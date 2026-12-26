/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include "imagewriter.h"
#include "ascentprotocol.h"
#include "appupdater.h"
#include "diskformatter.h"
#include "certificatevalidator.h"
#include "openhdimagecustomizer.h"
#include "openhdstorageservice.h"
#include "drivelistitem.h"
#include "downloadextractthread.h"
#include "dependencies/sha256crypt/sha256crypt.h"
#include "driveformatthread.h"
#include "localfileextractthread.h"
#include "updateuploadthread.h"
#include "rockchipflashthread.h"
#include "rockchipdevice.h"
#include "nxpflashthread.h"
#include "partitionimagereader.h"
#include "picodiskresize.h"
#include "imager_build_version.h"
#include <random>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QIODevice>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimeZone>
#include <QWindow>
#include <QGuiApplication>
#include <QNetworkInterface>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QVersionNumber>
#include <QtConcurrent/QtConcurrentRun>
#include <QtNetwork>
#ifndef QT_NO_WIDGETS
#include <QFileDialog>
#include <QApplication>
#endif
#ifdef Q_OS_DARWIN
#include <QMessageBox>
#include <security/security.h>
#else
#include "openssl/evp.h"
#include "openssl/sha.h"
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
#include <wlanapi.h>
#ifndef WLAN_PROFILE_GET_PLAINTEXT_KEY
#define WLAN_PROFILE_GET_PLAINTEXT_KEY 4
#endif

#include <QWinTaskbarButton>
#include <QWinTaskbarProgress>
#endif

#ifdef QT_NO_WIDGETS
#include <QtPlatformHeaders/QEglFSFunctions>
#endif

#include <iostream>
#include <filesystem>

ImageWriter::ImageWriter(QObject *parent)
    : QObject(parent), _repo(QUrl(QStringLiteral(IGOR_URL IGOR_CATALOG_PATH))), _dlnow(0), _writenow(0), _verifynow(0),
      _engine(nullptr), _thread(nullptr), _updateThread(nullptr), _rockchipThread(nullptr),
      _nxpFlashThread(nullptr),
      _rpiBootProcess(nullptr), _orqaSshProcess(nullptr),
      _rpiBootCancelled(false),
      _orqaBoardReachable(false), _orqaBootloaderReady(false), _nxpFlashPending(false),
      _verifyEnabled(false), _cachingEnabled(false),
      _embeddedMode(false), _online(false), _trans(nullptr)
{
    connect(&_polltimer, SIGNAL(timeout()), SLOT(pollProgress()));
    // Keep rpiboot waiting unobtrusively for supported Raspberry Pi devices.
    // Delay startup until the application event loop can deliver QProcess
    // notifications normally.
    QTimer::singleShot(0, this, [this]() {
        if (rpiBootAvailable())
            startRpiBoot();
    });

    QString platform;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) )
    {
        /* Development builds come from Igor for invited testers, not from developer.txt */
        platform = QGuiApplication::platformName();
    }
    else
    {
        platform = "cli";
    }

    if (platform == "eglfs" || platform == "linuxfb")
    {
        _embeddedMode = true;
        connect(&_networkchecktimer, SIGNAL(timeout()), SLOT(pollNetwork()));
        _networkchecktimer.start(100);
        changeKeyboard(detectPiKeyboard());
        if (_currentKeyboard.isEmpty())
            _currentKeyboard = "us";

        QFile f("/sys/bus/nvmem/devices/rmem0/nvmem");
        if (f.exists() && f.open(f.ReadOnly))
        {
            const QByteArrayList eepromSettings = f.readAll().split('\n');
            f.close();
            for (const QByteArray &setting : eepromSettings)
            {
                if (setting.startsWith("IMAGER_REPO_URL="))
                {
                    _repo = setting.mid(16).trimmed();
                    qDebug() << "Repository from EEPROM:" << _repo;
                }
            }
        }
    }

#ifdef Q_OS_WIN
    _taskbarButton = nullptr;
#endif

    if (!_settings.isWritable() && !_settings.fileName().isEmpty())
    {
        /* Settings file is not writable, probably run by root previously */
        QString settingsFile = _settings.fileName();
        qDebug() << "Settings file" << settingsFile << "not writable. Recreating it";
        QFile f(_settings.fileName());
        QByteArray oldsettings;

        if (f.open(f.ReadOnly))
        {
            oldsettings = f.readAll();
            f.close();
        }
        f.remove();
        if (f.open(f.WriteOnly))
        {
            f.write(oldsettings);
            f.close();
            _settings.sync();
        }
        else
        {
            qDebug() << "Error deleting and recreating settings file. Please remove manually.";
        }
    }

    _settings.beginGroup("caching");
    _cachingEnabled = !_embeddedMode && _settings.value("enabled", IMAGEWRITER_ENABLE_CACHE_DEFAULT).toBool();
    _cachedFileHash = _settings.value("lastDownloadSHA256").toByteArray();
    _cacheFileName = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+QDir::separator()+"lastdownload.cache";
    QDir().mkpath(cacheDirectory());
    // Preserve a completed cache from older ImageWriter versions, then use
    // hash-addressed files so several images can coexist.
    if (!_cachedFileHash.isEmpty())
    {
        QFileInfo f(_cacheFileName);
        const QString migratedFile = cacheFileNameForHash(_cachedFileHash);
        if (f.exists() && f.isReadable() && f.size() && !QFileInfo::exists(migratedFile))
            QFile::rename(_cacheFileName, migratedFile);
        if (!QFileInfo(migratedFile).isReadable() || !QFileInfo(migratedFile).size())
        {
            _cachedFileHash.clear();
            _settings.remove("lastDownloadSHA256");
            _settings.sync();
        }
    }
    _settings.endGroup();

    QDir dir(":/i18n", "rpi-imager_*.qm");
    const QStringList transFiles = dir.entryList();
    const QSet<QString> fullyTranslated = {"en", "de", "es", "it", "uk", "ro"};
    QString currentlangcode = "en";
    bool hasEnglish = false;

    for (const QString &tf : transFiles)
    {
        QString langcode = tf.mid(11, tf.length()-14);
        /* FIXME: we currently lack a font with support for Chinese characters in embedded mode */
        //if (isEmbeddedMode() && langcode == "zh")
        //    continue;

        if (!fullyTranslated.contains(langcode))
            continue;

        QLocale loc(langcode);
        /* Use "English" for "en" and not "American English" */
        QString langname = (langcode == "en" ? "English" : loc.nativeLanguageName() );
        _translations.insert(langname, langcode);
        if (langcode == currentlangcode)
        {
            _currentLang = langname;
            _currentLangcode = currentlangcode;
        }
        if (langcode == "en")
            hasEnglish = true;
    }
    if (!hasEnglish)
        _translations.insert("English", "en");
    if (_currentLang.isEmpty())
    {
        _currentLang = "English";
        _currentLangcode = "en";
    }
    //_currentKeyboard = "us";
}

ImageWriter::~ImageWriter()
{
    delete _recordingCardThread;
    cancelPartitionPlan();
    if (_orqaSshProcess)
    {
        _orqaSshProcess->kill();
        _orqaSshProcess->waitForFinished(2000);
    }
    if (_rpiBootProcess)
    {
        _rpiBootProcess->kill();
        _rpiBootProcess->waitForFinished(2000);
    }
    if (_updateThread)
    {
        _updateThread->quit();
        _updateThread->wait();
        delete _updateThread;
    }
    if (_rockchipThread)
    {
        _rockchipThread->cancel();
        _rockchipThread->wait();
        delete _rockchipThread;
    }
    if (_nxpFlashThread)
    {
        _nxpFlashThread->cancel();
        _nxpFlashThread->wait();
        delete _nxpFlashThread;
    }
    if (_trans)
    {
        QCoreApplication::removeTranslator(_trans);
        delete _trans;
    }
}

void ImageWriter::setEngine(QQmlApplicationEngine *engine)
{
    _engine = engine;
}

void ImageWriter::makeDeveloper()
{
    QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QString devFilePath;
    devFilePath = "developer.txt";
    QFile f(devFilePath);
    if (!f.exists()) {
        if (f.open(QIODevice::WriteOnly)) {
            qDebug() << "You are now a Developer!" << f;
            f.close();
            QCoreApplication::exit(-1);
            QProcess::startDetached(qApp->arguments()[0]);
        } else {
            qDebug() << "Failed to create developer file!" << devFilePath ;
            return;
        }
    } else {
        qDebug() << "You are already a Developer!";
    }
}

void ImageWriter::makeUser()
{
    QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QString devFilePath;
    devFilePath = "developer.txt";
    QFile f(devFilePath);
    if (f.exists()) {
        if (f.remove()) {
            qDebug() << "Developer file removed successfully!";
            QCoreApplication::exit(-1);
            QProcess::startDetached(qApp->arguments()[0]);
        } else {
            qDebug() << "Failed to remove developer file!";
        }
    } else {
        qDebug() << "Developer file doesn't exist!";
    }
}

/* Set URL to download from */
void ImageWriter::setSrc(const QUrl &url, quint64 downloadLen, quint64 extrLen, QByteArray expectedHash, bool multifilesinzip, QString parentcategory, QString osname, QByteArray initFormat)
{
    cancelPartitionPlan();
    _recordingsSizeBytes = 0;
    setImagePartitionSizes(0, 0);
    _src = url;
    _downloadLen = downloadLen;
    _extrLen = extrLen;
    _expectedHash = expectedHash;
    _multipleFilesInZip = multifilesinzip;
    _parentCategory = parentcategory;
    _osName = osname;
    _initFormat = (initFormat == "none") ? "" : initFormat;

    if (!_downloadLen && url.isLocalFile())
    {
        QFileInfo fi(url.toLocalFile());
        _downloadLen = fi.size();
    }
    if (url.isLocalFile())
    {
        _initFormat = "auto";
    }
}

/* Set device to write to */
void ImageWriter::setDst(const QString &device, quint64 deviceSize)
{
    cancelPartitionPlan();
    _recordingsSizeBytes = 0;
    setImagePartitionSizes(0, 0);
    _dst = device;
    _devLen = deviceSize;
}

QString ImageWriter::getDestination() const
{
    return _dst;
}

QVariantList ImageWriter::listTextFilesOnDevice(const QString &device) const
{
    return OpenHDStorageService::listTextFilesOnDevice(device);
}

QString ImageWriter::readTextFile(const QString &filePath) const
{
    return OpenHDStorageService::readTextFile(filePath);
}

QString ImageWriter::readResourceText(const QString &resourcePath) const
{
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    return QString::fromUtf8(file.readAll());
}

bool ImageWriter::prepareBootSplash(const QString &bootPartition) const
{
    return OpenHDImageCustomizer::prepareBootSplash(bootPartition).succeeded();
}

bool ImageWriter::writeTextFile(const QString &filePath, const QString &content) const
{
    return OpenHDStorageService::writeTextFile(filePath, content);
}

bool ImageWriter::fileExists(const QString &filePath) const
{
    return OpenHDStorageService::fileExists(filePath);
}

