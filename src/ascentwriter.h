// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "ascentprotocol.h"
#include "powersaveblocker.h"
#include <QThread>

class AscentWriter final : public QThread {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)
public:
    AscentWriter();
    ~AscentWriter() override;
    bool busy() const { return active; }
    bool ready() const { return !active && checked; }
    QString status() const { return message; }
    int progress() const { return value; }
    Q_INVOKABLE bool isAir(const QUrl &url) const { return Ascent::isAir(url); }
    Q_INVOKABLE bool isVrx(const QUrl &url) const { return Ascent::isVrx(url); }
    Q_INVOKABLE void check(const QUrl &url, const QString &digest);
    Q_INVOKABLE void flash();
signals:
    void changed();
    void update(int value, QString text);
private:
    void begin(bool write);
    void run() override;
    PowerSaveBlocker power;
    Ascent::Unit unit;
    QByteArray image, expectedHash;
    QUrl source;
    QString message;
    QString usbSerial;
    int value = 0;
    bool active = false;
    bool checked = false;
    bool writing = false;
};
