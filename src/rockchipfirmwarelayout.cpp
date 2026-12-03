/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 */

#include "rockchipfirmwarelayout.h"
#include "openhdprovisioning.h"
#include <QFile>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>
#include <QUuid>
#include <cstring>

#include <limits>

bool padRockchipNandUbiImage(const QString &imagePath, quint64 partitionBytes,
                             QString *errorMessage)
{
    QFile image(imagePath);
    if (!image.open(QIODevice::ReadWrite)) {
        if (errorMessage) *errorMessage = QStringLiteral("Cannot open NAND partition image.");
        return false;
    }
    if (image.peek(4) != QByteArrayLiteral("UBI#")) return true;
    const quint64 size = image.size();
    if (!partitionBytes || size > partitionBytes || partitionBytes % 131072) {
        if (errorMessage) *errorMessage = QStringLiteral("Invalid NAND UBI partition extent.");
        return false;
    }
    if (!image.seek(size)) return false;
    const QByteArray erased(131072, char(0xff));
    quint64 remaining = partitionBytes - size;
    while (remaining) {
        const qint64 count = qMin<quint64>(remaining, erased.size());
        if (image.write(erased.constData(), count) != count) {
            if (errorMessage) *errorMessage = QStringLiteral("Cannot prepare complete NAND UBI partition.");
            return false;
        }
        remaining -= count;
    }
    return image.flush();
}

namespace {

bool containsPartitionImage(const QString &directory)
{
    const QFileInfoList files = QDir(directory).entryInfoList(QDir::Files | QDir::Readable);
    for (const QFileInfo &file : files)
    {
        if (file.suffix().compare(QStringLiteral("img"), Qt::CaseInsensitive) == 0 &&
            file.size() > 0)
            return true;
    }
    return false;
}

int layoutScore(const QString &relativeDirectory)
{
    QString path = QDir::fromNativeSeparators(relativeDirectory).toLower();
    if (path == QStringLiteral("output/firmware"))
        return 500;
    if (path.endsWith(QStringLiteral("/output/firmware")))
        return 450;
    if (path == QStringLiteral("firmware"))
        return 400;
    if (path.endsWith(QStringLiteral("/firmware")))
        return 350;
    if (path == QStringLiteral("."))
        return 300;
    return 100;
}

} // namespace

QList<RockchipPartition> parseBlockDeviceParts(const QByteArray &environmentContent)
{
    QList<RockchipPartition> partitions;
    const QString text = QString::fromUtf8(environmentContent);
    int marker = text.indexOf(QStringLiteral("blkdevparts="));
    if (marker == -1) marker = text.indexOf(QStringLiteral("mtdparts="));
    if (marker == -1)
        return partitions;

    const int colon = text.indexOf(QLatin1Char(':'), marker);
    if (colon == -1)
        return partitions;

    QString definition = text.mid(colon + 1);
    const int lineEnd = definition.indexOf(QRegularExpression(QStringLiteral("[\\r\\n]")));
    if (lineEnd != -1)
        definition.truncate(lineEnd);

    auto bytesToSectors = [](const QString &value, quint64 &sectors) {
        QString number = value.trimmed();
        quint64 multiplier = 1;
        if (!number.isEmpty())
        {
            const QChar suffix = number.back().toUpper();
            if (suffix == QLatin1Char('K') || suffix == QLatin1Char('M') || suffix == QLatin1Char('G'))
            {
                multiplier = suffix == QLatin1Char('K') ? 1024ULL
                           : suffix == QLatin1Char('M') ? 1024ULL * 1024
                                                       : 1024ULL * 1024 * 1024;
                number.chop(1);
            }
        }

        bool ok = false;
        const quint64 numericValue = number.toULongLong(&ok, 0);
        if (!ok || numericValue > (std::numeric_limits<quint64>::max)() / multiplier)
            return false;
        const quint64 bytes = numericValue * multiplier;
        if ((bytes % 512) != 0)
            return false;
        sectors = bytes / 512;
        return true;
    };

    quint64 nextOffset = 0;
    const QStringList tokens = definition.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (int tokenIndex = 0; tokenIndex < tokens.size(); ++tokenIndex)
    {
        const QString token = tokens.at(tokenIndex).trimmed();
        const int openParen = token.indexOf(QLatin1Char('('));
        const int closeParen = token.indexOf(QLatin1Char(')'), openParen + 1);
        if (openParen <= 0 || closeParen != token.size() - 1)
            return {};

        const QString name = token.mid(openParen + 1, closeParen - openParen - 1).trimmed();
        const QString sizeAndOffset = token.left(openParen).trimmed();
        if (name.isEmpty() || sizeAndOffset.isEmpty())
            return {};

        const int at = sizeAndOffset.indexOf(QLatin1Char('@'));
        const QString sizeText = at == -1 ? sizeAndOffset : sizeAndOffset.left(at).trimmed();
        if (at != -1)
        {
            quint64 explicitOffset = 0;
            if (!bytesToSectors(sizeAndOffset.mid(at + 1), explicitOffset))
                return {};
            nextOffset = explicitOffset;
        }

        quint64 size = 0;
        if (sizeText != QStringLiteral("-") && !bytesToSectors(sizeText, size))
            return {};
        if (nextOffset > (std::numeric_limits<quint32>::max)() ||
            size > (std::numeric_limits<quint32>::max)() ||
            (size != 0 && nextOffset + size > (std::numeric_limits<quint32>::max)()))
            return {};

        RockchipPartition partition;
        partition.name = name;
        partition.offset = static_cast<quint32>(nextOffset);
        partition.size = static_cast<quint32>(size);
        partitions.append(partition);

        if (size == 0)
        {
            if (tokenIndex != tokens.size() - 1)
                return {};
        }
        else
        {
            nextOffset += size;
        }
    }
    return partitions;
}

