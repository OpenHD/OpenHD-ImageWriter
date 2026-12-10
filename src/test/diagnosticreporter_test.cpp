/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 *
 * "Report a problem": what a report holds, what it never holds, and the two steps to Igor
 * (POST /api/reports, PUT /api/reports/<code>/bundle) against a small fake Igor.
 */

#include "diagnosticreporter.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimer>
#include <QTemporaryDir>
#include <QFile>

static int failures = 0;
static void ok(bool c, const char *what) { QTextStream(stdout) << (c ? "ok   " : "FAIL ") << what << "\n"; if (!c) ++failures; }

/* Igor's two steps, as far as the ImageWriter needs them */
class FakeIgor : public QTcpServer {
public:
    QByteArray manifest, bundle, tester, key, agent;
    int postStatus = 200;
    FakeIgor() {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *s = nextPendingConnection()) {
                auto buffer = new QByteArray;
                connect(s, &QTcpSocket::readyRead, s, [this, s, buffer]() {
                    buffer->append(s->readAll());
                    const int end = buffer->indexOf("\r\n\r\n");
                    if (end < 0) return;
                    const QByteArray head = buffer->left(end);
                    QByteArray length = "0";
                    for (const QByteArray &line : head.split('\n')) {
                        const QByteArray l = line.trimmed();
                        if (l.toLower().startsWith("content-length:")) length = l.mid(15).trimmed();
                        if (l.toLower().startsWith("x-igor-tester:")) tester = l.mid(14).trimmed();
                        if (l.toLower().startsWith("x-igor-report-key:")) key = l.mid(18).trimmed();
                        if (l.toLower().startsWith("user-agent:")) agent = l.mid(11).trimmed();
                    }
                    if (buffer->size() - end - 4 < length.toInt()) return;
                    const QByteArray body = buffer->mid(end + 4, length.toInt());
                    QByteArray answer;
                    if (head.startsWith("POST /api/reports ")) {
                        manifest = body;
                        answer = postStatus == 200
                            ? QByteArray(R"({"code":"K7M3QX9PRT","key":"secretkey","maxSize":1000000,"status":"/report/K7M3QX9PRT","similar":2})")
                            : QByteArray();
                        s->write("HTTP/1.1 " + QByteArray::number(postStatus) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                                 + QByteArray::number(answer.size()) + "\r\nConnection: close\r\n\r\n" + answer);
                    } else if (head.startsWith("POST /moved/api/reports ")) {
                        s->write("HTTP/1.1 307 Moved\r\nLocation: http://192.0.2.1/api/reports\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    } else if (head.startsWith("PUT /api/reports/K7M3QX9PRT/bundle")) {
                        bundle = body;
                        s->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
                    } else {
                        s->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    }
                    s->flush();
                    s->disconnectFromHost();
                    delete buffer;
                });
            }
        });
    }
};

