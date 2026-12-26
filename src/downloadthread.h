#ifndef DOWNLOADTHREAD_H
#define DOWNLOADTHREAD_H

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include <QString>
#include <QThread>
#include <QFile>
#include <QSaveFile>
#include <QElapsedTimer>
#include <QMutex>
#include <QWaitCondition>
#include <fstream>
#include <atomic>
#include <time.h>
#include <curl/curl.h>
#include "acceleratedcryptographichash.h"
#include "blockbatcher.h"
#include "file_operations.h"
#ifdef Q_OS_WIN
#include "windows/windowsdiskpreparation.h"
#endif

class DownloadThread : public QThread
{
    Q_OBJECT
public:
    /*
     * Constructor
     *
     * - url: URL to download
     * - localfilename: File name to save downloaded file as. If empty, store data in memory buffer
     */
    explicit DownloadThread(const QByteArray &url, const QByteArray &localfilename = "", const QByteArray &expectedHash = "", QObject *parent = nullptr);

    /*
     * Destructor
     *
     * Waits until download is complete
     * If this is not desired, call cancelDownload() first
     */
    virtual ~DownloadThread();

    /*
     * Cancel download
     *
     * Async function. Returns immedeately, but can take a second before download actually stops
     */
    virtual void cancelDownload();

    /*
     * Set proxy server.
     * Specify a string like this: user:pass@proxyserver:8080/
     * Used globally, for all connections
     */
    static void setProxy(const QByteArray &proxy);

    /*
     * Returns proxy server used
     */
    static QByteArray proxy();

    /*
     * Set user-agent header string
     */
    void setUserAgent(const QByteArray &ua);

    /*
     * Returns true if download has been successful
     */
    bool successfull();

    /*
     * Returns the downloaded data if saved to memory buffer instead of file
     */
    QByteArray data();

    /*
     * Delete downloaded file
     */
    void deleteDownloadedFile();

    /*
     * Return last-modified date (if available) as unix timestamp
     * (seconds since 1970)
     */
    time_t lastModified();

    /*
     * Return current server time as unix timestamp
     */
    time_t serverTime();

    /*
     * Enable/disable verification
     */
    void setVerifyEnabled(bool verify);
    void preserveAscentVrx() { _preserveVrx = true; _verifyEnabled = true; }

    /*
     * Enable disk cache
     */
    void setCacheFile(const QString &filename, qint64 filesize = 0);

    /*
     * Set input buffer size
     */
    void setInputBufferSize(int len);
    void setRecordingsSizeBytes(quint64 sizeBytes) { _recordingsSizeBytes = sizeBytes; }

     /*
     * Thread safe download progress query functions
     */
    uint64_t dlNow();
    uint64_t dlTotal();
    uint64_t verifyNow();
    uint64_t verifyTotal();
    uint64_t bytesWritten();
    bool deviceOperationActive() const;
    void requestWriteRecovery();
    void retryFatMount();

    virtual bool isImage();
    size_t _writeFile(const char *buf, size_t len);

    static bool relocateGptBackup(char *firstBlock, std::size_t firstBlockSize,
                                  FileOperations &file, quint64 targetSize);

signals:
    void success();
    void error(QString msg);
    void cacheFileUpdated(QByteArray sha256);
    void finalizing();
    void preparationStatusUpdate(QString msg);
    void fatMountUnavailable(QString msg);

protected:
    virtual void run();
    virtual void _onDownloadSuccess();
    virtual void _onDownloadError(const QString &msg);

    void _hashData(const char *buf, size_t len);
    bool _performDeviceWrite(const quint8 *data, std::size_t size,
                             std::size_t &bytesWritten);
    bool _flushDevice();
    bool _writeBatch(const quint8 *data, std::size_t size);
    QString _storageFailureDetail() const;
    void _writeComplete();
    bool _verify();
    int _authopen(const QByteArray &filename);
    bool _openAndPrepareDevice();
    void _writeCache(const char *buf, size_t len);
    qint64 _sectorsWritten();
    void _closeDevice();
    void _closeFiles();
    QByteArray _fileGetContentsTrimmed(const QString &filename);
    bool _customizeImage();

    /*
     * libcurl callbacks
     */
    virtual size_t _writeData(const char *buf, size_t len);
    bool _progress(curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow);
    void _header(const std::string &header);

    static size_t _curl_write_callback(char *ptr, size_t size, size_t nmemb, void *userdata);
    static int _curl_xferinfo_callback(void *userdata, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow);
    static size_t _curl_header_callback( void *ptr, size_t size, size_t nmemb, void *userdata);

    CURL *_c;
    curl_off_t _startOffset;
    curl_off_t _rangeResponseTotal;
    std::atomic<std::uint64_t> _lastDlTotal, _lastDlNow, _verifyTotal, _lastVerifyNow, _bytesWritten;
    // Count the exact uncompressed image bytes accepted from the source. Physical
    // writes may include sector padding and are not a reliable image boundary.
    std::uint64_t _imageBytesReceived;
    bool _preserveVrx = false;
    quint64 _recordingsSizeBytes = 0;
    std::uint64_t _lastFailureOffset;
    qint64 _sectorsStart;
    QByteArray _url, _useragent, _buf, _filename, _lastError, _expectedHash, _config, _cmdline, _initFormat;
    char *_firstBlock;
    size_t _firstBlockSize;
    std::atomic<bool> _cancelled;
    std::atomic<bool> _deviceOperationActive;
    std::atomic<bool> _watchdogRecoveryRequested;
    QMutex _fatMountRetryMutex;
    QWaitCondition _fatMountRetryCondition;
    bool _fatMountRetryRequested = false;
    bool _successful;
    std::atomic<bool> _verifyEnabled;
    bool _cacheEnabled, _ejectEnabled;
    time_t _lastModified, _serverTime, _lastFailureTime;
    QElapsedTimer _timer;
    int _inputBufferSize;
    FileError _lastFileError;
    std::unique_ptr<FileOperations> _file;
    std::unique_ptr<BlockBatcher> _writeBatcher;
#ifdef Q_OS_WIN
    std::unique_ptr<WindowsDiskPreparation::LockedVolumes> _lockedVolumes;
#endif

    void _openCacheFile();
    void _discardCacheFile();
    void _publishCacheFile(const QByteArray &sha256);
    QString _cacheFilename;
    qint64 _cacheFileSize = 0;
    QSaveFile _cachefile;

    AcceleratedCryptographicHash _writehash, _verifyhash;
};

#endif // DOWNLOADTHREAD_H
