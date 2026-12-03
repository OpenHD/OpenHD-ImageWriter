#ifndef ROCKCHIPDEVICE_H
#define ROCKCHIPDEVICE_H

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 */

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QtGlobal>
#include <vector>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

struct RockchipDeviceDescriptor
{
    QString id;
    QString location;
    QString displayName;
    QString socName;
    quint16 vendorId = 0;
    quint16 productId = 0;
    quint16 bcdUsb = 0;
    bool isMaskrom = false;
    bool isLoader = false;
};

struct RockchipPartition
{
    QString name;
    quint32 offset = 0; // in 512-byte sectors (LBA)
    quint32 size = 0;   // in 512-byte sectors (0 = until next partition / remaining)
    QString fileName;    // filename in package or on disk
};

std::vector<RockchipDeviceDescriptor> listRockchipUsbDevices();
bool isNxpBootloaderDevicePresent();
bool isOrqaNxpBootloaderId(quint16 vendorId, quint16 productId);
QString rockchipSocName(quint16 vendorId, quint16 productId);
QString rockchipBoardName(quint16 vendorId, quint16 productId);
bool rockchipIsLoaderMode(quint16 productId, quint16 bcdUsb,
                         bool hasBulkPipes, bool hasLoaderStrings);
bool rockchipCommandSucceeded(quint32 signature, quint32 tag, quint32 expectedTag,
                              quint8 status, quint32 residue, bool readiness = false);
QByteArray loadDefaultBootloader(quint16 vendorId, quint16 productId);
// Validate the chip tag in LDR headers for the supported RV11 families.
bool rockchipLoaderMatchesDevice(const QByteArray &loader, quint16 vendorId, quint16 productId);

QByteArray makeParameterBuffer(const QByteArray &paramContent);

bool downloadRockchipBootloader(const QByteArray &bootloaderData, QString *errorMsg = nullptr);
bool waitForRockchipLoaderMode(int timeoutMs = 15000, RockchipDeviceDescriptor *outDescriptor = nullptr);

class RockchipTransport
{
public:
    RockchipTransport();
    ~RockchipTransport();

    bool open(QString *errorMsg = nullptr);
    void close();
    bool isOpen() const;

    bool writeLBA(quint32 lba, quint16 sectorCount, const quint8 *data, QString *errorMsg = nullptr);
    bool readLBA(quint32 lba, quint16 sectorCount, quint8 *data, QString *errorMsg = nullptr);
    quint32 flashSectorCount(QString *errorMsg = nullptr);
    bool resetDevice(QString *errorMsg = nullptr);

private:
    bool readCommand(quint8 opcode, quint32 lba, quint16 sectorCount, quint8 *data,
                     QString *errorMsg);
#ifdef Q_OS_WIN
    QString _devicePath;
#elif defined(Q_OS_MACOS)
    void *_deviceInterface = nullptr;
    void *_usbInterface = nullptr;
    quint8 _readPipe = 0;
    quint8 _writePipe = 0;
#endif
    quint32 _tag = 0;
};

Q_DECLARE_METATYPE(std::vector<RockchipDeviceDescriptor>)

#endif // ROCKCHIPDEVICE_H