bool ImageWriter::copyFile(const QString &sourcePath, const QString &destinationPath) const
{
    return OpenHDStorageService::copyFile(sourcePath, destinationPath);
}

bool ImageWriter::removeFile(const QString &filePath) const
{
    return OpenHDStorageService::removeFile(filePath);
}

QString ImageWriter::validatePremiumCertificate(const QString &filePath) const
{
    return CertificateValidator::validatePremiumCertificateFile(filePath);
}

bool ImageWriter::hasOpenHdSettingsCard() const
{
    if (isWriting())
        return false;
    return OpenHDStorageService::hasSettingsCard();
}

QVariantMap ImageWriter::openHdSettingsDevice() const
{
    if (isWriting())
        return {};
    return OpenHDStorageService::settingsDevice();
}

bool ImageWriter::isBusy() const
{
    return isWriting() || (_updateThread && _updateThread->isRunning());
}

bool ImageWriter::isWriting() const
{
    return _storageToolBusy || _recordingCardThread ||
           (_thread && _thread->isRunning()) ||
           (_rockchipThread && _rockchipThread->isRunning()) ||
           (_nxpFlashThread && _nxpFlashThread->isRunning());
}

bool ImageWriter::formatRemovableDisk(const QString &device, const QString &token)
{
    if (isBusy() || device.isEmpty() || token.isEmpty()) return false;
    auto *thread = new DriveFormatThread(device.toUtf8(), this, token, 0, true);
    _recordingCardThread = thread;
    connect(thread, &DriveFormatThread::success, this, [this] { emit diskFormatFinished({}); });
    connect(thread, &DriveFormatThread::error, this, &ImageWriter::diskFormatFinished);
    connect(thread, &QThread::finished, this, [this, thread] {
        _recordingCardThread = nullptr;
        thread->deleteLater();
    });
    thread->start(QThread::LowPriority);
    return true;
}

bool ImageWriter::formatRecordingCard(const QString &device, const QString &selectionToken,
                                      quint64 partitionBytes)
{
    if (device.isEmpty() || selectionToken.isEmpty() || _recordingCardThread)
        return false;

    // Rockchip may still be issuing its reset after the NAND was verified.
    // The card is a separate device and is revalidated by the formatter.
    auto *thread = new DriveFormatThread(device.toUtf8(), this, selectionToken, partitionBytes);
    _recordingCardThread = thread;
    connect(thread, &DriveFormatThread::success, this, &ImageWriter::recordingCardFormatSucceeded);
    connect(thread, &DriveFormatThread::error, this, &ImageWriter::recordingCardFormatFailed);
    connect(thread, &QThread::finished, this, [this, thread]() {
        _recordingCardThread = nullptr;
        thread->deleteLater();
    });
    thread->start(QThread::LowPriority);
    return true;
}

/* Returns true if src and dst are set */
bool ImageWriter::readyToWrite()
{
    return !_src.isEmpty() && !_dst.isEmpty() && !_settings.value("offlineMapsPending", false).toBool();
}


namespace {
bool isCompressedDiskImage(const QUrl &source)
{
    const QString url = source.toString(QUrl::FullyEncoded).toLower();
    const QString path = source.path().toLower();
    if (url.contains("archive=.img") || url.endsWith(".img") || path.endsWith(".img"))
        return false;
    for (const QString &suffix : {QStringLiteral(".zip"), QStringLiteral(".xz"),
                                 QStringLiteral(".bz2"), QStringLiteral(".gz"),
                                 QStringLiteral(".zst"), QStringLiteral(".7z"),
                                 QStringLiteral(".cache")}) {
        if (url.endsWith(suffix) || path.endsWith(suffix) || url.contains("archive=" + suffix))
            return true;
    }
    return false;
}
}

void ImageWriter::requestPartitionPlan()
{
    cancelPartitionPlan();
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    _partitionPlanCancelled = cancelled;
    const QUrl source = _src;
    const QString destination = _dst;
    const quint64 capacity = _devLen;
    const quint64 sizeHint = _extrLen;
    const bool multipleFiles = _multipleFilesInZip;
    const bool useCache = isCached(source, _expectedHash, _downloadLen);
    const QUrl input = useCache ? QUrl::fromLocalFile(cacheFileNameForHash(_expectedHash)) : source;
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, cancelled] {
        watcher->deleteLater();
        if (!cancelled->load())
            emit partitionPlanReady(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([source, input, destination, capacity, sizeHint, multipleFiles, cancelled] {
        return createPartitionPlan(source, input, destination, capacity, sizeHint,
                                   multipleFiles, 0, *cancelled);
    }));
}

void ImageWriter::cancelPartitionPlan()
{
    if (_partitionPlanCancelled)
        _partitionPlanCancelled->store(true);
}

