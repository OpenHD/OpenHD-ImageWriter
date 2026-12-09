#ifndef APPUPDATER_H
#define APPUPDATER_H

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Looks for a newer ImageWriter in Igor (/api/apps/imagewriter), downloads the installer for this
 * platform, checks its SHA-256 and starts it. The update channel (stable, testing, development) is a
 * setting; testing and development need a tester invitation, otherwise Igor answers for stable.
 */

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>

class QNetworkReply;

class AppUpdater : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString channel READ channel NOTIFY changed)
    Q_PROPERTY(QStringList channels READ channels NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(QString page READ page NOTIFY changed)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    Q_PROPERTY(QString installHint READ installHint NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QString file READ file NOTIFY changed)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)

public:
    /* idle, checking, current, available, downloading, ready, failed */
    explicit AppUpdater(QObject *parent = nullptr);

    /* igorUrl without trailing slash; token: tester token or empty; channel: stable, testing or development */
    Q_INVOKABLE void check(const QString &igorUrl, const QString &token, const QString &channel);
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancel();
    /* Checks the downloaded file once more, then starts the installer (Windows) or opens it;
       true when it could be started. Refused while busy() says a card or device is being written. */
    Q_INVOKABLE bool install();

    QString state() const { return _state; }
    QString version() const { return _version; }
    QString channel() const { return _channel; }
    QStringList channels() const { return _channels; }
    QString notes() const { return _notes; }
    QString page() const { return _page; }
    bool canInstall() const { return !_url.isEmpty(); }
    QString installHint() const;
    double progress() const { return _progress; }
    QString error() const { return _error; }
    QString platform() const { return _platform; }
    /* Where the installer was saved */
    QString file() const { return _path; }
    QString currentVersion() const;

    /* The platform this build asks Igor for, e.g. imagewriter-windows; empty if the installation is not managed by an installer of ours */
    static QString detectPlatform();
    /* Version a is newer than b, by numbers */
    static bool newer(const QString &a, const QString &b);
    /* The tester token only travels encrypted, or to this computer (local tests) */
    static bool mayCarryToken(const QUrl &url);
    /* For tests and odd installations */
    void setPlatform(const QString &platform) { _platform = platform; }
    /* Where installers are saved; default: the downloads folder, else the temporary one */
    void setDownloadDir(const QString &dir) { _downloadDir = dir; }
    /* Asked before installing: true while writing must not be interrupted */
    void setBusy(std::function<bool()> busy) { _busy = std::move(busy); }
    /* Reads Igor's answer; used by tests too */
    bool take(const QByteArray &json, const QString &current);

signals:
    void changed();
    void progressChanged();
    /* After install() on Windows: the installer runs and the ImageWriter should close */
    void quitRequested();

private:
    void setState(const QString &state, const QString &error = QString());
    void finishDownload();
    QString freePath(const QString &dir) const;

    QNetworkAccessManager _net;
    QPointer<QNetworkReply> _reply;
    QFile _file;
    QCryptographicHash _hash{QCryptographicHash::Sha256};
    QString _platform, _state = QStringLiteral("idle"), _version, _channel, _notes, _page, _error;
    QStringList _channels;
    QUrl _url;
    QString _sha256, _filename, _path, _downloadDir;
    std::function<bool()> _busy;
    qint64 _size = 0;
    double _progress = 0;
};

#endif // APPUPDATER_H
