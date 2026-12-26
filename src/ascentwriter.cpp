// SPDX-License-Identifier: Apache-2.0
#include "ascentwriter.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QSerialPort>
#include <QSerialPortInfo>

namespace {
QByteArray download(const QUrl &url, const QByteArray &digest) {
    if (url.scheme() != "https" || digest.size() != 64 || !Ascent::isAir(url))
        throw QStringLiteral("Missing firmware checksum or insecure download URL.");
    QNetworkAccessManager network;
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto reply = network.get(req);
    const int limit = 56*1024*1024;
    reply->setReadBufferSize(limit+1);
    QEventLoop loop;
    QObject::connect(reply,&QNetworkReply::readyRead,&loop,[=] {
        if (reply->bytesAvailable() > limit) reply->abort();
    });
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    QTimer::singleShot(180000,reply,&QNetworkReply::abort);
    if (!reply->isFinished()) loop.exec();
    if (reply->error() != QNetworkReply::NoError ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        throw QStringLiteral("Cannot download the Lite+ firmware. Check the connection and try again.");
    auto data = reply->readAll();
    if (data.size() > limit || QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex() != digest)
        throw QStringLiteral("Firmware SHA-256 does not match the catalog. No firmware sent.");
    return data;
}

class UsbLink final : public Ascent::Link {
    QSerialPort port;
    QByteArray incoming;
    QString location;
    quint32 seq = 0;
    bool afterReboot = false;

    static QList<QSerialPortInfo> ports() {
        QList<QSerialPortInfo> list;
        for (const auto &p : QSerialPortInfo::availablePorts()) {
#ifdef Q_OS_MACOS
            if (p.systemLocation().startsWith("/dev/tty.")) continue;
#endif
            const auto v = p.vendorIdentifier(), d = p.productIdentifier();
            if ((v == 0x1d76 && d == 0x0101) ||
                ((v == 0x4152 || v == 0x1d6b) && d == 0x8030))
                list << p;
        }
        if (list.size() > 1)
            throw QStringLiteral("Multiple Ascent ports found. Connect only the Lite+.");
        return list;
    }

    bool open(const QSerialPortInfo &p) {
        location = p.systemLocation();
        port.setPort(p);
        port.setBaudRate(115200);
        if (!port.open(QIODevice::ReadWrite)) return false;
        incoming.clear();
        port.clear();
        port.setDataTerminalReady(true);
        return true;
    }
public:
    QString connectUnit() {
        const auto devices = ports();
        if (devices.isEmpty()) throw QStringLiteral("Connect one Ascent Lite+ in USB serial mode and check again.");
        if (!open(devices.first()))
            throw QStringLiteral("Cannot open %1. Close other serial tools and check permissions.").arg(location);
        return devices.first().serialNumber();
    }
    void pause(int ms) override { QThread::msleep(ms); }
    void reconnect(int timeout) override {
        QElapsedTimer timer;
        timer.start();
        bool gone = port.error() == QSerialPort::ResourceError;
        port.close();
        while (timer.elapsed() < timeout) {
            const auto devices = ports();
            if (devices.isEmpty() || devices.first().systemLocation() != location) gone = true;
            if (gone && !devices.isEmpty() && open(devices.first())) {
                afterReboot = true;
                pause(500);
                return;
            }
            pause(100);
        }
        throw QStringLiteral("The USB port did not return after reboot.");
    }
    QByteArray request(quint32 cmd, const QByteArray &payload, int timeout) override {
        // USB enumerates before the Lite+ updater starts reading requests.
        // Retry only the read-only identity query, never a firmware command.
        if (afterReboot) {
            afterReboot = false;
            if (cmd == 60 && payload.isEmpty()) {
                for (int attempt = 0; attempt < 6; ++attempt) {
                    try { return request(cmd, payload, 2000); }
                    catch (const Ascent::Timeout &) {}
                }
            }
        }
        const auto packet = Ascent::frame(cmd,++seq,payload);
        QElapsedTimer timer;
        timer.start();
        if (port.write(packet) != packet.size()) throw Ascent::Disconnected();
        QByteArray reply;
        while (timer.elapsed() < timeout) {
            int left = int(timeout-timer.elapsed());
            if (left <= 0) break;
            if (port.bytesToWrite()) {
                if (port.waitForBytesWritten(qMin(left,200))) continue;
            } else {
                incoming += port.readAll();
                if (Ascent::takeReply(incoming,cmd,seq,reply)) return reply;
                if (port.waitForReadyRead(qMin(left,200))) continue;
            }
            if (port.error() != QSerialPort::NoError && port.error() != QSerialPort::TimeoutError)
                throw Ascent::Disconnected();
        }
        throw Ascent::Timeout{cmd};
    }
};
}

AscentWriter::AscentWriter() {
    connect(this,&AscentWriter::update,this,[this](int n, const QString &s) {
        value = n;
        message = s;
        emit changed();
    },Qt::QueuedConnection);
    connect(this,&QThread::finished,this,[this]() {
        wait();
        active = false;
        if (writing) {
            checked = false;
            image.clear();
        }
        power.removeBlock();
        emit changed();
    },Qt::QueuedConnection);
}
AscentWriter::~AscentWriter() { wait(); }
void AscentWriter::check(const QUrl &url, const QString &digest) {
    if (busy()) return;
    source = url;
    expectedHash = digest.toLatin1().toLower();
    checked = false;
    begin(false);
}
void AscentWriter::flash() {
    if (ready()) begin(true);
}
void AscentWriter::begin(bool write) {
    writing = write;
    active = true;
    value = 0;
    message = tr("Checking image and USB device…");
    power.applyBlock(tr("Ascent USB firmware update"));
    emit changed();
    start();
}
void AscentWriter::run() {
    QString reason;
    try {
        UsbLink usb;
        if (!writing) {
            if (source.isLocalFile()) {
                QFile f(source.toLocalFile());
                if (!f.open(QIODevice::ReadOnly) || f.size()>56*1024*1024)
                    throw tr("Choose a local uncompressed Lite+ .img file.");
                image = f.read(56*1024*1024+1);
            } else {
                emit update(0,tr("Downloading and checking Lite+ firmware…"));
                image = download(source,expectedHash);
            }
            Ascent::validateImage(image);
            usbSerial = usb.connectUnit();
            unit = Ascent::probe(usb);
            checked = true;
            emit update(0,tr("%1 • %2\nInstalled %3\nImage %4 • H_Sky 18.21.10\nSHA-256 %5")
                        .arg(unit.hardware,unit.serial,unit.firmware,source.fileName(),
                             QString::fromLatin1(QCryptographicHash::hash(image,QCryptographicHash::Sha256).toHex())));
        } else {
            if (usb.connectUnit() != usbSerial) throw tr("The USB device changed.");
            Ascent::install(usb,unit,image,[this](int n,const QString &s) { emit update(n,s); });
        }
        return;
    } catch (const QString &s) {
        reason = s;
    } catch (const Ascent::Timeout &e) {
        reason = tr("No USB reply for command %1.").arg(e.command);
    } catch (const Ascent::Disconnected &) {
        reason = tr("USB connection lost.");
    } catch (...) {
        reason = tr("Unexpected USB updater error.");
    }
    if (writing) reason += tr(" Update unconfirmed. Keep power and cooling on for 10 minutes before reconnecting.");
    emit update(0,reason);
}