QVariantMap ImageWriter::createPartitionPlan(const QUrl &source, const QUrl &input,
                                            const QString &destination, quint64 capacity,
                                            quint64 sizeHint, bool multipleFiles,
                                            quint64 recordingsSizeBytes,
                                            const std::atomic_bool &cancelled)
{
    QVariantMap result{{"ok", true}};
    if (source.toString() == QStringLiteral("internal://format")) {
        result["text"] = tr("Create a new partition table and one FAT32 partition using the whole device. All existing partitions and files will be erased.");
        return result;
    }
    if (OpenHDStorageService::isOhdFile(source)) {
        result["text"] = tr("Update upload: existing partitions and recordings are preserved.");
        return result;
    }
    if (destination.startsWith(QStringLiteral("rockusb:")) && input.isLocalFile() &&
        !source.path().endsWith(QStringLiteral(".img"), Qt::CaseInsensitive)) {
        QString error;
        bool picoNand = false;
        const auto layout = RockchipFlashThread::previewPartitions(input.toLocalFile(), cancelled, &error, &picoNand);
        if (layout.isEmpty()) {
            result["ok"] = false;
            result["text"] = tr("Cannot read the firmware partition layout. %1").arg(error);
            return result;
        }
        QVariantList rows;
        quint64 footprint = 0;
        bool openEnded = false;
        for (const auto &partition : layout) {
            const quint64 first = partition.offset;
            const quint64 size = partition.size;
            footprint = qMax(footprint, (first + size) * 512);
            openEnded |= size == 0;
            rows.append(QVariantMap{
                {"name", partition.name},
                {"startSector", QVariant::fromValue<qulonglong>(first)},
                {"sizeBytes", QVariant::fromValue<qulonglong>(size * 512)},
                {"fillsDevice", size == 0}
            });
        }
        result["partitions"] = rows;
        result["diskBytes"] = QVariant::fromValue<qulonglong>(
            capacity >= footprint ? capacity : (openEnded ? 0 : footprint));
        result["firmwareFootprintOnly"] = capacity < footprint && !openEnded;
        result["recordingCardSupported"] = picoNand;
        result["detail"] = picoNand
            ? tr("NAND partitions follow the firmware package. Recording storage uses a separate microSD card.")
            : tr("Partition sizes are defined by the firmware package.");
        return result;
    }
    if (destination.contains(QStringLiteral("rockusb")) || destination.startsWith(QStringLiteral("nxpusb:"))) {
        result["text"] = tr("The firmware package defines the storage layout for this USB bootloader target.");
        return result;
    }
    const bool localZip = input.isLocalFile() && source.path().endsWith(".zip", Qt::CaseInsensitive);
    if (localZip && !multipleFiles) {
        quint64 zipSize = 0;
        if (!PartitionImageReader::zipContents(input.toLocalFile(), zipSize, multipleFiles)) {
            result["ok"] = false;
            result["text"] = tr("Cannot read the selected ZIP archive.");
            return result;
        }
        if (zipSize)
            sizeHint = zipSize;
    }
    if (multipleFiles) {
        result["text"] = tr("ImageWriter will create a FAT32 partition and extract the package files onto it.");
        return result;
    }
    if (!capacity) {
        for (const auto &disk : Drivelist::ListStorageDevices()) {
            if (QString::fromStdString(disk.device).compare(destination, Qt::CaseInsensitive) == 0)
                capacity = disk.size;
        }
    }
    if (!capacity && QFileInfo(destination).isFile())
        capacity = quint64(QFileInfo(destination).size());
    if (!capacity) {
        result["ok"] = false;
        result["text"] = tr("Cannot determine the selected target’s capacity. Select the target again.");
        return result;
    }

    const auto unavailable = [&] {
        result["text"] = tr("A partition preview is unavailable for this download. Select a local copy to review the layout before writing.");
        return result;
    };
    const auto failure = [&](const QString &reason) {
        result["ok"] = false;
        result["text"] = tr("Cannot prepare this partition plan: %1\nNothing has been written.").arg(reason);
        return result;
    };
    PartitionImageReader reader(input, cancelled);
    if (!reader.open(isCompressedDiskImage(source), sizeHint, capacity))
        return !input.isLocalFile() ? unavailable() : failure(tr("Cannot read the selected disk image or archive"));
    quint64 imageSize = 0;
    reader.size(imageSize);
    if (imageSize > capacity)
        return failure(tr("The image is larger than the selected target"));

    QByteArray first(int(qMin<quint64>(imageSize, IMAGEWRITER_BLOCKSIZE)), Qt::Uninitialized);
    std::size_t readBytes = 0;
    if (reader.readSequential(reinterpret_cast<quint8 *>(first.data()), first.size(), readBytes) != FileError::Success ||
        readBytes != std::size_t(first.size()))
        return !input.isLocalFile() ? unavailable() : failure(tr("Cannot read the image partition table"));
    QStringList plan;
    QString error;
    const bool ok = DiskFormatter::prepareOpenHDStorage(first.data(), first.size(), reader,
        imageSize, capacity, &error, &plan, true, recordingsSizeBytes);
    if (reader.previewUnavailable())
        return unavailable();
    if (!ok)
        return failure(error);
    if (plan.isEmpty())
        plan.append(tr("The image supplies its own layout. There is no adjustable recordings partition."));
    result["text"] = plan.join("\n\n");
    result["diskBytes"] = QVariant::fromValue<qulonglong>(capacity);
    QVariantList partitions;
    quint64 recordingMaxBytes = 0;
    for (const QString &line : plan) {
        static const QRegularExpression imagePartition(
            QStringLiteral("^Partition (\\d+)(?: - (.*))?: ([0-9.]+) MiB, sectors (\\d+)-(\\d+); kept from image$"));
        static const QRegularExpression recordingPartition(
            QStringLiteral("^(Create|Expand) partition (\\d+) - RECORDINGS \\(FAT32\\): ([0-9.]+) GiB, sectors (\\d+)-(\\d+)$"));
        auto imageMatch = imagePartition.match(line);
        auto recordingMatch = recordingPartition.match(line);
        if (imageMatch.hasMatch()) {
            const quint64 start = imageMatch.captured(4).toULongLong();
            const quint64 end = imageMatch.captured(5).toULongLong();
            const QString label = imageMatch.captured(2).isEmpty()
                ? tr("Image partition") : imageMatch.captured(2);
            QVariantMap row;
            row["number"] = imageMatch.captured(1).toInt();
            row["name"] = label;
            row["filesystem"] = label.contains(QStringLiteral("EFI"), Qt::CaseInsensitive)
                ? QStringLiteral("FAT") : QStringLiteral("Image data");
            row["mountPoint"] = label.contains(QStringLiteral("EFI"), Qt::CaseInsensitive)
                ? QStringLiteral("/boot/efi") : (label.contains(QStringLiteral("Linux filesystem"), Qt::CaseInsensitive)
                    ? QStringLiteral("/") : QString());
            row["startSector"] = QVariant::fromValue<qulonglong>(start);
            row["endSector"] = QVariant::fromValue<qulonglong>(end);
            row["sizeBytes"] = QVariant::fromValue<qulonglong>((end - start + 1) * 512ULL);
            row["action"] = tr("Kept from image");
            row["recordings"] = false;
            partitions.append(row);
        } else if (recordingMatch.hasMatch()) {
            const quint64 start = recordingMatch.captured(4).toULongLong();
            const quint64 end = recordingMatch.captured(5).toULongLong();
            const quint64 size = (end - start + 1) * 512ULL;
            recordingMaxBytes = qMax(recordingMaxBytes, size);
            QVariantMap row;
            row["number"] = recordingMatch.captured(2).toInt();
            row["name"] = QStringLiteral("RECORDINGS");
            row["filesystem"] = QStringLiteral("FAT32");
            row["mountPoint"] = QStringLiteral("/recordings");
            row["startSector"] = QVariant::fromValue<qulonglong>(start);
            row["endSector"] = QVariant::fromValue<qulonglong>(end);
            row["sizeBytes"] = QVariant::fromValue<qulonglong>(size);
            row["action"] = recordingMatch.captured(1) == QStringLiteral("Create")
                ? tr("Created by ImageWriter") : tr("Expanded by ImageWriter");
            row["recordings"] = true;
            // An expanded partition replaces the corresponding original row.
            bool replaced = false;
            for (auto &partition : partitions) {
                if (partition.toMap().value("number") == row.value("number")) {
                    partition = row;
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                partitions.append(row);
        } else {
            result["detail"] = line;
        }
    }
    quint64 maximumGrowth = capacity - imageSize;
    if (input.isLocalFile() && PicoDiskResize::available()) {
        const auto resize = PicoDiskResize::systemResizeInfo(first, imageSize, reader);
        if (resize.partitionNumber) {
            maximumGrowth = qMin(maximumGrowth, resize.maximumGrowthBytes);
            result["systemPartitionNumber"] = resize.partitionNumber;
            result["systemPartitionBytes"] = QVariant::fromValue<qulonglong>(resize.bytes);
            result["systemStepBytes"] = QVariant::fromValue<qulonglong>(resize.stepBytes);
            result["systemEditable"] = !resize.configEditable || recordingMaxBytes >= 64ULL * 1024 * 1024;
            result["configEditable"] = resize.configEditable && recordingMaxBytes >= 64ULL * 1024 * 1024;
            for (auto &partition : partitions) {
                auto row = partition.toMap();
                if (row.value("number").toInt() == resize.partitionNumber) {
                    row["system"] = true;
                    if (row.value("name").toString() == tr("Image partition"))
                        row["name"] = QStringLiteral("rootfs");
                    partition = row;
                    break;
                }
            }
        }
    }
    result["partitions"] = partitions;
    result["recordingsMaxBytes"] = QVariant::fromValue<qulonglong>(recordingMaxBytes);
    result["recordingsEditable"] = recordingMaxBytes >= 64ULL * 1024 * 1024;
    result["maximumPartitionGrowthBytes"] = QVariant::fromValue<qulonglong>(maximumGrowth);
    return result;
}

void ImageWriter::setRecordingsSizeBytes(quint64 sizeBytes)
{
    _recordingsSizeBytes = sizeBytes;
}

void ImageWriter::setImagePartitionSizes(quint64 systemBytes, quint64 configBytes)
{
    _systemSizeBytes = systemBytes;
    _configSizeBytes = configBytes;
}

/* Start writing */
void ImageWriter::startWrite()
{
    qDebug() << "Write function executed.";

    if (!readyToWrite() || isWriting())
        return;
    if (Ascent::isAir(_src)) {
        onError(tr("Air firmware cannot be written to a disk. Open the .img under Local Images for USB flashing."));
        return;
    }
    const bool vrx = Ascent::isVrx(_src);
    if (vrx) {
        const bool catalogImage = _src.scheme() == "https" && _extrLen == Ascent::CardBytes &&
            QRegularExpression("^[0-9a-f]{64}$").match(QString::fromLatin1(_expectedHash)).hasMatch();
        if ((!_src.isLocalFile() && !catalogImage) || _dst.startsWith("nxpusb:") || _dst.contains("rockusb") ||
            _systemSizeBytes || _configSizeBytes || _recordingsSizeBytes ||
            (_devLen && _devLen < Ascent::CardBytes)) {
            onError(tr("Select a valid Ascent VRX Pro image and a microSD card of at least 4 GB."));
            return;
        }
        const std::atomic_bool cancelled(false);
        PartitionImageReader input(_src,cancelled);
        QByteArray header(17408,0);
        std::size_t n = 0;
        if (!input.open(isCompressedDiskImage(_src),Ascent::CardBytes,Ascent::CardBytes) ||
            input.readSequential(reinterpret_cast<quint8 *>(header.data()),header.size(),n) != FileError::Success ||
            n != std::size_t(header.size()) || !Ascent::validCardHeader(header)) {
            onError(tr("Invalid Ascent VRX Pro partition table. No data was written."));
            return;
        }
        _extrLen = Ascent::CardBytes;
    }
    const bool resize = _systemSizeBytes || _configSizeBytes;
    if (resize && (_dst.contains(QStringLiteral("rockusb")) || _dst.startsWith(QStringLiteral("nxpusb:")) ||
                   _src.toString() == QStringLiteral("internal://format") || isOhdFile(_src))) {
        onError(tr("The selected target and image do not support resizing."));
        return;
    }

    // Reject invalid local image layouts before any target preparation/erase.
    if (!vrx && !resize && _src.isLocalFile() && QFileInfo(_src.toLocalFile()).suffix().compare("img", Qt::CaseInsensitive) == 0 &&
        !_dst.startsWith(QStringLiteral("rockusb:")) && !_dst.startsWith(QStringLiteral("nxpusb:"))) {
        const std::atomic_bool cancelled(false);
        const auto plan = createPartitionPlan(_src, _src, _dst, _devLen, _extrLen,
                                              _multipleFilesInZip, _recordingsSizeBytes, cancelled);
        if (!plan.value("ok").toBool()) {
            onError(plan.value("text").toString());
            return;
        }
    }

    stopDriveListPolling();
    delete _thread;
    _thread = nullptr;

    if (_dst.startsWith(QStringLiteral("nxpusb:")))
    {
        _nxpFlashPending = true;
        if (_orqaBootloaderReady)
            startNxpFlashThread();
        else if (_orqaBoardReachable)
        {
            emit preparationStatusUpdate(tr("Rebooting the ORQA/NXP board into USB bootloader mode..."));
            rebootOrqaToBootloader();
        }
        else
        {
            _nxpFlashPending = false;
            onError(tr("The ORQA/NXP board is no longer connected. Return to target selection and refresh."));
        }
        return;
    }

    if (_dst.startsWith(QStringLiteral("rockusb:")) || _dst.contains(QStringLiteral("rockusb")))
    {
        if (_rockchipThread)
        {
            _rockchipThread->cancel();
            _rockchipThread->wait();
            delete _rockchipThread;
            _rockchipThread = nullptr;
        }

        _rockchipThread = new RockchipFlashThread(_src, _dst, this);
        connect(_rockchipThread, &RockchipFlashThread::writeProgress, this, &ImageWriter::writeProgress);
        connect(_rockchipThread, &RockchipFlashThread::preparationStatusUpdate, this, &ImageWriter::preparationStatusUpdate);
        connect(_rockchipThread, &RockchipFlashThread::finalizing, this, &ImageWriter::onFinalizing);
        connect(_rockchipThread, &RockchipFlashThread::success, this, [this](bool offerRecordingCard) {
            // Notify the flash page directly as well as legacy consumers that
            // listen to ImageWriter::success through the root QML object.
            emit rockchipWriteCompleted(offerRecordingCard);
            onSuccess();
        });
        connect(_rockchipThread, &RockchipFlashThread::error, this, [this](QVariant msg) {
            onError(msg.toString());
        });
        // Image extraction/flashing can saturate a CPU core. Keep the GUI
        // thread responsive for window movement, cancellation and repainting.
        _rockchipThread->start(QThread::LowPriority);
        return;
    }

    if (_src.toString() == "internal://format")
    {
        DriveFormatThread *dft = new DriveFormatThread(_dst.toLatin1(), this);
        connect(dft, SIGNAL(success()), SLOT(onSuccess()));
        connect(dft, SIGNAL(error(QString)), SLOT(onError(QString)));
        dft->start(QThread::LowPriority);
        return;
    }

    if (isOhdFile(_src))
    {
        qDebug() << "[ImageWriter] .ohd update file detected in startWrite(), writing to FAT32 partition of" << _dst;
        startUpdateUpload(_src.toString(), _dst, QString(), QString(), QByteArray());
        return;
    }

    QByteArray urlstr = _src.toString(_src.FullyEncoded).toLatin1();
    const bool compressed = isCompressedDiskImage(_src);

    if (!_extrLen && _src.isLocalFile())
    {
        if (!compressed)
            _extrLen = _downloadLen;
        else if (_src.path().endsWith(".zip", Qt::CaseInsensitive) &&
                 !PartitionImageReader::zipContents(_src.toLocalFile(), _extrLen, _multipleFilesInZip))
        {
            onError(tr("Cannot read the selected ZIP archive."));
            return;
        }
    }

    if (_devLen && _extrLen > _devLen)
    {
        emit error(tr("Storage capacity is not large enough.<br>Needs to be at least %1 GB.").arg(QString::number(_extrLen/1000000000.0, 'f', 1)));
        return;
    }

    if (_extrLen && !_multipleFilesInZip && _extrLen % 512 != 0)
    {
        emit error(tr("Input file is not a valid disk image.<br>File size %1 bytes is not a multiple of 512 bytes.").arg(_extrLen));
        return;
    }

    const QString cachedFile = cacheFileNameForHash(_expectedHash);
    if (isCached(_src, _expectedHash, _downloadLen))
    {
        // Use cached file
        QFile(cachedFile).setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
        urlstr = QUrl::fromLocalFile(cachedFile).toString(_src.FullyEncoded).toLatin1();
    }

    const bool local = QUrl(urlstr).isLocalFile();
    if (resize && (!local || _multipleFilesInZip))
    {
        onError(tr("Select a local disk image to change partition sizes."));
        return;
    }
    if (local)
    {
        auto *local = new LocalFileExtractThread(urlstr, _dst.toLatin1(), _expectedHash, this);
        if (resize)
            local->setPartitionSizes(_systemSizeBytes, _configSizeBytes, _devLen, _extrLen, compressed);
        _thread = local;
    }
    else if (compressed)
    {
        /* Igor counts downloads itself when its link is followed */
        _thread = new DownloadExtractThread(urlstr, _dst.toLatin1(), _expectedHash, this);
    }
    else
    {
        _thread = new DownloadThread(urlstr, _dst.toLatin1(), _expectedHash, this);
        _thread->setInputBufferSize(IMAGEWRITER_UNCOMPRESSED_BLOCKSIZE);
    }

    connect(_thread, SIGNAL(success()), SLOT(onSuccess()));
    connect(_thread, SIGNAL(error(QString)), SLOT(onError(QString)));
    connect(_thread, SIGNAL(finalizing()), SLOT(onFinalizing()));
    connect(_thread, SIGNAL(preparationStatusUpdate(QString)), SLOT(onPreparationStatusUpdate(QString)));
    connect(_thread, &DownloadThread::fatMountUnavailable, this, [this](const QString &msg) {
        emit fatMountUnavailable(msg);
    });
    if (vrx) _thread->preserveAscentVrx();
    _thread->setVerifyEnabled(_verifyEnabled);
    _thread->setRecordingsSizeBytes(_recordingsSizeBytes);
    _thread->setUserAgent(QString("Mozilla/5.0 rpi-imager/%1").arg(constantVersion()).toUtf8());

    if (!resize && !cachedFile.isEmpty() && !local && _cachingEnabled)
    {
        {
            QStorageInfo si(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
            qint64 avail = si.bytesAvailable();
            qDebug() << "Available disk space for caching:" << avail/1024/1024/1024 << "GB";

            if (avail-_downloadLen < IMAGEWRITER_MINIMAL_SPACE_FOR_CACHING)
            {
                qDebug() << "Low disk space. Not caching files to disk.";
            }
            else
            {
                const qint64 remaining = evictCache(_downloadLen);
                const qint64 effectiveLimit = qMax(cacheLimitBytes(), qint64(_downloadLen));
                if (remaining + qint64(_downloadLen) <= effectiveLimit)
                {
                    _thread->setCacheFile(cachedFile, _downloadLen);
                    connect(_thread, SIGNAL(cacheFileUpdated(QByteArray)), SLOT(onCacheFileUpdated(QByteArray)));
                }
                else
                {
                    qDebug() << "Unable to free enough cache space; not caching this download.";
                }
            }
        }
    }

    if (_multipleFilesInZip)
    {
        static_cast<DownloadExtractThread *>(_thread)->enableMultipleFileExtraction();
        DriveFormatThread *dft = new DriveFormatThread(_dst.toLatin1(), this);
        connect(dft, &DriveFormatThread::success, this, [this]() {
            if (_thread)
                _thread->start(QThread::LowPriority);
        });
        connect(dft, SIGNAL(error(QString)), SLOT(onError(QString)));
        dft->start(QThread::LowPriority);
    }
    else
    {
        _thread->start(QThread::LowPriority);
    }

    startProgressPolling();
}

void ImageWriter::onCacheFileUpdated(QByteArray sha256)
{
    _settings.setValue("caching/lastDownloadSHA256", sha256);
    _settings.sync();
    _cachedFileHash = sha256;
    evictCache();
    emit cacheChanged();
    qDebug() << "Done writing cache file";
}

/* Cancel write */
void ImageWriter::cancelWrite()
{
    if (_nxpFlashThread)
    {
        _nxpFlashThread->cancel();
        _nxpFlashThread->wait();
        delete _nxpFlashThread;
        _nxpFlashThread = nullptr;
        emit cancelled();
        return;
    }
    if (_rockchipThread)
    {
        _rockchipThread->cancel();
        _rockchipThread->wait();
        delete _rockchipThread;
        _rockchipThread = nullptr;
        emit cancelled();
        return;
    }

    if (_updateThread)
    {
        _updateThread->cancel();
        _updateThread->wait();
        delete _updateThread;
        _updateThread = nullptr;
        emit cancelled();
        return;
    }

    if (_thread)
    {
        connect(_thread, SIGNAL(finished()), SLOT(onCancelled()));
        _thread->cancelDownload();
    }

    if (!_thread || !_thread->isRunning())
    {
        emit cancelled();
    }
}

void ImageWriter::onCancelled()
{
    sender()->deleteLater();
    if (sender() == _thread)
    {
        _thread = nullptr;
    }
    emit cancelled();
}

/* Return true if url is in our local disk cache */
bool ImageWriter::isCached(const QUrl &, const QByteArray &sha256, quint64 downloadBytes)
{
    const QFileInfo file(cacheFileNameForHash(sha256));
    return file.isFile() && file.isReadable() && file.size() > 0 &&
           (!downloadBytes || quint64(file.size()) == downloadBytes);
}

void ImageWriter::retryWrite()
{
    if (_retryWriteRequested)
        return;

    _retryWriteRequested = true;
    const auto restart = [this]() {
        if (!_retryWriteRequested)
            return;
        _retryWriteRequested = false;
        if (_thread)
        {
            _thread->deleteLater();
            _thread = nullptr;
        }
        startWrite();
    };

    if (_thread && _thread->isRunning())
        connect(_thread, &QThread::finished, this, restart);
    else
        QTimer::singleShot(0, this, restart);
}

QString ImageWriter::cacheDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QDir::separator() + "images";
}

QString ImageWriter::cacheFileNameForHash(const QByteArray &sha256) const
{
    const QString hash = QString::fromLatin1(sha256);
    if (hash.isEmpty() || !QRegularExpression("^[a-fA-F0-9]{64}$").match(hash).hasMatch())
        return QString();
    return cacheDirectory() + QDir::separator() + hash.toLower() + ".cache";
}

qint64 ImageWriter::cacheLimitBytes() const
{
    const int limitGb = qBound(1, _settings.value("caching/limitGb", IMAGEWRITER_CACHE_LIMIT_GB_DEFAULT).toInt(), 1000);
    return qint64(limitGb) * 1024 * 1024 * 1024;
}

int ImageWriter::cacheLimitGb() const
{
    return qBound(1, _settings.value("caching/limitGb", IMAGEWRITER_CACHE_LIMIT_GB_DEFAULT).toInt(), 1000);
}

void ImageWriter::setCacheLimitGb(int gigabytes)
{
    _settings.setValue("caching/limitGb", qBound(1, gigabytes, 1000));
    _settings.sync();
    evictCache();
    emit cacheLimitChanged();
    emit cacheChanged();
}

qint64 ImageWriter::cacheSizeBytes() const
{
    qint64 total = 0;
    const QFileInfoList files = QDir(cacheDirectory()).entryInfoList(QStringList() << "*.cache", QDir::Files);
    for (const QFileInfo &file : files)
        total += file.size();
    return total;
}

bool ImageWriter::clearImageCache()
{
    bool complete = true;
    const QFileInfoList files = QDir(cacheDirectory()).entryInfoList(QStringList() << "*.cache", QDir::Files);
    for (const QFileInfo &file : files)
        complete = QFile::remove(file.absoluteFilePath()) && complete;
    if (complete) {
        _cachedFileHash.clear();
        _settings.remove("caching/lastDownloadSHA256");
        _settings.sync();
        emit cacheChanged();
    }
    return complete;
}

qint64 ImageWriter::evictCache(qint64 incomingBytes)
{
    QFileInfoList files = QDir(cacheDirectory()).entryInfoList(QStringList() << "*.cache", QDir::Files, QDir::Time | QDir::Reversed);
    qint64 total = 0;
    qint64 largestImage = incomingBytes;
    for (const QFileInfo &file : files)
    {
        total += file.size();
        largestImage = qMax(largestImage, file.size());
    }

    // The configured value is the normal cache budget, but retaining one
    // complete image is more useful than evicting a valid download solely
    // because that image is larger than the budget.
    const qint64 effectiveLimit = qMax(cacheLimitBytes(), largestImage);

    for (const QFileInfo &file : files)
    {
        if (total + incomingBytes <= effectiveLimit)
            break;
        if (QFile::remove(file.absoluteFilePath()))
            total -= file.size();
    }
    return total;
}

/* Utility function to return filename part from URL */
QString ImageWriter::fileNameFromUrl(const QUrl &url)
{
    //return QFileInfo(url.toLocalFile()).fileName();
    return url.fileName();

}

QString ImageWriter::srcFileName()
{
    return _src.isEmpty() ? "" : _src.fileName();
}

/* Function to return OS list URL */
QUrl ImageWriter::constantOsListUrl() const
{
    return _repo;
}

QUrl ImageWriter::fallbackOsListUrl() const
{
    return customRepo() ? QUrl() : QUrl(QStringLiteral(OSLIST_URL));
}

QString ImageWriter::igorUrl() const
{
    const QString repo = _repo.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
    return repo.endsWith(QStringLiteral(IGOR_CATALOG_PATH))
            ? repo.chopped(int(qstrlen(IGOR_CATALOG_PATH))) : QStringLiteral(IGOR_URL);
}

QString ImageWriter::originOf(const QUrl &url)
{
    return url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment | QUrl::RemoveUserInfo)
            .toString(QUrl::StripTrailingSlash).toLower();
}

bool ImageWriter::mayCarryToken(const QUrl &url)
{
    return AppUpdater::mayCarryToken(url);
}

QString ImageWriter::testerTokenFor(const QUrl &url)
{
    const QString token = getValue(QStringLiteral("igor_tester_token"));
    if (token.isEmpty() || !AppUpdater::mayCarryToken(url))
        return QString();
    // Tokens from before the origin was kept came from the default Igor
    QString origin = getValue(QStringLiteral("igor_tester_origin"));
    if (origin.isEmpty())
        origin = originOf(QUrl(QStringLiteral(IGOR_URL)));
    return originOf(url) == origin ? token : QString();
}

/* Function to return version */
QString ImageWriter::constantVersion() const
{
    return IMAGER_VERSION_STR;
}

/* Returns true if version argument is newer than current program */
bool ImageWriter::isVersionNewer(const QString &version)
{
    return QVersionNumber::fromString(version) > QVersionNumber::fromString(IMAGER_VERSION_STR);
}

void ImageWriter::setCustomOsListUrl(const QUrl &url)
{
    _repo = url;
}

/* Start polling the list of available drives */
void ImageWriter::startDriveListPolling()
{
    _drivelist.startPolling();
}

/* Stop polling the list of available drives */
void ImageWriter::stopDriveListPolling()
{
    _drivelist.stopPolling();
}

DriveListModel *ImageWriter::getDriveList()
{
    return &_drivelist;
}

void ImageWriter::startProgressPolling()
{
    _powersave.applyBlock(tr("Downloading and writing image"));
#ifdef Q_OS_WIN
    if (!_taskbarButton && _engine)
    {
        QWindow* window = qobject_cast<QWindow*>( _engine->rootObjects().at(0) );
        if (window)
        {
            _taskbarButton = new QWinTaskbarButton(this);
            _taskbarButton->setWindow(window);
            _taskbarButton->progress()->setMaximum(0);
            _taskbarButton->progress()->setVisible(true);
        }
    }
#endif
    _dlnow = 0; _writenow = 0; _verifynow = 0;
    _writeWatchdog.start(QDateTime::currentMSecsSinceEpoch());
    _polltimer.start(PROGRESS_UPDATE_INTERVAL);
}

void ImageWriter::stopProgressPolling()
{
    _writeWatchdog.stop();
    _polltimer.stop();
    pollProgress();
#ifdef Q_OS_WIN
    if (_taskbarButton)
    {
        _taskbarButton->progress()->setVisible(false);
        _taskbarButton->deleteLater();
        _taskbarButton = nullptr;
    }
#endif
    _powersave.removeBlock();
}

void ImageWriter::pollProgress()
{
    if (!_thread)
        return;

    quint64 downloadNow = _thread->dlNow();
    quint64 downloadTotal = _thread->dlTotal();
    quint64 writeTotal = _extrLen;
    quint64 writeNow = writeTotal ? _thread->bytesWritten() : 0;

    bool downloadActive = downloadTotal && downloadNow < downloadTotal;
    bool writingPhase = !downloadActive && writeTotal;

    quint64 progressNow = writingPhase ? writeNow : downloadNow;
    quint64 progressTotal = writingPhase ? writeTotal : downloadTotal;

    if (writingPhase)
    {
        if (progressNow != _writenow)
        {
            _writenow = progressNow;
#ifdef Q_OS_WIN
            if (_taskbarButton)
            {
                _taskbarButton->progress()->setMaximum(progressTotal/1048576);
                _taskbarButton->progress()->setValue(progressNow/1048576);
            }
#endif
            emit writeProgress(progressNow, progressTotal);
        }
    }
    else if (progressNow != _dlnow)
    {
        _dlnow = progressNow;
#ifdef Q_OS_WIN
        if (_taskbarButton)
        {
            _taskbarButton->progress()->setMaximum(progressTotal/1048576);
            _taskbarButton->progress()->setValue(progressNow/1048576);
        }
#endif
        emit downloadProgress(progressNow, progressTotal);
    }

    quint64 newVerifyNow = _thread->verifyNow();

    WriteProgressWatchdog::Snapshot watchdogSnapshot;
    watchdogSnapshot.downloaded = downloadNow;
    watchdogSnapshot.written = writeNow;
    watchdogSnapshot.verified = newVerifyNow;
    watchdogSnapshot.deviceOperationActive = _thread->deviceOperationActive();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    switch (_writeWatchdog.observe(nowMs, watchdogSnapshot))
    {
    case WriteProgressWatchdog::Action::Warn:
        qWarning() << "Storage write has made no progress for"
                   << _writeWatchdog.stalledForMs(nowMs) / 1000 << "seconds";
        break;
    case WriteProgressWatchdog::Action::RequestRecovery:
        qWarning() << "Storage write stalled; requesting native I/O cancellation and retry";
        _thread->requestWriteRecovery();
        break;
    case WriteProgressWatchdog::Action::HardTimeout:
        qCritical() << "Storage write hard timeout after"
                    << _writeWatchdog.stalledForMs(nowMs) / 1000 << "seconds";
        _writeWatchdog.stop();
        _thread->cancelDownload();
        onError(tr("Write stalled because the storage device stopped responding.<br>"
                   "Please reconnect or replace the storage device and try again."));
        return;
    case WriteProgressWatchdog::Action::None:
        break;
    }

    if (newVerifyNow != _verifynow)
    {
        _verifynow = newVerifyNow;
        quint64 verifyTotal = _thread->verifyTotal();
#ifdef Q_OS_WIN
        if (_taskbarButton)
        {
            _taskbarButton->progress()->setMaximum(verifyTotal/1048576);
            _taskbarButton->progress()->setValue(newVerifyNow/1048576);
        }
#endif
        emit verifyProgress(newVerifyNow, verifyTotal);
    }
}

void ImageWriter::setVerifyEnabled(bool verify)
{
    _verifyEnabled = verify;
    if (_thread)
        _thread->setVerifyEnabled(verify);
}

bool ImageWriter::isOhdFile(const QUrl &url) const
{
    return OpenHDStorageService::isOhdFile(url);
}

QString ImageWriter::findFatPartition(const QString &device) const
{
    return OpenHDStorageService::findFatPartition(device);
}

void ImageWriter::startUpdateUpload(const QString &sourceFile, const QString &device,
                                    const QString &targetSubdirectory,
                                    const QString &destinationFileName,
                                    const QByteArray &expectedSha256)
{
    QString targetDevice = device.isEmpty() ? _dst : device;
    if (sourceFile.isEmpty())
    {
        emit updateUploadError(tr("No update package selected."));
        onError(tr("No update package selected."));
        return;
    }
    if (targetDevice.isEmpty())
    {
        emit updateUploadError(tr("No destination drive selected."));
        onError(tr("No destination drive selected."));
        return;
    }

    if (targetDevice.startsWith(QStringLiteral("rockusb:")) || targetDevice.contains(QStringLiteral("rockusb")))
    {
        if (_rockchipThread)
        {
            _rockchipThread->cancel();
            _rockchipThread->wait();
            delete _rockchipThread;
            _rockchipThread = nullptr;
        }

        QUrl srcUrl = sourceFile.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
                      sourceFile.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
                ? QUrl(sourceFile)
                : QUrl::fromLocalFile(sourceFile);

        _rockchipThread = new RockchipFlashThread(srcUrl, targetDevice, this);
        connect(_rockchipThread, &RockchipFlashThread::writeProgress, this, [this](QVariant now, QVariant total) {
            quint64 n = now.toULongLong();
            quint64 t = total.toULongLong();
            if (t > 0)
            {
                qreal prog = static_cast<qreal>(n) / static_cast<qreal>(t);
                emit updateUploadProgress(prog);
                emit writeProgress(n, t);
            }
        });
        connect(_rockchipThread, &RockchipFlashThread::preparationStatusUpdate, this, [this](QVariant msg) {
            emit updateUploadStatus(msg.toString());
            emit preparationStatusUpdate(msg);
        });
        connect(_rockchipThread, &RockchipFlashThread::finalizing, this, [this]() {
            emit updateUploadStatus(tr("Finalizing and rebooting OpenHD device..."));
            emit onFinalizing();
        });
        connect(_rockchipThread, &RockchipFlashThread::success, this, [this]() {
            emit updateUploadSuccess();
            onSuccess();
        });
        connect(_rockchipThread, &RockchipFlashThread::error, this, [this](QVariant msg) {
            emit updateUploadError(msg.toString());
            onError(msg.toString());
        });
        _rockchipThread->start(QThread::LowPriority);
        return;
    }

    QString mountpoint = findFatPartition(targetDevice);
    if (mountpoint.isEmpty())
    {
        emit updateUploadError(tr("Unable to find OpenHD FAT partition on %1").arg(targetDevice));
        onError(tr("Unable to find OpenHD FAT partition on %1").arg(targetDevice));
        return;
    }

    QString targetSubdir = targetSubdirectory;
    bool isOhd = isOhdFile(QUrl::fromUserInput(sourceFile)) ||
                 isOhdFile(QUrl::fromUserInput(destinationFileName));
    if (isOhd && targetSubdir == QStringLiteral("openhd"))
    {
        targetSubdir.clear(); // .ohd files belong directly on the FAT32 partition root
    }

    if (_updateThread)
    {
        _updateThread->cancel();
        _updateThread->wait();
        _updateThread->deleteLater();
        _updateThread = nullptr;
    }

    _updateThread = new UpdateUploadThread(sourceFile, mountpoint, targetSubdir,
                                           destinationFileName, expectedSha256, this);
    connect(_updateThread, &UpdateUploadThread::progress, this, [this](qreal percentage) {
        emit updateUploadProgress(percentage);
        emit writeProgress(static_cast<quint64>(percentage * 1000000), 1000000);
    });
    connect(_updateThread, &UpdateUploadThread::status, this, [this](const QString &msg) {
        emit updateUploadStatus(msg);
        emit preparationStatusUpdate(msg);
    });
    connect(_updateThread, &UpdateUploadThread::error, this, [this](const QString &msg) {
        emit updateUploadError(msg);
        onError(msg);
    });
    connect(_updateThread, &UpdateUploadThread::success, this, [this]() {
        emit updateUploadSuccess();
        onSuccess();
    });
    _updateThread->start(QThread::LowPriority);
}

/* Relay events from download thread to QML */
void ImageWriter::onSuccess()
{
    stopProgressPolling();
    emit success();

#ifndef QT_NO_WIDGETS
    if (_settings.value("beep").toBool() && qobject_cast<QApplication*>(QCoreApplication::instance()) )
    {
        QApplication::beep();
    }
#endif
}

void ImageWriter::onError(QString msg)
{
    stopProgressPolling();
    emit error(msg);

#ifndef QT_NO_WIDGETS
    if (_settings.value("beep").toBool() && qobject_cast<QApplication*>(QCoreApplication::instance()) )
        QApplication::beep();
#endif
}

void ImageWriter::onFinalizing()
{
    _polltimer.stop();
    emit finalizing();
}

void ImageWriter::onPreparationStatusUpdate(QString msg)
{
    emit preparationStatusUpdate(msg);
}

void ImageWriter::onUpdateUploadProgress(qreal progress)
{
    emit updateUploadProgress(progress);
}

void ImageWriter::onUpdateUploadStatus(const QString &msg)
{
    emit updateUploadStatus(msg);
}

void ImageWriter::onUpdateUploadError(const QString &msg)
{
    emit updateUploadError(msg);
    if (_updateThread)
    {
        _updateThread->deleteLater();
        _updateThread = nullptr;
    }
}

void ImageWriter::onUpdateUploadSuccess()
{
    emit updateUploadSuccess();
    if (_updateThread)
    {
        _updateThread->deleteLater();
        _updateThread = nullptr;
    }
}

void ImageWriter::openFileDialog()
{
#ifndef QT_NO_WIDGETS
    QSettings settings;
    QString path = settings.value("lastpath").toString();
    QFileInfo fi(path);

    if (path.isEmpty() || !fi.exists() || !fi.isReadable() )
        path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);

    QFileDialog *fd = new QFileDialog(nullptr, tr("Select image"),
                                      path,
                                      "Image & Update files (*.img *.zip *.iso *.gz *.xz *.zst *.ohd *.ohd_base);;OpenHD Update (*.ohd *.ohd_base);;All files (*.*)");
    connect(fd, SIGNAL(fileSelected(QString)), SLOT(onFileSelected(QString)));

    if (_engine)
    {
        fd->createWinId();
        QWindow *handle = fd->windowHandle();
        QWindow *qmlwindow = qobject_cast<QWindow *>(_engine->rootObjects().value(0));
        if (qmlwindow)
        {
            handle->setTransientParent(qmlwindow);
        }
    }

    fd->show();
#endif
}

