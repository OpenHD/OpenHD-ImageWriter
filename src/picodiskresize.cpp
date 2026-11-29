#include "picodiskresize.h"

#include "diskformatter.h"
#include "file_operations.h"
#include "openhdprovisioning.h"
#include "partitionimagereader.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QOperatingSystemVersion>
#include <QProcess>
#include <QSysInfo>
#include <QTemporaryFile>
#include <QVector>
#include <QtEndian>

#include <array>
#include <algorithm>
#include <cstring>

namespace {
constexpr quint64 Sector = 512;
constexpr quint64 MiB = 1024 * 1024;
constexpr quint64 SystemGrowthStep = 128 * MiB;
constexpr quint64 FirstBlockBytes = MiB;
constexpr quint64 EnvironmentOffset = 17 * 1024;
constexpr int EnvironmentBytes = 15 * 1024;
constexpr int GptEntriesOffset = 1024;
constexpr int GptEntryBytes = 128;
constexpr int GptTableBytes = 128 * GptEntryBytes;
constexpr quint64 BackupBytes = GptTableBytes + Sector;

struct Partition {
    quint64 offset = 0;
    quint64 bytes = 0;
};

struct Layout {
    // Only the known Pico SD layout has matching GPT and boot-defined partitions.
    std::array<Partition, 7> partitions{};
    QByteArray environment;
    int commandLineOffset = 0;
    QByteArray originalCommandLine;
    QByteArray fixedCommandLine;
};

struct StandardSystem {
    PicoDiskResize::SystemResizeInfo info;
    quint64 offset = 0;
    int entryOffset = 0;
    int entriesOffset = 0;
    int entriesBytes = 0;
};

StandardSystem readStandardSystem(const QByteArray &first, quint64 imageBytes, FileOperations &source)
{
    if (first.size() < 1024 || imageBytes < quint64(first.size()) || imageBytes % Sector ||
        first.mid(510, 2) != QByteArray::fromHex("55aa"))
        return {};
    const bool gpt = first.mid(512, 8) == "EFI PART";
    const quint64 sectors = imageBytes / Sector;
    const auto read32 = [](const char *p) { return qFromLittleEndian<quint32>(p); };
    const auto read64 = [](const char *p) { return qFromLittleEndian<quint64>(p); };
    int entriesOffset = 446;
    int entryBytes = 16;
    int count = 4;
    quint64 firstUsable = 1;
    quint64 lastUsable = qMin(sectors - 1, 0xffffffffULL);
    if (gpt) {
        const char *header = first.constData() + Sector;
        const auto headerSize = read32(header + 12);
        const auto tableLba = read64(header + 72);
        const auto entries = read32(header + 80);
        if (headerSize < 92 || headerSize > Sector || read64(header + 24) != 1 ||
            read64(header + 32) != sectors - 1 || tableLba < 2 || tableLba > quint64(first.size()) / Sector ||
            !entries || entries > 1024 || read32(header + 84) != GptEntryBytes ||
            tableLba * Sector + quint64(entries) * GptEntryBytes > quint64(first.size()))
            return {};
        QByteArray checked(header, int(headerSize));
        std::memset(checked.data() + 16, 0, 4);
        entriesOffset = int(tableLba * Sector);
        entryBytes = GptEntryBytes;
        count = int(entries);
        firstUsable = read64(header + 40);
        lastUsable = read64(header + 48);
        const quint64 tableSectors = (quint64(count * entryBytes) + Sector - 1) / Sector;
        if (sectors <= tableSectors + 2 || firstUsable < tableLba + tableSectors ||
            lastUsable < firstUsable || lastUsable >= sectors - tableSectors - 1 ||
            openhd_provisioning::crc32(checked.constData(), headerSize) != read32(header + 16) ||
            openhd_provisioning::crc32(first.constData() + entriesOffset, count * entryBytes) != read32(header + 88))
            return {};
    }
    for (int i = 0; i < 4; ++i) {
        const auto type = quint8(first[446 + i * 16 + 4]);
        if (gpt ? (i == 0 ? type != 0xee : type != 0)
                : (type == 0xee || type == 0x05 || type == 0x0f || type == 0x85))
            return {};
    }

    const auto linuxType = QByteArray::fromHex("af3dc60f838472478e793d69d8477de4");
    const QByteArray unusedGuid(16, '\0');
    QVector<QPair<quint64, quint64>> ranges;
    StandardSystem system;
    int linuxPartitions = 0;
    quint64 lastEnd = 0;
    for (int i = 0; i < count; ++i) {
        const int offset = entriesOffset + i * entryBytes;
        const char *entry = first.constData() + offset;
        const QByteArray type(entry, gpt ? 16 : 0);
        if (gpt ? type == unusedGuid : entry[4] == 0)
            continue;
        const quint64 start = gpt ? read64(entry + 32) : read32(entry + 8);
        const quint64 length = gpt ? 0 : read32(entry + 12);
        const quint64 end = gpt ? read64(entry + 40) : start + length - 1;
        if ((!gpt && !length) || start < firstUsable || end < start || end > lastUsable)
            return {};
        for (const auto &range : ranges)
            if (start <= range.second && end >= range.first)
                return {};
        ranges.append({start, end});
        lastEnd = qMax(lastEnd, end);
        if (gpt ? type == linuxType : quint8(entry[4]) == 0x83) {
            ++linuxPartitions;
            if (!system.info.partitionNumber || start * Sector > system.offset)
                system = {{i + 1, (end - start + 1) * Sector, 0, false,
                           gpt ? std::numeric_limits<quint64>::max() : (0xffffffffULL - end) * Sector},
                          start * Sector, offset,
                          gpt ? entriesOffset : 0, gpt ? count * entryBytes : 0};
        }
    }
    if (!system.info.partitionNumber || system.offset < FirstBlockBytes ||
        system.offset + system.info.bytes != (lastEnd + 1) * Sector ||
        system.info.bytes < 2048)
        return {};
    QByteArray sb(1024, Qt::Uninitialized);
    std::size_t read = 0;
    const quint64 fsOffset = system.offset + 1024;
    if (fsOffset + quint64(sb.size()) <= quint64(first.size()))
        sb = first.mid(int(fsOffset), sb.size());
    else if (source.seek(fsOffset) != FileError::Success ||
             source.readSequential(reinterpret_cast<quint8 *>(sb.data()), sb.size(), read) != FileError::Success ||
             read != std::size_t(sb.size()))
        return {};
    const auto fsName = sb.mid(120, 16).split('\0').first().trimmed().toLower();
    if (linuxPartitions > 1 && fsName != "rootfs" && fsName != "system")
        return {};
    const auto shift = read32(sb.constData() + 24);
    const auto blockGroup = read32(sb.constData() + 32);
    const auto incompat = read32(sb.constData() + 96);
    const auto blocks = quint64(read32(sb.constData() + 4)) |
        ((incompat & 0x80) ? quint64(read32(sb.constData() + 336)) << 32 : 0);
    if (qFromLittleEndian<quint16>(sb.constData() + 56) != 0xef53 ||
        shift > 2 || !blockGroup || (incompat & 0x4) || !blocks ||
        blocks > system.info.bytes / (1024ULL << shift))
        return {};
    const quint64 groupBytes = quint64(blockGroup) * (1024ULL << shift);
    if (groupBytes % MiB || groupBytes > SystemGrowthStep)
        return {};
    system.info.stepBytes = groupBytes;
    return system;
}

QByteArray hexSize(quint64 bytes)
{
    return "0x" + QByteArray::number(bytes, 16);
}

bool readLayout(const QByteArray &first, quint64 imageBytes, Layout &layout)
{
    if (quint64(first.size()) < FirstBlockBytes || imageBytes < FirstBlockBytes + BackupBytes || imageBytes % Sector ||
        first.mid(512, 8) != "EFI PART")
        return false;
    const char *header = first.constData() + Sector;
    const quint32 headerBytes = qFromLittleEndian<quint32>(header + 12);
    if (headerBytes < 92 || headerBytes > Sector || qFromLittleEndian<quint64>(header + 24) != 1 ||
        qFromLittleEndian<quint64>(header + 32) != imageBytes / Sector - 1 ||
        qFromLittleEndian<quint64>(header + 72) != 2 ||
        qFromLittleEndian<quint32>(header + 80) != 128 ||
        qFromLittleEndian<quint32>(header + 84) != GptEntryBytes)
        return false;
    QByteArray headerCheck(header, int(headerBytes));
    std::memset(headerCheck.data() + 16, 0, 4);
    if (openhd_provisioning::crc32(headerCheck.constData(), headerBytes) != qFromLittleEndian<quint32>(header + 16))
        return false;
    const char *entries = first.constData() + GptEntriesOffset;
    if (openhd_provisioning::crc32(entries, GptTableBytes) != qFromLittleEndian<quint32>(header + 88))
        return false;

    const std::array<QString, 7> names{
        QStringLiteral("boot"), QStringLiteral("oem"), QStringLiteral("userdata"),
        QStringLiteral("rootfs"), QStringLiteral("ohd_config"), QStringLiteral("swap"), QStringLiteral("recordings")};
    quint64 lastEnd = 0;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const char *entry = entries + i * GptEntryBytes;
        QString name;
        for (int c = 0; c < 36; ++c) {
            const auto character = qFromLittleEndian<quint16>(entry + 56 + c * 2);
            if (!character) break;
            name.append(QChar(character));
        }
        const quint64 start = qFromLittleEndian<quint64>(entry + 32);
        const quint64 end = qFromLittleEndian<quint64>(entry + 40);
        if (name.toLower() != names[i] || start < lastEnd || (i && lastEnd != start) || end < start ||
            end >= imageBytes / Sector - BackupBytes / Sector)
            return false;
        layout.partitions[i] = {start * Sector, (end - start + 1) * Sector};
        lastEnd = end + 1;
    }
    for (int i = int(names.size()); i < 128; ++i) {
        if (QByteArray(entries + i * GptEntryBytes, 16) != QByteArray(16, '\0'))
            return false;
    }

