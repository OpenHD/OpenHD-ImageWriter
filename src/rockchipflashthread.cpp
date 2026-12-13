/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 */

#include "rockchipflashthread.h"
#include "openhdupdatefile.h"
#include "archivepathvalidator.h"
#include "rockchipdevice.h"
#include "rockchipfirmwarelayout.h"
#include "rockchipimageverify.h"
#include "rockchipconfiguration.h"
#include "fatimagewriter.h"
#include "openhdimagecustomizer.h"

#include <QDebug>
#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <archive.h>
#include <archive_entry.h>

namespace {

QString packageLoaderPath(const QString &firmwareDirectory)
{
    const QStringList candidates = {QStringLiteral("MiniLoaderAll.bin"),
                                    QStringLiteral("download.bin")};
    for (const QString &name : candidates)
    {
        const QString path = QDir(firmwareDirectory).filePath(name);
        QFile loader(path);
        if (loader.open(QIODevice::ReadOnly) && loader.size() > 4 &&
            loader.read(4) == QByteArrayLiteral("LDR "))
            return path;
    }
    return {};
}

int openArchive(struct archive *reader, const QString &path)
{
#ifdef Q_OS_WIN
    return archive_read_open_filename_w(reader, reinterpret_cast<const wchar_t *>(path.utf16()), 65536);
#else
    return archive_read_open_filename(reader, QFile::encodeName(path).constData(), 65536);
#endif
}

bool isReadableArchive(const QString &path)
{
    struct archive *reader = archive_read_new();
    archive_read_support_format_all(reader);
    archive_read_support_filter_all(reader);
    const int openResult = openArchive(reader, path);
    struct archive_entry *entry = nullptr;
    const int headerResult = openResult == ARCHIVE_OK
            ? archive_read_next_header(reader, &entry) : openResult;
    archive_read_close(reader);
    archive_read_free(reader);
    return headerResult == ARCHIVE_OK;
}

QStringList findFirmwareArchives(const QString &rootPath)
{
    QStringList matches;
    QDirIterator iterator(rootPath, QDir::Files | QDir::Readable,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext())
    {
        const QFileInfo candidate(iterator.next());
        if (candidate.fileName().compare(QStringLiteral("firmware.zip"),
                                         Qt::CaseInsensitive) == 0)
            matches.append(candidate.absoluteFilePath());
    }
    return matches;
}

bool extractZip(const QString &zipPath, const QString &destDir, QString *errorMsg,
                const std::atomic_bool &cancelled, bool preview, bool *containsUpdate = nullptr)
{
    constexpr int MaxEntries = 4096;
    constexpr quint64 MaxExtractedBytes = 64ULL * 1024 * 1024 * 1024;
    struct archive *a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);

    const int openResult = openArchive(a, zipPath);
    if (openResult != ARCHIVE_OK)
    {
        if (errorMsg)
            *errorMsg = QString::fromUtf8(archive_error_string(a));
        archive_read_free(a);
        return false;
    }

