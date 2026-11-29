#ifndef NXPFIRMWARELAYOUT_H
#define NXPFIRMWARELAYOUT_H

#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <cmath>

namespace NxpFirmwareLayout {
inline bool supportsConfigImage(const QJsonObject &manifest, qint64 bytes, const QByteArray &script)
{
    if (manifest.value("schema_version") != QJsonValue(1) || bytes < 512 || bytes % 512 ||
        bytes / 512 > 0xffffffffLL)
        return false;
    QJsonObject config;
    for (const auto &entry : manifest.value("partitions").toArray()) {
        const auto partition = entry.toObject();
        if (partition.value("name") != QStringLiteral("config")) continue;
        if (!config.isEmpty()) return false;
        config = partition;
    }
    const auto first = config.value("first_lba").toDouble(-1);
    const auto last = config.value("last_lba").toDouble(-1);
    if (config.value("filesystem") != QStringLiteral("vfat") ||
        first < 1 || last < first || last > 9007199254740991.0 ||
        std::floor(first) != first || std::floor(last) != last ||
        last - first + 1 != bytes / 512)
        return false;
    static const QRegularExpression flashConfig(
        QStringLiteral("^[ \\t]*FB(?:\\[-t[ \\t]+[0-9]+\\])?:[ \\t]+flash[ \\t]+-raw2sparse[ \\t]+config[ \\t]+config\\.img[ \\t]*\\r?$"),
        QRegularExpression::MultilineOption);
    return flashConfig.match(QString::fromUtf8(script)).hasMatch();
}

// Artifact downloads wrap the vendor firmware ZIP in another ZIP. Accept one
// unambiguous package, and let the existing validated extractor unpack it.
inline bool locate(const QString &root, QString &script, QString &archive, QString &error)
{
    script.clear(); archive.clear(); error.clear();
    QStringList scripts, archives;
    QDirIterator entries(root, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        const QString path = entries.next();
        const QFileInfo info(path);
        if (info.fileName() == QStringLiteral("uuu.auto")) scripts << path;
        if (info.suffix().compare(QStringLiteral("zip"), Qt::CaseInsensitive) == 0) archives << path;
    }
    if (scripts.size() == 1) { script = scripts.first(); return true; }
    if (scripts.size() > 1) { error = QStringLiteral("The NXP firmware package contains more than one uuu.auto script."); return false; }
    if (archives.size() == 1) { archive = archives.first(); return true; }
    error = archives.isEmpty() ? QStringLiteral("The NXP firmware package does not contain uuu.auto.")
                              : QStringLiteral("The NXP artifact contains multiple firmware ZIPs.");
    return false;
}
}
#endif
