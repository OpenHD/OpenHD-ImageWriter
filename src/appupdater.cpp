/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "appupdater.h"
#include "imager_build_version.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrlQuery>
#include <QVersionNumber>

namespace {
const char *APP = "imagewriter";
const qint64 MAX_SIZE = 2LL << 30; // an installer, not an image
}

AppUpdater::AppUpdater(QObject *parent)
    : QObject(parent), _platform(detectPlatform())
{
}

QString AppUpdater::currentVersion() const
{
    return QStringLiteral(IMAGER_VERSION_STR);
}

QString AppUpdater::detectPlatform()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("imagewriter-windows");
#elif defined(Q_OS_MACOS)
#  if defined(Q_PROCESSOR_ARM)
    return QStringLiteral("imagewriter-macos-arm64");
#  else
    return QStringLiteral("imagewriter-macos-x64");
#  endif
#elif defined(Q_OS_LINUX)
    // Only our .deb can be replaced by our .deb; AUR and self-built ones update their own way
    if (!QFileInfo::exists(QStringLiteral("/var/lib/dpkg/info/openhdimagewriter.list")))
        return QString();
    QFile release(QStringLiteral("/etc/os-release"));
    if (!release.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    QTextStream in(&release);
    QString id, codename;
    while (!in.atEnd()) {
        const QString line = in.readLine();
        const QString value = line.section(QLatin1Char('='), 1).remove(QLatin1Char('"')).trimmed();
        if (line.startsWith(QLatin1String("ID="))) id = value;
        else if (line.startsWith(QLatin1String("VERSION_CODENAME="))) codename = value;
        else if (line.startsWith(QLatin1String("UBUNTU_CODENAME="))) codename = value; // Mint and others name Ubuntu's here
    }
    return codename.isEmpty() ? QString() : QStringLiteral("imagewriter-ubuntu-") + codename;
#else
    return QString();
#endif
}

bool AppUpdater::newer(const QString &a, const QString &b)
{
    return QVersionNumber::fromString(a) > QVersionNumber::fromString(b);
}

QString AppUpdater::installHint() const
{
#if defined(Q_OS_WIN)
    return tr("The installer starts and the ImageWriter closes.");
#elif defined(Q_OS_MACOS)
    return tr("The disk image opens; drag the ImageWriter into Applications.");
#else
    return tr("The package opens in your software installer.");
#endif
}

void AppUpdater::setState(const QString &state, const QString &error)
{
    _state = state;
    _error = error;
    emit changed();
}

void AppUpdater::check(const QString &igorUrl, const QString &token, const QString &channel)
{
    if (_state == QLatin1String("checking") || _state == QLatin1String("downloading"))
        return;
    QUrl url(igorUrl + QStringLiteral("/api/apps/") + QLatin1String(APP));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("channel"), channel.isEmpty() ? QStringLiteral("stable") : channel);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(15000);
    if (!token.isEmpty())
        request.setRawHeader("X-Igor-Tester", token.toUtf8());
    setState(QStringLiteral("checking"));
    QNetworkReply *reply = _net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) { setState(QStringLiteral("current")); return; } // nothing released yet
        if (reply->error() != QNetworkReply::NoError) { setState(QStringLiteral("failed"), reply->errorString()); return; }
        if (!take(reply->readAll(), currentVersion()))
            setState(QStringLiteral("current"));
    });
}

