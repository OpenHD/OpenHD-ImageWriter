#pragma once

#include "rockchipdevice.h"
#include <QRegularExpression>

namespace StorageErase {

inline QString luckfoxTarget(const std::vector<RockchipDeviceDescriptor> &devices)
{
    if (devices.size() != 1) return {};
    const auto &board = devices.front();
    if (board.vendorId != 0x2207 || board.productId != 0x110c ||
        !board.isMaskrom || board.location.isEmpty()) return {};
    return board.id;
}

// UUU -lsusb lists path, chip, protocol, VID, PID, revision and serial.
// Require a single i.MX8MP in ROM download mode and pin UUU to that port.
inline QString nxpPort(const QString &listing)
{
    QString port;
    for (const auto &line : listing.split('\n')) {
        const auto fields = line.simplified().toUpper().split(' ');
        if (!line.contains("0x", Qt::CaseInsensitive)) continue;
        if (!port.isEmpty() || fields.size() < 6 ||
            (fields[1] != "MX865" && fields[1] != "MX8MP") || fields[2] != "SDPS:" ||
            fields[3] != "0X1FC9" || fields[4] != "0X0146" ||
            !QRegularExpression("^[0-9]+:[0-9]+$").match(fields[0]).hasMatch())
            return {};
        port = fields[0];
    }
    return port;
}

// ORQA i.MX8MP uses USDHC3 (mmc 2). Boot the supplied U-Boot in RAM.
// The ORQA 2024.04 loader lacks mmc reg. Read the primary GPT's alternate
// LBA and verify its reciprocal header before clearing the GPT-covered area.
// Clear the first MiB (including the boot signature) in each boot partition.
// No SD, RPMB or fuse commands. U-Boot numbers are hexadecimal.
inline QByteArray orqaScript()
{
    return R"(uuu_version 1.4.193
CFG: FB: -vid 0x35b6 -pid 0x0200
CFG: FB: -vid 0x35b6 -pid 0x0210
SDPS: boot -scanterm -f bootloader.img -scanlimited 0x800000
SDPV: delay 1000
SDPV: write -f bootloader.img -skipspl -scanterm -scanlimited 0x800000
SDPV: jump -scanlimited 0x800000
FB: ucmd setenv fastboot_dev mmc
FB: ucmd setenv mmcdev 2
FB: ucmd mmc dev 2 0
FB: ucmd mmc partconf 2
FB: ucmd mmc read 40400000 1 1
FB: ucmd itest.l *40400000 == 20494645
FB: ucmd itest.l *40400004 == 54524150
FB: ucmd itest.l *40400024 == 0
FB: ucmd setexpr.l last *40400020
FB: ucmd itest.l ${last} -gt 8000
FB: ucmd mmc read 40400000 ${last} 1
FB: ucmd itest.l *40400000 == 20494645
FB: ucmd itest.l *40400004 == 54524150
FB: ucmd itest.l *40400018 == ${last}
FB: ucmd itest.l *40400020 == 1
FB: ucmd setexpr sectors ${last} + 1
FB: ucmd mmc dev 2 1
FB: ucmd mmc read 40400000 7ff 1
FB: ucmd mmc dev 2 2
FB: ucmd mmc read 40400000 7ff 1
FB[-t 60000]: ucmd mmc erase 0 800
FB: ucmd mmc dev 2 1
FB[-t 60000]: ucmd mmc erase 0 800
FB: ucmd mmc dev 2 0
FB[-t 1200000]: ucmd mmc erase 0 ${sectors}
FB: ucmd mmc partconf 2 0 0 0
FB: done
)";
}
}