void ImageWriter::onFileSelected(QString filename)
{
#ifndef QT_NO_WIDGETS
    QFileInfo fi(filename);
    QSettings settings;

    if (fi.isFile())
    {
        QString path = fi.path();
        if (path != settings.value("lastpath"))
        {
            settings.setValue("lastpath", path);
            settings.sync();
        }
        emit fileSelected(QUrl::fromLocalFile(filename));
    }
    else
    {
        qDebug() << "Item selected is not a regular file";
    }

    sender()->deleteLater();
#endif
}

bool ImageWriter::isOnline()
{
    return _online || !_embeddedMode;
}

void ImageWriter::pollNetwork()
{
#ifdef Q_OS_LINUX
    /* Check if we have an IP-address other than localhost */
    QList<QHostAddress> addresses = QNetworkInterface::allAddresses();

    foreach (QHostAddress a, addresses)
    {
        if (!a.isLoopback() && a.scopeId().isEmpty())
        {
            /* Not a loopback or IPv6 link-local address, so online */
            qDebug() << "IP:" << a;
            _online = true;
            break;
        }
    }

    if (_online)
    {
        _networkchecktimer.stop();

        // Wait another 0.1 sec, as dhcpcd may not have set up nameservers yet
        QTimer::singleShot(100, this, SLOT(syncTime()));
    }
#endif
}