    const char *env = first.constData() + EnvironmentOffset;
    if (openhd_provisioning::crc32(env + 4, EnvironmentBytes - 4) != qFromLittleEndian<quint32>(env))
        return false;
    layout.environment = QByteArray(env + 4, EnvironmentBytes - 4);
    const int end = layout.environment.indexOf(QByteArray(2, '\0'));
    if (end < 0)
        return false;
    layout.environment.truncate(end + 2);
    const QByteArray fixedTail("15K@17K(env),512K@32K(idblock),256K@544K(uboot),32M@817K(boot),512M(oem),256M(userdata),");
    if (layout.partitions[0].offset != 817 * 1024 || layout.partitions[0].bytes != 32 * MiB ||
        layout.partitions[1].bytes != 512 * MiB || layout.partitions[2].bytes != 256 * MiB ||
        layout.partitions[5].bytes != 256 * MiB || layout.partitions[3].offset < FirstBlockBytes)
        return false;
    const auto sizeTokenMatches = [](const QByteArray &token, quint64 bytes) {
        return token == hexSize(bytes) ||
            (bytes % MiB == 0 && token == QByteArray::number(bytes / MiB) + 'M') ||
            (bytes % (1024 * MiB) == 0 && token == QByteArray::number(bytes / (1024 * MiB)) + 'G');
    };
    for (int i = 0; i < end;) {
        const int next = layout.environment.indexOf('\0', i);
        const QByteArray variable = layout.environment.mid(i, next - i);
        const int offset = i;
        i = next + 1;
        if (!variable.startsWith("blkdevparts=mmcblk"))
            continue;
        const int colon = variable.indexOf(':');
        if ((variable.left(colon) != "blkdevparts=mmcblk0" && variable.left(colon) != "blkdevparts=mmcblk1") ||
            !variable.mid(colon + 1).startsWith(fixedTail))
            return false;
        const auto tail = variable.mid(colon + 1 + fixedTail.size()).split(',');
        if (tail.size() != 4 || !tail[0].endsWith("(rootfs)") || !tail[1].endsWith("(ohd_config)") ||
            !tail[2].endsWith("(swap)") || tail[3] != "-(RECORDINGS)" ||
            !sizeTokenMatches(tail[0].chopped(8), layout.partitions[3].bytes) ||
            !sizeTokenMatches(tail[1].chopped(12), layout.partitions[4].bytes) ||
            !sizeTokenMatches(tail[2].chopped(6), layout.partitions[5].bytes))
            return false;
        layout.commandLineOffset = offset;
        layout.originalCommandLine = variable;
        layout.fixedCommandLine = variable.left(colon + 1) + fixedTail;
        return true;
    }
    return false;
}

