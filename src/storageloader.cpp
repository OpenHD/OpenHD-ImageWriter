#include "storageloader.h"
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <archive.h>
#include <archive_entry.h>

namespace StorageLoader {
static bool verified(const Source &source, const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == source.sha256;
}

static QByteArray download(const Source &source)
{
    QNetworkAccessManager network;
    QNetworkRequest request(QUrl(source.url()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setRawHeader("Range", "bytes=" + QByteArray::number(source.offset) + "-" +
                         QByteArray::number(source.offset + source.length - 1));
    QNetworkReply *reply = network.get(request);
    reply->setReadBufferSize(source.length + 1);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        if (reply->bytesAvailable() > source.length) reply->abort();
    });
    QTimer::singleShot(30000, reply, &QNetworkReply::abort);
    loop.exec();
    if (reply->error() != QNetworkReply::NoError ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 206 ||
        reply->bytesAvailable() != source.length) return {};
    return reply->readAll();
}

QByteArray load(const Source &source, bool allowDownload)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (path.isEmpty()) return {};
    QDir cache(path + "/storage-loaders");
    QFile file(cache.filePath(QString::fromLatin1(source.sha256)));
    if (file.open(QIODevice::ReadOnly) && file.size() <= 2 * 1024 * 1024) {
        const auto bytes = file.readAll();
        if (verified(source, bytes)) return bytes;
    }
    file.close();
    if (!allowDownload) return {};

    const auto zip = download(source);
    if (zip.isEmpty()) return {};
    auto *reader = archive_read_new();
    archive_read_support_format_zip_streamable(reader);
    archive_entry *entry = nullptr;
    QByteArray bytes;
    if (archive_read_open_memory(reader, zip.constData(), zip.size()) == ARCHIVE_OK &&
        archive_read_next_header(reader, &entry) == ARCHIVE_OK &&
        QByteArray(archive_entry_pathname(entry)) == (source.nxp() ? "bootloader.img" : "download.bin") &&
        archive_entry_size(entry) > 0 && archive_entry_size(entry) <= 2 * 1024 * 1024) {
        bytes.resize(int(archive_entry_size(entry)));
        if (archive_read_data(reader, bytes.data(), bytes.size()) != bytes.size()) bytes.clear();
    }
    archive_read_free(reader);
    if (!verified(source, bytes) || !cache.mkpath(".")) return {};
    QSaveFile output(file.fileName());
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return {};
    return bytes;
}
}