void ImageWriter::syncTime()
{
#ifdef Q_OS_LINUX
    qDebug() << "Network online. Synchronizing time.";
    QNetworkAccessManager *manager = new QNetworkAccessManager(this);
    connect(manager, SIGNAL(finished(QNetworkReply*)), SLOT(onTimeSyncReply(QNetworkReply*)));
    manager->head(QNetworkRequest(QUrl(TIME_URL)));
#endif
}

void ImageWriter::onTimeSyncReply(QNetworkReply *reply)
{
#ifdef Q_OS_LINUX
    if (reply->hasRawHeader("Date"))
    {
        QDateTime dt = QDateTime::fromString(reply->rawHeader("Date"), Qt::RFC2822Date);
        qDebug() << "Received current time from server:" << dt;
        struct timeval tv = {
            (time_t) dt.toSecsSinceEpoch(), 0
        };
        ::settimeofday(&tv, NULL);

        emit networkOnline();
    }
    else
    {
        qDebug() << "Error synchronizing time. Trying again in 3 seconds";
        QTimer::singleShot(3000, this, SLOT(syncTime()));
    }

    reply->deleteLater();
#else
    Q_UNUSED(reply)
#endif
}

bool ImageWriter::isEmbeddedMode()
{
    return _embeddedMode;
}