bool AppUpdater::take(const QByteArray &json, const QString &current)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    _channel = o.value(QStringLiteral("channel")).toString(QStringLiteral("stable"));
    _channels.clear();
    for (const QJsonValue &c : o.value(QStringLiteral("channels")).toArray())
        _channels << c.toString();
    _page = o.value(QStringLiteral("page")).toString();
    _url.clear(); _sha256.clear(); _filename.clear(); _size = 0;

    // The newest version for this platform; without an installer for it, the newest at all (with the download page)
    QString latest = o.value(QStringLiteral("latest")).toObject().value(QStringLiteral("version")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("platforms")).toArray()) {
        const QJsonObject p = v.toObject();
        if (_platform.isEmpty() || p.value(QStringLiteral("slug")).toString() != _platform)
            continue;
        latest = p.value(QStringLiteral("version")).toString();
        const QUrl url(p.value(QStringLiteral("url")).toString());
        const QString sha = p.value(QStringLiteral("sha256")).toString();
        const QString filename = QFileInfo(p.value(QStringLiteral("filename")).toString()).fileName();
        const qint64 size = qint64(p.value(QStringLiteral("size")).toDouble());
        if (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")) {
            if (sha.size() == 64 && !filename.isEmpty() && size > 0 && size < MAX_SIZE) {
                _url = url; _sha256 = sha.toLower(); _filename = filename; _size = size;
            }
        }
    }
    if (latest.isEmpty() || !newer(latest, current)) {
        _version.clear();
        return false;
    }
    _version = latest;
    // What is new in every version between this one and the new one
    QStringList parts;
    for (const QJsonValue &v : o.value(QStringLiteral("releases")).toArray()) {
        const QJsonObject r = v.toObject();
        const QString version = r.value(QStringLiteral("version")).toString();
        const QString text = r.value(QStringLiteral("notes")).toString().trimmed();
        if (text.isEmpty() || !newer(version, current) || newer(version, latest))
            continue;
        const QString title = r.value(QStringLiteral("title")).toString();
        parts << QStringLiteral("## ") + version + (title.isEmpty() ? QString() : QStringLiteral(" – ") + title) + QStringLiteral("\n\n") + text;
    }
    _notes = parts.join(QStringLiteral("\n\n"));
    _progress = 0;
    setState(QStringLiteral("available"));
    return true;
}

void AppUpdater::download()
{
    if (_url.isEmpty() || _state == QLatin1String("downloading"))
        return;
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    _path = QDir(dir).filePath(_filename);
    _file.setFileName(_path + QStringLiteral(".part"));
    if (!_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setState(QStringLiteral("failed"), tr("Cannot write to %1").arg(dir));
        return;
    }
    _hash.reset();
    _progress = 0;
    emit progressChanged();
    QNetworkRequest request(_url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    _reply = _net.get(request);
    setState(QStringLiteral("downloading"));
    connect(_reply, &QNetworkReply::readyRead, this, [this]() {
        const QByteArray data = _reply->readAll();
        _hash.addData(data);
        _file.write(data);
        if (_file.size() > _size) _reply->abort();
    });
    connect(_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64) {
        _progress = _size > 0 ? double(received) / double(_size) : 0;
        emit progressChanged();
    });
    connect(_reply, &QNetworkReply::finished, this, &AppUpdater::finishDownload);
}

void AppUpdater::finishDownload()
{
    QNetworkReply *reply = _reply;
    if (!reply) return;
    reply->deleteLater();
    _file.write(reply->readAll());
    _file.close();
    const bool cancelled = reply->error() == QNetworkReply::OperationCanceledError && _file.size() <= _size;
    if (reply->error() != QNetworkReply::NoError && !cancelled) {
        _file.remove();
        setState(QStringLiteral("failed"), reply->errorString());
        return;
    }
    if (cancelled) { _file.remove(); setState(QStringLiteral("available")); return; }
    const QString sha = QString::fromLatin1(_hash.result().toHex());
    if (_file.size() != _size || sha != _sha256) {
        _file.remove();
        setState(QStringLiteral("failed"), tr("The download is damaged (checksum does not match). Please try again."));
        return;
    }
    QFile::remove(_path);
    if (!_file.rename(_path)) {
        setState(QStringLiteral("failed"), tr("Cannot save %1").arg(_path));
        return;
    }
    _progress = 1;
    emit progressChanged();
    setState(QStringLiteral("ready"));
}

void AppUpdater::cancel()
{
    if (_reply) _reply->abort();
}

bool AppUpdater::install()
{
    if (_state != QLatin1String("ready"))
        return false;
#if defined(Q_OS_WIN)
    if (!QProcess::startDetached(_path, QStringList())) {
        setState(QStringLiteral("failed"), tr("The installer could not be started: %1").arg(_path));
        return false;
    }
    emit quitRequested();
    return true;
#else
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(_path))) {
        setState(QStringLiteral("failed"), tr("Could not open %1; it is in your downloads.").arg(_path));
        return false;
    }
    return true;
#endif
}
