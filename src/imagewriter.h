#ifndef IMAGEWRITER_H
#define IMAGEWRITER_H

/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QSettings>
#include <QVariant>
#include <atomic>
#include <memory>
#include "config.h"
#include "powersaveblocker.h"
#include "drivelistmodel.h"
#include "writeprogresswatchdog.h"

class QQmlApplicationEngine;
class DriveFormatThread;
class DownloadThread;
class UpdateUploadThread;
class RockchipFlashThread;
class NxpFlashThread;
class QNetworkReply;
class QProcess;
class QWinTaskbarButton;
class QTranslator;

class ImageWriter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool rpiBootRunning READ rpiBootRunning NOTIFY rpiBootRunningChanged)
    Q_PROPERTY(bool orqaBoardReachable READ orqaBoardReachable NOTIFY orqaBoardReachableChanged)
    Q_PROPERTY(bool orqaSshBusy READ orqaSshBusy NOTIFY orqaSshBusyChanged)
    Q_PROPERTY(QString orqaSshMessage READ orqaSshMessage NOTIFY orqaSshMessageChanged)
    Q_PROPERTY(bool orqaBootloaderReady READ orqaBootloaderReady NOTIFY orqaBootloaderReadyChanged)
public:
    explicit ImageWriter(QObject *parent = nullptr);
    virtual ~ImageWriter();
    void setEngine(QQmlApplicationEngine *engine);
    Q_INVOKABLE void makeDeveloper();
    Q_INVOKABLE void makeUser();

    /* Set URL to download from, and if known download length and uncompressed length */
    Q_INVOKABLE void setSrc(const QUrl &url, quint64 downloadLen = 0, quint64 extrLen = 0, QByteArray expectedHash = "", bool multifilesinzip = false, QString parentcategory = "", QString osname = "", QByteArray initFormat = "");

    /* Set device to write to */
    Q_INVOKABLE void setDst(const QString &device, quint64 deviceSize = 0);

    /* Return the active source and destination to QML status handlers. */
    Q_INVOKABLE QUrl src() const { return _src; }
    Q_INVOKABLE QString dst() const { return _dst; }

    /* Expose Raspberry Pi Compute Module storage through rpiboot. */
    Q_INVOKABLE bool rpiBootAvailable() const;
    Q_INVOKABLE bool rpiBootRunning() const;
    Q_INVOKABLE void startRpiBoot();
    Q_INVOKABLE void cancelRpiBoot();

    /* Discover an ORQA/NXP board over its USB-network SSH endpoint and ask
       U-Boot to enter the NXP download gadget on the next reboot. */
    Q_INVOKABLE bool orqaSshAvailable() const;
    Q_INVOKABLE bool orqaBoardReachable() const { return _orqaBoardReachable; }
    Q_INVOKABLE bool orqaSshBusy() const;
    Q_INVOKABLE QString orqaSshMessage() const { return _orqaSshMessage; }
    Q_INVOKABLE void scanForOrqaBoard();
    Q_INVOKABLE void rebootOrqaToBootloader();
    Q_INVOKABLE bool nxpUuuAvailable() const;
    Q_INVOKABLE bool orqaBootloaderReady() const { return _orqaBootloaderReady; }

    /* Enable/disable verification */
    Q_INVOKABLE void setVerifyEnabled(bool verify);

    /* Returns true if src and dst are set */
    Q_INVOKABLE bool readyToWrite();

    /* Start writing */
    Q_INVOKABLE void startWrite();
    Q_INVOKABLE void requestPartitionPlan();
    Q_INVOKABLE void cancelPartitionPlan();
    Q_INVOKABLE void setRecordingsSizeBytes(quint64 sizeBytes);
    Q_INVOKABLE void setImagePartitionSizes(quint64 systemBytes, quint64 configBytes);

    /* Cancel write */
    Q_INVOKABLE void cancelWrite();
    Q_INVOKABLE void retryWrite();
    Q_INVOKABLE void retryFatMount();

    /* Return true if url is in our local disk cache */
    Q_INVOKABLE bool isCached(const QUrl &url, const QByteArray &sha256, quint64 downloadBytes = 0);
    Q_INVOKABLE int cacheLimitGb() const;
    Q_INVOKABLE void setCacheLimitGb(int gigabytes);
    Q_INVOKABLE qint64 cacheSizeBytes() const;
    Q_INVOKABLE bool clearImageCache();
    Q_INVOKABLE QString readResourceText(const QString &resourcePath) const;

    /* Start polling the list of available drives */
    Q_INVOKABLE void startDriveListPolling();

    /* Stop polling the list of available drives */
    Q_INVOKABLE void stopDriveListPolling();
    Q_INVOKABLE QString chooseStorageLoader(bool nxp);
    Q_INVOKABLE bool storageBoardOperation(bool nxp, const QString &loader, const QString &confirmed);
    Q_INVOKABLE bool formatRemovableDisk(const QString &device, const QString &token);
    Q_INVOKABLE bool formatRecordingCard(const QString &device, const QString &selectionToken, quint64 partitionBytes);

    /* Return list of available drives. Call startDriveListPolling() first */
    DriveListModel *getDriveList();

    /* Utility function to return filename part from URL */
    Q_INVOKABLE QString fileNameFromUrl(const QUrl &url);

    /* Function to return OS list URL */
    Q_INVOKABLE QUrl constantOsListUrl() const;
    /* The older list to try when the default catalog cannot be loaded; empty for a custom repository */
    Q_INVOKABLE QUrl fallbackOsListUrl() const;
    /* Address of Igor, taken from the repository when it is an Igor catalog */
    Q_INVOKABLE QString igorUrl() const;
    /* scheme://host[:port] of a URL; what a tester token is bound to */
    Q_INVOKABLE static QString originOf(const QUrl &url);
    /* The tester token, if url belongs to the Igor that issued it and the way there is encrypted (or local); else empty */
    Q_INVOKABLE QString testerTokenFor(const QUrl &url);
    /* https, or this computer: the only ways a tester token may go */
    Q_INVOKABLE static bool mayCarryToken(const QUrl &url);

    /* Function to return version */
    Q_INVOKABLE QString constantVersion() const;

    /* Returns true if version argument is newer than current program */
    Q_INVOKABLE bool isVersionNewer(const QString &version);

    /* Set custom repository */
    Q_INVOKABLE void setCustomOsListUrl(const QUrl &url);

    /* Utility function to open OS file dialog */
    Q_INVOKABLE void openFileDialog();

    /* Return filename part of URL set */
    Q_INVOKABLE QString srcFileName();

    /* Returns true if online */
    Q_INVOKABLE bool isOnline();

    /* Returns true if run on embedded Linux platform */
    Q_INVOKABLE bool isEmbeddedMode();

    /* Mount any USB sticks that can contain source images under /media
       Returns true if at least one device was mounted */
    Q_INVOKABLE bool mountUsbSourceMedia();

    /* Returns a json formatted list of the OS images found on USB stick */
    Q_INVOKABLE QByteArray getUsbSourceOSlist();

    /* Functions to collect information from computer running imager to make image customization easier */
    Q_INVOKABLE QString getDefaultPubKey();
    Q_INVOKABLE QString getTimezone();
    Q_INVOKABLE QStringList getTimezoneList();
    Q_INVOKABLE QStringList getCountryList();
    Q_INVOKABLE QStringList getKeymapLayoutList();
    Q_INVOKABLE QString getSSID();
    Q_INVOKABLE QString getPSK(const QString &ssid);

    Q_INVOKABLE void startUpdateUpload(const QString &sourceFile, const QString &device,
                                       const QString &targetSubdirectory,
                                       const QString &destinationFileName,
                                       const QByteArray &expectedSha256);
    Q_INVOKABLE QString getDestination() const;
    Q_INVOKABLE bool isOhdFile(const QUrl &url) const;
    QString findFatPartition(const QString &device) const;

    /* Helpers for reading and writing configuration files on target devices */
    Q_INVOKABLE QVariantList listTextFilesOnDevice(const QString &device) const;
    Q_INVOKABLE QString readTextFile(const QString &filePath) const;
    Q_INVOKABLE bool prepareBootSplash(const QString &bootPartition) const;
    Q_INVOKABLE bool writeTextFile(const QString &filePath, const QString &content) const;
    Q_INVOKABLE bool fileExists(const QString &filePath) const;
    Q_INVOKABLE bool copyFile(const QString &sourcePath, const QString &destinationPath) const;
    Q_INVOKABLE bool removeFile(const QString &filePath) const;
    Q_INVOKABLE QString validatePremiumCertificate(const QString &filePath) const;
    Q_INVOKABLE bool hasOpenHdSettingsCard() const;
    Q_INVOKABLE QVariantMap openHdSettingsDevice() const;
    Q_INVOKABLE bool isWriting() const;
    /* Writing, or sending an update to a device: nothing may quit the ImageWriter now */
    bool isBusy() const;

    Q_INVOKABLE bool getBoolSetting(const QString &key);
    Q_INVOKABLE QString getValue(const QString &key);
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);
    Q_INVOKABLE QVariantMap initialConfiguration() const;
    Q_INVOKABLE QVariantMap getSavedCustomizationSettings();
    Q_INVOKABLE void clearSavedCustomizationSettings();
    Q_INVOKABLE bool hasSavedCustomizationSettings();
    Q_INVOKABLE bool imageSupportsCustomization();
    Q_INVOKABLE QString stageFleetControlQOpenHDConfig(const QString &profileId,
                                                       const QString &content) const;
    Q_INVOKABLE void stageFleetControlOfflineMap(const QString &profileId, const QString &mapId,
                                                const QUrl &downloadUrl, const QString &sha256);

    Q_INVOKABLE QString crypt(const QByteArray &password);
    Q_INVOKABLE QString pbkdf2(const QByteArray &psk, const QByteArray &ssid);

    Q_INVOKABLE QStringList getTranslations();
    Q_INVOKABLE QString getCurrentLanguage();
    Q_INVOKABLE QString getCurrentKeyboard();
    Q_INVOKABLE void changeLanguage(const QString &newLanguageName);
    Q_INVOKABLE void changeKeyboard(const QString &newKeymapLayout);
    Q_INVOKABLE bool customRepo() const;

    void replaceTranslator(QTranslator *trans);
    QString detectPiKeyboard();
    Q_INVOKABLE bool hasMouse();

