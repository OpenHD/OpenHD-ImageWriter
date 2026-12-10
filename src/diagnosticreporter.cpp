/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "diagnosticreporter.h"
#include "appupdater.h"
#include "imager_build_version.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrlQuery>

#include <deque>

namespace {
constexpr int MAX_LINES = 3000;
constexpr int MAX_TEXT = 4000;
const char *USER_AGENT = "OpenHD-ImageWriter-report";

QMutex logMutex;
std::deque<QString> &lines()
{
    static std::deque<QString> kept;
    return kept;
}
QtMessageHandler previousHandler = nullptr;

void capture(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    static const char *const names[] = {"debug", "warning", "critical", "fatal", "info"};
    const int index = int(type);
    DiagnosticReporter::logLine(QStringLiteral("%1 %2 %3")
                                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                         QLatin1String(index >= 0 && index < 5 ? names[index] : "?"), message));
    if (previousHandler)
        previousHandler(type, context, message);
}
}

DiagnosticReporter::DiagnosticReporter(QObject *parent) : QObject(parent) {}

void DiagnosticReporter::installLogCapture()
{
    // Chained, so that --debug and the default output keep working
    QtMessageHandler before = qInstallMessageHandler(capture);
    if (before != capture)
        previousHandler = before;
}

void DiagnosticReporter::logLine(const QString &line)
{
    QMutexLocker lock(&logMutex);
    // Scrubbed before it is cut: a cut could separate a password from its name
    lines().push_back(scrub(line).left(2000));
    while (int(lines().size()) > MAX_LINES)
        lines().pop_front();
}

QStringList DiagnosticReporter::recentLog()
{
    QMutexLocker lock(&logMutex);
    return QStringList(lines().begin(), lines().end());
}

QString DiagnosticReporter::scrub(QString text)
{
    static const QRegularExpression secrets(
        QStringLiteral(R"((?i)\b(pass(?:word|wd)?|psk|secret|token|api[_-]?key|wifi_?pw|ssh[_-]?key)(\s*[:=]\s*)("[^"]*(?:"|$)|'[^']*(?:'|$)|\S+))"));
    text.replace(secrets, QStringLiteral("\\1\\2<removed>"));
    // JSON and quoted names: "password": "x", 'psk' = 'x'
    static const QRegularExpression quoted(
        QStringLiteral(R"((?i)(["'](?:pass(?:word|wd)?|psk|secret|token|api[_-]?key|wifi_?pw|ssh[_-]?key)["']\s*[:=]\s*)("(?:[^"\\]|\\.)*(?:"|\\?$)|'(?:[^'\\]|\\.)*(?:'|\\?$)|[^\s,}]+))"));
    text.replace(quoted, QStringLiteral("\\1\"<removed>\""));
    // Igor tester tokens, wherever they appear
    static const QRegularExpression testerToken(QStringLiteral(R"(igor_t_[0-9a-f]{16,})"));
    text.replace(testerToken, QStringLiteral("<removed>"));
    // The user name in paths: C:\Users\jane, /home/jane, /Users/jane
    static const QRegularExpression home(QStringLiteral(R"((?i)([\\/](?:users|home)[\\/])[^\\/\s"']+)"));
    text.replace(home, QStringLiteral("\\1<user>"));
    return text;
}

DiagnosticReporter::Facts DiagnosticReporter::facts(const QString &text, const QString &contact, const QString &lastError,
                                                    const QString &image, const QString &storage, bool includeLog) const
{
    Facts f;
    // Scrubbed before they are cut, for the same reason
    f.text = scrub(text.trimmed()).left(MAX_TEXT);
    f.contact = scrub(contact.trimmed()).left(200);
    f.lastError = lastError.trimmed();
    f.image = image.trimmed();
    f.storage = storage.trimmed();
    f.version = QStringLiteral(IMAGER_VERSION_STR);
    f.includeLog = includeLog;
    return f;
}

QJsonObject DiagnosticReporter::manifest(const Facts &f, qint64 bundleSize)
{
    // Without markup, numbers and paths the same error is the same text on every computer; Igor groups by it
    QString signature = f.lastError;
    signature.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    signature = scrub(signature.section(QLatin1Char('\n'), 0, 0)).simplified().left(300);
    QJsonObject hardware;
    if (!f.image.isEmpty())
        hardware.insert(QStringLiteral("image"), QJsonArray{scrub(f.image).left(120)});
    if (!f.storage.isEmpty())
        hardware.insert(QStringLiteral("storage"), QJsonArray{scrub(f.storage).left(120)});
    QString text = f.text;
    if (text.isEmpty() && signature.isEmpty())
        text = QStringLiteral("(no description)");
    return QJsonObject{
        {QStringLiteral("format"), 1},
        {QStringLiteral("source"), QStringLiteral("imagewriter")},
        {QStringLiteral("app"), QJsonObject{{QStringLiteral("name"), QStringLiteral("ImageWriter")}, {QStringLiteral("version"), f.version}}},
        {QStringLiteral("openhd"), QString()},
        {QStringLiteral("side"), QString()},
        {QStringLiteral("platform"), QJsonObject{
             {QStringLiteral("board"), QString()},
             {QStringLiteral("os"), QSysInfo::prettyProductName().left(60)},
             {QStringLiteral("kernel"), QSysInfo::kernelVersion().left(60)},
             {QStringLiteral("arch"), QSysInfo::currentCpuArchitecture()}}},
        {QStringLiteral("hardware"), hardware},
        {QStringLiteral("crash"), false},
        {QStringLiteral("signature"), signature},
        {QStringLiteral("text"), scrub(text)},
        {QStringLiteral("contact"), f.contact},
        {QStringLiteral("files"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("imagewriter-report.txt")},
                                                          {QStringLiteral("size"), bundleSize},
                                                          {QStringLiteral("what"), f.includeLog ? QStringLiteral("log") : QStringLiteral("system")}}}},
        {QStringLiteral("createdAt"), QDateTime::currentSecsSinceEpoch()},
    };
}

