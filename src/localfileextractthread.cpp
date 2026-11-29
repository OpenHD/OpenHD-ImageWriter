/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include "localfileextractthread.h"
#include "config.h"
#include "picodiskresize.h"
#include <QTemporaryDir>
#include <memory>

LocalFileExtractThread::LocalFileExtractThread(const QByteArray &url, const QByteArray &dst, const QByteArray &expectedHash, QObject *parent)
    : DownloadExtractThread(url, dst, expectedHash, parent)
{
    _inputBuf = (char *) qMallocAligned(IMAGEWRITER_UNCOMPRESSED_BLOCKSIZE, 4096);
}

LocalFileExtractThread::~LocalFileExtractThread()
{
    _cancelled = true;
    wait();
    qFreeAligned(_inputBuf);
}

void LocalFileExtractThread::_cancelExtract()
{
    _cancelled = true;
    if (_inputfile.isOpen())
        _inputfile.close();
}

void LocalFileExtractThread::run()
{
    std::unique_ptr<QTemporaryDir> resized;
    if (_systemSizeBytes || _configSizeBytes) {
        emit preparationStatusUpdate(tr("Resizing the system and configuration partitions…"));
        resized = std::make_unique<QTemporaryDir>();
        QString error;
        if (!resized->isValid() ||
            !PicoDiskResize::stage(QUrl(_url), _resizeCompressed, _resizeSizeHint, _expectedHash,
                                  _resizeTargetBytes, _systemSizeBytes, _configSizeBytes, _recordingsSizeBytes,
                                  resized->filePath(QStringLiteral("disk.img")), _cancelled, error)) {
            if (!_cancelled)
                _onDownloadError(tr("Could not resize the image. The target was not changed. %1").arg(error));
            return;
        }
        _url = QUrl::fromLocalFile(resized->filePath(QStringLiteral("disk.img"))).toEncoded();
        // The staging step has already verified the original image hash.
        _expectedHash.clear();
    }
    if (isImage() && !_openAndPrepareDevice())
    {
        _closeFiles();
        return;
    }

    _openCacheFile();

    emit preparationStatusUpdate(tr("opening image file"));
    _timer.start();
    _inputfile.setFileName( QUrl(_url).toLocalFile() );
    if (!_inputfile.open(_inputfile.ReadOnly))
    {
        _onDownloadError(tr("Error opening image file"));
        _closeFiles();
        return;
    }
    _lastDlTotal = _inputfile.size();

    if (isImage())
        extractImageRun();
    else
        extractMultiFileRun();

    if (resized)
        _inputfile.close();
    if (_cancelled || resized)
        _closeFiles();
}

void LocalFileExtractThread::setPicoPartitionSizes(quint64 systemBytes, quint64 configBytes, quint64 targetBytes,
                                                  quint64 sourceSizeHint, bool compressed)
{
    _systemSizeBytes = systemBytes;
    _configSizeBytes = configBytes;
    _resizeTargetBytes = targetBytes;
    _resizeSizeHint = sourceSizeHint;
    _resizeCompressed = compressed;
}

ssize_t LocalFileExtractThread::_on_read(struct archive *, const void **buff)
{
    if (_cancelled)
        return -1;

    *buff = _inputBuf;
    ssize_t len = _inputfile.read(_inputBuf, IMAGEWRITER_UNCOMPRESSED_BLOCKSIZE);

    if (len > 0)
    {
        _lastDlNow += len;
        if (!_isImage)
        {
            _inputHash.addData(_inputBuf, len);
        }
    }

    return len;
}

int LocalFileExtractThread::_on_close(struct archive *)
{
    _inputfile.close();
    return 0;
}
