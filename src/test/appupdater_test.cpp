/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 *
 * The ImageWriter reads Igor's update answer (/api/apps/imagewriter), downloads the installer of its
 * platform and refuses one whose checksum does not match.
 */

#include "appupdater.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QTextStream>

static int failures = 0;
static void ok(bool c, const char *what) { QTextStream(stdout) << (c ? "ok   " : "FAIL ") << what << "\n"; if (!c) ++failures; }

static QByteArray feed(const QString &url, const QByteArray &sha, qint64 size)
{
    return QStringLiteral(R"({"product":"imagewriter","name":"ImageWriter","page":"https://igor.example/apps/imagewriter",
      "channel":"testing","channels":["stable","testing","development"],
      "latest":{"version":"4.2.30","channel":"testing","title":"","notes":"newest"},
      "releases":[{"version":"4.2.30","channel":"testing","title":"Swift","notes":"- faster"},
                  {"version":"4.2.20","channel":"stable","title":"","notes":"- igor"},
                  {"version":"4.2.5","channel":"stable","title":"","notes":"- old"}],
      "platforms":[{"slug":"imagewriter-windows","version":"4.2.30","url":"%1","sha256":"%2","size":%3,"filename":"../setup.exe"},
                   {"slug":"imagewriter-ubuntu-noble","version":"4.2.20","url":"%1","sha256":"%2","size":%3,"filename":"iw.deb"}]})")
        .arg(url, QString::fromLatin1(sha)).arg(size).toUtf8();
}

/* Answers every request with the same body */
class OneFile : public QTcpServer {
public:
    QByteArray body;
    OneFile() {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [this, s]() {
                s->readAll();
                s->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
        listen(QHostAddress::LocalHost);
    }
};

static void waitFor(AppUpdater &u, const QStringList &states)
{
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    QObject::connect(&u, &AppUpdater::changed, &loop, [&]() { if (states.contains(u.state())) loop.quit(); });
    if (!states.contains(u.state())) loop.exec();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    ok(AppUpdater::newer("4.2.117", "4.2.98") && !AppUpdater::newer("4.2.5", "4.2.5") && AppUpdater::newer("4.10.0", "4.9.9"), "versions compare by numbers");

    const QByteArray installer = "installer bytes";
    const QByteArray sha = QCryptographicHash::hash(installer, QCryptographicHash::Sha256).toHex();
    OneFile server; server.body = installer;
    const QString url = QStringLiteral("http://127.0.0.1:%1/setup.exe").arg(server.serverPort());

    AppUpdater windows; windows.setPlatform("imagewriter-windows");
    ok(!windows.take(feed(url, sha, installer.size()), "4.2.30"), "the newest version is no update");
    ok(windows.take(feed(url, sha, installer.size()), "4.2.10"), "an older version gets the update");
    ok(windows.version() == "4.2.30" && windows.canInstall() && windows.channel() == "testing", "of its platform, with an installer");
    ok(windows.channels().size() == 3, "testers may choose a channel");
    ok(windows.notes().contains("4.2.30 – Swift") && windows.notes().contains("igor") && !windows.notes().contains("old"), "the texts of the versions in between");

    AppUpdater ubuntu; ubuntu.setPlatform("imagewriter-ubuntu-noble");
    ok(ubuntu.take(feed(url, sha, installer.size()), "4.2.10") && ubuntu.version() == "4.2.20", "a platform may lag behind");
    ok(!ubuntu.notes().contains("Swift"), "and gets only its own texts");

    AppUpdater other; other.setPlatform("");
    ok(other.take(feed(url, sha, installer.size()), "4.2.10") && !other.canInstall() && other.version() == "4.2.30", "without installer: only the download page");

    windows.download();
    waitFor(windows, {"ready", "failed"});
    ok(windows.state() == "ready", "the download is checked and kept");
    const QString saved = windows.file();
    const QString folder = QFileInfo(saved).absolutePath();
    QFile file(saved);
    ok(QFileInfo(saved).fileName() == "setup.exe" && (folder == QFileInfo(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).absoluteFilePath()
        || folder == QFileInfo(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).absoluteFilePath()), "under its own name, in the downloads (or temp)");
    ok(file.open(QIODevice::ReadOnly) && file.readAll() == installer, "with the checked content");
    file.close(); file.remove();

    AppUpdater damaged; damaged.setPlatform("imagewriter-windows");
    damaged.take(feed(url, QByteArray(64, 'a'), installer.size()), "4.2.10");
    damaged.download();
    waitFor(damaged, {"ready", "failed"});
    ok(damaged.state() == "failed" && !QFile::exists(saved), "a wrong checksum is refused and nothing stays");

    return failures ? 1 : 0;
}