QByteArray DiagnosticReporter::bundle(const Facts &f)
{
    QStringList out;
    out << QStringLiteral("OpenHD ImageWriter %1").arg(f.version)
        << QStringLiteral("Made: %1").arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODate))
        << QStringLiteral("System: %1 (%2, kernel %3, %4)").arg(QSysInfo::prettyProductName(), QSysInfo::productType(),
                                                                  QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture())
        << QStringLiteral("Image: %1").arg(f.image.isEmpty() ? QStringLiteral("-") : f.image)
        << QStringLiteral("Storage: %1").arg(f.storage.isEmpty() ? QStringLiteral("-") : f.storage)
        << QString()
        << QStringLiteral("## What happened") << (f.text.isEmpty() ? QStringLiteral("-") : f.text)
        << QString()
        << QStringLiteral("## Last error") << (f.lastError.isEmpty() ? QStringLiteral("-") : f.lastError)
        << QString();
    if (f.includeLog) {
        out << QStringLiteral("## Recent messages");
        out << recentLog();
    }
    return scrub(out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
}

QString DiagnosticReporter::preview(const QString &text, const QString &contact, const QString &lastError,
                                    const QString &image, const QString &storage, bool includeLog) const
{
    return QString::fromUtf8(bundle(facts(text, contact, lastError, image, storage, includeLog)));
}

void DiagnosticReporter::setState(const QString &state, const QString &error)
{
    _state = state;
    _error = error;
    emit changed();
}

void DiagnosticReporter::reset()
{
    if (_reply)
        _reply->abort();
    _code.clear();
    _statusUrl.clear();
    _similar = 0;
    setState(QStringLiteral("idle"));
}

void DiagnosticReporter::send(const QString &igorUrl, const QString &token, const QString &text, const QString &contact,
                              const QString &lastError, const QString &image, const QString &storage, bool includeLog)
{
    if (_state == QLatin1String("sending"))
        return;
    const QUrl url(igorUrl + QStringLiteral("/api/reports"));
    // Logs travel encrypted, or stay on this computer (local tests)
    if (!AppUpdater::mayCarryToken(url)) {
        setState(QStringLiteral("failed"), tr("Reports are only sent over https."));
        return;
    }
    const Facts f = facts(text, contact, lastError, image, storage, includeLog);
    const QByteArray data = bundle(f);
    QNetworkRequest request(url);
    // Igor never redirects these; following one could carry the log elsewhere
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(USER_AGENT));
    if (!token.isEmpty())
        request.setRawHeader("X-Igor-Tester", token.toUtf8());
    _code.clear();
    _statusUrl.clear();
    setState(QStringLiteral("sending"));
    QNetworkReply *reply = _net.post(request, QJsonDocument(manifest(f, data.size())).toJson(QJsonDocument::Compact));
    _reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, igorUrl, data]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429 || status == 503) { setState(QStringLiteral("failed"), tr("Too many reports right now. Please try again later.")); return; }
        if (status >= 300 && status < 400) { setState(QStringLiteral("failed"), tr("Igor answered with a redirect; the report was not sent.")); return; }
        if (reply->error() != QNetworkReply::NoError) { setState(QStringLiteral("failed"), reply->errorString()); return; }
        const QJsonObject got = QJsonDocument::fromJson(reply->readAll()).object();
        const QString code = got.value(QStringLiteral("code")).toString(), key = got.value(QStringLiteral("key")).toString();
        if (code.isEmpty() || key.isEmpty()) { setState(QStringLiteral("failed"), tr("Igor's answer could not be read.")); return; }
        _code = code;
        _statusUrl = igorUrl + QStringLiteral("/report/") + code;
        _similar = got.value(QStringLiteral("similar")).toInt();
        if (data.size() > got.value(QStringLiteral("maxSize")).toDouble(1e9)) { setState(QStringLiteral("sent")); return; }
        upload(igorUrl, code, key, data);
    });
}

void DiagnosticReporter::upload(const QString &igorUrl, const QString &code, const QString &key, const QByteArray &data)
{
    QUrl url(igorUrl + QStringLiteral("/api/reports/") + code + QStringLiteral("/bundle"));
    url.setQuery(QUrlQuery{{QStringLiteral("name"), QStringLiteral("imagewriter-report.txt")}});
    QNetworkRequest request(url);
    // Igor never redirects these; following one could carry the log elsewhere
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(60000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(USER_AGENT));
    request.setRawHeader("X-Igor-Report-Key", key.toUtf8());
    QNetworkReply *reply = _net.put(request, data);
    _reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        // The report is there even if the log did not make it; the team still sees the description
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || (status >= 300 && status < 400))
            qWarning() << "Report" << _code << "arrived without its log:" << (status >= 300 && status < 400 ? QStringLiteral("redirect refused") : reply->errorString());
        setState(QStringLiteral("sent"));
    });
}

QString DiagnosticReporter::saveToFile(const QString &text, const QString &contact, const QString &lastError,
                                       const QString &image, const QString &storage, bool includeLog)
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QDir::homePath();
    const QString path = QDir(dir).filePath(QStringLiteral("imagewriter-report-%1.txt")
                                                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    // Complete or not at all, also when the disk is full
    QSaveFile file(path);
    const QByteArray data = bundle(facts(text, contact, lastError, image, storage, includeLog));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        return QString();
    return QDir::toNativeSeparators(path);
}