bool findRockchipFirmwareDirectory(const QString &extractionRoot,
                                   QString &firmwareDirectory,
                                   QString *errorMessage)
{
    firmwareDirectory.clear();
    QDir root(extractionRoot);
    if (!root.exists())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Firmware extraction directory does not exist.");
        return false;
    }

    int bestScore = -1;
    bool ambiguous = false;
    QDirIterator iterator(extractionRoot,
                          QStringList() << QStringLiteral("parameter.txt")
                                        << QStringLiteral(".env.txt"),
                          QDir::Files | QDir::Readable | QDir::Hidden,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext())
    {
        const QFileInfo metadata(iterator.next());
        const QString relativeDirectory = root.relativeFilePath(metadata.absolutePath());
        const QString normalized = QDir::fromNativeSeparators(relativeDirectory);
        if (!containsPartitionImage(metadata.absolutePath()))
            continue;

        const int score = layoutScore(normalized);
        if (score > bestScore)
        {
            bestScore = score;
            firmwareDirectory = metadata.absolutePath();
            ambiguous = false;
        }
        else if (score == bestScore &&
                 QDir(firmwareDirectory).absolutePath() != QDir(metadata.absolutePath()).absolutePath())
        {
            ambiguous = true;
        }
    }

    if (firmwareDirectory.isEmpty())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The package does not contain Rockchip partition metadata together with partition images.");
        return false;
    }
    if (ambiguous)
    {
        firmwareDirectory.clear();
        if (errorMessage)
            *errorMessage = QStringLiteral("The package contains more than one possible firmware directory.");
        return false;
    }
    return true;
}

static QList<RockchipPartition> parseParameterTxt(const QByteArray &paramContent, bool strict)
{
    QList<RockchipPartition> partitions;
    const QString text = QString::fromUtf8(paramContent);
    const QStringList lines = text.split(QLatin1Char('\n'));

    for (const QString &rawLine : lines)
    {
        QString line = rawLine.trimmed();
        if (line.startsWith(QLatin1Char('#')) || !line.contains(QStringLiteral("mtdparts")))
            continue;

        // A standard Rockchip line starts with
        // "CMDLINE: mtdparts=rk29xxnand:".  Use the separator following the
        // mtdparts device name, not the earlier CMDLINE separator.
        const int mtdpartsIdx = line.indexOf(QStringLiteral("mtdparts="));
        int colonIdx = line.indexOf(QLatin1Char(':'), mtdpartsIdx);
        if (colonIdx == -1)
            continue;

        QString partsStr = line.mid(colonIdx + 1);
        const QStringList partTokens = partsStr.split(QLatin1Char(','));
        for (const QString &token : partTokens)
        {
            QString trimmedToken = token.trimmed();
            int atIdx = trimmedToken.indexOf(QLatin1Char('@'));
            int openParen = trimmedToken.indexOf(QLatin1Char('('));
            int closeParen = trimmedToken.indexOf(QLatin1Char(')'));
            if (atIdx < 1 || openParen <= atIdx + 1 || closeParen <= openParen + 1) {
                if (strict) return {};
                continue;
            }

            QString sizeStr = trimmedToken.left(atIdx).trimmed();
            QString offsetStr = trimmedToken.mid(atIdx + 1, openParen - atIdx - 1).trimmed();
            QString nameStr = trimmedToken.mid(openParen + 1, closeParen - openParen - 1).trimmed();

            bool ok = false;
            quint32 offset = offsetStr.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive)
                    ? offsetStr.toUInt(&ok, 16)
                    : offsetStr.toUInt(&ok, 10);
            if (!ok) {
                if (strict) return {};
                continue;
            }

            quint32 size = 0;
            if (sizeStr != QStringLiteral("-"))
            {
                size = sizeStr.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive)
                        ? sizeStr.toUInt(&ok, 16)
                        : sizeStr.toUInt(&ok, 10);
                if (!ok || (strict && size == 0)) {
                    if (strict) return {};
                    continue;
                }
            }

            RockchipPartition part;
            part.name = nameStr;
            part.offset = offset;
            part.size = size;
            partitions.append(part);
        }
    }
    return partitions;
}

