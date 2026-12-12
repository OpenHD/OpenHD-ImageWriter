#include "partitionimagereader.h"

#include "config.h"
#include <archive.h>
#include <archive_entry.h>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QtEndian>
#include <algorithm>
#include <cstdlib>
#ifdef HAVE_XZ_PREVIEW_INDEX
#include <functional>
#ifdef Q_OS_WIN
#define LZMA_API_STATIC
#endif
#include <lzma.h>
#endif

namespace {
constexpr qint64 NetworkBudget = 64LL * 1024 * 1024;
constexpr quint64 NetworkDecodedBudget = 256ULL * 1024 * 1024;
constexpr qint64 NetworkDeadlineMs = 30000;

using Archive = std::unique_ptr<struct archive, decltype(&archive_read_free)>;

Archive makeArchive()
{
    Archive reader(archive_read_new(), &archive_read_free);
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_zip(reader.get());
    archive_read_support_format_7zip(reader.get());
    archive_read_support_format_raw(reader.get());
    return reader;
}

bool nextFile(struct archive *reader, struct archive_entry **entry)
{
    int status;
    do {
        status = archive_read_next_header(reader, entry);
    } while (status == ARCHIVE_OK && archive_entry_filetype(*entry) == AE_IFDIR);
    return status == ARCHIVE_OK && archive_entry_filetype(*entry) == AE_IFREG;
}

QString entryPath(struct archive_entry *entry)
{
    const char *path = archive_entry_pathname_utf8(entry);
    return QString::fromUtf8(path ? path : archive_entry_pathname(entry));
}

bool isNestedArchive(QString name)
{
    name = name.toLower();
    return name.endsWith(".xz") || name.endsWith(".bz2") || name.endsWith(".gz") ||
           name.endsWith(".zst") || name.endsWith(".7z") || name.endsWith(".zip");
}

#ifdef HAVE_XZ_PREVIEW_INDEX
struct IndexedXz
{
    explicit IndexedXz(const QString &path) : file(path) {}
    ~IndexedXz() { lzma_index_end(index, nullptr); }

    QFile file;
    std::function<QByteArray(quint64, qint64)> remoteRead;
    lzma_index *index = nullptr;
    quint64 offset = 0;
    lzma_check check = LZMA_CHECK_NONE;
    quint64 decodedOffset = 0;
    QByteArray decoded;

    quint64 size() const { return lzma_index_uncompressed_size(index); }

    QByteArray readAt(quint64 position, qint64 length)
    {
        if (remoteRead)
            return remoteRead(position, length);
        return file.seek(qint64(position)) ? file.read(length) : QByteArray{};
    }

