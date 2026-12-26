#ifndef DRIVEFORMATTHREAD_H
#define DRIVEFORMATTHREAD_H

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include <QThread>

namespace Drivelist { struct DeviceDescriptor; }

class DriveFormatThread : public QThread
{
    Q_OBJECT
public:
    DriveFormatThread(const QByteArray &device, QObject *parent = nullptr,
                      const QString &recordingCardToken = {}, quint64 recordingBytes = 0,
                      bool wholeDisk = false);
    static QString recordingCardToken(const Drivelist::DeviceDescriptor &device);
    virtual ~DriveFormatThread();
    virtual void run();

signals:
    void success();
    void error(QString msg);

protected:
    QByteArray _device;
    QString _recordingCardToken;
    quint64 _recordingBytes;
    bool _wholeDisk;
};

#endif // DRIVEFORMATTHREAD_H
