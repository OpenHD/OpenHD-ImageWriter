// SPDX-License-Identifier: Apache-2.0
// Ascent H_Sky ASW container and OTRA serial protocol. See fpvOS Companion:
// devices/ascent-air.js, transports/ascent.js and stages/ascent.js.
#include "ascentprotocol.h"
#include "openhdprovisioning.h"
#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>

namespace Ascent {
static quint32 word(const QByteArray &b, int i) {
    return qFromLittleEndian<quint32>(b.constData() + i);
}
static void put(QByteArray &b, int i, quint32 x) {
    qToLittleEndian(x, b.data() + i);
}
static quint32 crc(const QByteArray &b, int offset = 0) {
    return openhd_provisioning::crc32(b.constData() + offset, b.size() - offset);
}
static QString field(const QByteArray &b, int offset, int width) {
    return QString::fromLatin1(b.mid(offset, width).constData());
}

bool isVrx(const QUrl &url) {
    const QString name = url.fileName().toLower();
    return name.startsWith("openhd-ascent-vrx-pro-") &&
           (name.endsWith(".img.xz") || name.endsWith(".img"));
}
bool isAir(const QUrl &url) {
    if (url.fileName().startsWith("Ascent_H_Sky_", Qt::CaseInsensitive)) return true;
    if (!url.isLocalFile()) return false;
    QFile file(url.toLocalFile());
    return file.open(QIODevice::ReadOnly) && file.read(4) == QByteArray("ASW\0", 4);
}

bool validCardHeader(const QByteArray &b) {
    if (b.size() < 17408 || b.mid(512, 8) != "EFI PART" ||
        word(b, 524) != 92 || qFromLittleEndian<quint64>(b.constData()+544) != CardBytes/512-1 ||
        qFromLittleEndian<quint64>(b.constData()+584) != 2 ||
        word(b, 592) != 128 || word(b, 596) != 128) return false;
    QByteArray header = b.mid(512, 92);
    put(header, 16, 0);
    if (crc(header) != word(b, 528) || crc(b.mid(1024, 16384)) != word(b, 600)) return false;
    const quint64 first[] = {32768, 163840, 6455296};
    const quint64 last[] = {163839, 6455295, 6586367};
    for (int i = 0; i < 3; ++i) {
        const char *entry = b.constData() + 1024 + i*128;
        if (qFromLittleEndian<quint64>(entry+32) != first[i] ||
            qFromLittleEndian<quint64>(entry+40) != last[i]) return false;
    }
    return true;
}

void validateImage(const QByteArray &b) {
    if (b.size() < 128 || b.size() > 56*1024*1024 || b.mid(0,4) != QByteArray("ASW\0",4) ||
        b.at(4) != 3 || word(b,8) != 18 || word(b,12) != 21 || word(b,16) != 10)
        throw QStringLiteral("Select the Lite+ H_Sky 18.21.10 firmware image.");
    if (word(b,116) != quint32(b.size()) || word(b,112) != crc(b,128))
        throw QStringLiteral("Damaged firmware. The size or payload CRC does not match.");
    const int ids[] = {0,1,2,4,5};
    // The stock kernel exceeds its descriptor allocation. Bound payloads by NAND partition sizes.
    const quint32 allocations[] = {0x80000,0x80000,0x300000,0xf00000,0xf00000};
    const quint32 limits[] = {0x80000,0x80000,0x400000,0x1000000,0x2000000};
    for (int i=0; i<5; ++i) {
        const int pos = 20 + i*12;
        const quint32 start = word(b,pos+8);
        const quint32 end = i == 4 ? quint32(b.size()) : word(b,pos+20);
        if (word(b,pos+4) != allocations[i] || b.at(pos) != ids[i] || word(b,pos) >> 8 != 0x101 ||
            (i == 0 && start != 128) || end <= start || end > quint32(b.size()) ||
            end-start > limits[i] || (i >= 3 && b.mid(start,4) != "UBI#"))
            throw QStringLiteral("Invalid H_Sky firmware section layout.");
    }
}

QByteArray frame(quint32 cmd, quint32 seq, const QByteArray &payload) {
    QByteArray b(36, 0);
    b.replace(0,4,"OTRA");
    put(b,4,3292 | (1u<<16));
    put(b,8,0xabcd0000);
    put(b,12,cmd);
    put(b,16,2);
    put(b,20,payload.size());
    put(b,24,seq);
    b += payload;
    put(b,32,crc(b));
    return b;
}

bool takeReply(QByteArray &buf, quint32 cmd, quint32 seq, QByteArray &reply) {
    while (buf.size() >= 36) {
        const int offset = buf.indexOf("OTRA");
        if (offset < 0) { buf = buf.right(3); break; }
        buf.remove(0,offset);
        if (buf.size() < 36) break;
        const quint32 len = word(buf,20);
        if (len > 65536) { buf.remove(0,4); continue; }
        if (buf.size() < int(len)+36) break;
        QByteArray b = buf.left(36+len);
        buf.remove(0,b.size());
        if (word(b,12) != cmd || word(b,24) != seq) continue;
        const quint32 expected = word(b,32);
        put(b,32,0);
        if (word(b,4) != (3292 | (2u<<16)) || crc(b) != expected)
            throw QStringLiteral("Invalid USB response type or checksum.");
        reply = b.mid(36);
        return true;
    }
    return false;
}

static Unit info(Link &link) {
    const auto b = link.request(60, {}, 15000);
    if (b.size() < 300 || word(b,232) != 0)
        throw QStringLiteral("Invalid Ascent device response.");
    return {field(b,36,32),field(b,200,32),field(b,168,32),field(b,104,64),
            field(b,236,64),word(b,0)};
}
Unit probe(Link &link) {
    const auto u = info(link);
    if (!u.hardware.startsWith("FPV-Ascent-Sky-472-") ||
        !QRegularExpression("^Ascent(_H_Sky|_lite(_plus|\\+)?|_liteplus)$",
                            QRegularExpression::CaseInsensitiveOption).match(u.name).hasMatch() ||
        (u.firmware != "Ascent_H_Sky_18_21_10" && u.firmware != "Ascent_H_Sky_18_21_17") ||
        (u.mode != "OK" && u.mode != "normal mode" && u.mode != "bridge mode"))
        throw QStringLiteral("Expected an Ascent Lite+ 472 in normal mode on 18.21.10 or 18.21.17.");
    return u;
}
static bool same(const Unit &a, const Unit &b) {
    return a.hardware == b.hardware && a.serial == b.serial &&
           a.name.compare(b.name,Qt::CaseInsensitive) == 0;
}
static void ack(const QByteArray &b) {
    if (b.size() < 80 || word(b,12) || field(b,16,64) != "OK")
        throw QStringLiteral("The updater rejected the upload.");
}

void install(Link &link, const Unit &confirmed, const QByteArray &image, Progress report) {
    validateImage(image);
    const auto before = probe(link);
    if (!same(before,confirmed) || confirmed.firmware != before.firmware)
        throw QStringLiteral("The connected air unit changed. Check it again.");
    report(2,QStringLiteral("Restarting the Lite+ in update mode…"));
    try { link.request(3,QByteArray("clean").leftJustified(32,0),8000); }
    catch (Disconnected &) {} // Reboot can precede the acknowledgement.
    link.reconnect(90000);
    const Unit clean = info(link);
    const bool placeholder = clean.name == "Ascent" && clean.hardware == "FPV-Edu-Sky-V0.0-0.0" &&
        (clean.serial.isEmpty() || clean.serial == before.serial) &&
        (clean.mode.isEmpty() || clean.mode == "OK");
    if ((!same(clean,before) && !placeholder) || clean.firmware != before.firmware)
        throw QStringLiteral("Update mode identity mismatch. No firmware sent.");
    const quint32 chunk = before.chunk ? std::min(before.chunk, quint32(1024*1024)) : 1024*1024;
    if (chunk < 1 || chunk > 1048576 || before.chunk > 0x7fffffff)
        throw QStringLiteral("Invalid USB transfer size.");
    auto control = [](const QByteArray &b) {
        if (!b.isEmpty() && (b.size() < 68 || word(b,0) || field(b,4,64) != "OK"))
            throw QStringLiteral("The updater rejected firmware staging.");
    };
    control(link.request(114,{},30000));
    // Stock takes the current firmware name on upload, including on 18.21.17.
    const QByteArray name = before.firmware.toLatin1() + ".img";
    QByteArray meta(328,0);
    meta.replace(0,32,QCryptographicHash::hash(image,QCryptographicHash::Md5).toHex());
    put(meta,64,image.size());
    put(meta,68,1);
    meta.replace(72,8+name.size(),"/tmp/pc/"+name);
    meta.replace(200,8+name.size(),"/openhd/"+name);
    control(link.request(115,meta,30000));
    link.pause(100);
    // The updater appends chunks. Never replay a data or end command.
    for (int sent=0; sent<image.size();) {
        auto part = image.mid(sent,chunk);
        auto b = link.request(116,part,30000);
        sent += part.size();
        ack(b);
        if ((word(b,0) && word(b,0) != quint32(part.size())) ||
            word(b,4) != quint32(sent) || word(b,8) != quint32(image.size()))
            throw QStringLiteral("The air unit reported a different transfer length.");
        report(5+int(70LL*sent/image.size()),QStringLiteral("Uploading firmware…"));
    }
    report(75,QStringLiteral("Checking firmware on the Lite+…"));
    try { ack(link.request(117,{},60000)); }
    catch (const Timeout &) {
        // Stock can lose the last reply. Query progress without resending FILE_END.
    }
    int percent = 0;
    for (int polls=0; ; ++polls) {
        if (polls >= 1200) throw QStringLiteral("Firmware installation timed out.");
        link.pause(500);
        QByteArray b;
        try { b = link.request(118,{},8000); }
        catch (Disconnected &) { if (percent >= 90) break; throw; }
        if (b.size()<72 || word(b,0)>100 || qint32(word(b,4))<0 ||
            field(b,8,64).contains(QRegularExpression("fail|error|err\\b",QRegularExpression::CaseInsensitiveOption)))
            throw QStringLiteral("The unit reported an installation error.");
        percent = word(b,0);
        report(75+percent*23/100,QStringLiteral("Writing internal flash… %1%").arg(percent));
        if (percent == 100) break;
    }
    report(99,QStringLiteral("Waiting for the Lite+ to restart…"));
    link.reconnect(120000);
    const auto after = probe(link);
    // Stock 18.21.17 and fpvOS 18.21.10 report different Lite+ revisions.
    // Allow this transition only after installation on the same serialized unit.
    auto expected = before;
    if (before.hardware == "FPV-Ascent-Sky-472-V1.3-1.1" &&
        before.name == "Ascent_lite_plus" && !before.serial.isEmpty() &&
        before.mode == "OK" && before.firmware == "Ascent_H_Sky_18_21_17" &&
        after.firmware == "Ascent_H_Sky_18_21_10" && after.mode == "normal mode" &&
        after.hardware == "FPV-Ascent-Sky-472-V1.2-1.1")
        expected.hardware = after.hardware;
    if (!same(after,expected) || (after.firmware != before.firmware && after.firmware != "Ascent_H_Sky_18_21_10") ||
        after.mode == "OK")
        throw QStringLiteral("Could not verify the fpvOS restart. Check the unit before another update.");
    report(100,QStringLiteral("Firmware installed. The Lite+ restarted in fpvOS."));
}
}