/* Mount any USB sticks that can contain source images under /media */
bool ImageWriter::mountUsbSourceMedia()
{
    int devices = 0;
#ifdef Q_OS_LINUX
    QDir dir("/sys/class/block");
    const QStringList list = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    if (!dir.exists("/media"))
        dir.mkdir("/media");

    for (const QString &devname : list)
    {
        if (!devname.startsWith("mmcblk0") && !QFile::symLinkTarget("/sys/class/block/"+devname).contains("/devices/virtual/"))
        {
            QString mntdir = "/media/"+devname;

            if (dir.exists(mntdir))
            {
                devices++;
                continue;
            }

            dir.mkdir(mntdir);
            QStringList args = { "-o", "ro", QString("/dev/")+devname, mntdir };

            if ( QProcess::execute("mount", args) == 0 )
                devices++;
            else
                dir.rmdir(mntdir);
        }
    }
#endif
    return devices > 0;
}

QByteArray ImageWriter::getUsbSourceOSlist()
{
#ifdef Q_OS_LINUX
    QJsonArray oslist;
    QDir dir("/media");
    const QStringList medialist = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QStringList namefilters = {"*.img", "*.zip", "*.gz", "*.xz", "*.zst"};

    for (const QString &devname : medialist)
    {
        QDir subdir("/media/"+devname);
        const QStringList files = subdir.entryList(namefilters, QDir::Files, QDir::Name);
        for (const QString &file : files)
        {
            QString path = "/media/"+devname+"/"+file;
            QFileInfo fi(path);

            QJsonObject f = {
                {"name", file},
                {"description", devname+"/"+file},
                {"url", QUrl::fromLocalFile(path).toString() },
                {"release_date", ""},
                {"image_download_size", fi.size()}
            };
            oslist.append(f);
        }
    }

    return QJsonDocument(oslist).toJson();
#else
    return QByteArray();
#endif
}

QString ImageWriter::getDefaultPubKey()
{
    QByteArray pubkey;
    QFile pubfile(QDir::homePath()+"/.ssh/id_rsa.pub");

    if (pubfile.exists() && pubfile.open(QFile::ReadOnly))
    {
        pubkey = pubfile.readAll().trimmed();
        pubfile.close();
    }

    return pubkey;
}

QString ImageWriter::getTimezone()
{
    return QTimeZone::systemTimeZoneId();
}

QStringList ImageWriter::getTimezoneList()
{
    QStringList timezones;
    QFile f(":/timezones.txt");
    if ( f.open(f.ReadOnly) )
    {
        timezones = QString(f.readAll()).split('\n');
        f.close();
    }

    return timezones;
}

QStringList ImageWriter::getCountryList()
{
    QStringList countries;
    QFile f(":/countries.txt");
    if ( f.open(f.ReadOnly) )
    {
        countries = QString(f.readAll()).trimmed().split('\n');
        f.close();
    }

    return countries;
}

QStringList ImageWriter::getKeymapLayoutList()
{
    QStringList keymaps;
    QFile f(":/keymap-layouts.txt");
    if ( f.open(f.ReadOnly) )
    {
        keymaps = QString(f.readAll()).trimmed().split('\n');
        f.close();
    }

    return keymaps;
}


QString ImageWriter::getSSID()
{
    /* Qt used to have proper bearer management that was able to provide a list of
       SSIDs, but since they retired it, resort to calling platform specific tools for now.
       Minimal implementation that only gets the currently connected SSID */

    QString program, regexpstr, ssid;
    QStringList args;
    QProcess proc;

#ifdef Q_OS_WIN
    program = "netsh";
    args << "wlan" << "show" << "interfaces";
    regexpstr = "[ \t]+SSID[ \t]*: (.+)";
#else
#ifdef Q_OS_DARWIN
    program = "/System/Library/PrivateFrameworks/Apple80211.framework/Versions/Current/Resources/airport";
    args << "-I";
    regexpstr = "[ \t]+SSID: (.+)";
#else
    program = "iwgetid";
    args << "-r";
#endif
#endif

    proc.start(program, args);
    if (proc.waitForStarted(2000) && proc.waitForFinished(2000))
    {
        if (regexpstr.isEmpty())
        {
            ssid = proc.readAll().trimmed();
        }
        else
        {
            QRegularExpression rx(regexpstr);
            const QList<QByteArray> outputlines = proc.readAll().replace('\r', "").split('\n');

            for (const QByteArray &line : outputlines) {
                QRegularExpressionMatch match = rx.match(line);
                if (match.hasMatch())
                {
                    ssid = match.captured(1);
                    break;
                }
            }
        }
    }

    return ssid;
}

QString ImageWriter::getPSK(const QString &ssid)
{
#ifdef Q_OS_WIN
    /* Windows allows retrieving wifi PSK */
    HANDLE h;
    DWORD ret = 0;
    DWORD supportedVersion = 0;
    DWORD clientVersion = 2;
    QString psk;

    if (WlanOpenHandle(clientVersion, NULL, &supportedVersion, &h) != ERROR_SUCCESS)
        return QString();

    PWLAN_INTERFACE_INFO_LIST ifList = NULL;

    if (WlanEnumInterfaces(h, NULL, &ifList) == ERROR_SUCCESS)
    {
        for (int i=0; i < ifList->dwNumberOfItems; i++)
        {
            PWLAN_PROFILE_INFO_LIST profileList = NULL;

            if (WlanGetProfileList(h, &ifList->InterfaceInfo[i].InterfaceGuid,
                                   NULL, &profileList) == ERROR_SUCCESS)
            {
                for (int j=0; j < profileList->dwNumberOfItems; j++)
                {
                    QString s = QString::fromWCharArray(profileList->ProfileInfo[j].strProfileName);
                    qDebug() << "Enumerating wifi profiles, SSID found:" << s << " looking for:" << ssid;

                    if (s == ssid) {
                        DWORD flags = WLAN_PROFILE_GET_PLAINTEXT_KEY;
                        DWORD access = 0;
                        DWORD ret = 0;
                        LPWSTR xmlstr = NULL;

                        if ( (ret = WlanGetProfile(h, &ifList->InterfaceInfo[i].InterfaceGuid, profileList->ProfileInfo[j].strProfileName,
                                          NULL, &xmlstr, &flags, &access)) == ERROR_SUCCESS && xmlstr)
                        {
                            QString xml = QString::fromWCharArray(xmlstr);
                            qDebug() << "XML wifi profile:" << xml;
                            QRegularExpression rx("<keyMaterial>(.+)</keyMaterial>");
                            QRegularExpressionMatch match = rx.match(xml);

                            if (match.hasMatch()) {
                                psk = match.captured(1);
                            }

                            WlanFreeMemory(xmlstr);
                            break;
                        }
                    }
                }
            }

            if (profileList) {
                WlanFreeMemory(profileList);
            }
        }
    }

    if (ifList)
        WlanFreeMemory(ifList);
    WlanCloseHandle(h, NULL);

    return psk;

#else
#ifdef Q_OS_DARWIN
    SecKeychainRef keychainRef;
    QString psk;
    QByteArray ssidAscii = ssid.toLatin1();

    if (QMessageBox::question(nullptr, "",
                          tr("Would you like to prefill the wifi password from the system keychain?")) == QMessageBox::Yes)
    {
        if (SecKeychainOpen("/Library/Keychains/System.keychain", &keychainRef) == errSecSuccess)
        {
            UInt32 resultLen;
            void *result;
            if (SecKeychainFindGenericPassword(keychainRef, 0, NULL, ssidAscii.length(), ssidAscii.constData(), &resultLen, &result, NULL) == errSecSuccess)
            {
                psk = QByteArray((char *) result, resultLen);
                SecKeychainItemFreeContent(NULL, result);
            }
            CFRelease(keychainRef);
        }
    }

    return psk;
#else
    Q_UNUSED(ssid)
    return QString();
#endif
#endif
}

bool ImageWriter::getBoolSetting(const QString &key)
{
    /* Some keys have defaults */
    if (key == "eject")
        return _settings.value(key, true).toBool();
    else if (key == "disableEthernetLink")
        return _settings.value(key, true).toBool();
    else if (key == "check_version")
        return _settings.value(key, CHECK_VERSION_DEFAULT).toBool();
    else
        return _settings.value(key).toBool();
}

QString ImageWriter::getValue(const QString &key)
{
    return _settings.value(key).toString();
}

void ImageWriter::retryFatMount()
{
    if (_thread && _thread->isRunning())
        _thread->retryFatMount();
}

void ImageWriter::setSetting(const QString &key, const QVariant &value)
{
    if (_settings.contains(key) && _settings.value(key) == value)
        return;

    _settings.setValue(key, value);
    _settings.sync();
    emit settingChanged(key, value);

}

QVariantMap ImageWriter::initialConfiguration() const
{
    return OpenHDImageCustomizer::initialConfiguration(_settings).toVariantMap();
}