signals:
    void partitionPlanReady(const QVariantMap &plan);
    void settingChanged(const QString &key, const QVariant &value);
    /* We are emiting signals with QVariant as parameters because QML likes it that way */

    void downloadProgress(QVariant dlnow, QVariant dltotal);
    void writeProgress(QVariant now, QVariant total);
    void verifyProgress(QVariant now, QVariant total);
    void error(QVariant msg);
    void success();
    void rockchipWriteCompleted(bool offerRecordingCard);
    void storageBoardFinished(const QString &target, const QString &error);
    void diskFormatFinished(const QString &error);
    void recordingCardFormatSucceeded();
    void recordingCardFormatFailed(const QString &message);
    void rpiBootRunningChanged();
    void rpiBootStatus(QVariant msg);
    void rpiBootSuccess();
    void rpiBootError(QVariant msg);
    void orqaBoardReachableChanged();
    void orqaSshBusyChanged();
    void orqaSshMessageChanged();
    void orqaSshStatus(QVariant msg);
    void orqaSshError(QVariant msg);
    void orqaBootloaderRebootSent();
    void orqaBootloaderReadyChanged();
    void fileSelected(QVariant filename);
    void cancelled();
    void finalizing();
    void networkOnline();
    void cacheChanged();
    void cacheLimitChanged();
    void preparationStatusUpdate(QVariant msg);
    void fatMountUnavailable(QVariant msg);
    void updateUploadProgress(QVariant percentage);
    void updateUploadStatus(QVariant msg);
    void updateUploadError(QVariant msg);
    void updateUploadSuccess();
    void fleetControlOfflineMapStaged(const QString &mapId, const QString &filePath, const QString &error);