QString helperPath()
{
    const QString name = QStringLiteral("/openhd-fs-resize");
#ifdef Q_OS_WIN
    return QCoreApplication::applicationDirPath() + name + QStringLiteral(".exe");
#else
    return QCoreApplication::applicationDirPath() + name;
#endif
}

bool resizeFilesystem(const QString &kind, const QString &path, quint64 bytes,
                      const std::atomic_bool &cancelled, QString &error)
{
    QProcess process;
    process.start(helperPath(), {kind, path, QString::number(bytes)}, QIODevice::ReadOnly);
    if (!process.waitForStarted()) {
        error = process.errorString();
        return false;
    }
    while (process.state() != QProcess::NotRunning && !process.waitForFinished(100)) {
        if (cancelled.load()) {
            process.kill();
            process.waitForFinished();
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() || QFileInfo(path).size() != qint64(bytes)) {
        error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (error.isEmpty())
            error = QStringLiteral("Filesystem tool did not produce the requested size.");
        return false;
    }
    return true;
}

bool copyImageBytes(QIODevice &destination, FileOperations &source, quint64 bytes,
                    QByteArray &buffer, const std::atomic_bool &cancelled, QCryptographicHash *hash = nullptr)
{
    while (bytes && !cancelled.load()) {
        const auto step = std::min<quint64>(bytes, buffer.size());
        std::size_t count = 0;
        if (source.readSequential(reinterpret_cast<quint8 *>(buffer.data()), step, count) != FileError::Success ||
            count != step || destination.write(buffer.constData(), step) != qint64(step))
            return false;
        if (hash)
            hash->addData(buffer.constData(), int(step));
        bytes -= step;
    }
    return bytes == 0 && !cancelled.load();
}

bool stageStandard(QByteArray &first, PartitionImageReader &reader, quint64 imageBytes, quint64 targetBytes,
                   quint64 systemBytes, quint64 configBytes, quint64 recordingsBytes, const QByteArray &expectedHash,
                   const QString &outputPath, const std::atomic_bool &cancelled, QString &error)
{
    const auto fail = [&error](const QString &message) { error = message; return false; };
    const StandardSystem system = readStandardSystem(first, imageBytes, reader);
    const auto oldSize = system.info.bytes;
    if (configBytes || !system.info.stepBytes || systemBytes <= oldSize || systemBytes % system.info.stepBytes)
        return fail(QStringLiteral("The image does not have a supported final ext4 system partition or the size is invalid."));
    const quint64 growth = systemBytes - oldSize;
    if (imageBytes > targetBytes || growth > targetBytes - imageBytes ||
        recordingsBytes > targetBytes - imageBytes - growth ||
        growth > system.info.maximumGrowthBytes)
        return fail(QStringLiteral("The resized system partition does not fit on the selected device."));

    QFile output(outputPath);
    QTemporaryFile scratch(outputPath + QStringLiteral(".XXXXXX"));
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly) || !scratch.open())
        return fail(output.isOpen() ? scratch.errorString() : output.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto *sourceHash = expectedHash.isEmpty() ? nullptr : &hash;
    QByteArray buffer(int(MiB), Qt::Uninitialized);
    const auto transfer = [&](QIODevice &destination, quint64 bytes) {
        return copyImageBytes(destination, reader, bytes, buffer, cancelled, sourceHash);
    };
    if (sourceHash)
        sourceHash->addData(first);
    if (reader.seek(first.size()) != FileError::Success || system.offset < quint64(first.size()) ||
        output.write(first) != first.size() || !transfer(output, system.offset - first.size()) ||
        !transfer(scratch, oldSize))
        return fail(QStringLiteral("Could not copy the system partition to temporary storage."));
    const QString scratchPath = scratch.fileName();
    scratch.close();
    if (!resizeFilesystem(QStringLiteral("ext4"), scratchPath, systemBytes, cancelled, error))
        return false;
    QFile resized(scratchPath);
    if (!resized.open(QIODevice::ReadOnly) || !resized.seek(1024))
        return fail(QStringLiteral("Could not verify the resized system filesystem."));
    const QByteArray sb = resized.read(1024);
    if (sb.size() != 1024)
        return fail(QStringLiteral("Could not read the resized ext4 superblock."));
    const auto shift = qFromLittleEndian<quint32>(sb.constData() + 24);
    const auto incompat = qFromLittleEndian<quint32>(sb.constData() + 96);
    const auto blocks = quint64(qFromLittleEndian<quint32>(sb.constData() + 4)) |
        ((incompat & 0x80) ? quint64(qFromLittleEndian<quint32>(sb.constData() + 336)) << 32 : 0);
    if (qFromLittleEndian<quint16>(sb.constData() + 56) != 0xef53 || shift > 2 ||
        blocks != systemBytes / (1024ULL << shift) || !resized.seek(0))
        return fail(QStringLiteral("The resized ext4 filesystem has an unexpected size."));
    while (!resized.atEnd() && !cancelled.load()) {
        const qint64 count = resized.read(buffer.data(), buffer.size());
        if (count <= 0 || output.write(buffer.constData(), count) != count)
            return fail(QStringLiteral("Could not save the resized system filesystem."));
    }
    if (!transfer(output, imageBytes - system.offset - oldSize) || !output.flush())
        return fail(QStringLiteral("Could not save the resized disk image."));
    if (sourceHash && sourceHash->result().toHex() != expectedHash)
        return fail(QStringLiteral("Source image checksum does not match."));
    const auto newSize = imageBytes + growth;
    if (output.size() != qint64(newSize))
        return fail(QStringLiteral("The resized disk image has an unexpected size."));
    output.close();

    auto file = FileOperations::create();
    if (cancelled.load() || file->openDevice(outputPath, true) != FileError::Success)
        return fail(QStringLiteral("Could not open the resized partition table."));
    char *entry = first.data() + system.entryOffset;
    if (system.entriesBytes) {
        qToLittleEndian<quint64>((system.offset + systemBytes) / Sector - 1, entry + 40);
        qToLittleEndian<quint32>(openhd_provisioning::crc32(first.constData() + system.entriesOffset,
                                                          system.entriesBytes), first.data() + Sector + 88);
        if (!DiskFormatter::relocateGptBackup(first.data(), first.size(), *file, newSize))
            return fail(QStringLiteral("Could not relocate the backup GPT."));
    } else {
        qToLittleEndian<quint32>(quint32(systemBytes / Sector), entry + 12);
        // Preserve the partition's start CHS and signal LBA addressing for its new end.
        entry[5] = char(0xfe);
        entry[6] = char(0xff);
        entry[7] = char(0xff);
    }
    std::size_t count = 0;
    if (file->seek(0) != FileError::Success ||
        file->writeSequential(reinterpret_cast<const quint8 *>(first.constData()), first.size(), count) != FileError::Success ||
        count != std::size_t(first.size()) || file->flush() != FileError::Success)
        return fail(QStringLiteral("Could not save the resized partition table."));
    return true;
}
}