    qint64 read(quint64 position, char *data, qint64 length)
    {
        if (position >= size())
            return 0;
        if (position < decodedOffset || position - decodedOffset >= quint64(decoded.size())) {
            lzma_index_iter iter;
            lzma_index_iter_init(&iter, index);
            if (lzma_index_iter_locate(&iter, position))
                return -1;
            const QByteArray encoded = readAt(offset + iter.block.compressed_file_offset,
                                              qint64(iter.block.total_size));
            if (quint64(encoded.size()) != iter.block.total_size || encoded.isEmpty() || !encoded[0])
                return -1;

            lzma_filter filters[LZMA_FILTERS_MAX + 1];
            lzma_block block{};
            block.header_size = lzma_block_header_size_decode(quint8(encoded[0]));
            block.check = check;
            block.filters = filters;
            const auto *input = reinterpret_cast<const uint8_t *>(encoded.constData());
            if (block.header_size > unsigned(encoded.size()) ||
                lzma_block_header_decode(&block, nullptr, input) != LZMA_OK)
                return -1;
            const bool valid = lzma_block_compressed_size(&block, iter.block.unpadded_size) == LZMA_OK &&
                (block.uncompressed_size == LZMA_VLI_UNKNOWN || block.uncompressed_size == iter.block.uncompressed_size) &&
                lzma_raw_decoder_memusage(filters) <= 128ULL * 1024 * 1024;
            lzma_ret status = LZMA_DATA_ERROR;
            size_t inputPosition = block.header_size;
            size_t outputPosition = 0;
            if (valid) {
                block.uncompressed_size = iter.block.uncompressed_size;
                decoded.resize(int(iter.block.uncompressed_size));
                status = lzma_block_buffer_decode(&block, nullptr, input, &inputPosition, size_t(encoded.size()),
                    reinterpret_cast<uint8_t *>(decoded.data()), &outputPosition, size_t(decoded.size()));
            }
            for (const lzma_filter *filter = filters; filter->id != LZMA_VLI_UNKNOWN; ++filter)
                std::free(filter->options);
            if (status != LZMA_OK || inputPosition != size_t(encoded.size()) || outputPosition != size_t(decoded.size())) {
                decoded.clear();
                return -1;
            }
            decodedOffset = iter.block.uncompressed_file_offset;
        }
        const auto skip = position - decodedOffset;
        const auto count = std::min<quint64>(quint64(length), quint64(decoded.size()) - skip);
        std::copy_n(decoded.constData() + skip, count, data);
        return qint64(count);
    }
};

bool readXzIndex(IndexedXz &reader, quint64 offset, quint64 length)
{
    // Validate a single XZ stream's header, footer and index. Other layouts
    // use the sequential reader, so an index can never describe only part of the image.
    constexpr quint64 headerBytes = LZMA_STREAM_HEADER_SIZE;
    if (length < 2 * headerBytes)
        return false;
    const QByteArray header = reader.readAt(offset, headerBytes);
    lzma_stream_flags start{}, end{};
    if (header.size() != headerBytes ||
        lzma_stream_header_decode(&start, reinterpret_cast<const uint8_t *>(header.constData())) != LZMA_OK)
        return false;
    const QByteArray footer = reader.readAt(offset + length - headerBytes, headerBytes);
    if (footer.size() != headerBytes ||
        lzma_stream_footer_decode(&end, reinterpret_cast<const uint8_t *>(footer.constData())) != LZMA_OK ||
        lzma_stream_flags_compare(&start, &end) != LZMA_OK ||
        end.backward_size > std::min<quint64>(length - 2 * headerBytes, 1024 * 1024))
        return false;
    const QByteArray bytes = reader.readAt(offset + length - headerBytes - end.backward_size,
                                          qint64(end.backward_size));
    uint64_t memoryLimit = 8 * 1024 * 1024;
    size_t position = 0;
    if (quint64(bytes.size()) != end.backward_size ||
        lzma_index_buffer_decode(&reader.index, &memoryLimit, nullptr,
            reinterpret_cast<const uint8_t *>(bytes.constData()), &position, size_t(bytes.size())) != LZMA_OK ||
        position != size_t(bytes.size()) || lzma_index_stream_size(reader.index) != length || !reader.size())
        return false;
    lzma_index_iter iter;
    lzma_index_iter_init(&iter, reader.index);
    constexpr quint64 maxBlockBytes = 64 * 1024 * 1024;
    while (!lzma_index_iter_next(&iter, LZMA_INDEX_ITER_NONEMPTY_BLOCK)) {
        if (iter.block.total_size > maxBlockBytes || iter.block.uncompressed_size > maxBlockBytes)
            return false;
    }
    reader.offset = offset;
    reader.check = end.check;
    return true;
}

std::unique_ptr<IndexedXz> openIndexedXz(const QString &path, const QString &entryName = {}, quint64 entryBytes = 0)
{
    auto reader = std::make_unique<IndexedXz>(path);
    QFile &file = reader->file;
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;

    quint64 offset = 0;
    quint64 length = quint64(file.size());
    if (!entryName.isEmpty()) {
        // A stored first ZIP member is a contiguous XZ stream. Its size comes
        // from libarchive's ZIP directory, including archives with data descriptors.
        const QByteArray header = file.read(30);
        if (header.size() != 30 || !header.startsWith("PK\x03\x04") ||
            (qFromLittleEndian<quint16>(header.constData() + 6) & 0x41) ||
            qFromLittleEndian<quint16>(header.constData() + 8) != 0)
            return nullptr;
        const auto nameLength = qFromLittleEndian<quint16>(header.constData() + 26);
        const auto extraLength = qFromLittleEndian<quint16>(header.constData() + 28);
        if (file.read(nameLength) != entryName.toUtf8())
            return nullptr;
        offset = 30 + quint64(nameLength) + extraLength;
        if (offset > length || entryBytes > length - offset)
            return nullptr;
        length = entryBytes;
    }
    if (!readXzIndex(*reader, offset, length))
        return nullptr;
    return reader;
}
#endif
}

struct PartitionImageReader::Input
{
    Input(const QUrl &source, const std::atomic_bool &stop)
        : url(source), cancelled(stop), file(source.toLocalFile()) { elapsed.start(); }