QList<RockchipPartition> readRockchipPartitions(const QString &directory,
                                               QByteArray &parameterData, QString *error)
{
    parameterData.clear();
    const QDir root(directory);
    QFile parameter(root.filePath(QStringLiteral("parameter.txt")));
    const bool usesParameter = parameter.exists();
    QFile environment(root.filePath(QStringLiteral(".env.txt")));
    QFile &metadata = usesParameter ? parameter : environment;
    QList<RockchipPartition> partitions;
    if (metadata.open(QIODevice::ReadOnly) && metadata.size() <= 64 * 1024) {
        const QByteArray data = metadata.readAll();
        if (usesParameter) {
            parameterData = data;
            partitions = parseParameterTxt(data, isRockchipGptParameter(data));
        } else {
            partitions = parseBlockDeviceParts(data);
        }
    }
    if (partitions.isEmpty() && error)
        *error = QStringLiteral("Cannot read the Rockchip partition layout from %1.").arg(QFileInfo(metadata).fileName());
    return partitions;
}

bool isRockchipGptParameter(const QByteArray &parameterData)
{
    static const QRegularExpression type(QStringLiteral("^TYPE:[ \t]*GPT[ \t]*\r?$"),
                                         QRegularExpression::MultilineOption |
                                         QRegularExpression::CaseInsensitiveOption);
    return type.match(QString::fromUtf8(parameterData)).hasMatch();
}

bool makeRockchipGpt(const QList<RockchipPartition> &partitions, quint32 sectorCount,
                    QByteArray &primary, QByteArray &backup)
{
    constexpr quint32 sectorSize = 512, entryCount = 128, entrySize = 128;
    constexpr quint32 tableSize = entryCount * entrySize;
    constexpr quint32 backupSectors = tableSize / sectorSize + 1;
    constexpr quint32 firstUsable = 2 + tableSize / sectorSize;
    if (sectorCount <= firstUsable + backupSectors || partitions.isEmpty() || partitions.size() > entryCount)
        return false;

    const quint64 lastUsable = sectorCount - backupSectors - 1;
    QByteArray entries(tableSize, '\0');
    // EFI on-disk byte order for the basic data partition GUID used by Rockchip.
    const QByteArray type = QByteArray::fromHex("a2a0d0ebe5b9334487c068b6b72699c7");
    const auto writeGuid = [](char *output) {
        const auto guid = QUuid::createUuid();
        qToLittleEndian(guid.data1, output);
        qToLittleEndian(guid.data2, output + 4);
        qToLittleEndian(guid.data3, output + 6);
        std::memcpy(output + 8, guid.data4, sizeof(guid.data4));
    };
    QSet<QString> names;
    quint64 previousEnd = firstUsable - 1;
    for (int i = 0; i < partitions.size(); ++i) {
        const auto &partition = partitions[i];
        const quint64 first = partition.offset;
        const quint64 last = partition.size ? first + partition.size - 1 : lastUsable;
        if (first <= previousEnd || last > lastUsable || last < first ||
            partition.name.isEmpty() || partition.name.size() > 36 ||
            names.contains(partition.name))
            return false;
        names.insert(partition.name);
        previousEnd = last;
        char *entry = entries.data() + i * entrySize;
        std::memcpy(entry, type.constData(), type.size());
        writeGuid(entry + 16);
        qToLittleEndian(first, entry + 32);
        qToLittleEndian(last, entry + 40);
        for (int j = 0; j < partition.name.size(); ++j)
            qToLittleEndian(partition.name[j].unicode(), entry + 56 + j * 2);
    }

    QByteArray mbr(sectorSize, '\0');
    mbr[450] = char(0xee);
    mbr[448] = 2;
    mbr[451] = mbr[452] = mbr[453] = char(0xff);
    qToLittleEndian<quint32>(1, mbr.data() + 454);
    qToLittleEndian(sectorCount - 1, mbr.data() + 458);
    mbr[510] = char(0x55);
    mbr[511] = char(0xaa);

    constexpr quint32 headerSize = 92;
    QByteArray header(sectorSize, '\0');
    std::memcpy(header.data(), "EFI PART", 8);
    qToLittleEndian<quint32>(0x00010000, header.data() + 8);
    qToLittleEndian(headerSize, header.data() + 12);
    qToLittleEndian<quint64>(firstUsable, header.data() + 40);
    qToLittleEndian(lastUsable, header.data() + 48);
    writeGuid(header.data() + 56);
    qToLittleEndian(entryCount, header.data() + 80);
    qToLittleEndian(entrySize, header.data() + 84);
    qToLittleEndian(openhd_provisioning::crc32(entries.constData(), entries.size()), header.data() + 88);

    const auto makeHeader = [&](quint64 here, quint64 other, quint64 table) {
        QByteArray copy = header;
        qToLittleEndian(here, copy.data() + 24);
        qToLittleEndian(other, copy.data() + 32);
        qToLittleEndian(table, copy.data() + 72);
        qToLittleEndian(openhd_provisioning::crc32(copy.constData(), headerSize), copy.data() + 16);
        return copy;
    };
    primary = mbr + makeHeader(1, sectorCount - 1, 2) + entries;
    backup = entries + makeHeader(sectorCount - 1, 1, sectorCount - backupSectors);
    return true;
}
