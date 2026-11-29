#ifndef PICODISKRESIZE_H
#define PICODISKRESIZE_H

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <atomic>

namespace PicoDiskResize {

bool available();
bool supports(const QByteArray &firstBlock, quint64 imageBytes);
bool stage(const QUrl &source, bool compressed, quint64 sourceSizeHint, const QByteArray &expectedHash,
           quint64 targetBytes, quint64 systemBytes, quint64 configBytes, quint64 recordingsBytes,
           const QString &outputPath, const std::atomic_bool &cancelled, QString &error);

}

#endif
