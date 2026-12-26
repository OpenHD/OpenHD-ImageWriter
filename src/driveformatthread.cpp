/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include "driveformatthread.h"
#include "diskformatter.h"
#include "drivelist/drivelist.h"
#include "drivesafetypolicy.h"
#include "dependencies/mountutils/src/mountutils.hpp"
#include <algorithm>
#include <regex>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDebug>
#include <QProcess>

#ifdef Q_OS_WIN
#include "windows/windowsdiskpreparation.h"
#endif

#ifdef Q_OS_LINUX
#include "linux/udisks2api.h"
#include <unistd.h>
#endif

DriveFormatThread::DriveFormatThread(const QByteArray &device, QObject *parent,
                                     const QString &recordingCardToken, quint64 recordingBytes, bool wholeDisk)
    : QThread(parent), _device(device), _recordingCardToken(recordingCardToken),
      _recordingBytes(recordingBytes), _wholeDisk(wholeDisk)
{

}

DriveFormatThread::~DriveFormatThread()
{
    wait();
}

QString DriveFormatThread::recordingCardToken(const Drivelist::DeviceDescriptor &device)
{
    // FAT32 needs room for at least 65525 data clusters and its metadata.
    constexpr quint64 minimumCapacity = 64 * 1024 * 1024;
    if (device.device.empty() || device.size < minimumCapacity || device.isSystem || device.isVirtual ||
        device.isReadOnly || device.logicalBlockSize != 512 ||
        !(device.isCard || (device.isUSB && device.hasRemovableMedia)))
        return {};

    QStringList mountpoints;
    for (const auto &mountpoint : device.mountpoints)
        mountpoints.append(QString::fromStdString(mountpoint));
    if (DriveSafetyPolicy::hasSystemMountpoint(mountpoints))
        return {};

    QByteArray identity;
    QDataStream stream(&identity, QIODevice::WriteOnly);
    stream << QString::fromStdString(device.device) << QString::fromStdString(device.devicePath)
           << QString::fromStdString(device.mediaChangeId) << QString::fromStdString(device.description)
           << quint64(device.size);
    return QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
}

void DriveFormatThread::run()
{
    const bool recording = !_recordingCardToken.isEmpty();
    const QByteArray label = recording && !_wholeDisk ? QByteArrayLiteral("RECORDINGS") : QByteArrayLiteral("SDCARD");
    const auto sizeFits = [this](quint64 size) {
        constexpr quint64 mib = 1024 * 1024;
        return !_recordingBytes ||
            (size >= 68 * mib && _recordingBytes >= 64 * mib &&
             _recordingBytes % mib == 0 &&
             _recordingBytes <= qMin<quint64>(size, 2ULL * 1024 * 1024 * mib - 512) - 4 * mib);
    };
    // Match the exact selection against a fresh enumeration before touching the card.
#ifndef Q_OS_WIN
    Drivelist::DeviceDescriptor recordingCard;
    if (recording)
    {
        const auto devices = Drivelist::ListStorageDevices();
        const auto target = std::find_if(devices.cbegin(), devices.cend(), [this](const auto &device) {
            return QByteArray::fromStdString(device.device) == _device &&
                   recordingCardToken(device) == _recordingCardToken;
        });
        if (target == devices.cend())
        {
            emit error(tr("The selected recording card changed or is no longer available. Select it again."));
            return;
        }
        recordingCard = *target;
        if (!sizeFits(recordingCard.size)) {
            emit error(tr("The recording partition size does not fit the selected card."));
            return;
        }
    }
#endif
#ifdef Q_OS_WIN
    std::regex windriveregex("\\\\\\\\.\\\\PHYSICALDRIVE([0-9]+)", std::regex_constants::icase);
    std::cmatch m;

    if (std::regex_match(_device.constData(), m, windriveregex))
    {
        const auto devices = Drivelist::ListStorageDevices();
        const QByteArray target = _device.toLower();
        const Drivelist::DeviceDescriptor *targetDevice = nullptr;
        if (!devices.empty() && devices.front().device == "__error__")
        {
            emit error(tr("Cannot enumerate the target drive: %1")
                       .arg(QString::fromStdString(devices.front().error)));
            return;
        }
        for (const Drivelist::DeviceDescriptor &device : devices)
        {
            if (QByteArray::fromStdString(device.device).toLower() == target)
            {
                targetDevice = &device;
                break;
            }
        }
        if (!targetDevice)
        {
            emit error(tr("The selected storage device is no longer available."));
            return;
        }
        if (recording && recordingCardToken(*targetDevice) != _recordingCardToken)
        {
            emit error(tr("The selected recording card changed. Select it again."));
            return;
        }
        if (targetDevice->isSystem)
        {
            emit error(tr("Refusing to format a system drive."));
            return;
        }

        if (recording && !sizeFits(targetDevice->size)) {
            emit error(tr("The recording partition size does not fit the selected card."));
            return;
        }
        WindowsDiskPreparation::LockedVolumes lockedVolumes;
        QString nativeError;
        if (!lockedVolumes.lockAndDismount(QString::fromUtf8(_device),
                                            targetDevice->mountpoints, &nativeError))
        {
            emit error(tr("Cannot lock the target volumes: %1").arg(nativeError));
            return;
        }
        if (!WindowsDiskPreparation::probeWritableTail(QString::fromUtf8(_device),
                                                        &nativeError))
        {
            emit error(tr("Storage write preflight failed before formatting: %1")
                       .arg(nativeError));
            return;
        }
        if (!WindowsDiskPreparation::clearPartitionTable(
                QString::fromUtf8(_device), &nativeError))
        {
            emit error(nativeError);
            return;
        }

        DiskFormatter formatter;
        const DiskFormatError formatResult =
            formatter.formatFat32(QString::fromUtf8(_device), label, _recordingBytes);
        if (formatResult != DiskFormatError::Success)
        {
            emit error(tr("Error formatting: %1")
                       .arg(DiskFormatter::errorMessage(formatResult)));
            return;
        }
        lockedVolumes.release();
        if (!WindowsDiskPreparation::rescanDisk(QString::fromUtf8(_device), &nativeError))
        {
            emit error(nativeError);
            return;
        }
        if ((!recording || _wholeDisk) && WindowsDiskPreparation::ensureDriveLetter(
                QString::fromUtf8(_device), 10000, &nativeError).isEmpty())
        {
            emit error(tr("Error determining new drive letter: %1").arg(nativeError));
            return;
        }
        emit success();
    }
    else
    {
        emit error(tr("Invalid device: %1").arg(QString(_device)));
    }
#elif defined(Q_OS_DARWIN)
    QProcess proc;
    QStringList args;
    if (recording && _recordingBytes) {
        args << "partitionDisk" << _device << "2" << "MBRFormat"
             << "FAT32" << QString::fromLatin1(label) << (QString::number(_recordingBytes) + "B")
             << "Free Space" << "Unused" << "R";
    } else {
        args << "eraseDisk" << "FAT32" << QString::fromLatin1(label) << "MBRFormat" << _device;
    }
    proc.start("diskutil", args);
    if (!proc.waitForStarted())
    {
        emit error(tr("Could not start diskutil: %1").arg(proc.errorString()));
        return;
    }
    proc.waitForFinished(-1);

    QByteArray output = proc.readAllStandardError();
    qDebug() << args;
    qDebug() << "diskutil output:" << output;

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode())
    {
        emit error(tr("Error partitioning: %1").arg(QString(output)));
    }
    else
    {
        emit success();
    }

