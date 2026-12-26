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
// Read EXT_CSD first so unsupported loaders fail before the first erase.
// SEC_COUNT is little endian, BOOT_SIZE_MULT counts 128 KiB units.
// U-Boot setexpr and mmc erase use hexadecimal. Never touch RPMB or fuses.
inline QByteArray orqaScript()
{
    return R"(uuu_version 1.4.149
CFG: FB: -vid 0x35b6 -pid 0x0200
CFG: FB: -vid 0x35b6 -pid 0x0210
SDPS: boot -scanterm -f bootloader.img -scanlimited 0x800000
SDPV: delay 1000
SDPV: write -f bootloader.img -skipspl -scanterm -scanlimited 0x800000
SDPV: jump -scanlimited 0x800000
FB: ucmd mmc dev 2 0
FB: ucmd mmc partconf 2
FB: ucmd mmc reg read extcsd 226 bootmult
FB: ucmd mmc reg read extcsd 215 sectors
FB: ucmd mmc reg read extcsd 214 byte2
FB: ucmd mmc reg read extcsd 213 byte1
FB: ucmd mmc reg read extcsd 212 byte0
FB: ucmd setexpr bootblocks ${bootmult} * 100
FB: ucmd setexpr sectors ${sectors} * 100
FB: ucmd setexpr sectors ${sectors} + ${byte2}
FB: ucmd setexpr sectors ${sectors} * 100
FB: ucmd setexpr sectors ${sectors} + ${byte1}
FB: ucmd setexpr sectors ${sectors} * 100
FB: ucmd setexpr sectors ${sectors} + ${byte0}
FB: ucmd itest.l ${bootblocks} -gt 0
FB: ucmd itest.l ${sectors} -gt 0
FB: ucmd mmc dev 2 1
FB[-t 60000]: ucmd mmc erase 0 ${bootblocks}
FB: ucmd mmc dev 2 2
FB[-t 60000]: ucmd mmc erase 0 ${bootblocks}
FB: ucmd mmc dev 2 0
FB[-t 1200000]: ucmd mmc erase 0 ${sectors}
FB: ucmd mmc partconf 2 0 0 0
FB: done
)";
}
}