bool PicoDiskResize::available()
{
#if defined(Q_OS_MACOS)
    if (QOperatingSystemVersion::current().majorVersion() < 13)
        return false;
#elif defined(Q_OS_WIN)
    const auto version = QOperatingSystemVersion::current();
    const auto arch = QSysInfo::currentCpuArchitecture();
    if (version.majorVersion() < 10 ||
        (arch != QStringLiteral("x86_64") && !(arch == QStringLiteral("arm64") && version.microVersion() >= 22000)))
        return false;
#else
    if (QSysInfo::WordSize < 64)
        return false;
#endif
    return QFileInfo(helperPath()).isExecutable();
}

PicoDiskResize::SystemResizeInfo PicoDiskResize::systemResizeInfo(
    const QByteArray &firstBlock, quint64 imageBytes, FileOperations &source)
{
    Layout layout;
    if (readLayout(firstBlock, imageBytes, layout))
        return {4, layout.partitions[3].bytes, SystemGrowthStep, true};
    return readStandardSystem(firstBlock, imageBytes, source).info;
}

bool PicoDiskResize::stage(const QUrl &source, bool compressed, quint64 hint, const QByteArray &expectedHash,
                           quint64 targetBytes, quint64 systemBytes, quint64 configBytes, quint64 recordingsBytes,
                           const QString &outputPath, const std::atomic_bool &cancelled, QString &error)
{
    const auto fail = [&error](const QString &message) { error = message; return false; };
    if (!source.isLocalFile() || !available() || !targetBytes)
        return fail(QStringLiteral("Filesystem resizing is unavailable for this source."));
    PartitionImageReader reader(source, cancelled);
    if (!reader.open(compressed, hint, targetBytes))
        return fail(QStringLiteral("Cannot open the source disk image."));
    quint64 imageBytes = 0;
    reader.size(imageBytes);
    QByteArray first(int(qMin(imageBytes, FirstBlockBytes)), Qt::Uninitialized);
    std::size_t count = 0;
    Layout layout;
    if (reader.readSequential(reinterpret_cast<quint8 *>(first.data()), first.size(), count) != FileError::Success ||
        count != std::size_t(first.size()))
        return fail(QStringLiteral("Could not read the source partition table."));
    if (!readLayout(first, imageBytes, layout))
        return stageStandard(first, reader, imageBytes, targetBytes, systemBytes, configBytes,
                             recordingsBytes, expectedHash, outputPath, cancelled, error);

    const auto &system = layout.partitions[3];
    const auto &config = layout.partitions[4];
    systemBytes = systemBytes ? systemBytes : system.bytes;
    configBytes = configBytes ? configBytes : config.bytes;
    if (systemBytes < system.bytes || (systemBytes - system.bytes) % SystemGrowthStep ||
        configBytes < 64 * MiB || configBytes % MiB ||
        systemBytes > targetBytes || configBytes > targetBytes - systemBytes)
        return fail(QStringLiteral("Invalid system or configuration partition size."));

    const quint64 unchanged = imageBytes - system.bytes - config.bytes;
    const quint64 recordingsOffset = system.offset + systemBytes + configBytes + layout.partitions[5].bytes;
    if (unchanged > targetBytes - systemBytes - configBytes || recordingsOffset + BackupBytes > targetBytes ||
        qMax(recordingsBytes, 64 * MiB) > targetBytes - recordingsOffset - BackupBytes ||
        recordingsOffset / Sector > 0xffffffffULL)
        return fail(QStringLiteral("The resized layout does not fit on the selected device."));

    QFile output(outputPath);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(output.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const bool verifySource = !expectedHash.isEmpty();
    if (verifySource)
        hash.addData(first);
    QByteArray buffer(int(MiB), Qt::Uninitialized);
    const auto transfer = [&] (QIODevice &destination, quint64 bytes) {
        return copyImageBytes(destination, reader, bytes, buffer, cancelled,
                              verifySource ? &hash : nullptr);
    };
    const auto copyResized = [&] (const Partition &partition, quint64 bytes, const QString &kind) {
        if (partition.bytes == bytes && kind != QStringLiteral("fat32"))
            return transfer(output, partition.bytes);
        QTemporaryFile scratch(outputPath + QStringLiteral(".XXXXXX"));
        if (!scratch.open() || !transfer(scratch, partition.bytes))
            return false;
        scratch.close();
        if (partition.bytes != bytes && !resizeFilesystem(kind, scratch.fileName(), bytes, cancelled, error))
            return false;
        QFile copy(scratch.fileName());
        if (!copy.open(QIODevice::ReadWrite))
            return false;
        if (kind == QStringLiteral("ext4")) {
            if (!copy.seek(1024))
                return false;
            const QByteArray superblock = copy.read(1024);
            if (superblock.size() != 1024 || qFromLittleEndian<quint16>(superblock.constData() + 56) != 0xef53)
                return false;
            const auto shift = qFromLittleEndian<quint32>(superblock.constData() + 24);
            const auto blocksPerGroup = qFromLittleEndian<quint32>(superblock.constData() + 32);
            const auto blocks = qFromLittleEndian<quint32>(superblock.constData() + 4);
            if (shift > 6 || quint64(blocksPerGroup) * (1024ULL << shift) != SystemGrowthStep ||
                quint64(blocks) * (1024ULL << shift) != bytes)
                return false;
        } else {
            const QByteArray boot = copy.read(Sector);
            if (boot.size() != Sector || boot.mid(82, 8) != "FAT32   " || boot.mid(71, 11) != "OPENHD     " ||
                qFromLittleEndian<quint16>(boot.constData() + 11) != Sector ||
                quint64(qFromLittleEndian<quint32>(boot.constData() + 32)) * Sector != bytes)
                return false;
            const auto backup = qFromLittleEndian<quint16>(boot.constData() + 50);
            const auto reserved = qFromLittleEndian<quint16>(boot.constData() + 14);
            if (!backup || backup >= reserved || quint64(backup) * Sector >= bytes)
                return false;
            char hidden[4];
            qToLittleEndian<quint32>(quint32((system.offset + systemBytes) / Sector), hidden);
            if (!copy.seek(28) || copy.write(hidden, 4) != 4 ||
                !copy.seek(quint64(backup) * Sector + 28) || copy.write(hidden, 4) != 4 || !copy.flush())
                return false;
        }
        if (!copy.seek(0))
            return false;
        while (!copy.atEnd() && !cancelled.load()) {
            const auto read = copy.read(buffer.data(), buffer.size());
            if (read <= 0 || output.write(buffer.constData(), read) != read)
                return false;
        }
        return copy.atEnd() && !cancelled.load();
    };

    if (output.write(first) != first.size() || !transfer(output, system.offset - FirstBlockBytes) ||
        !copyResized(system, systemBytes, QStringLiteral("ext4")) ||
        !copyResized(config, configBytes, QStringLiteral("fat32")) ||
        !transfer(output, imageBytes - layout.partitions[5].offset))
        return fail(error.isEmpty() ? QStringLiteral("Could not prepare the resized disk image.") : error);
    if (verifySource && hash.result().toHex() != expectedHash)
        return fail(QStringLiteral("Source image checksum does not match."));
    const quint64 newSize = unchanged + systemBytes + configBytes;
    if (output.size() != qint64(newSize) || !output.flush())
        return fail(QStringLiteral("Could not save the resized disk image."));
    output.close();

    const QByteArray commandLine = layout.fixedCommandLine + hexSize(systemBytes) + "(rootfs)," +
        hexSize(configBytes) + "(ohd_config),256M(swap),-(RECORDINGS)";
    layout.environment.replace(layout.commandLineOffset, layout.originalCommandLine.size(), commandLine);
    if (layout.environment.size() > EnvironmentBytes - 4)
        return fail(QStringLiteral("Resized partitions do not fit the boot configuration."));
    layout.environment.append(QByteArray(EnvironmentBytes - 4 - layout.environment.size(), '\0'));
    char *environment = first.data() + EnvironmentOffset;
    std::memcpy(environment + 4, layout.environment.constData(), layout.environment.size());
    qToLittleEndian<quint32>(openhd_provisioning::crc32(environment + 4, EnvironmentBytes - 4), environment);

    char *entries = first.data() + GptEntriesOffset;
    quint64 start = system.offset;
    const std::array<quint64, 4> sizes{systemBytes, configBytes, layout.partitions[5].bytes, layout.partitions[6].bytes};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        char *entry = entries + (i + 3) * GptEntryBytes;
        qToLittleEndian<quint64>(start / Sector, entry + 32);
        start += sizes[i];
        qToLittleEndian<quint64>(start / Sector - 1, entry + 40);
    }
    char *header = first.data() + Sector;
    qToLittleEndian<quint32>(openhd_provisioning::crc32(entries, GptTableBytes), header + 88);
    qToLittleEndian<quint64>(newSize / Sector - 2, header + 32);
    auto file = FileOperations::create();
    if (cancelled.load() || file->openDevice(outputPath, true) != FileError::Success ||
        !DiskFormatter::relocateGptBackup(first.data(), first.size(), *file, newSize) ||
        file->seek(0) != FileError::Success ||
        file->writeSequential(reinterpret_cast<const quint8 *>(first.constData()), first.size(), count) != FileError::Success ||
        count != FirstBlockBytes || file->flush() != FileError::Success)
        return fail(QStringLiteral("Could not save the resized partition table."));
    return true;
}
