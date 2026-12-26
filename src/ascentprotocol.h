// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <QByteArray>
#include <QString>
#include <QUrl>
#include <functional>

namespace Ascent {
constexpr quint64 CardBytes = 3422552064ULL;
bool isVrx(const QUrl &url);
bool isAir(const QUrl &url);
bool validCardHeader(const QByteArray &header);
void validateImage(const QByteArray &image);
QByteArray frame(quint32 command, quint32 sequence, const QByteArray &payload);
bool takeReply(QByteArray &buffer, quint32 command, quint32 sequence, QByteArray &reply);

struct Unit {
    QString name, hardware, serial, firmware, mode;
    quint32 chunk;
};
struct Disconnected {};
struct Timeout { quint32 command; };
class Link {
public:
    virtual ~Link() = default;
    virtual QByteArray request(quint32 command, const QByteArray &payload, int timeout) = 0;
    virtual void reconnect(int timeout) = 0;
    virtual void pause(int ms) = 0;
};
using Progress = std::function<void(int, const QString &)>;
Unit probe(Link &link);
void install(Link &link, const Unit &confirmed, const QByteArray &image, Progress report);
}