    struct archive_entry *entry = nullptr;
    int entryCount = 0;
    quint64 extractedBytes = 0;
    QSet<QString> extractedPaths;
    int result = ARCHIVE_OK;
    while ((result = archive_read_next_header(a, &entry)) == ARCHIVE_OK)
    {
        if (cancelled)
            break;

        if (++entryCount > MaxEntries)
        {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Firmware archive contains too many entries.");
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }

        const char *rawPath = archive_entry_pathname_utf8(entry);
        if (!rawPath)
            rawPath = archive_entry_pathname(entry);
        QString normalizedPath;
        QString pathError;
        if (!rawPath || !ArchivePathValidator::normalizeRelativePath(
                    QString::fromUtf8(rawPath), normalizedPath, &pathError))
        {
            if (errorMsg) *errorMsg = pathError;
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }

        const auto fileType = archive_entry_filetype(entry);
        if ((fileType != AE_IFDIR && fileType != AE_IFREG) ||
            archive_entry_symlink(entry) || archive_entry_hardlink(entry))
        {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Firmware archive contains a link or unsupported special file.");
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }

        const QString pathKey = normalizedPath.toLower();
        if (extractedPaths.contains(pathKey))
        {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Firmware archive contains duplicate paths.");
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }
        extractedPaths.insert(pathKey);

        QString destFilePath = QDir(destDir).filePath(normalizedPath);

        if (fileType == AE_IFDIR)
        {
            if (!QDir().mkpath(destFilePath))
            {
                if (errorMsg) *errorMsg = RockchipFlashThread::tr("Unable to create a firmware package directory.");
                archive_read_close(a);
                archive_read_free(a);
                return false;
            }
            continue;
        }

        QFileInfo fi(destFilePath);
        // A preview reads metadata and the optional nested archive. Small
        // placeholders let it use the same firmware-directory selection.
        const bool metadata = fi.fileName() == QStringLiteral("parameter.txt") ||
                              fi.fileName() == QStringLiteral(".env.txt");
        const bool nested = fi.fileName().compare(QStringLiteral("firmware.zip"), Qt::CaseInsensitive) == 0;
        if (containsUpdate && isOpenHDUpdateFile(fi.filePath()))
        {
            *containsUpdate = true;
            continue;
        }
        const bool image = fi.suffix().compare(QStringLiteral("img"), Qt::CaseInsensitive) == 0 &&
                           archive_entry_size(entry) > 0;
        if (preview && !metadata && !nested && !image)
            continue;
        if (!QDir().mkpath(fi.path()))
        {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Unable to create a firmware package directory.");
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }

        QFile outFile(destFilePath);
        if (!outFile.open(QIODevice::WriteOnly))
        {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Unable to extract %1.").arg(normalizedPath);
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }

        if (preview && !metadata && !nested) {
            if (!outFile.putChar('\0')) {
                if (errorMsg) *errorMsg = RockchipFlashThread::tr("Unable to stage firmware preview.");
                archive_read_free(a);
                return false;
            }
            continue;
        }
        if (preview && metadata && archive_entry_size(entry) > 64 * 1024) {
            if (errorMsg) *errorMsg = RockchipFlashThread::tr("Firmware partition metadata is too large.");
            archive_read_free(a);
            return false;
        }

        char buffer[65536];
        la_ssize_t bytesRead = 0;
        while ((bytesRead = archive_read_data(a, buffer, sizeof(buffer))) > 0)
        {
            if (cancelled)
                break;
            extractedBytes += static_cast<quint64>(bytesRead);
            if (extractedBytes > MaxExtractedBytes || outFile.write(buffer, bytesRead) != bytesRead)
            {
                if (errorMsg) *errorMsg = extractedBytes > MaxExtractedBytes
                        ? RockchipFlashThread::tr("Firmware archive is too large.")
                        : RockchipFlashThread::tr("Unable to write extracted firmware data.");
                outFile.close();
                archive_read_close(a);
                archive_read_free(a);
                return false;
            }
        }
        outFile.close();
        if (bytesRead < 0)
        {
            if (errorMsg) *errorMsg = QString::fromUtf8(archive_error_string(a));
            archive_read_close(a);
            archive_read_free(a);
            return false;
        }
    }

    if (result != ARCHIVE_EOF && !cancelled)
    {
        if (errorMsg) *errorMsg = QString::fromUtf8(archive_error_string(a));
        archive_read_close(a);
        archive_read_free(a);
        return false;
    }
    archive_read_close(a);
    archive_read_free(a);
    return !cancelled;
}

