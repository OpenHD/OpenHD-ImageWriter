#ifndef LOCALFILEEXTRACTTHREAD_H
#define LOCALFILEEXTRACTTHREAD_H

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include "downloadextractthread.h"
#include <QFile>

class LocalFileExtractThread : public DownloadExtractThread
{
    Q_OBJECT
public:
    explicit LocalFileExtractThread(const QByteArray &url, const QByteArray &dst = "", const QByteArray &expectedHash = "", QObject *parent = nullptr);
    virtual ~LocalFileExtractThread();
    void setPicoPartitionSizes(quint64 systemBytes, quint64 configBytes, quint64 targetBytes,
                               quint64 sourceSizeHint, bool compressed);

protected:
    virtual void _cancelExtract();
    virtual void run();
    virtual ssize_t _on_read(struct archive *a, const void **buff);
    virtual int _on_close(struct archive *a);
    QFile _inputfile;
    char *_inputBuf;
    quint64 _systemSizeBytes = 0;
    quint64 _configSizeBytes = 0;
    quint64 _resizeTargetBytes = 0;
    quint64 _resizeSizeHint = 0;
    bool _resizeCompressed = false;
};

#endif // LOCALFILEEXTRACTTHREAD_H