static bool waitFor(DiagnosticReporter &r)
{
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    QObject::connect(&r, &DiagnosticReporter::changed, &loop, [&]() { if (r.state() != QLatin1String("sending")) loop.quit(); });
    if (r.state() == QLatin1String("sending")) loop.exec();
    return r.state() != QLatin1String("sending");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    DiagnosticReporter::installLogCapture();
    qWarning("Verify failed at 87%% on /home/jane/Downloads/openhd.img password=hunter22");
    qInfo("token: igor_t_0123456789abcdef0123456789abcdef");

    // Scrubbing
    ok(DiagnosticReporter::scrub(QStringLiteral("psk: \"my wifi\" rest")) == QStringLiteral("psk: <removed> rest"), "passwords and keys are removed");
    ok(DiagnosticReporter::scrub(QStringLiteral("C:\\Users\\jane\\Downloads\\x.img")) == QStringLiteral("C:\\Users\\<user>\\Downloads\\x.img"), "user names in paths are removed");
    ok(DiagnosticReporter::scrub(QStringLiteral("mcs=3 size=8 GB")) == QStringLiteral("mcs=3 size=8 GB"), "ordinary words stay");
    ok(DiagnosticReporter::scrub(QStringLiteral(R"({"password":"s3cr\"et","ssid":"Home"})")) == QStringLiteral(R"({"password":"<removed>","ssid":"Home"})"),
       "quoted JSON passwords are removed");
    {
        // A long description cut inside a password: the cut is made after scrubbing
        const QString longText = QStringLiteral(R"({"notes":")") + QString(3950, QLatin1Char('x')) + QStringLiteral(R"(","password":"correct horse battery staple"})");
        DiagnosticReporter rr;
        const QString shown = rr.preview(longText, QString(), QString(), QString(), QString(), false);
        ok(!shown.contains(QStringLiteral("horse")), "a password cut off at the end is still removed");
        ok(!DiagnosticReporter::scrub(QStringLiteral(R"({"psk":"half open)")).contains(QStringLiteral("half")), "an unterminated quoted value is removed");
        ok(!DiagnosticReporter::scrub(QStringLiteral(R"({"psk":"half open\)")).contains(QStringLiteral("open")), "also when it ends in a backslash");
    }

    // Content
    DiagnosticReporter::Facts f;
    f.text = QStringLiteral("Verifying fails");
    f.lastError = QStringLiteral("<b>Verifying write failed.</b> Contents of SD card is different from what was written to it.\nMore lines");
    f.image = QStringLiteral("OpenHD 2.6.4 Raspberry Pi");
    f.storage = QStringLiteral("Generic SD 32 GB");
    f.version = QStringLiteral("2.1.0");
    const QByteArray bundle = DiagnosticReporter::bundle(f);
    ok(bundle.contains("Verifying fails") && bundle.contains("Generic SD 32 GB"), "the report says what happened and what was chosen");
    ok(bundle.contains("Verify failed at 87%"), "recent messages are in it");
    ok(!bundle.contains("hunter22") && !bundle.contains("igor_t_0123") && !bundle.contains("jane"), "no secrets and no user name in it");
    f.includeLog = false;
    ok(!DiagnosticReporter::bundle(f).contains("Verify failed at 87%"), "without the log when the user says so");
    f.includeLog = true;
    const QJsonObject m = DiagnosticReporter::manifest(f, bundle.size());
    ok(m.value(QStringLiteral("format")).toInt() == 1 && m.value(QStringLiteral("source")).toString() == QStringLiteral("imagewriter"), "manifest in Igor's format");
    ok(m.value(QStringLiteral("signature")).toString() == QStringLiteral("Verifying write failed. Contents of SD card is different from what was written to it."),
       "signature: the first line of the error, without markup");
    ok(m.value(QStringLiteral("side")).toString().isEmpty(), "no air or ground side for the ImageWriter");
    DiagnosticReporter::Facts empty;
    ok(!DiagnosticReporter::manifest(empty, 0).value(QStringLiteral("text")).toString().isEmpty(), "never an empty report, Igor would refuse it");

    // Sending
    FakeIgor igor;
    igor.listen(QHostAddress::LocalHost);
    const QString base = QStringLiteral("http://127.0.0.1:%1").arg(igor.serverPort());
    DiagnosticReporter r;
    r.send(base, QStringLiteral("igor_t_abc"), QStringLiteral("It broke"), QStringLiteral("pilot42"), f.lastError, f.image, f.storage, true);
    ok(waitFor(r) && r.state() == QStringLiteral("sent"), "a report is sent");
    ok(r.code() == QStringLiteral("K7M3QX9PRT") && r.statusUrl() == base + QStringLiteral("/report/K7M3QX9PRT") && r.similar() == 2, "the code and the status page are known");
    const QJsonObject sent = QJsonDocument::fromJson(igor.manifest).object();
    ok(sent.value(QStringLiteral("text")).toString() == QStringLiteral("It broke") && sent.value(QStringLiteral("contact")).toString() == QStringLiteral("pilot42"), "Igor gets the description");
    ok(igor.tester == "igor_t_abc", "a tester is known to the team");
    ok(igor.key == "secretkey" && igor.bundle.contains("It broke"), "the log follows with the key");
    ok(!igor.agent.contains("Qt") || igor.agent == "OpenHD-ImageWriter-report", "own user agent");

    igor.postStatus = 429;
    r.reset();
    r.send(base, QString(), QStringLiteral("again"), QString(), QString(), QString(), QString(), false);
    ok(waitFor(r) && r.state() == QStringLiteral("failed") && !r.error().isEmpty(), "too many reports: a clear message");

    r.reset();
    r.send(QStringLiteral("http://igor.example"), QString(), QStringLiteral("x"), QString(), QString(), QString(), QString(), true);
    ok(r.state() == QStringLiteral("failed"), "logs never travel unencrypted to another computer");

    igor.postStatus = 200;
    r.reset();
    r.send(base + QStringLiteral("/moved"), QString(), QStringLiteral("x"), QString(), QString(), QString(), QString(), true);
    ok(waitFor(r) && r.state() == QStringLiteral("failed"), "redirects are not followed");

    QTemporaryDir home;
    qputenv("HOME", home.path().toUtf8());
    const QString saved = r.saveToFile(QStringLiteral("offline"), QString(), QString(), QString(), QString(), false);
    QFile savedFile(saved);
    ok(!saved.isEmpty() && savedFile.open(QIODevice::ReadOnly) && savedFile.readAll().contains("offline"), "a report can be saved as a file");

    QTextStream(stdout) << (failures ? "FAILED\n" : "all ok\n");
    return failures ? 1 : 0;
}