bool openRockchipPackage(const QString &path, const QTemporaryDir &temporary,
                         const std::atomic_bool &cancelled, bool preview,
                         QString &firmwareDirectory, QString *error)
{
    QString root = temporary.filePath(QStringLiteral("artifact"));
    if (!temporary.isValid() || !QDir().mkpath(root)) {
        if (error) *error = RockchipFlashThread::tr("Unable to create the firmware extraction directory.");
        return false;
    }
    bool containsUpdate = false;
    if (!extractZip(path, root, error, cancelled, preview, &containsUpdate))
        return false;

    const QStringList nested = findFirmwareArchives(root);
    if (nested.size() > 1) {
        if (error) *error = RockchipFlashThread::tr("The archive contains more than one firmware.zip.");
        return false;
    }
    if (!nested.isEmpty()) {
        root = temporary.filePath(QStringLiteral("firmware"));
        if (!QDir().mkpath(root)) {
            if (error) *error = RockchipFlashThread::tr("Unable to create the firmware extraction directory.");
            return false;
        }
        if (!extractZip(nested.first(), root, error, cancelled, preview))
            return false;
    }
    if (findRockchipFirmwareDirectory(root, firmwareDirectory, error))
        return true;
    if (error && containsUpdate && nested.isEmpty())
        *error = RockchipFlashThread::tr("This ZIP contains an OpenHD update. For a USB flash, select the X21 firmware ZIP named firmware-x21b-….zip.");
    return false;
}
} // namespace

QList<RockchipPartition> RockchipFlashThread::previewPartitions(const QString &path,
                                                               const std::atomic_bool &cancelled,
                                                               QString *error, bool *picoNand)
{
    QTemporaryDir temporary;
    QString firmwareDirectory;
    if (!openRockchipPackage(path, temporary, cancelled, true, firmwareDirectory, error))
        return {};
    if (picoNand) {
        QFile environment(QDir(firmwareDirectory).filePath(".env.txt"));
        *picoNand = environment.open(QIODevice::ReadOnly) &&
                    environment.readAll().contains("mtdparts=spi-nand0:");
    }
    QByteArray parameterData;
    return readRockchipPartitions(firmwareDirectory, parameterData, error);
}

RockchipFlashThread::RockchipFlashThread(const QUrl &source, const QString &deviceId, QObject *parent)
    : QThread(parent), _source(source), _deviceId(deviceId)
{
}

RockchipFlashThread::~RockchipFlashThread()
{
    cancel();
    wait();
}

void RockchipFlashThread::cancel()
{
    _cancelled = true;
}

