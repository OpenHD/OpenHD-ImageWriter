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
#include <QTemporaryDir>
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

    ok(AppUpdater::mayCarryToken(QUrl("https://igor.openhdfpv.org/api/apps/imagewriter"))
       && AppUpdater::mayCarryToken(QUrl("http://igor.localhost:8088/api"))
       && AppUpdater::mayCarryToken(QUrl("http://127.0.0.1:9/api"))
       && !AppUpdater::mayCarryToken(QUrl("http://catalog.example/api"))
       && !AppUpdater::mayCarryToken(QUrl("http://localhost.example.com/api")), "the tester token only goes over https or to this computer");

    // Everything happens in a folder of its own; a file of the same name that is already there stays as it is
    QTemporaryDir dir;
    windows.setDownloadDir(dir.path());
    QFile mine(dir.filePath("setup.exe"));
    ok(mine.open(QIODevice::WriteOnly) && mine.write("the user's own file") > 0, "a file of the same name exists");
    mine.close();
    windows.download();
    waitFor(windows, {"ready", "failed"});
    ok(windows.state() == "ready", "the download is checked and kept");
    const QString saved = windows.file();
    QFile file(saved);
    ok(QFileInfo(saved).fileName() == "setup (1).exe" && QFileInfo(saved).absolutePath() == QFileInfo(dir.path()).absoluteFilePath(),
       "under a free name next to it, never ../ outside");
    ok(file.open(QIODevice::ReadOnly) && file.readAll() == installer, "with the checked content");
    file.close();
    ok(mine.open(QIODevice::ReadOnly) && mine.readAll() == "the user's own file", "the existing file is untouched");
    mine.close();

    // A checked download stays as it is: no new check or download replaces what it is checked against
    windows.check(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()), QString(), "stable");
    windows.download();
    ok(windows.state() == "ready", "a new check or download waits until the checked one is installed or dropped");

    OneFile broken; broken.body = "<html>not json</html>";
    AppUpdater confused; confused.setPlatform("imagewriter-windows");
    confused.check(QStringLiteral("http://127.0.0.1:%1").arg(broken.serverPort()), QString(), "stable");
    waitFor(confused, {"current", "failed", "available"});
    ok(confused.state() == "failed", "an answer that is not JSON is a failure, not 'newest version'");

    AppUpdater plain; plain.setPlatform("imagewriter-windows");
    plain.check(QStringLiteral("http://igor.example"), QString(), "stable");
    ok(plain.state() == "failed", "update answers are only taken over https (or from this computer)");

    // Not while a card is written
    bool writing = true;
    windows.setBusy([&writing]() { return writing; });
    ok(!windows.install() && windows.state() == "ready" && !windows.error().isEmpty(), "installing waits while writing");

    // Swapped after the check: not started
    writing = false;
    ok(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("evil bytes here") > 0, "someone swaps the file");
    file.close();
    ok(!windows.install() && windows.state() == "failed", "a changed file is not started");

    AppUpdater damaged; damaged.setPlatform("imagewriter-windows");
    damaged.setDownloadDir(dir.path());
    damaged.take(feed(url, QByteArray(64, 'a'), installer.size()), "4.2.10");
    damaged.download();
    waitFor(damaged, {"ready", "failed"});
    ok(damaged.state() == "failed" && !QFile::exists(damaged.file()) && !QFile::exists(damaged.file() + ".part"), "a wrong checksum is refused and nothing stays");

    return failures ? 1 : 0;
}