#elif defined(Q_OS_LINUX)

    if (::access(_device.constData(), W_OK) != 0)
    {
        /* Not running as root, try to outsource formatting to udisks2 */

#ifndef QT_NO_DBUS
        UDisks2Api udisks2;
        if (udisks2.formatDrive(_device, !recording, recording ? QString::fromLatin1(label) : QString(),
                                _recordingBytes))
        {
            emit success();
        }
        else
        {
#endif
            emit error(tr("Error formatting (through udisks2)"));
#ifndef QT_NO_DBUS
        }
#endif

        return;
    }


    QProcess proc;
    QByteArray partitionTable;
    QStringList args;
    QByteArray fatpartition = _device;
    partitionTable = "8192,,0E\n"
            "0,0\n"
            "0,0\n"
            "0,0\n";
    if (recording)
    {
        partitionTable = "label: dos\n\nstart=8192";
        if (_recordingBytes) partitionTable += ",size=" + QByteArray::number(_recordingBytes / 512);
        partitionTable += ",type=c\n";
        args << "--wipe" << "always" << "--wipe-partitions" << "always";
    }
    else
        args << "-uS";
    args << _device;
    if (isdigit(fatpartition.at(fatpartition.length()-1)))
        fatpartition += "p1";
    else
        fatpartition += "1";

    if (recording)
    {
        for (const auto &mountpoint : recordingCard.mountpoints)
        {
            if (QProcess::execute(QStringLiteral("umount"),
                                  {QStringLiteral("--"), QString::fromStdString(mountpoint)}) != 0)
            {
                emit error(tr("Could not unmount the recording card. Close files on the card and try again."));
                return;
            }
        }
    }
    else
    {
        unmount_disk(_device);
    }
    proc.setProcessChannelMode(proc.MergedChannels);
    proc.start("sfdisk", args);
    if (!proc.waitForStarted())
    {
        emit error(tr("Error starting sfdisk"));
        return;
    }
    proc.write(partitionTable);
    proc.closeWriteChannel();
    proc.waitForFinished();
    QByteArray output = proc.readAll();
    qDebug() << "sfdisk:" << output;

    if (proc.exitCode())
    {
        emit error(tr("Error partitioning: %1").arg(QString(output)));
        return;
    }

    proc.execute("partprobe", QStringList() );
    for (int tries = 0; tries < 30; tries++)
    {
        if (QFile::exists(fatpartition))
            break;

        QThread::msleep(100);
    }
    if (!QFile::exists(fatpartition))
    {
        emit error(tr("Partitioning did not create expected FAT partition %1").arg(QString(fatpartition)));
        return;
    }

    args.clear();
    if (recording)
        args << "-F" << "32" << "-n" << QString::fromLatin1(label);
    args << fatpartition;
    proc.start("mkfs.fat", args);
    if (!proc.waitForStarted())
    {
        emit error(tr("Error starting mkfs.fat"));
        return;
    }

    proc.waitForFinished();
    output = proc.readAll();
    qDebug() << "mkfs.fat:" << output;

    if (proc.exitCode())
    {
        emit error(tr("Error running mkfs.fat: %1").arg(QString(output)));
        return;
    }

    emit success();

#else
    emit error(tr("Formatting not implemented for this platform"));
#endif
}