void RockchipFlashThread::run()
{
    QTemporaryDir tempDir;
    if (!tempDir.isValid())
    {
        emit error(tr("Failed to create temporary working directory."));
        return;
    }

    QString localPackagePath;
    if (_source.isLocalFile())
    {
        localPackagePath = _source.toLocalFile();
    }
    else
    {
        emit preparationStatusUpdate(tr("Downloading firmware package..."));
        QNetworkAccessManager nam;
        QNetworkRequest req(_source);
        req.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
        QNetworkReply *reply = nam.get(req);
        QElapsedTimer downloadProgressTimer;
        downloadProgressTimer.start();

        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        connect(reply, &QNetworkReply::downloadProgress, this, [this, &downloadProgressTimer](qint64 bytesReceived, qint64 bytesTotal) {
            if (_cancelled)
                return;
            if (bytesTotal > 0 &&
                (bytesReceived >= bytesTotal || downloadProgressTimer.elapsed() >= 100))
            {
                downloadProgressTimer.restart();
                int pct = static_cast<int>(bytesReceived * 100 / bytesTotal);
                emit preparationStatusUpdate(tr("Downloading firmware package (%1%)...").arg(pct));
                emit writeProgress(bytesReceived, bytesTotal);
            }
        });

        loop.exec();

        if (_cancelled)
        {
            reply->abort();
            reply->deleteLater();
            return;
        }

        if (reply->error() != QNetworkReply::NoError)
        {
            emit error(tr("Failed to download firmware: %1").arg(reply->errorString()));
            reply->deleteLater();
            return;
        }

        QString fileName = _source.fileName();
        if (fileName.isEmpty())
            fileName = QStringLiteral("firmware.zip");
        localPackagePath = tempDir.filePath(fileName);

        QFile downloadFile(localPackagePath);
        if (!downloadFile.open(QIODevice::WriteOnly))
        {
            emit error(tr("Failed to save downloaded firmware."));
            reply->deleteLater();
            return;
        }
        downloadFile.write(reply->readAll());
        downloadFile.close();
        reply->deleteLater();
    }

    if (_cancelled)
        return;

    emit preparationStatusUpdate(tr("Inspecting firmware files..."));

    QString extractedDir = tempDir.path();
    QString lowerPath = localPackagePath.toLower();
    if (isOpenHDUpdateFile(lowerPath))
    {
        emit error(tr("Copy SWUpdate files to the update card. For USB recovery, select the complete firmware ZIP."));
        return;
    }
    bool isRawImg = lowerPath.endsWith(QStringLiteral(".img"));
    // GitHub's artifact endpoint commonly ends in /download, so the URL and
    // temporary filename do not identify the ZIP. Inspect the downloaded
    // content instead.
    bool isFirmwarePackage = !isRawImg && isReadableArchive(localPackagePath);

    if (isFirmwarePackage)
    {
        QString layoutError;
        if (!openRockchipPackage(localPackagePath, tempDir, _cancelled, false, extractedDir, &layoutError))
        {
            if (!_cancelled)
                emit error(tr("Invalid Rockchip firmware package: %1").arg(layoutError));
            return;
        }

        if (packageLoaderPath(extractedDir).isEmpty())
        {
            emit error(tr("The selected firmware ZIP does not contain a valid Rockchip loader (MiniLoaderAll.bin or download.bin)."));
            return;
        }

        emit preparationStatusUpdate(tr("Found Rockchip firmware in %1.")
                                     .arg(QDir(tempDir.path()).relativeFilePath(extractedDir)));
    }

    if (_cancelled)
        return;

    struct FlashTarget {
        QString name;
        quint32 lbaOffset;
        QString filePath;
        quint64 sizeBytes;
    };
    QList<FlashTarget> targets;
    QByteArray parameterData;
    QList<RockchipPartition> partitions;
    if (isFirmwarePackage) {
        QString layoutError;
        partitions = readRockchipPartitions(extractedDir, parameterData, &layoutError);
        if (partitions.isEmpty()) {
            emit error(layoutError);
            return;
        }
    }

    if (!partitions.isEmpty())
    {
        QDir d(extractedDir);
        for (const auto &part : partitions)
        {
            QString candidateName = part.name + QStringLiteral(".img");
            QString candidatePath = d.filePath(candidateName);
            if (!QFileInfo::exists(candidatePath))
            {
                // Try alternate names e.g. uboot_a -> uboot.img, boot_a -> boot.img, rootfs_a -> rootfs.img
                if (part.name.startsWith(QStringLiteral("uboot")))
                    candidatePath = d.filePath(QStringLiteral("uboot.img"));
                else if (part.name.startsWith(QStringLiteral("boot")))
                    candidatePath = d.filePath(QStringLiteral("boot.img"));
                else if (part.name.startsWith(QStringLiteral("rootfs")))
                    candidatePath = d.filePath(QStringLiteral("rootfs.img"));
            }

            if (QFileInfo::exists(candidatePath))
            {
                QFileInfo fi(candidatePath);
                if (part.size > 0 && static_cast<quint64>(fi.size()) > static_cast<quint64>(part.size) * 512)
                {
                    emit error(tr("Firmware image %1 is larger than its %2 partition.")
                               .arg(fi.fileName(), part.name));
                    return;
                }
                FlashTarget target;
                target.name = part.name;
                target.lbaOffset = part.offset;
                target.filePath = candidatePath;
                target.sizeBytes = fi.size();
                targets.append(target);
            }
        }
    }
    else if (isRawImg)
    {
        // Direct full disk image -> LBA 0x0
        FlashTarget target;
        target.name = QStringLiteral("image");
        target.lbaOffset = 0x0;
        target.filePath = localPackagePath;
        target.sizeBytes = QFileInfo(localPackagePath).size();
        targets.append(target);
    }
    else
    {
        // Look for any .img file in extracted directory
        QDir d(extractedDir);
        QStringList imgFiles = d.entryList(QStringList() << QStringLiteral("*.img"), QDir::Files);
        for (const QString &img : imgFiles)
        {
            FlashTarget target;
            target.name = QFileInfo(img).baseName();
            target.lbaOffset = (target.name.toLower() == QStringLiteral("ohd")) ? 0x0009a100 : 0x0;
            target.filePath = d.filePath(img);
            target.sizeBytes = QFileInfo(target.filePath).size();
            targets.append(target);
        }
    }

    if (targets.isEmpty())
    {
        emit error(tr("No flashable partition images found in the selected package."));
        return;
    }

    QFile nandEnvironment(QDir(extractedDir).filePath(".env.txt"));
    const bool picoNand = nandEnvironment.open(QIODevice::ReadOnly) &&
                          nandEnvironment.readAll().contains("mtdparts=spi-nand0:");
    nandEnvironment.close();

    QSettings settings;
    if (settings.value("useSettings").toBool()) {
        // The transport subsequently verifies the complete customized image,
        // before resetting. Never edit a running/mounted target filesystem.
        QTemporaryDir staging;
        if (!staging.isValid()) { emit error(tr("Could not stage Rockchip configuration. Nothing has been flashed.")); return; }
        const auto result = OpenHDImageCustomizer::apply(staging.path(), settings);
        if (!result.succeeded()) {
            emit error(tr("Could not prepare Rockchip settings (error %1). %2 Nothing has been flashed.")
                       .arg(static_cast<int>(result.error)).arg(result.detail));
            return;
        }
        const QString role = OpenHDImageCustomizer::buildSettings(settings).value("role").toString();
        if (role == "air" || role == "ground") {
            QFile marker(QDir(staging.path()).filePath("openhd/" + role + ".txt"));
            if (!marker.open(QIODevice::WriteOnly)) {
                emit error(tr("Could not stage the selected device role. Nothing has been flashed.")); return;
            }
        }
        int targetIndex = -1;
        enum class ConfigKind { Fat, Disk, Ubi, PicoUbi } kind = ConfigKind::Fat;
        for (int i = 0; i < targets.size(); ++i) {
            const auto name = targets.at(i).name.toLower();
            if (name != "ohd_config" && name != "disk" && name != "image" && name != "ohd" && !(picoNand && name == "rootfs")) continue;
            if (targetIndex != -1) { emit error(tr("Ambiguous Rockchip configuration targets. Nothing has been flashed.")); return; }
            targetIndex = i;
            kind = name == "ohd_config" ? ConfigKind::Fat : name == "ohd" ? ConfigKind::Ubi : picoNand && name == "rootfs" ? ConfigKind::PicoUbi : ConfigKind::Disk;
        }
        if (targetIndex == -1) {
            emit error(tr("This package cannot accept configuration through USB. Select a current full Luckfox/X21 firmware ZIP. Nothing has been flashed."));
            return;
        }
        auto &target = targets[targetIndex];
        // Direct raw sources belong to the user; copy before modifying.
        if (isRawImg) {
            const QString disposable = tempDir.filePath("configured-disk.img");
            if (!QFile::copy(target.filePath, disposable)) {
                emit error(tr("Could not copy the disk image for customization. Nothing has been flashed.")); return;
            }
            target.filePath = disposable;
        }
        emit preparationStatusUpdate(tr("Preparing Rockchip configuration before flashing..."));
        QString detail;
        const auto cancelled = [this]() { return _cancelled.load(); };
        bool ok = false;
        if (kind == ConfigKind::Fat) ok = FatImageWriter::install(target.filePath, staging.path(), &detail, cancelled);
        else if (kind == ConfigKind::Disk) ok = RockchipConfiguration::installDisk(target.filePath, staging.path(), &detail, cancelled);
        else ok = RockchipConfiguration::installUbi(target.filePath, staging.path(), &detail, cancelled,
            kind == ConfigKind::PicoUbi ? RockchipConfiguration::UbiProfile::PicoRootfs : RockchipConfiguration::UbiProfile::X21Ohd);
        if (!ok) {
            if (!_cancelled) emit error(tr("Could not prepare Rockchip config: %1 Nothing has been flashed.").arg(detail));
            return;
        }
    }

    // Cover the complete NAND UBI partition, including the erased tail. A short
    // userdata image otherwise leaves old UBI journals/provisioning markers
    // behind, which can suppress importing settings into the fresh rootfs.
    if (picoNand) {
        for (auto &target : targets) {
            for (const auto &partition : partitions) {
                if (partition.name != target.name) continue;
                QString detail;
                if (!padRockchipNandUbiImage(target.filePath, quint64(partition.size) * 512, &detail)) {
                    emit error(tr("Could not prepare NAND partition: %1 Nothing has been flashed.").arg(detail));
                    return;
                }
                target.sizeBytes = QFileInfo(target.filePath).size();
            }
        }
    }

    if (_cancelled)
        return;

    // Check device state
    emit preparationStatusUpdate(tr("Checking Rockchip device status..."));
    auto devices = listRockchipUsbDevices();
    bool deviceFound = false;
    bool isMaskrom = false;
    RockchipDeviceDescriptor selectedDevice;

    // The native transport opens the first Rockusb interface. Refuse an
    // ambiguous setup rather than flashing a different connected board.
    if (devices.size() > 1)
    {
        emit error(tr("Connect only the Rockchip device selected for flashing, then retry."));
        return;
    }

    for (const auto &dev : devices)
    {
        if (dev.vendorId == 0x2207 && dev.id == _deviceId)
        {
            deviceFound = true;
            isMaskrom = dev.isMaskrom;
            selectedDevice = dev;
            break;
        }
    }

    if (!deviceFound)
    {
        emit error(tr("The selected Rockchip device is not connected. Reconnect it and select it again."));
        return;
    }

    QByteArray bootloader;
    const QString customLoaderPath = packageLoaderPath(extractedDir);
    if (!customLoaderPath.isEmpty())
    {
        QFile loaderFile(customLoaderPath);
        if (loaderFile.open(QIODevice::ReadOnly))
            bootloader = loaderFile.readAll();
    }
    // Check package compatibility even if a loader is already running.
    if (!bootloader.isEmpty() && !rockchipLoaderMatchesDevice(
                bootloader, selectedDevice.vendorId, selectedDevice.productId))
    {
        emit error(tr("The firmware loader does not match the connected %1. Select firmware built for this device.")
                   .arg(selectedDevice.socName));
        return;
    }

    if (isMaskrom)
    {
        emit preparationStatusUpdate(tr("%1 detected in MaskROM mode. Loading bootloader...")
                                     .arg(selectedDevice.socName));

        // Full ImageBuilder firmware ZIPs are self-contained. Their loader
        // must match the firmware package and must never be substituted with
        // the copy embedded in ImageWriter.
        if (isFirmwarePackage && bootloader.isEmpty())
        {
            emit error(tr("The selected firmware ZIP does not contain a readable Rockchip loader."));
            return;
        }
        if (!isFirmwarePackage && bootloader.isEmpty())
        {
            bootloader = loadDefaultBootloader(selectedDevice.vendorId, selectedDevice.productId);
        }

        if (bootloader.isEmpty())
        {
            emit error(tr("A matching loader is required for %1 in MaskROM mode. Select a full firmware ZIP containing its MiniLoaderAll.bin or download.bin.")
                       .arg(selectedDevice.socName));
            return;
        }

        if (isFirmwarePackage)
        {
            emit preparationStatusUpdate(tr("Loading the Rockchip loader from the selected firmware ZIP..."));
        }

        QString dlErr;
        if (!downloadRockchipBootloader(bootloader, &dlErr))
        {
            emit error(tr("Failed to initialize bootloader: %1").arg(dlErr));
            return;
        }
    }

    if (_cancelled)
        return;

    emit preparationStatusUpdate(tr("Connecting to device in Loader mode..."));
    RockchipTransport transport;
    QString openErr;
    QElapsedTimer readinessTimer;
    readinessTimer.start();
    const int readinessTimeoutMs = isMaskrom ? 15000 : 3000;
    // Enumeration can finish before Rockusb will accept bulk commands.
    // Only the read-only readiness probe is retried, before any flash writes.
    if (isMaskrom)
        QThread::msleep(200);
    while (!_cancelled)
    {
        if (transport.open(&openErr, selectedDevice.id, isMaskrom))
            break;
        if (readinessTimer.elapsed() >= readinessTimeoutMs)
            break;
        QThread::msleep(200);
    }
    if (_cancelled)
        return;
    if (!transport.isOpen())
    {
        emit error(tr("Failed to connect to Loader interface: %1\nNo flash writes were attempted. Reconnect in MaskROM mode and retry with the matching firmware ZIP.").arg(openErr));
        return;
    }

    QList<QPair<quint32, QByteArray>> partitionTables;
    if (selectedDevice.productId == 0x110f && isRockchipGptParameter(parameterData)) {
        QString detail;
        const quint32 sectors = transport.flashSectorCount(&detail);
        QByteArray primary, backup;
        if (!sectors || !makeRockchipGpt(partitions, sectors, primary, backup)) {
            emit error(tr("Cannot prepare the X21 partition table for this device. %1").arg(detail));
            return;
        }
        // Keep a valid backup GPT available before publishing the primary copy.
        partitionTables.append({sectors - quint32(backup.size() / 512), backup});
        partitionTables.append({0, primary});
    } else if (!parameterData.isEmpty()) {
        QByteArray parameter = makeParameterBuffer(parameterData);
        parameter.append(QByteArray((512 - parameter.size() % 512) % 512, '\0'));
        partitionTables.append({0x2000, parameter});
    }

    quint64 totalBytes = 0;
    for (const auto &table : partitionTables)
        totalBytes += table.second.size();
    for (const auto &target : targets)
        totalBytes += ((target.sizeBytes + 511) / 512) * 512;

    quint64 totalWritten = 0;
    emit writeProgress(0, totalBytes);
    QElapsedTimer progressUpdateTimer;
    progressUpdateTimer.start();

    if (!partitionTables.isEmpty())
        emit preparationStatusUpdate(tr("Writing partition table..."));
    for (const auto &table : partitionTables) {
        if (_cancelled)
            return;
        QString writeError;
        if (!transport.writeLBA(table.first, table.second.size() / 512,
                               reinterpret_cast<const quint8 *>(table.second.constData()), &writeError)) {
            emit error(tr("Failed writing partition metadata at sector %1: %2")
                           .arg(table.first).arg(writeError));
            return;
        }
        totalWritten += table.second.size();
        emit writeProgress(totalWritten, totalBytes);
    }

    // Flash partition targets
    constexpr quint16 ChunkSectors = 128; // 64 KB per USB transfer
    constexpr quint32 ChunkBytes = ChunkSectors * 512;
    QByteArray chunkBuffer(ChunkBytes, '\0');

    for (const auto &target : targets)
    {
        if (_cancelled)
            break;

        emit preparationStatusUpdate(tr("Flashing %1 (%2 MB)...")
                                     .arg(target.name)
                                     .arg(target.sizeBytes / (1024 * 1024)));

        QFile partFile(target.filePath);
        if (!partFile.open(QIODevice::ReadOnly))
        {
            emit error(tr("Unable to open image file: %1").arg(target.filePath));
            transport.close();
            return;
        }

        quint32 currentLba = target.lbaOffset;
        quint64 fileRemaining = target.sizeBytes;

        while (fileRemaining > 0 && !_cancelled)
        {
            chunkBuffer.fill('\0');
            qint64 readBytes = partFile.read(chunkBuffer.data(), ChunkBytes);
            if (readBytes != static_cast<qint64>(qMin<quint64>(fileRemaining, ChunkBytes)))
            {
                emit error(tr("Unable to read the complete image: %1").arg(target.filePath));
                return;
            }

            quint16 sectorsInChunk = static_cast<quint16>((readBytes + 511) / 512);
            QString writeErr;
            if (!transport.writeLBA(currentLba, sectorsInChunk,
                                   reinterpret_cast<const quint8 *>(chunkBuffer.constData()), &writeErr))
            {
                emit error(tr("Failed flashing %1 at sector %2: %3")
                           .arg(target.name).arg(currentLba).arg(writeErr));
                partFile.close();
                transport.close();
                return;
            }

            currentLba += sectorsInChunk;
            totalWritten += (sectorsInChunk * 512);
            fileRemaining = (fileRemaining > static_cast<quint64>(readBytes)) ? (fileRemaining - readBytes) : 0;
            // A 64 KiB transfer can complete thousands of times per image.
            // Queueing a QML update for every transfer starves the GUI thread.
            if (fileRemaining == 0 || progressUpdateTimer.elapsed() >= 100)
            {
                progressUpdateTimer.restart();
                emit writeProgress(totalWritten, totalBytes);
            }
        }
        partFile.close();
    }

    if (_cancelled)
    {
        transport.close();
        return;
    }

    // A successful bulk write is not proof that eMMC contains the image.
    // Verify every padded sector before reporting success or resetting.
    emit preparationStatusUpdate(tr("Verifying flashed image..."));
    for (const auto &table : partitionTables) {
        QBuffer source;
        source.setData(table.second);
        source.open(QIODevice::ReadOnly);
        QString verifyError;
        if (!verifyRockchipImage(source, table.second.size(), table.first,
                [&transport](quint32 lba, quint16 count, quint8 *data, QString *message) {
                    return transport.readLBA(lba, count, data, message);
                }, [this]() { return _cancelled.load(); }, &verifyError)) {
            if (!_cancelled)
                emit error(tr("Failed verifying partition metadata: %1").arg(verifyError));
            return;
        }
    }
    quint64 verified = 0;
    for (const auto &target : targets)
    {
        QFile source(target.filePath);
        if (!source.open(QIODevice::ReadOnly))
        {
            emit error(tr("Unable to reopen image for verification: %1").arg(target.filePath));
            return;
        }
        QString verifyError;
        const bool valid = verifyRockchipImage(source, target.sizeBytes, target.lbaOffset,
            [&transport](quint32 lba, quint16 count, quint8 *data, QString *message) {
                return transport.readLBA(lba, count, data, message);
            }, [this]() { return _cancelled.load(); }, &verifyError,
            [this, &progressUpdateTimer, verified, totalBytes](quint64 done) {
                if (progressUpdateTimer.elapsed() >= 100) {
                    progressUpdateTimer.restart();
                    emit preparationStatusUpdate(tr("Verifying flashed image: %1%")
                        .arg((verified + done) * 100 / totalBytes));
                }
            });
        if (!valid)
        {
            if (!_cancelled)
                emit error(tr("Failed verifying %1: %2").arg(target.name, verifyError));
            return;
        }
        verified += target.sizeBytes;
    }

    emit preparationStatusUpdate(tr("Flashing complete. Rebooting OpenHD device..."));
    emit finalizing();

    // Persistent writes are complete at this point. Notify the UI before the
    // reset command because some Windows Rockusb drivers keep reset I/O
    // pending while the device disconnects and re-enumerates.
    emit success(picoNand && selectedDevice.productId == 0x110c &&
                 !_source.path().endsWith(QStringLiteral(".ohd"), Qt::CaseInsensitive));

    QString resetErr;
    transport.resetDevice(&resetErr);
    transport.close();
}