    QUrl url;
    const std::atomic_bool &cancelled;
    QFile file;
    std::unique_ptr<QNetworkAccessManager> network;
    QNetworkReply *reply = nullptr;
    QElapsedTimer elapsed;
    QByteArray buffer = QByteArray(64 * 1024, Qt::Uninitialized);
    QByteArray nestedBuffer = QByteArray(64 * 1024, Qt::Uninitialized);
    Archive outer{nullptr, &archive_read_free};
    Archive nested{nullptr, &archive_read_free};
#ifdef HAVE_XZ_PREVIEW_INDEX
    std::unique_ptr<IndexedXz> indexedXz;
#endif
    bool compressed = false;
    bool unavailable = false;
    qint64 networkBytes = 0;
    qint64 networkSize = 0;
    qint64 networkOffset = 0;
    qint64 requestOffset = 0;
    quint64 cursor = 0;
    quint64 imageBytes = 0;
    quint64 entryBytes = 0;

    struct archive *imageArchive() const { return nested ? nested.get() : outer.get(); }

    void openNetwork(qint64 offset)
    {
        if (!network)
            network.reset(new QNetworkAccessManager);
        delete reply;
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setRawHeader("Accept-Encoding", "identity");
        request.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
        requestOffset = networkOffset = offset;
        reply = network->get(request);
        reply->setReadBufferSize(buffer.size());
    }

