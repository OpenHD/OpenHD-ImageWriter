#ifndef PICODISKRESIZE_H
#define PICODISKRESIZE_H

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <atomic>
#include <limits>

class FileOperations;

namespace PicoDiskResize {

struct SystemResizeInfo {
    int partitionNumber = 0;
    quint64 bytes = 0;
    quint64 stepBytes = 0;
    bool configEditable = false;
    quint64 maximumGrowthBytes = std::numeric_limits<quint64>::max();
};

bool available();
SystemResizeInfo systemResizeInfo(const QByteArray &firstBlock, quint64 imageBytes, FileOperations &source);
bool stage(const QUrl &source, bool compressed, quint64 sourceSizeHint, const QByteArray &expectedHash,
           quint64 targetBytes, quint64 systemBytes, quint64 configBytes, quint64 recordingsBytes,
           const QString &outputPath, const std::atomic_bool &cancelled, QString &error);

}

#endif