protected slots:

    void startProgressPolling();
    void stopProgressPolling();
    void pollProgress();
    void pollNetwork();
    void syncTime();
    void onSuccess();
    void onError(QString msg);
    void onFileSelected(QString filename);
    void onCancelled();
    void onCacheFileUpdated(QByteArray sha256);
    void onFinalizing();
    void onTimeSyncReply(QNetworkReply *reply);
    void onPreparationStatusUpdate(QString msg);
    void onUpdateUploadProgress(qreal progress);
    void onUpdateUploadStatus(const QString &msg);
    void onUpdateUploadError(const QString &msg);
    void onUpdateUploadSuccess();

private:
    static QVariantMap createPartitionPlan(const QUrl &source, const QUrl &input,
                                           const QString &destination, quint64 capacity,
                                           quint64 sizeHint, bool multipleFiles,
                                           quint64 recordingsSizeBytes,
                                           const std::atomic_bool &cancelled);
    std::shared_ptr<std::atomic_bool> _partitionPlanCancelled;

protected:
    QUrl _src, _repo;
    QString _dst, _cacheFileName, _parentCategory, _osName, _currentLang, _currentLangcode, _currentKeyboard;
    QByteArray _expectedHash, _cachedFileHash, _cmdline, _config, _initFormat;
    quint64 _downloadLen, _extrLen, _devLen, _dlnow, _writenow, _verifynow;
    quint64 _recordingsSizeBytes = 0;
    quint64 _systemSizeBytes = 0, _configSizeBytes = 0;
    DriveListModel _drivelist;
    QQmlApplicationEngine *_engine;
    QTimer _polltimer, _networkchecktimer;
    WriteProgressWatchdog _writeWatchdog;
    PowerSaveBlocker _powersave;
    DownloadThread *_thread;
    UpdateUploadThread *_updateThread;
    RockchipFlashThread *_rockchipThread;
    bool _storageToolBusy = false;
    DriveFormatThread *_recordingCardThread = nullptr;
    NxpFlashThread *_nxpFlashThread;
    QProcess *_rpiBootProcess;
    QProcess *_orqaSshProcess;
    bool _rpiBootCancelled;
    bool _retryWriteRequested = false;
    bool _orqaBoardReachable;
    bool _orqaBootloaderReady;
    bool _nxpFlashPending;
    QString _orqaSshMessage;
    bool _verifyEnabled, _multipleFilesInZip, _cachingEnabled, _embeddedMode, _online;
    QSettings _settings;
    QMap<QString,QString> _translations;
    QTranslator *_trans;
#ifdef Q_OS_WIN
    QWinTaskbarButton *_taskbarButton;
#endif

    QString findRpiBootExecutable() const;
    QString findSshExecutable() const;
    void startOrqaSshOperation(bool rebootToBootloader);
    void setOrqaSshMessage(const QString &message);
    void startNxpFlashThread();
    QString cacheDirectory() const;
    QString cacheFileNameForHash(const QByteArray &sha256) const;
    qint64 cacheLimitBytes() const;
    qint64 evictCache(qint64 incomingBytes = 0);
};

#endif // IMAGEWRITER_H