QString ImageWriter::crypt(const QByteArray &password)
{
    QByteArray salt = "$5$";
    QByteArray saltchars =
      "./0123456789ABCDEFGHIJKLMNOPQRST"
      "UVWXYZabcdefghijklmnopqrstuvwxyz";
    std::mt19937 gen(static_cast<unsigned>(QDateTime::currentMSecsSinceEpoch()));
    std::uniform_int_distribution<> uid(0, saltchars.length()-1);

    for (int i=0; i<10; i++)
        salt += saltchars[uid(gen)];

    return sha256_crypt(password.constData(), salt.constData());
}

QString ImageWriter::pbkdf2(const QByteArray &psk, const QByteArray &ssid)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha1, psk, ssid, 4096, 32).toHex();
}

QVariantMap ImageWriter::getSavedCustomizationSettings()
{
    QVariantMap result;

    _settings.beginGroup("imagecustomization");
    const QStringList keys = _settings.childKeys();
    for (const QString &key : keys) {
        result.insert(key, _settings.value(key));
    }
    _settings.endGroup();

    return result;
}

void ImageWriter::clearSavedCustomizationSettings()
{
    _settings.beginGroup("imagecustomization");
    _settings.remove("");
    _settings.endGroup();
}

bool ImageWriter::hasSavedCustomizationSettings()
{
    _settings.beginGroup("imagecustomization");
    bool result = !_settings.childKeys().isEmpty();
    _settings.endGroup();

    return result;
}

bool ImageWriter::imageSupportsCustomization()
{
    return !_initFormat.isEmpty();
}

QString ImageWriter::findRpiBootExecutable() const
{
    const QString applicationDirectory = QCoreApplication::applicationDirPath();
    QStringList candidates;
    candidates << QDir(applicationDirectory).filePath(QStringLiteral("rpiboot/rpiboot.exe"))
               << QDir(applicationDirectory).filePath(QStringLiteral("rpiboot.exe"));

#ifdef Q_OS_WIN
    const QString programFilesX86 = qEnvironmentVariable("ProgramFiles(x86)");
    const QString programFiles = qEnvironmentVariable("ProgramFiles");
    if (!programFilesX86.isEmpty())
        candidates << QDir(programFilesX86).filePath(QStringLiteral("Raspberry Pi/rpiboot.exe"));
    if (!programFiles.isEmpty())
        candidates << QDir(programFiles).filePath(QStringLiteral("Raspberry Pi/rpiboot.exe"));
#endif

    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("rpiboot"));
    if (!fromPath.isEmpty())
        candidates << fromPath;

    for (const QString &candidate : candidates)
    {
        const QFileInfo info(candidate);
        if (info.exists() && info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    return QString();
}

bool ImageWriter::rpiBootAvailable() const
{
    return !findRpiBootExecutable().isEmpty();
}

bool ImageWriter::rpiBootRunning() const
{
    return _rpiBootProcess && _rpiBootProcess->state() != QProcess::NotRunning;
}

void ImageWriter::startRpiBoot()
{
    if (rpiBootRunning())
        return;

    const QString executable = findRpiBootExecutable();
    if (executable.isEmpty())
    {
        emit rpiBootError(tr("Raspberry Pi rpiboot is not installed. Install the official Raspberry Pi USB boot package first."));
        return;
    }

    const QFileInfo executableInfo(executable);
    const QString gadgetDirectory = QDir(executableInfo.absolutePath())
            .filePath(QStringLiteral("mass-storage-gadget64"));

    QStringList arguments;
    if (QFileInfo(gadgetDirectory).isDir())
        arguments << QStringLiteral("-d") << QDir::toNativeSeparators(gadgetDirectory);

    _rpiBootCancelled = false;
    _rpiBootProcess = new QProcess(this);
    QProcess *process = _rpiBootProcess;
    process->setWorkingDirectory(executableInfo.absolutePath());
    process->setProcessChannelMode(QProcess::MergedChannels);

    connect(process, &QProcess::readyReadStandardOutput, this, [this, process]() {
        const QString output = QString::fromLocal8Bit(process->readAllStandardOutput()).trimmed();
        if (!output.isEmpty())
            emit rpiBootStatus(output.section(QLatin1Char('\n'), -1).trimmed());
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || process != _rpiBootProcess)
            return;
        emit rpiBootError(tr("Could not start rpiboot: %1").arg(process->errorString()));
        _rpiBootProcess = nullptr;
        emit rpiBootRunningChanged();
        process->deleteLater();
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, process](int exitCode, QProcess::ExitStatus exitStatus) {
        if (process != _rpiBootProcess)
            return;
        const bool cancelled = _rpiBootCancelled;
        _rpiBootProcess = nullptr;
        emit rpiBootRunningChanged();
        process->deleteLater();

        if (cancelled)
        {
            emit rpiBootStatus(tr("Raspberry Pi USB boot cancelled."));
        }
        else if (exitStatus == QProcess::NormalExit && exitCode == 0)
        {
            emit rpiBootStatus(tr("Raspberry Pi storage exposed. Waiting for Windows to enumerate it..."));
            emit rpiBootSuccess();
        }
        else
        {
            emit rpiBootError(tr("rpiboot failed with exit code %1. Check the USB boot jumper and Windows driver.").arg(exitCode));
        }
    });

    // -l keeps the helper alive after serving a device, ready for the next
    // compatible Pi, while consuming no meaningful resources when idle.
    arguments.prepend(QStringLiteral("-l"));
    emit rpiBootStatus(tr("Waiting in the background for Raspberry Pi USB boot devices..."));
    process->start(executable, arguments);
    if (process->state() != QProcess::NotRunning)
    {
        emit rpiBootRunningChanged();
    }
}

void ImageWriter::cancelRpiBoot()
{
    if (!_rpiBootProcess)
        return;
    _rpiBootCancelled = true;
    _rpiBootProcess->kill();
}

QString ImageWriter::findSshExecutable() const
{
    const QString applicationDirectory = QCoreApplication::applicationDirPath();
    QStringList candidates;
#ifdef Q_OS_WIN
    candidates << QDir(applicationDirectory).filePath(QStringLiteral("ssh.exe"));
    const QString windowsDirectory = qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows"));
    // A 32-bit ImageWriter cannot see the native 64-bit OpenSSH client via
    // System32 because WOW64 redirects it. Sysnative is the supported escape.
    candidates << QDir(windowsDirectory).filePath(QStringLiteral("Sysnative/OpenSSH/ssh.exe"))
               << QDir(windowsDirectory).filePath(QStringLiteral("System32/OpenSSH/ssh.exe"));
#else
    candidates << QDir(applicationDirectory).filePath(QStringLiteral("ssh"));
#endif
    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("ssh"));
    if (!fromPath.isEmpty())
        candidates << fromPath;

    for (const QString &candidate : candidates)
    {
        const QFileInfo info(candidate);
        if (info.exists() && info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    return QString();
}

bool ImageWriter::orqaSshAvailable() const
{
    return !findSshExecutable().isEmpty();
}

bool ImageWriter::nxpUuuAvailable() const
{
    return !NxpFlashThread::findUuuExecutable().isEmpty();
}

bool ImageWriter::orqaSshBusy() const
{
    return _orqaSshProcess != nullptr;
}

void ImageWriter::setOrqaSshMessage(const QString &message)
{
    if (_orqaSshMessage == message)
        return;
    _orqaSshMessage = message;
    emit orqaSshMessageChanged();
}

void ImageWriter::scanForOrqaBoard()
{
    if (orqaSshBusy())
        return;
    const bool found = isNxpBootloaderDevicePresent();
    if (_orqaBootloaderReady != found)
    {
        _orqaBootloaderReady = found;
        emit orqaBootloaderReadyChanged();
    }
    if (found)
    {
        if (_orqaBoardReachable)
        {
            _orqaBoardReachable = false;
            emit orqaBoardReachableChanged();
        }
        setOrqaSshMessage(tr("ORQA/NXP board found in USB bootloader mode."));
        return;
    }
    startOrqaSshOperation(false);
}

void ImageWriter::rebootOrqaToBootloader()
{
    startOrqaSshOperation(true);
}

void ImageWriter::startOrqaSshOperation(bool rebootToBootloader)
{
    if (orqaSshBusy())
        return;

    const QString executable = findSshExecutable();
    if (executable.isEmpty())
    {
        const QString message = tr("SSH is not installed. Install an OpenSSH client to discover and prepare ORQA/NXP boards.");
        setOrqaSshMessage(message);
        emit orqaSshError(message);
        return;
    }

    const QString appDataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataDirectory);
    const QString knownHostsFile = QDir(appDataDirectory).filePath(QStringLiteral("orqa_known_hosts"));
    const QString remoteCommand = rebootToBootloader
            ? QStringLiteral("fw_setenv bootcmd 'fastboot 0' && fw_printenv bootcmd && sync && echo OPENHD_BOOTLOADER_ARMED && systemctl reboot")
            : QStringLiteral("echo OPENHD_ORQA_READY && cat /etc/hostname 2>/dev/null");

    QStringList arguments;
    arguments << QStringLiteral("-o") << QStringLiteral("BatchMode=yes")
              << QStringLiteral("-o") << QStringLiteral("ConnectTimeout=3")
              << QStringLiteral("-o") << QStringLiteral("ConnectionAttempts=1")
              // Reflashing replaces the board's SSH host key. This is a
              // dedicated USB-network endpoint and a dedicated known-hosts
              // file, so stale keys must not block recovery.
              << QStringLiteral("-o") << QStringLiteral("StrictHostKeyChecking=no")
              << QStringLiteral("-o") << QStringLiteral("UserKnownHostsFile=%1").arg(knownHostsFile)
              << QStringLiteral("root@192.168.75.1") << remoteCommand;

    _orqaSshProcess = new QProcess(this);
    QProcess *process = _orqaSshProcess;
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setProperty("orqaReboot", rebootToBootloader);
    emit orqaSshBusyChanged();
    const QString startingMessage = rebootToBootloader
            ? tr("Preparing the ORQA/NXP board for USB bootloader mode...")
            : tr("Searching for an ORQA/NXP board at 192.168.75.1...");
    setOrqaSshMessage(startingMessage);
    emit orqaSshStatus(startingMessage);

    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || process != _orqaSshProcess)
            return;
        _orqaSshProcess = nullptr;
        emit orqaSshBusyChanged();
        const QString message = tr("Could not start SSH: %1").arg(process->errorString());
        setOrqaSshMessage(message);
        emit orqaSshError(message);
        process->deleteLater();
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, process](int exitCode, QProcess::ExitStatus exitStatus) {
        if (process != _orqaSshProcess)
            return;
        const bool reboot = process->property("orqaReboot").toBool();
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        const bool probeSucceeded = output.contains(QStringLiteral("OPENHD_ORQA_READY"));
        const bool rebootArmed = output.contains(QStringLiteral("OPENHD_BOOTLOADER_ARMED")) &&
                                 output.contains(QStringLiteral("bootcmd=fastboot 0"));
        _orqaSshProcess = nullptr;
        emit orqaSshBusyChanged();
        process->deleteLater();

        if (reboot && rebootArmed)
        {
            if (_orqaBoardReachable)
            {
                _orqaBoardReachable = false;
                emit orqaBoardReachableChanged();
            }
            if (!_orqaBootloaderReady)
            {
                _orqaBootloaderReady = true;
                emit orqaBootloaderReadyChanged();
            }
            const QString message = tr("Bootloader command sent. Waiting for the NXP USB download gadget...");
            setOrqaSshMessage(message);
            emit orqaSshStatus(message);
            emit orqaBootloaderRebootSent();
            if (_nxpFlashPending)
                startNxpFlashThread();
            return;
        }
        if (!reboot && probeSucceeded && exitStatus == QProcess::NormalExit && exitCode == 0)
        {
            if (_orqaBootloaderReady)
            {
                _orqaBootloaderReady = false;
                emit orqaBootloaderReadyChanged();
            }
            if (!_orqaBoardReachable)
            {
                _orqaBoardReachable = true;
                emit orqaBoardReachableChanged();
            }
            const QString message = tr("ORQA/NXP board found at 192.168.75.1.");
            setOrqaSshMessage(message);
            emit orqaSshStatus(message);
            return;
        }

        if (_orqaBoardReachable)
        {
            _orqaBoardReachable = false;
            emit orqaBoardReachableChanged();
        }
        const QString detail = output.section(QLatin1Char('\n'), -1).trimmed();
        const QString message = reboot
                ? tr("Could not reboot the ORQA/NXP board into bootloader mode.%1")
                  .arg(detail.isEmpty() ? QString() : QStringLiteral(" ") + detail)
                : tr("No passwordless ORQA/NXP SSH board was found at 192.168.75.1.%1")
                  .arg(detail.isEmpty() ? QString() : QStringLiteral(" ") + detail);
        setOrqaSshMessage(message);
        emit orqaSshError(message);
        if (reboot && _nxpFlashPending)
        {
            _nxpFlashPending = false;
            onError(message);
        }
    });

    process->start(executable, arguments);
    QTimer::singleShot(rebootToBootloader ? 12000 : 7000, process, [process]() {
        if (process->state() != QProcess::NotRunning)
            process->kill();
    });
}