    bool waitForNetworkData()
    {
        while (!reply->bytesAvailable() && !reply->isFinished() && !cancelled.load() &&
               elapsed.elapsed() < NetworkDeadlineMs) {
            QEventLoop wait;
            QTimer poll;
            poll.setSingleShot(true);
            QObject::connect(&poll, &QTimer::timeout, &wait, &QEventLoop::quit);
            QObject::connect(reply, &QNetworkReply::readyRead, &wait, &QEventLoop::quit);
            QObject::connect(reply, &QNetworkReply::finished, &wait, &QEventLoop::quit);
            poll.start(100);
            wait.exec();
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool validRange = status == 206 && reply->rawHeader("Content-Range")
            .startsWith("bytes " + QByteArray::number(requestOffset) + "-");
        if (cancelled.load() || elapsed.elapsed() >= NetworkDeadlineMs || networkBytes >= NetworkBudget ||
            reply->error() != QNetworkReply::NoError ||
            (!validRange && (status != 200 || requestOffset != 0))) {
            unavailable = true;
            return false;
        }
        return true;
    }

    qint64 readNetwork(char *data, qint64 length)
    {
        if (networkSize && networkOffset == networkSize)
            return 0;
        if (!waitForNetworkData())
            return -1;
        if (!reply->bytesAvailable() && reply->isFinished())
            return 0;
        const qint64 n = reply->read(data, std::min(length, NetworkBudget - networkBytes));
        if (n > 0) {
            networkBytes += n;
            networkOffset += n;
        }
        return n;
    }

#ifdef HAVE_XZ_PREVIEW_INDEX
    QByteArray readNetworkAt(quint64 position, qint64 length)
    {
        if (position > quint64(networkSize) || length > networkSize - qint64(position) ||
            length > NetworkBudget - networkBytes)
            return {};
        if (networkOffset != qint64(position))
            openNetwork(qint64(position));
        QByteArray bytes(int(length), Qt::Uninitialized);
        qint64 offset = 0;
        while (offset < length) {
            const qint64 count = readNetwork(bytes.data() + offset, length - offset);
            if (count <= 0)
                return {};
            offset += count;
        }
        return bytes;
    }
#endif

    static la_ssize_t readSource(struct archive *, void *data, const void **buffer)
    {
        auto &self = *static_cast<Input *>(data);
        if (self.cancelled.load())
            return -1;
        char *bytes = self.buffer.data();
        *buffer = bytes;
        return self.reply ? self.readNetwork(bytes, self.buffer.size())
                          : self.file.read(bytes, self.buffer.size());
    }

    static la_int64_t seekSource(struct archive *, void *data, la_int64_t offset, int whence)
    {
        auto &self = *static_cast<Input *>(data);
        const bool local = self.file.isOpen();
        const qint64 length = local ? self.file.size() : self.networkSize;
        const qint64 position = local ? self.file.pos() : self.networkOffset;
        const qint64 base = whence == SEEK_END ? length : (whence == SEEK_CUR ? position : 0);
        if (offset < -base || offset > length - base)
            return ARCHIVE_FATAL;
        const qint64 target = base + offset;
        if (local)
            return self.file.seek(target) ? target : ARCHIVE_FATAL;
        if (target == length)
            self.networkOffset = target;
        else if (target != position)
            self.openNetwork(target);
        return target;
    }

    static la_ssize_t readNested(struct archive *, void *data, const void **buffer)
    {
        auto &self = *static_cast<Input *>(data);
        if (self.cancelled.load())
            return -1;
        char *bytes = self.nestedBuffer.data();
        *buffer = bytes;
        return archive_read_data(self.outer.get(), bytes, self.nestedBuffer.size());
    }

    bool openOuter()
    {
        outer = makeArchive();
        if (file.isOpen() || networkSize)
            archive_read_set_seek_callback(outer.get(), &seekSource);
        return archive_read_open(outer.get(), this, nullptr, &readSource, nullptr) == ARCHIVE_OK;
    }

    bool reset()
    {
#ifdef HAVE_XZ_PREVIEW_INDEX
        indexedXz.reset();
#endif
        nested.reset();
        outer.reset();
        cursor = 0;
        entryBytes = 0;
        if (url.isLocalFile()) {
            if ((!file.isOpen() && !file.open(QIODevice::ReadOnly)) || !file.seek(0))
                return false;
        } else {
            openNetwork(0);
            if (!waitForNetworkData())
                return false;
            const QByteArray range = reply->rawHeader("Content-Range");
            networkSize = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 206
                ? range.mid(range.lastIndexOf('/') + 1).toLongLong() : 0;
        }
        if (!compressed)
            return true;

#ifdef HAVE_XZ_PREVIEW_INDEX
        if (networkSize > 0) {
            auto reader = std::make_unique<IndexedXz>(QString{});
            reader->remoteRead = [this](quint64 position, qint64 length) {
                return readNetworkAt(position, length);
            };
            if (readXzIndex(*reader, 0, quint64(networkSize))) {
                entryBytes = reader->size();
                indexedXz = std::move(reader);
                return true;
            }
            if (networkOffset != 0)
                openNetwork(0);
        }
#endif

        struct archive_entry *entry = nullptr;
        if (!openOuter() || !nextFile(outer.get(), &entry))
            return false;
        const int outerFormat = archive_format(outer.get()) & ARCHIVE_FORMAT_BASE_MASK;
        if (outerFormat != ARCHIVE_FORMAT_RAW &&
            isNestedArchive(entryPath(entry))) {
#ifdef HAVE_XZ_PREVIEW_INDEX
            if (file.isOpen() && !imageBytes && outerFormat == ARCHIVE_FORMAT_ZIP &&
                entryPath(entry).endsWith(".xz", Qt::CaseInsensitive) && archive_entry_size(entry) > 0)
                indexedXz = openIndexedXz(file.fileName(), entryPath(entry), quint64(archive_entry_size(entry)));
#endif
            nested = makeArchive();
            if (archive_read_open(nested.get(), this, nullptr, &readNested, nullptr) != ARCHIVE_OK ||
                !nextFile(nested.get(), &entry))
                return false;
        }
        if (archive_entry_size_is_set(entry) && archive_entry_size(entry) > 0)
            entryBytes = quint64(archive_entry_size(entry));
#ifdef HAVE_XZ_PREVIEW_INDEX
        else if (file.isOpen() && !imageBytes && archive_filter_code(imageArchive(), 0) == ARCHIVE_FILTER_XZ) {
            if (!nested)
                indexedXz = openIndexedXz(file.fileName());
            if (indexedXz)
                entryBytes = indexedXz->size();
        }
#endif
        return true;
    }

    qint64 read(char *data, qint64 length)
    {
        if (cancelled.load())
            return -1;
#ifdef HAVE_XZ_PREVIEW_INDEX
        if (indexedXz) {
            const qint64 n = indexedXz->read(cursor, data, length);
            if (n > 0)
                cursor += quint64(n);
            return n;
        }
#endif
        // A raw range seek can reach distant metadata without decoding or
        // downloading the intervening bytes. readNetwork() limits the transfer.
        if (reply && (((compressed || !networkSize) && cursor >= NetworkDecodedBudget) ||
                      elapsed.elapsed() >= NetworkDeadlineMs)) {
            unavailable = true;
            return -1;
        }
        const qint64 n = compressed ? archive_read_data(imageArchive(), data, length)
                                    : (reply ? readNetwork(data, length) : file.read(data, length));
        if (n > 0)
            cursor += quint64(n);
        return n;
    }
};

PartitionImageReader::PartitionImageReader(const QUrl &source, const std::atomic_bool &cancelled)
    : input(new Input(source, cancelled)) {}
PartitionImageReader::~PartitionImageReader() = default;

bool PartitionImageReader::open(bool compressed, quint64 sizeHint, quint64 capacity)
{
    input->compressed = compressed;
    input->imageBytes = 0;
    if (!input->reset())
        return false;
    if (input->file.isOpen() && !compressed) {
        input->imageBytes = quint64(input->file.size());
    } else if (input->entryBytes) {
        input->imageBytes = input->entryBytes;
    } else if (sizeHint) {
        input->imageBytes = sizeHint;
    } else if (input->reply && !compressed) {
        input->imageBytes = input->networkSize > 0 ? quint64(input->networkSize)
            : input->reply->header(QNetworkRequest::ContentLengthHeader).toULongLong();
    } else if (input->file.isOpen()) {
        // Raw compression filters have no entry length. Count in the worker
        // with bounded memory, stopping as soon as the image cannot fit.
        QByteArray chunk(IMAGEWRITER_BLOCKSIZE, Qt::Uninitialized);
        qint64 n;
        do {
            n = input->read(chunk.data(), chunk.size());
        } while (n > 0 && input->cursor <= capacity);
        if (n < 0)
            return false;
        input->imageBytes = input->cursor;
        if (input->imageBytes <= capacity && !input->reset())
            return false;
    }
    if (!input->imageBytes && input->reply)
        input->unavailable = true;
    return input->imageBytes != 0;
}

bool PartitionImageReader::zipContents(const QString &path, quint64 &imageSize, bool &multipleFiles)
{
    const std::atomic_bool cancelled(false);
    Input source(QUrl::fromLocalFile(path), cancelled);
    if (!source.file.open(QIODevice::ReadOnly) || !source.openOuter())
        return false;
    int status;
    int files = 0;
    quint64 bytes = 0;
    bool nestedImage = false;
    struct archive_entry *entry = nullptr;
    while ((status = archive_read_next_header(source.outer.get(), &entry)) == ARCHIVE_OK) {
        if ((archive_format(source.outer.get()) & ARCHIVE_FORMAT_BASE_MASK) != ARCHIVE_FORMAT_ZIP)
            return false;
        if (archive_entry_filetype(entry) == AE_IFDIR)
            continue;
        const qint64 size = archive_entry_size(entry);
        if (size <= 0)
            continue;
        ++files;
        bytes += quint64(size);
        nestedImage = isNestedArchive(entryPath(entry));
    }
    if (status != ARCHIVE_EOF || !files)
        return false;
    multipleFiles = files > 1;
    imageSize = !multipleFiles && nestedImage ? 0 : bytes;
    return true;
}

bool PartitionImageReader::previewUnavailable() const { return input->unavailable; }

FileError PartitionImageReader::close()
{
#ifdef HAVE_XZ_PREVIEW_INDEX
    input->indexedXz.reset();
#endif
    input->nested.reset();
    input->outer.reset();
    input->file.close();
    delete input->reply;
    input->reply = nullptr;
    return FileError::Success;
}

bool PartitionImageReader::isOpen() const { return input->file.isOpen() || input->reply; }

FileError PartitionImageReader::readSequential(quint8 *data, std::size_t length, std::size_t &n)
{
    n = 0;
    while (n < length) {
        const qint64 count = input->read(reinterpret_cast<char *>(data + n), qint64(length - n));
        if (count < 0)
            return FileError::IoError;
        if (!count)
            break;
        n += std::size_t(count);
    }
    return FileError::Success;
}

FileError PartitionImageReader::seek(quint64 offset)
{
#ifdef HAVE_XZ_PREVIEW_INDEX
    if (input->indexedXz) {
        if (offset > input->imageBytes)
            return FileError::IoError;
        input->cursor = offset;
        return FileError::Success;
    }
#endif
    if (!input->compressed && input->file.isOpen()) {
        if (!input->file.seek(qint64(offset)))
            return FileError::IoError;
        input->cursor = offset;
        return FileError::Success;
    }
    if (!input->compressed && input->networkSize > 0) {
        if (offset > input->imageBytes || offset > quint64(input->networkSize))
            return FileError::IoError;
        if (Input::seekSource(nullptr, input.get(), qint64(offset), SEEK_SET) < 0)
            return FileError::IoError;
        input->cursor = offset;
        return FileError::Success;
    }
    if (offset < input->cursor && !input->reset())
        return FileError::IoError;
    QByteArray chunk(64 * 1024, Qt::Uninitialized);
    while (input->cursor < offset) {
        const auto count = std::min<quint64>(offset - input->cursor, chunk.size());
        if (input->read(chunk.data(), qint64(count)) <= 0)
            return FileError::IoError;
    }
    return FileError::Success;
}

quint64 PartitionImageReader::position() const { return input->cursor; }
FileError PartitionImageReader::size(quint64 &bytes) const { bytes = input->imageBytes; return FileError::Success; }
