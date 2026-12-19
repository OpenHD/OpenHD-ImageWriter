#ifndef DIAGNOSTICREPORTER_H
#define DIAGNOSTICREPORTER_H

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * "Report a problem": sends what went wrong to the OpenHD team, with one click.
 * The ImageWriter keeps its recent messages in memory (installLogCapture); a report is a manifest
 * for Igor (/api/reports, format 1) and a text file with those messages and facts about this computer.
 * Igor answers with a code; whoever sent the report can follow it at <Igor>/report/<code>.
 * Without a connection the report can be saved as a file and sent at <Igor>/report later.
 */

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QNetworkReply;

class DiagnosticReporter : public QObject
{
    Q_OBJECT
    /* idle, sending, sent, failed */
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString code READ code NOTIFY changed)
    Q_PROPERTY(QString statusUrl READ statusUrl NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int similar READ similar NOTIFY changed)

public:
    explicit DiagnosticReporter(QObject *parent = nullptr);

    /* Keeps the last messages of qDebug, qWarning … in memory, and still passes them on */
    static void installLogCapture();
    static QStringList recentLog();
    /* For tests */
    static void logLine(const QString &line);

    /* What happened, who to ask, the last error message, the image and the storage that were chosen */
    struct Facts {
        QString text, contact, lastError, image, storage, version;
        bool includeLog = true;
    };

    /*
     * igorUrl without trailing slash; token: tester token for this Igor or empty.
     * image/storage: what was chosen, as shown to the user.
     */
    Q_INVOKABLE void send(const QString &igorUrl, const QString &token, const QString &text, const QString &contact,
                          const QString &lastError, const QString &image, const QString &storage, bool includeLog);
    /* Saves the report as a text file (downloads folder) and returns its path, or empty */
    Q_INVOKABLE QString saveToFile(const QString &text, const QString &contact, const QString &lastError,
                                   const QString &image, const QString &storage, bool includeLog);
    /* What would be sent, for the user to read before sending */
    Q_INVOKABLE QString preview(const QString &text, const QString &contact, const QString &lastError,
                                const QString &image, const QString &storage, bool includeLog) const;
    Q_INVOKABLE void reset();

    QString state() const { return _state; }
    QString code() const { return _code; }
    QString statusUrl() const { return _statusUrl; }
    QString error() const { return _error; }
    int similar() const { return _similar; }

    /* Built from the facts; public for tests */
    static QJsonObject manifest(const Facts &facts, qint64 bundleSize);
    static QByteArray bundle(const Facts &facts);
    /* Passwords, keys, tokens and user names out of a text */
    static QString scrub(QString text);

signals:
    void changed();

private:
    void setState(const QString &state, const QString &error = QString());
    void upload(const QString &igorUrl, const QString &code, const QString &key, const QByteArray &data);
    Facts facts(const QString &text, const QString &contact, const QString &lastError,
                const QString &image, const QString &storage, bool includeLog) const;

    QNetworkAccessManager _net;
    QPointer<QNetworkReply> _reply;
    QString _state = QStringLiteral("idle"), _code, _statusUrl, _error;
    int _similar = 0;
};

#endif // DIAGNOSTICREPORTER_H