void ImageWriter::startNxpFlashThread()
{
    _nxpFlashPending = false;
    if (_nxpFlashThread)
    {
        _nxpFlashThread->cancel();
        _nxpFlashThread->wait();
        delete _nxpFlashThread;
    }
    _nxpFlashThread = new NxpFlashThread(_src, this);
    connect(_nxpFlashThread, &NxpFlashThread::writeProgress, this, &ImageWriter::writeProgress);
    connect(_nxpFlashThread, &NxpFlashThread::preparationStatusUpdate,
            this, &ImageWriter::preparationStatusUpdate);
    connect(_nxpFlashThread, &NxpFlashThread::finalizing, this, &ImageWriter::onFinalizing);
    connect(_nxpFlashThread, &NxpFlashThread::success, this, &ImageWriter::onSuccess);
    connect(_nxpFlashThread, &NxpFlashThread::error, this, [this](QVariant message) {
        onError(message.toString());
    });
    _nxpFlashThread->start(QThread::LowPriority);
}

QString ImageWriter::stageFleetControlQOpenHDConfig(const QString &profileId,
                                                     const QString &content) const
{
    if (content.isEmpty() || content.toUtf8().size() > 1024 * 1024)
        return QString();

    QString safeProfileId = profileId;
    safeProfileId.replace(QRegularExpression("[^A-Za-z0-9_-]"), "_");
    if (safeProfileId.isEmpty())
        safeProfileId = "profile";

    QDir profileDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    if (!profileDir.mkpath("fleetcontrol/" + safeProfileId) ||
        !profileDir.cd("fleetcontrol/" + safeProfileId))
        return QString();

    const QString filePath = profileDir.filePath("QOpenHD.conf");
    QSaveFile output(filePath);
    if (!output.open(QIODevice::WriteOnly | QIODevice::Text))
        return QString();

    const QByteArray encoded = content.toUtf8();
    if (output.write(encoded) != encoded.size() || !output.commit())
        return QString();

    return filePath;
}

void ImageWriter::stageFleetControlOfflineMap(const QString &profileId, const QString &mapId,
                                              const QUrl &downloadUrl, const QString &sha256)
{
    const QRegularExpression safeId("^[A-Za-z0-9_-]{1,100}$");
    if (!safeId.match(profileId).hasMatch() || !safeId.match(mapId).hasMatch() ||
        downloadUrl.scheme() != "https" || !sha256.contains(QRegularExpression("^[a-fA-F0-9]{64}$"))) {
        emit fleetControlOfflineMapStaged(mapId, QString(), tr("Invalid offline map download."));
        return;
    }

    QDir directory(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    if (!directory.mkpath("fleetcontrol/" + profileId) || !directory.cd("fleetcontrol/" + profileId)) {
        emit fleetControlOfflineMapStaged(mapId, QString(), tr("Could not create the offline map folder."));
        return;
    }
    const bool vectorRegion = mapId.startsWith("vector-");
    const QString filePath = directory.filePath(mapId + (vectorRegion ? ".mbtiles" : ".glidemap"));
    auto *output = new QSaveFile(filePath);
    if (!output->open(QIODevice::WriteOnly)) {
        delete output;
        emit fleetControlOfflineMapStaged(mapId, QString(), tr("Could not save the offline map."));
        return;
    }
    auto *manager = new QNetworkAccessManager(this);
    QNetworkRequest request(downloadUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = manager->get(request);
    auto *hash = new QCryptographicHash(QCryptographicHash::Sha256);
    auto *size = new qint64(0);
    auto *prefix = new QByteArray;
    connect(reply, &QIODevice::readyRead, this, [reply, output, hash, size, prefix]() {
        const QByteArray chunk = reply->readAll();
        if (prefix->size() < 8) prefix->append(chunk.left(8 - prefix->size()));
        *size += chunk.size();
        if (*size <= 100 * 1024 * 1024) {
            output->write(chunk);
            hash->addData(chunk);
        } else
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, manager, output, hash, size, prefix, filePath, mapId, sha256, vectorRegion]() {
        const QByteArray tail = reply->readAll();
        if (prefix->size() < 8) prefix->append(tail.left(8 - prefix->size()));
        *size += tail.size();
        if (*size <= 100 * 1024 * 1024) {
            output->write(tail);
            hash->addData(tail);
        }
        QString error;
        if (*size > 100 * 1024 * 1024)
            error = tr("Offline map exceeds the 100 MB download limit. Choose a smaller area.");
        else if (reply->error() != QNetworkReply::NoError ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            error = tr("Offline map download failed.");
        else if (QString::fromLatin1(hash->result().toHex()).compare(sha256, Qt::CaseInsensitive) != 0)
            error = tr("Offline map size or checksum is invalid.");
        if (error.isEmpty() && *prefix != (vectorRegion ? QByteArray("SQLite f") : QByteArray("GLDMAP1\0", 8)))
            error = tr("Downloaded file is not an OpenHD offline map.");
        if (error.isEmpty() && !output->commit())
            error = tr("Could not save the offline map.");
        if (!error.isEmpty()) output->cancelWriting();
        emit fleetControlOfflineMapStaged(mapId, error.isEmpty() ? filePath : QString(), error);
        delete output;
        delete hash;
        delete size;
        delete prefix;
        reply->deleteLater();
        manager->deleteLater();
    });
}

QStringList ImageWriter::getTranslations()
{
    QStringList t = _translations.keys();
    t.sort(Qt::CaseInsensitive);
    return t;
}

QString ImageWriter::getCurrentLanguage()
{
    return _currentLang;
}

QString ImageWriter::getCurrentKeyboard()
{
    return _currentKeyboard;
}

void ImageWriter::changeLanguage(const QString &newLanguageName)
{
    if (newLanguageName.isEmpty() || newLanguageName == _currentLang || !_translations.contains(newLanguageName))
        return;

    QString langcode = _translations[newLanguageName];
    qDebug() << "Changing language to" << langcode;

    if (langcode == "en")
    {
        if (_trans)
        {
            QCoreApplication::removeTranslator(_trans);
            delete _trans;
            _trans = nullptr;
            if (_engine)
                _engine->retranslate();
        }
        _currentLang = newLanguageName;
        _currentLangcode = langcode;
        return;
    }

    QTranslator *trans = new QTranslator();
    if (trans->load(":/i18n/rpi-imager_"+langcode+".qm"))
    {
        replaceTranslator(trans);
        _currentLang = newLanguageName;
        _currentLangcode = langcode;
    }
    else
    {
        qDebug() << "Failed to load translation file";
        delete trans;
    }
}

void ImageWriter::changeKeyboard(const QString &newKeymapLayout)
{
    if (newKeymapLayout.isEmpty() || newKeymapLayout == _currentKeyboard)
        return;

#ifdef QT_NO_WIDGETS
    QString kmapfile = "/usr/share/qmaps/"+newKeymapLayout+".qmap";

    if (QFile::exists(kmapfile))
        QEglFSFunctions::loadKeymap(kmapfile);
#endif

    _currentKeyboard = newKeymapLayout;
}

void ImageWriter::replaceTranslator(QTranslator *trans)
{
    if (_trans)
    {
        QCoreApplication::removeTranslator(_trans);
        delete _trans;
    }

    _trans = trans;
    QCoreApplication::installTranslator(_trans);

    if (_engine)
    {
        _engine->retranslate();
    }
}

QString ImageWriter::detectPiKeyboard()
{
    unsigned int typenr = 0;
    QFile f("/proc/device-tree/chosen/rpi-country-code");
    if (f.exists() && f.open(f.ReadOnly))
    {
        QByteArray d = f.readAll();
        f.close();

        if (d.length() == 4)
        {
            typenr = d.at(2);
        }
    }

    if (!typenr)
    {
        QDir dir("/dev/input/by-id");
        QRegularExpression rx("RPI_Wired_Keyboard_([0-9]+)");

        const QStringList entries = dir.entryList(QDir::Files);
        for (const QString &fn : entries)
        {
            QRegularExpressionMatch match = rx.match(fn);
            if (match.hasMatch())
            {
                typenr = match.captured(1).toUInt();
            }
        }
    }

    if (typenr)
    {
        QStringList kbcountries = {
            "",
            "gb",
            "fr",
            "es",
            "us",
            "de",
            "it",
            "jp",
            "pt",
            "no",
            "se",
            "dk",
            "ru",
            "tr",
            "il"
        };

        if (typenr < kbcountries.count())
        {
            return kbcountries.at(typenr);
        }
    }

    return QString();
}

bool ImageWriter::hasMouse()
{
    return !_embeddedMode || QFile::exists("/dev/input/mouse0");
}

bool ImageWriter::customRepo() const
{
    return _repo.toString() != QStringLiteral(IGOR_URL IGOR_CATALOG_PATH);
}

void MountUtilsLog(std::string msg) {
    Q_UNUSED(msg)
    //qDebug() << "mountutils:" << msg.c_str();
}
