/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2026 OpenHD
 */

#include "openhdimagecustomizer.h"
#include "offlinemaps/vectorpack.h"
#include "archivepathvalidator.h"
#include "openhdstorageselector.h"
#include "file_operations.h"
#include "blockbatcher.h"
#include "curlretrypolicy.h"
#include "drivesafetypolicy.h"
#include "diskformatter.h"
#include "openhdprovisioning.h"
#include "ringbuffer.h"
#include "rockchipfirmwarelayout.h"
#include "nxpfirmwarelayout.h"
#include "writeprogresswatchdog.h"
#include "fatimagewriter.h"
#include "rockchipconfiguration.h"
bool testRockchipConfiguration(const QString &fatImage, const QString &staging);

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QList>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>

#include <cstring>
#include <cstdio>

#include <QtEndian>

namespace {

bool check(bool condition, const QString &message)
{
    if (!condition)
    {
        qCritical().noquote() << message;
        std::fprintf(stderr, "%s\n", message.toLocal8Bit().constData());
    }
    return condition;
}

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool testGroundSettingsAndCameraMapping()
{
    QTemporaryDir temporaryDirectory;
    QSettings settings(temporaryDirectory.filePath("settings.ini"), QSettings::IniFormat);
    const QJsonObject defaults = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(defaults.value("disable_ethernet_link").toBool(),
               "Ethernet transport must be disabled by default"))
        return false;
    settings.setValue("disableEthernetLink", false);
    const QJsonObject ethernetEnabled = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(ethernetEnabled.contains("disable_ethernet_link") &&
               !ethernetEnabled.value("disable_ethernet_link").toBool(),
               "Explicit Ethernet opt-in must be written as false"))
        return false;
    settings.setValue("sbc", "rpi");
    settings.setValue("camera", "IMX219");
    settings.setValue("camera2", "IP-CAMERA");
    settings.setValue("cameraPort", "cam0");
    settings.setValue("camera2Resolution", "1920x1080@30");
    settings.setValue("camera2IpCameraAddress", "10.0.0.2");
    settings.setValue("bootType", "Ground");
    settings.setValue("displayForceMode", true);
    settings.setValue("displayWidth", 100);       // Verify lower clamp.
    settings.setValue("displayHeight", 9000);    // Verify upper clamp.
    settings.setValue("displayRefreshHz", 5);    // Verify lower clamp.
    settings.setValue("mapboxApiKey", "  pk.test-token  ");
    settings.setValue("disableEthernetLink", true);
    settings.setValue("fleetcontrol_signed_in", true);
    settings.setValue("fleetcontrol_username", "pilot@example.test");
    settings.setValue("fleetcontrol_password", "test-password");

    const QJsonObject result = OpenHDImageCustomizer::buildSettings(settings);
    return check(result.value("camera").toString() == "31", "IMX219 mapping changed") &&
           check(result.value("camera2").toString() == "3", "IP camera mapping changed") &&
           check(result.value("camera_port").toString() == "cam0", "Raspberry Pi camera port was lost") &&
           check(result.value("camera2_ip_camera_address").toString() == "10.0.0.2", "Second IP camera address was lost") &&
           check(result.value("role").toString() == "ground", "Ground role was not generated") &&
           check(result.value("display_force_mode").toBool(), "Forced display mode was not generated") &&
           check(result.value("display_width").toInt() == 320, "Display width was not clamped") &&
           check(result.value("display_height").toInt() == 4320, "Display height was not clamped") &&
           check(result.value("display_refresh_hz").toInt() == 20, "Display refresh was not clamped") &&
           check(result.value("display_connector").toString() == "HDMI-A-1", "Display connector changed") &&
           check(result.value("mapbox_api_key").toString() == "pk.test-token", "Mapbox token was not generated") &&
           check(result.value("disable_ethernet_link").toBool(), "Ethernet link disable setting was not generated") &&
           check(result.value("fleetcontrol_username").toString() == "pilot@example.test", "FleetControl username was not generated") &&
           check(result.value("fleetcontrol_password").toString() == "test-password", "FleetControl password was not generated");
}

bool testZero3wImx708Provisioning()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Air");
    settings.setValue("platform", "zero3w");
    settings.setValue("sbc", "zero3w");
    settings.setValue("camera", "IMX708");
    settings.setValue("cameraResolution", "1280x720@120");
    const auto boot = directory.filePath("OPENHD");
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(),
               "Zero 3W customization failed")) return false;
    QFile file(QDir(boot).filePath("openhd/settings.json"));
    if (!check(file.open(QIODevice::ReadOnly), "Zero 3W settings were not staged")) return false;
    const auto result = QJsonDocument::fromJson(file.readAll()).object();
    return check(result.value("camera").toString() == "93", "Zero 3W IMX708 camera ID changed") &&
           check(result.value("role").toString() == "air", "Zero 3W Air role was lost") &&
           check(result.value("camera_resolution_fps").toString() == "1280x720@120",
                 "Zero 3W IMX708 resolution was lost");
}

bool testZero3wImx519Provisioning()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Air");
    settings.setValue("platform", "zero3w");
    settings.setValue("sbc", "zero3w");
    settings.setValue("camera", "IMX519");
    settings.setValue("cameraResolution", "1280x720@120");
    const auto boot = directory.filePath("OPENHD");
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(),
               "Zero 3W IMX519 customization failed")) return false;
    QFile file(QDir(boot).filePath("openhd/settings.json"));
    if (!check(file.open(QIODevice::ReadOnly), "Zero 3W settings were not staged")) return false;
    const auto result = QJsonDocument::fromJson(file.readAll()).object();
    return check(result.value("camera").toString() == "95", "Zero 3W IMX519 camera ID changed") &&
           check(result.value("camera_resolution_fps").toString() == "1280x720@120",
                 "Zero 3W IMX519 resolution was lost");
}

bool testZero3wHdmiProvisioning()
{
    struct Profile { const char *label; const char *cameraType; const char *resolution; };
    const Profile profiles[] = {
        {"TC358743 (2 CSI lanes)", "90", "1920x1080@30"},
        {"TC358743 (4 CSI lanes)", "99", "1920x1080@60"},
        {"Radxa HDMI to CSI (RK628H)", "100", "1280x720@30"},
    };
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Air");
    settings.setValue("platform", "zero3w");
    settings.setValue("sbc", "zero3w");
    for (const auto &profile : profiles) {
        settings.setValue("camera", profile.label);
        settings.setValue("cameraResolution", profile.resolution);
        const auto boot = directory.filePath(QString::fromLatin1(profile.cameraType));
        if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(),
                   "Could not provision the Zero 3W HDMI profile")) return false;
        QFile file(QDir(boot).filePath("openhd/settings.json"));
        if (!check(file.open(QIODevice::ReadOnly), "Zero 3W HDMI settings were not staged")) return false;
        const auto result = QJsonDocument::fromJson(file.readAll()).object();
        if (!check(result.value("camera").toString() == QLatin1String(profile.cameraType) &&
                   result.value("camera_resolution_fps").toString() == QLatin1String(profile.resolution) &&
                   result.value("role").toString() == "air",
                   "Zero 3W HDMI camera or input mode was lost")) return false;
    }
    return true;
}

bool testImageNameRoleOverrides()
{
    QTemporaryDir temporaryDirectory;
    QSettings settings(temporaryDirectory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Ground");
    settings.setValue("fileName", "OpenHD-X20-release.img.xz");

    const QJsonObject x20Result = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(x20Result.value("role").toString() == "air", "X20 image no longer forces the Air role"))
        return false;

    settings.setValue("bootType", "Air");
    settings.setValue("fileName", "OpenHD-minimal.img.xz");
    const QJsonObject minimalResult = OpenHDImageCustomizer::buildSettings(settings);
    return check(minimalResult.value("role").toString() == "ground", "Minimal image no longer forces the Ground role");
}

bool testCustomizationInstall()
{
    QTemporaryDir temporaryDirectory;
    const QString bootPartition = temporaryDirectory.filePath("boot");
    if (!QDir().mkpath(bootPartition))
        return check(false, "Could not create temporary boot partition");

    const QString sourceConfig = temporaryDirectory.filePath("QOpenHD-source.conf");
    if (!writeFile(sourceConfig, "test-setting=true\n"))
        return check(false, "Could not create temporary QOpenHD.conf");

    QSettings settings(temporaryDirectory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Air");
    settings.setValue("qopenhdConfPath", sourceConfig);

    const OpenHDImageCustomizer::Result result = OpenHDImageCustomizer::apply(bootPartition, settings);
    if (!check(result.succeeded(), "Valid customization failed to install"))
        return false;

    QFile settingsFile(QDir(bootPartition).filePath("openhd/settings.json"));
    if (!check(settingsFile.open(QIODevice::ReadOnly), "settings.json was not created"))
        return false;
    const QJsonObject json = QJsonDocument::fromJson(settingsFile.readAll()).object();

    QFile copiedConfig(QDir(bootPartition).filePath("openhd/QOpenHD.conf"));
    if (!check(copiedConfig.open(QIODevice::ReadOnly), "QOpenHD.conf was not copied"))
        return false;

    return check(json.value("role").toString() == "air", "Installed settings.json has the wrong role") &&
           check(copiedConfig.readAll() == "test-setting=true\n", "Installed QOpenHD.conf contents changed");
}

bool testBootSplashPreparation()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("writer.ini"), QSettings::IniFormat);
    const QString boot = directory.filePath("boot");
    QDir().mkpath(boot);
    const auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const QByteArray originalCmdline = "console=tty1 root=PARTUUID=1234-02 rootwait video=HDMI-A-1:1280x720@60 loglevel=7 quiet quiet\n";
    const QByteArray originalConfig = "[pi4]\ngpu_mem=256\ndisable_splash=0\n#OPENHD_DYNAMIC_CONTENT_BEGIN#\ndtoverlay=vc4-fkms-v3d\n";
    writeFile(QDir(boot).filePath("cmdline.txt"), originalCmdline);
    writeFile(QDir(boot).filePath("config.txt"), originalConfig);
    if (!check(OpenHDImageCustomizer::prepareBootSplash(boot).succeeded() &&
               read(QDir(boot).filePath("cmdline.txt")) == originalCmdline &&
               read(QDir(boot).filePath("config.txt")) == originalConfig,
               "An image without bundled splash support was modified")) return false;

    writeFile(QDir(boot).filePath("openhd-boot-splash.version"), "1\n");
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(),
               "Flashing customization did not prepare the supported Pi image")) return false;
    const QByteArray cmdline = read(QDir(boot).filePath("cmdline.txt"));
    const QByteArray config = read(QDir(boot).filePath("config.txt"));
    if (!check(cmdline.contains("root=PARTUUID=1234-02") && cmdline.contains("video=HDMI-A-1:1280x720@60") &&
               cmdline.contains("plymouth.ignore-serial-consoles") && cmdline.contains("console=tty3") &&
               cmdline.contains("systemd.show_status=false") && cmdline.count("quiet") == 1 &&
               !cmdline.contains("console=tty1") && !cmdline.contains("loglevel=7") && cmdline.count('\n') == 1,
               "Pi splash preparation lost root/display settings or retained visible boot output") ||
        !check(config.contains("[all]\n# OpenHD boot splash\ndisable_splash=1\n#OPENHD_DYNAMIC_CONTENT_BEGIN#") &&
               config.contains("gpu_mem=256") && config.contains("dtoverlay=vc4-fkms-v3d"),
               "Firmware splash suppression was not global or dynamic display content was lost")) return false;
    if (!check(OpenHDImageCustomizer::prepareBootSplash(boot).succeeded() &&
               cmdline == read(QDir(boot).filePath("cmdline.txt")) && config == read(QDir(boot).filePath("config.txt")),
               "Repeated Pi boot preparation changed the configuration")) return false;
    QFile::remove(QDir(boot).filePath("cmdline.txt"));
    return check(OpenHDImageCustomizer::prepareBootSplash(boot).error == OpenHDImageCustomizer::Error::WriteBootConfiguration,
                 "Missing boot files on a supported image did not report failure");
}

bool testPiGroundHdmiConfiguration()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("writer.ini"), QSettings::IniFormat);
    const QString boot = directory.filePath("boot");
    QDir().mkpath(boot);
    const QDir files(boot);
    const auto read = [&files](const QString &name) {
        QFile file(files.filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    settings.setValue("sbc", "rpi");
    settings.setValue("platform", "rpi4");
    settings.setValue("bootType", "Ground");
    settings.setValue("displayConnector", 1);
    settings.setValue("displayForceHotplug", true);
    const QByteArray config = "gpu_mem=128\n[pi5]\ndtoverlay=vc4-kms-v3d\n[pi4]\ninclude Legacy.cfg\n";
    const QByteArray cmdline = "root=PARTUUID=1234-02 rootwait video=HDMI-A-1:1280x720@60 "
                               "video=HDMI-A-2:800x600@50 video=HDMI-A-2:640x480@60,rotate=90\n";
    writeFile(files.filePath("config.txt"), config);
    writeFile(files.filePath("Legacy.cfg"), "dtoverlay=vc4-fkms-v3d\n");
    writeFile(files.filePath("cmdline.txt"), cmdline);
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded() &&
               read("config.txt") == config && read("cmdline.txt") == cmdline,
               "Automatic Pi HDMI mode changed boot files"))
        return false;
    settings.setValue("displayForceMode", true);
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(), "Pi FKMS HDMI mode failed"))
        return false;
    QByteArray result = read("config.txt");
    if (!check(result.startsWith(config) && result.contains("hdmi_group:1=1\n") &&
               result.contains("hdmi_mode:1=16\n") && result.contains("hdmi_force_hotplug:1=1\n") &&
               read("cmdline.txt") == cmdline, "Pi FKMS lost boot settings or wrote the wrong HDMI mode"))
        return false;
    settings.setValue("displayRefreshHz", 100);
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded() &&
               read("config.txt").contains("hdmi_mode:1=64\n") &&
               !read("config.txt").contains("hdmi_cvt"),
               "Pi FKMS did not use CTA mode 64 for 1080p100"))
        return false;
    settings.setValue("displayRefreshHz", 60);
    settings.setValue("displayWidth", 1024);
    settings.setValue("displayHeight", 600);
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded() &&
               read("config.txt").contains("hdmi_mode:1=87\n") &&
               read("config.txt").contains("hdmi_cvt:1=1024 600 60 3 0 0 0\n") &&
               read("config.txt").count("hdmi_mode:1=") == 1, "Pi FKMS custom timings were not replaced"))
        return false;

    settings.setValue("platform", "rpi5");
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded(), "Pi KMS HDMI mode failed"))
        return false;
    result = read("cmdline.txt");
    const auto kmsConfig = read("config.txt");
    if (!check(result.contains("video=HDMI-A-2:1024x600M@60D,rotate=90") &&
               result.contains("video=HDMI-A-1:1280x720@60") && result.contains("root=PARTUUID=1234-02") &&
               result.count("video=HDMI-A-2:") == 1 && result.count('\n') == 1 &&
               kmsConfig.startsWith(config) && kmsConfig.count("disable_fw_kms_setup=1") == 1 &&
               !kmsConfig.contains("hdmi_mode:1="), "Pi KMS lost boot settings or duplicated a mode override"))
        return false;
    if (!check(OpenHDImageCustomizer::apply(boot, settings).succeeded() &&
                 read("config.txt") == kmsConfig && read("cmdline.txt") == result,
                 "Repeated Pi KMS customization changed the boot files"))
        return false;
    settings.setValue("displayWidth", 1920);
    settings.setValue("displayHeight", 1080);
    settings.setValue("displayRefreshHz", 100);
    settings.setValue("displayForceHotplug", false);
    return check(OpenHDImageCustomizer::apply(boot, settings).succeeded() &&
                 read("cmdline.txt").contains("video=HDMI-A-2:1920x1080@100,rotate=90") &&
                 OpenHDImageCustomizer::buildSettings(settings).value("display_force_hotplug") == QJsonValue(false),
                 "Pi KMS did not preserve 1080p100 with hotplug disabled");
}

bool testRockchipGroundHdmiConfiguration()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("writer.ini"), QSettings::IniFormat);
    settings.setValue("sbc", "zero3w");
    settings.setValue("platform", "zero3w");
    settings.setValue("bootType", "Ground");
    settings.setValue("displayForceMode", true);
    settings.setValue("displayWidth", 1280);
    settings.setValue("displayHeight", 720);
    settings.setValue("displayRefreshHz", 50);
    settings.setValue("displayConnector", 1);
    settings.setValue("displayForceHotplug", true);
    if (!check(OpenHDImageCustomizer::apply(directory.path(), settings).succeeded(),
               "Zero 3W display settings could not be written to its settings volume"))
        return false;
    QFile provisioned(directory.filePath("openhd/settings.json"));
    if (!check(provisioned.open(QIODevice::ReadOnly), "Zero 3W settings file is missing"))
        return false;
    const auto manual = QJsonDocument::fromJson(provisioned.readAll()).object();
    if (!check(manual.value("display_force_mode").toBool() &&
               manual.value("display_force_hotplug").toBool() &&
               manual.value("display_connector") == "HDMI-A-1" &&
               manual.value("display_width").toInt() == 1280 &&
               manual.value("display_height").toInt() == 720 &&
               manual.value("display_refresh_hz").toInt() == 50,
               "Zero 3W Ground HDMI settings were not serialized"))
        return false;
    settings.setValue("displayForceHotplug", false);
    const auto withoutHotplug = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(withoutHotplug.value("display_force_hotplug") == QJsonValue(false),
               "Zero 3W hotplug off was not sent explicitly"))
        return false;
    settings.setValue("displayForceMode", false);
    const auto automatic = OpenHDImageCustomizer::buildSettings(settings);
    settings.setValue("bootType", "Air");
    settings.setValue("displayForceMode", true);
    const auto air = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(automatic.value("display_force_mode") == QJsonValue(false) &&
                 !automatic.contains("display_force_hotplug") && !air.contains("display_force_mode"),
                 "Zero 3W Automatic or Air leaked manual HDMI settings"))
        return false;
    settings.setValue("bootType", "Ground");
    settings.setValue("displayForceHotplug", true);
    for (const auto board : {"rock-3a", "rock-3b", "rock-3c", "radxa-cm3", "rock-5a", "rock-5b", "radxa-cm5"}) {
        settings.setValue("sbc", board);
        const auto output = OpenHDImageCustomizer::buildSettings(settings);
        const QString expected = (QString(board) == "rock-5a" || QString(board) == "rock-5b")
            ? QStringLiteral("HDMI-A-2") : QStringLiteral("HDMI-A-1");
        if (!check(output.value("display_connector") == expected &&
                   output.value("display_force_hotplug").toBool(),
                   "Incorrect HDMI connector or hotplug for a ROCK board"))
            return false;
    }
    return true;
}

bool testGroundOfflineMapInstall()
{
    QTemporaryDir temporaryDirectory;
    const QString bootPartition = temporaryDirectory.filePath("boot");
    QDir().mkpath(bootPartition);
    const QString source = temporaryDirectory.filePath("field.glidemap");
    const QByteArray package("GLDMAP1\0test", 12);
    if (!writeFile(source, package))
        return check(false, "Could not create temporary offline map");
    QSettings settings(temporaryDirectory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Ground");
    settings.setValue("offlineMapPackagePath", source);
    if (!check(OpenHDImageCustomizer::apply(bootPartition, settings).succeeded(),
               "Ground offline map customization failed")) return false;
    QFile installed(QDir(bootPartition).filePath("openhd/maps/field.glidemap"));
    if (!check(installed.open(QIODevice::ReadOnly) && installed.readAll() == package,
               "Ground offline map was not copied to Config")) return false;
    const QString localSource = temporaryDirectory.filePath("created.mbtiles");
    const QString connection = "ground-vector-fixture";
    bool fixtureReady = false;
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setDatabaseName(localSource);
        if (database.open()) {
            QSqlQuery query(database);
            fixtureReady = query.exec("CREATE TABLE metadata(name TEXT, value TEXT)")
                && query.exec(R"SQL(INSERT INTO metadata VALUES
                    ('format','pbf'),('bounds','7,49,8,50'),('minzoom','0'),('maxzoom','14'),
                    ('json','{"vector_layers":[{"id":"streets"},{"id":"place_labels"}]}'))SQL")
                && query.exec("CREATE TABLE tiles(zoom_level INTEGER, tile_column INTEGER, tile_row INTEGER, tile_data BLOB)")
                && query.exec("INSERT INTO tiles VALUES(0,0,0,X'1a00')");
        }
    }
    QSqlDatabase::removeDatabase(connection);
    if (!check(fixtureReady, "Could not create vector pack fixture")) return false;
    settings.setValue("offlineMapCreatorPackagePath", localSource);
    const QString localBoot = temporaryDirectory.filePath("local-boot");
    QDir().mkpath(localBoot);
    if (!check(OpenHDImageCustomizer::apply(localBoot, settings).succeeded() &&
               isShortbreadVectorPack(QDir(localBoot).filePath("openhd/maps/created.mbtiles")) &&
               !QFile::exists(QDir(localBoot).filePath("openhd/maps/field.glidemap")),
               "The map selected in the Offline maps tab did not reach the Ground image")) return false;
    settings.setValue("bootType", "Air");
    const QString airPartition = temporaryDirectory.filePath("air-boot");
    QDir().mkpath(airPartition);
    return check(OpenHDImageCustomizer::apply(airPartition, settings).succeeded(),
                 "Air customization failed with a ground map selected") &&
           check(!QDir(QDir(airPartition).filePath("openhd/maps")).exists(),
                 "Offline map was copied to an aircraft image");
}

bool testInvalidCertificateRejected()
{
    QTemporaryDir temporaryDirectory;
    const QString bootPartition = temporaryDirectory.filePath("boot");
    QDir().mkpath(bootPartition);
    const QString certificate = temporaryDirectory.filePath("invalid.ohdcert");
    writeFile(certificate, "version=invalid\n");

    QSettings settings(temporaryDirectory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("premiumCertificatePath", certificate);
    const OpenHDImageCustomizer::Result result = OpenHDImageCustomizer::apply(bootPartition, settings);

    return check(result.error == OpenHDImageCustomizer::Error::InvalidCertificate,
                 "Invalid premium certificate was not rejected") &&
           check(!QFile::exists(QDir(bootPartition).filePath("openhd/premium_certificate.ohdcert")),
                 "Invalid premium certificate was installed");
}

bool testStorageSelection()
{
    QTemporaryDir temporaryDirectory;
    const QString settingsVolume = temporaryDirectory.filePath("settings-volume");
    const QString updateVolume = temporaryDirectory.filePath("update-volume");
    QDir().mkpath(QDir(settingsVolume).filePath("openhd"));
    QDir().mkpath(updateVolume);
    writeFile(QDir(settingsVolume).filePath("openhd/settings.json"), "{}");
    writeFile(QDir(updateVolume).filePath("config.txt"), "# OpenHD\n");

    QString selected = OpenHDStorageSelector::selectBestMountPoint({updateVolume, settingsVolume});
    if (!check(selected == settingsVolume, "settings.json volume was not preferred"))
        return false;

    writeFile(QDir(updateVolume).filePath("release.ohd"), "update");
    selected = OpenHDStorageSelector::selectBestMountPoint({settingsVolume, updateVolume});
    if (!check(selected == updateVolume, ".ohd plus config.txt volume was not preferred"))
        return false;
    QFile::remove(QDir(updateVolume).filePath("release.ohd"));
    writeFile(QDir(updateVolume).filePath("release.ohd_base"), "full update");
    selected = OpenHDStorageSelector::selectBestMountPoint({settingsVolume, updateVolume});
    return check(selected == updateVolume, ".ohd_base update volume was not preferred") &&
           check(OpenHDStorageSelector::selectBestMountPoint({temporaryDirectory.filePath("missing")}).isEmpty(),
                 "Missing mount point was selected");
}

bool testPlatformFileOperations()
{
    QTemporaryDir temporaryDirectory;
    const QString imagePath = temporaryDirectory.filePath("scratch.img");
    if (!writeFile(imagePath, QByteArray(4096, '\0')))
        return check(false, "Could not create scratch image");

    std::unique_ptr<FileOperations> file = FileOperations::create();
    if (!check(file->openDevice(imagePath, true) == FileError::Success,
               "Could not exclusively open scratch image"))
        return false;

    std::unique_ptr<FileOperations> competingFile = FileOperations::create();
    if (!check(competingFile->openDevice(imagePath, true) == FileError::Busy,
               "Exclusive open did not reject a competing writer"))
        return false;

    const QByteArray payload("OpenHD file operations");
    std::size_t bytesWritten = 0;
    if (!check(file->writeSequential(reinterpret_cast<const quint8 *>(payload.constData()),
                                     static_cast<std::size_t>(payload.size()), bytesWritten) == FileError::Success,
               "Sequential write failed") ||
        !check(bytesWritten == static_cast<std::size_t>(payload.size()), "Sequential write was partial") ||
        !check(file->position() == static_cast<quint64>(payload.size()), "Write position is incorrect") ||
        !check(file->flush() == FileError::Success, "Flush failed"))
        return false;

    quint64 imageSize = 0;
    if (!check(file->size(imageSize) == FileError::Success && imageSize == 4096,
               "Native size detection failed") ||
        !check(file->seek(0) == FileError::Success, "Seek failed"))
        return false;

    QByteArray readBack(payload.size(), '\0');
    std::size_t bytesRead = 0;
    if (!check(file->readSequential(reinterpret_cast<quint8 *>(readBack.data()),
                                    static_cast<std::size_t>(readBack.size()), bytesRead) == FileError::Success,
               "Sequential read failed") ||
        !check(bytesRead == static_cast<std::size_t>(payload.size()) && readBack == payload,
               "Read-back verification failed"))
        return false;

    file->cancel();
    bytesWritten = 0;
    if (!check(file->writeSequential(reinterpret_cast<const quint8 *>(payload.constData()),
                                     static_cast<std::size_t>(payload.size()), bytesWritten) == FileError::Cancelled,
               "Cancellation did not stop a write"))
        return false;

    file->resetCancellation();
    return check(file->close() == FileError::Success, "Close failed") &&
           check(!file->isOpen(), "File remained open after close");
}

bool testRingBufferFlowAndBackpressure()
{
    RingBuffer buffer(2, 8);
    quint8 *firstWrite = buffer.acquireWriteSlot(0);
    if (!check(firstWrite != nullptr, "Could not acquire first ring-buffer write slot"))
        return false;
    memcpy(firstWrite, "first", 5);
    if (!check(buffer.commitWrite(5), "Could not commit first ring-buffer slot"))
        return false;

    quint8 *secondWrite = buffer.acquireWriteSlot(0);
    if (!check(secondWrite != nullptr, "Could not acquire second ring-buffer write slot"))
        return false;
    memcpy(secondWrite, "second", 6);
    if (!check(buffer.commitWrite(6), "Could not commit second ring-buffer slot") ||
        !check(buffer.acquireWriteSlot(1) == nullptr, "Full ring buffer did not apply backpressure"))
        return false;

    std::size_t bytesRead = 0;
    const quint8 *firstRead = buffer.acquireReadSlot(bytesRead, 0);
    if (!check(firstRead != nullptr && bytesRead == 5 && memcmp(firstRead, "first", 5) == 0,
               "First ring-buffer slot was corrupted") ||
        !check(buffer.releaseReadSlot(), "Could not release first ring-buffer slot"))
        return false;

    const quint8 *secondRead = buffer.acquireReadSlot(bytesRead, 0);
    if (!check(secondRead != nullptr && bytesRead == 6 && memcmp(secondRead, "second", 6) == 0,
               "Second ring-buffer slot was corrupted") ||
        !check(buffer.releaseReadSlot(), "Could not release second ring-buffer slot") ||
        !check(buffer.pendingSlots() == 0, "Ring buffer did not drain"))
        return false;

    buffer.cancel();
    return check(buffer.acquireReadSlot(bytesRead, 0) == nullptr, "Cancelled ring buffer still allowed reads") &&
           check(buffer.reset(), "Drained ring buffer could not be reset") &&
           check(!buffer.isCancelled(), "Ring-buffer cancellation was not reset");
}

bool testBlockBatching()
{
    QByteArray output;
    QList<int> writeSizes;
    BlockBatcher batcher(8, [&](const quint8 *data, std::size_t size) {
        output.append(reinterpret_cast<const char *>(data), static_cast<int>(size));
        writeSizes.append(static_cast<int>(size));
        return true;
    });

    const QByteArray first("abc");
    const QByteArray second("defghijkl");
    if (!check(batcher.append(reinterpret_cast<const quint8 *>(first.constData()), first.size()),
               "Could not append first archive block") ||
        !check(batcher.append(reinterpret_cast<const quint8 *>(second.constData()), second.size()),
               "Could not append second archive block") ||
        !check(writeSizes == QList<int>({8}), "Block batcher emitted an unexpected full batch") ||
        !check(batcher.pendingBytes() == 4, "Block batcher retained the wrong byte count") ||
        !check(batcher.flush(), "Could not flush final partial batch"))
        return false;

    return check(output == first + second, "Block batching changed the byte stream") &&
           check(writeSizes == QList<int>({8, 4}), "Block batching emitted incorrect write sizes");
}

bool testWriteProgressWatchdog()
{
    WriteProgressWatchdog::Configuration configuration;
    configuration.warningAfterMs = 10;
    configuration.recoverAfterMs = 20;
    configuration.hardTimeoutAfterMs = 40;
    WriteProgressWatchdog watchdog(configuration);

    WriteProgressWatchdog::Snapshot snapshot;
    watchdog.start(100, snapshot);
    snapshot.deviceOperationActive = true;
    if (!check(watchdog.observe(101, snapshot) == WriteProgressWatchdog::Action::None,
               "Watchdog treated operation start as a stall") ||
        !check(watchdog.observe(111, snapshot) == WriteProgressWatchdog::Action::Warn,
               "Watchdog did not warn about a stalled write") ||
        !check(watchdog.observe(121, snapshot) == WriteProgressWatchdog::Action::RequestRecovery,
               "Watchdog did not request write recovery") ||
        !check(watchdog.observe(141, snapshot) == WriteProgressWatchdog::Action::HardTimeout,
               "Watchdog did not report the hard timeout"))
        return false;

    snapshot.deviceOperationActive = false;
    if (!check(watchdog.observe(142, snapshot) == WriteProgressWatchdog::Action::None,
               "Inactive device operation remained stalled"))
        return false;
    snapshot.written = 1024;
    snapshot.deviceOperationActive = true;
    return check(watchdog.observe(143, snapshot) == WriteProgressWatchdog::Action::None,
                 "Fresh write progress did not reset the watchdog");
}

bool testCurlRetryPolicy()
{
    CurlRetryPolicy policy(8);
    if (!check(policy.next(CURLE_COULDNT_CONNECT, false) ==
                   CurlRetryPolicy::Action::RetryWithIPv4,
               "Initial connection failure did not trigger IPv4 fallback") ||
        !check(policy.next(CURLE_SSL_CONNECT_ERROR, false) ==
                   CurlRetryPolicy::Action::RetryWithHttp11,
               "TLS failure did not trigger HTTP/1.1 fallback") ||
        !check(policy.next(CURLE_PARTIAL_FILE, true) == CurlRetryPolicy::Action::Retry,
               "Partial transfer was not resumable") ||
        !check(policy.next(CURLE_RECV_ERROR, false) == CurlRetryPolicy::Action::Stop,
               "Receive error without progress was retried"))
        return false;

    CurlRetryPolicy boundedPolicy(2);
    if (!check(boundedPolicy.next(CURLE_PARTIAL_FILE, true) == CurlRetryPolicy::Action::Retry,
                 "First bounded retry was rejected") ||
        !check(boundedPolicy.next(CURLE_PARTIAL_FILE, true) == CurlRetryPolicy::Action::Retry,
               "Second bounded retry was rejected"))
        return false;
    if (!check(boundedPolicy.next(CURLE_PARTIAL_FILE, true) == CurlRetryPolicy::Action::Stop,
               "Retry limit was not enforced"))
        return false;

    CurlRetryPolicy http2Policy;
    return check(http2Policy.next(CURLE_HTTP2_STREAM, false) == CurlRetryPolicy::Action::Retry,
                 "First HTTP/2 stream retry was rejected") &&
           check(http2Policy.next(CURLE_HTTP2_STREAM, false) == CurlRetryPolicy::Action::Retry,
                 "Second HTTP/2 stream retry was rejected") &&
           check(http2Policy.next(CURLE_HTTP2_STREAM, false) ==
                     CurlRetryPolicy::Action::RetryWithHttp11,
                 "Repeated HTTP/2 stream errors did not fall back to HTTP/1.1");
}

bool testArchivePathValidation()
{
    QString normalized;
    QString error;
    if (!check(ArchivePathValidator::normalizeRelativePath(
                   QStringLiteral("openhd/config/settings.json"), normalized, &error),
               "Valid archive path was rejected") ||
        !check(normalized == QStringLiteral("openhd/config/settings.json"),
               "Valid archive path changed unexpectedly"))
        return false;

    const QStringList unsafePaths = {
        QStringLiteral("../outside"), QStringLiteral("openhd/../../outside"),
        QStringLiteral("/absolute/path"), QStringLiteral("C:\\absolute\\path"),
        QStringLiteral("\\\\server\\share\\file")
    };
    for (const QString &path : unsafePaths)
    {
        if (!check(!ArchivePathValidator::normalizeRelativePath(path, normalized, &error),
                   QStringLiteral("Unsafe archive path was accepted: %1").arg(path)))
            return false;
    }
    return true;
}

bool testDriveSafetyPolicy()
{
    DriveCandidate candidate;
    candidate.device = QStringLiteral("\\\\.\\PHYSICALDRIVE7");
    candidate.description = QStringLiteral("Trusted") + QChar(0x202e) + QStringLiteral("USB");
    candidate.busType = QStringLiteral("SCSI");
    candidate.enumerator = QStringLiteral("UASPSTOR");
    candidate.size = 32000000000ULL;
    candidate.removable = true;
    candidate.uas = true;
    candidate.scsi = true;
    SafeDrive drive = DriveSafetyPolicy::evaluate(candidate);
    if (!check(drive.displayable, "Removable UASP drive was hidden") ||
        !check(drive.usb && !drive.scsi, "UASP drive was not classified as USB") ||
        !check(!drive.description.contains(QChar(0x202e)),
               "Bidirectional control remained in drive description"))
        return false;

    candidate.mountpoints = QStringList() << QStringLiteral("C:\\");
    drive = DriveSafetyPolicy::evaluate(candidate);
    if (!check(drive.system, "Windows system mount was not protected"))
        return false;

    candidate.mountpoints.clear();
    candidate.virtualDevice = true;
    candidate.removable = false;
    drive = DriveSafetyPolicy::evaluate(candidate);
    return check(!drive.displayable, "Non-removable virtual disk was exposed as a target");
}

bool testSizedRecordingCard()
{
    constexpr quint64 mib = 1024 * 1024;
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("recording-card.img"));
    QFile image(path);
    if (!check(image.open(QIODevice::ReadWrite) && image.resize(256 * mib),
               "Could not create recording-card fixture"))
        return false;
    image.close();

    DiskFormatter formatter;
    if (!check(formatter.formatFat32(path, "RECORDINGS", 96 * mib) == DiskFormatError::Success,
               "Could not format the chosen recording extent") ||
        !check(formatter.formatFat32(path, "RECORDINGS", 256 * mib) == DiskFormatError::InvalidSize,
               "Accepted an extent that exceeded the device") ||
        !check(image.open(QIODevice::ReadOnly), "Could not reopen the recording card"))
        return false;
    const auto mbr = image.read(512);
    image.seek(4 * mib);
    const auto boot = image.read(512);
    return check(mbr.size() == 512 && boot.size() == 512 &&
                     qFromLittleEndian<quint32>(mbr.constData() + 458) == 96 * mib / 512 &&
                     qFromLittleEndian<quint32>(boot.constData() + 32) == 96 * mib / 512 &&
                     boot.mid(71, 11) == "RECORDINGS " && image.size() == 256 * mib,
                 "Recording FAT32 extent, label or target capacity differs from the requested layout");
}

bool testDiskFormatter()
{
    QTemporaryDir temporaryDirectory;
    const QString path = temporaryDirectory.filePath(QStringLiteral("fat32.img"));
    QFile image(path);
    const qint64 imageSize = 64LL * 1024 * 1024;
    if (!check(image.open(QIODevice::ReadWrite) && image.resize(imageSize),
               "Could not create FAT32 formatter scratch image"))
        return false;
    image.close();

    DiskFormatter formatter;
    if (!check(formatter.formatFat32(path, QByteArray("OPENHD")) ==
                   DiskFormatError::Success,
               "Native FAT32 formatter failed"))
        return false;

    if (!check(image.open(QIODevice::ReadOnly), "Could not inspect formatted image"))
        return false;
    const QByteArray mbr = image.read(512);
    image.seek(8192LL * 512);
    const QByteArray boot = image.read(512);
    const QByteArray fsInfo = image.read(512);
    image.seek((8192LL + 6) * 512);
    const QByteArray backupBoot = image.read(512);
    image.seek((8192LL + 32) * 512);
    const QByteArray fatStart = image.read(12);
    if (!check(mbr.size() == 512 && boot.size() == 512 && fsInfo.size() == 512,
               "Formatted image metadata was truncated"))
        return false;

    const quint32 firstLba = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(mbr.constData() + 454));
    const quint32 hiddenSectors = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(boot.constData() + 28));
    const quint32 fsInfoLead = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(fsInfo.constData()));
    const quint32 firstFatEntry = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(fatStart.constData()));
    const quint32 diskSignature = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(mbr.constData() + 440));
    return check(diskSignature != 0, "Formatter omitted the 32-bit NT disk signature") &&
           check(static_cast<uchar>(mbr.at(450)) == 0x0C,
                 "Formatter produced the wrong MBR partition type") &&
           check(firstLba == 8192, "Formatter produced the wrong partition offset") &&
           check(static_cast<uchar>(mbr.at(510)) == 0x55 &&
                     static_cast<uchar>(mbr.at(511)) == 0xAA,
                 "Formatter omitted the MBR signature") &&
           check(hiddenSectors == 8192, "FAT32 hidden-sector field is incorrect") &&
           check(boot.mid(71, 11) == QByteArray("OPENHD     "),
                 "FAT32 volume label is incorrect") &&
           check(fsInfoLead == 0x41615252, "FAT32 FSInfo signature is incorrect") &&
           check(firstFatEntry == 0x0FFFFFF8, "FAT32 reserved entries are incorrect") &&
           check(boot == backupBoot, "FAT32 backup boot sector differs from primary") &&
           check(image.size() == imageSize, "Formatting changed the target size");
}



class RejectStorageWrites final : public FileOperations
{
public:
    explicit RejectStorageWrites(FileOperations &file) : inner(file) {}
    FileError openDevice(const QString &p, bool e) override { return inner.openDevice(p, e); }
    FileError adoptNativeHandle(qintptr h, bool o, bool e) override { return inner.adoptNativeHandle(h, o, e); }
    FileError close() override { return FileError::Success; }
    bool isOpen() const override { return inner.isOpen(); }
    qintptr nativeHandle() const override { return inner.nativeHandle(); }
    FileError writeSequential(const quint8 *, std::size_t, std::size_t &n) override { n = 0; return FileError::IoError; }
    FileError readSequential(quint8 *p, std::size_t s, std::size_t &n) override { return inner.readSequential(p, s, n); }
    FileError seek(quint64 n) override { return inner.seek(n); }
    quint64 position() const override { return inner.position(); }
    FileError size(quint64 &n) const override { return inner.size(n); }
    FileError flush() override { return inner.flush(); }
    void cancel() override { inner.cancel(); }
    void resetCancellation() override { inner.resetCancellation(); }
private:
    FileOperations &inner;
};

bool testOfflineStorageProvisioning(bool gpt)
{
    QTemporaryDir temporary;
    const QString path = temporary.filePath("storage.img");
    const quint64 imageSize = 64ULL * 1024 * 1024;
    const quint64 targetSize = 160ULL * 1024 * 1024;
    QFile disk(path);
    if (!check(disk.open(QIODevice::ReadWrite) && disk.resize(gpt ? imageSize - 33 * 512 : imageSize), "Cannot create storage fixture")) return false;
    disk.close();
    if (!check(DiskFormatter().formatFat32(path, "OPENHD") == DiskFormatError::Success, "Cannot format config fixture")) return false;
    disk.open(QIODevice::ReadWrite);
    QByteArray block = disk.read(1024 * 1024);
    disk.seek(8192 * 512);
    const QByteArray configBefore = disk.read(65536);
    disk.resize(targetSize);
    disk.close();
    const auto put32 = [](char *p, quint32 n) { qToLittleEndian<quint32>(n, reinterpret_cast<uchar *>(p)); };
    const auto put64 = [](char *p, quint64 n) { qToLittleEndian<quint64>(n, reinterpret_cast<uchar *>(p)); };
    if (gpt) {
        std::memset(block.data() + 446, 0, 64);
        block[450] = char(0xee);
        put32(block.data() + 454, 1);
        put32(block.data() + 458, quint32(imageSize / 512 - 1));
        char *hdr = block.data() + 512;
        std::memset(hdr, 0, 512 + 128 * 128);
        std::memcpy(hdr, "EFI PART", 8);
        put32(hdr + 8, 0x10000); put32(hdr + 12, 92);
        put64(hdr + 24, 1); put64(hdr + 32, imageSize / 512 - 1);
        put64(hdr + 40, 34); put64(hdr + 48, imageSize / 512 - 34);
        put64(hdr + 72, 2); put32(hdr + 80, 128); put32(hdr + 84, 128);
        char *entry = block.data() + 1024;
        const auto guid = QByteArray::fromHex("a2a0d0ebe5b9334487c068b6b72699c7");
        std::memcpy(entry, guid.constData(), 16);
        std::memcpy(entry + 16, guid.constData(), 16);
        put64(entry + 32, 8192); put64(entry + 40, imageSize / 512 - 34);
        put32(hdr + 88, openhd_provisioning::crc32(entry, 128 * 128));
        put32(hdr + 16, openhd_provisioning::crc32(hdr, 92));
    }
    auto file = FileOperations::create();
    if (!check(file->openDevice(path, true) == FileError::Success, "Cannot open storage fixture")) return false;
    QString error;
    const QByteArray originalBlock = block;
    RejectStorageWrites previewFile(*file);
    QStringList previewPlan;
    file->seek(1024 * 1024); // A verification cursor may be anywhere in the image.
    if (!check(DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), previewFile,
                imageSize, targetSize, &error, &previewPlan, true) && block == originalBlock &&
                previewPlan.join(" ").contains("RECORDINGS"),
               "Read-only partition preview wrote data, changed metadata, or omitted recordings")) return false;
    const quint64 manualRecordingsBytes = 64ULL * 1024 * 1024;
    QByteArray manualBlock = originalBlock;
    QStringList manualPlan;
    if (!check(DiskFormatter::prepareOpenHDStorage(manualBlock.data(), manualBlock.size(), previewFile,
                imageSize, targetSize, &error, &manualPlan, true, manualRecordingsBytes) &&
                manualBlock == originalBlock && manualPlan.join(" ").contains("0.06 GiB"),
               "Manual partition preview did not preserve the image block or requested size")) return false;
    if (gpt) {
        // Pico images reserve the final GPT slot before formatting it, and
        // their U-Boot environment supplies the kernel's partition sizes.
        QByteArray pico = originalBlock;
        char *header = pico.data() + 512;
        char *entry = pico.data() + 1024 + 128;
        std::memcpy(entry, pico.constData() + 1024, 32);
        const quint64 start = imageSize / 512;
        const quint64 picoImageSize = 96ULL * 1024 * 1024;
        put64(entry + 32, start);
        put64(entry + 40, start + 16 * 2048 - 1);
        const QString name = QStringLiteral("RECORDINGS");
        for (int i = 0; i < name.size(); ++i)
            qToLittleEndian<quint16>(name[i].unicode(), entry + 56 + i * 2);
        put64(header + 32, picoImageSize / 512 - 1);
        put64(header + 48, picoImageSize / 512 - 34);
        put32(header + 88, openhd_provisioning::crc32(pico.constData() + 1024, 128 * 128));
        put32(header + 16, 0);
        put32(header + 16, openhd_provisioning::crc32(header, 92));
        constexpr int environmentOffset = 17 * 1024;
        constexpr int environmentSize = 15 * 1024 - 4;
        char *environment = pico.data() + environmentOffset;
        const char vars[] = "blkdevparts=mmcblk1:64M(reserved),-(RECORDINGS)\0bootdelay=0\0";
        std::memcpy(environment + 4, vars, sizeof(vars));
        put32(environment, openhd_provisioning::crc32(environment + 4, environmentSize));
        const QByteArray untouched = pico;
        QStringList plan;
        if (!check(DiskFormatter::prepareOpenHDStorage(pico.data(), pico.size(), previewFile,
                   picoImageSize, targetSize, &error, &plan, true, manualRecordingsBytes) && pico == untouched &&
                   plan.join(" ").contains("Expand partition 2 - RECORDINGS"),
                   "Pico preview did not plan to reuse the boot-defined slot: " + error)) return false;
        if (!check(DiskFormatter::prepareOpenHDStorage(pico.data(), pico.size(), *file,
                   picoImageSize, targetSize, &error, nullptr, false, manualRecordingsBytes),
                   "Could not apply the Pico recordings size: " + error)) return false;
        const QByteArray saved = pico.mid(environmentOffset + 4, environmentSize);
        if (!check(saved.startsWith("blkdevparts=mmcblk1:64M(reserved),0x4000000(RECORDINGS)") &&
                   saved.contains("bootdelay=0") &&
                   qFromLittleEndian<quint32>(pico.constData() + environmentOffset) ==
                       openhd_provisioning::crc32(saved.constData(), saved.size()) &&
                   qFromLittleEndian<quint64>(pico.constData() + 1024 + 128 + 40) == start + manualRecordingsBytes / 512 - 1,
                   "Pico boot environment and GPT did not retain the same recordings size")) return false;
    }
    // Invalid layouts must fail before touching the buffered partition table.
    if (gpt) {
        block[1024] = char(block[1024] ^ 1);
        const QByteArray corrupt = block;
        if (!check(!DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), *file, imageSize, targetSize, &error) && block == corrupt,
                   "Invalid GPT was accepted or modified")) return false;
        block = originalBlock;
    } else {
        std::memcpy(block.data() + 462, block.data() + 446, 16);
        const QByteArray overlap = block;
        if (!check(!DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), *file, imageSize, targetSize, &error) && block == overlap,
                   "Overlapping MBR was accepted or modified")) return false;
        block = originalBlock;
    }
    if (!check(DiskFormatter::prepareOpenHDStorage(manualBlock.data(), manualBlock.size(), *file,
                imageSize, targetSize, &error, nullptr, false, manualRecordingsBytes),
               "Manual recordings partitioning failed: " + error)) return false;
    const char *manualEntry = manualBlock.constData() + (gpt ? 1024 + 128 : 462);
    const quint64 manualStart = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(manualEntry + 32)) :
                                     qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(manualEntry + 8));
    const quint64 manualEnd = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(manualEntry + 40)) :
                                   manualStart + qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(manualEntry + 12)) - 1;
    if (!check(manualEnd - manualStart + 1 == manualRecordingsBytes / 512,
               "Manual recordings partition did not use the requested size")) return false;
    block = originalBlock;
    RejectStorageWrites broken(*file);
    if (!check(!DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), broken, imageSize, targetSize, &error) && block == originalBlock,
               "Failed formatting published a partition table")) return false;
    if (!check(DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), *file, imageSize, targetSize, &error),
               "Offline storage provisioning failed: " + error)) return false;
    const char *entry = block.constData() + (gpt ? 1024 + 128 : 462);
    const quint64 start = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(entry + 32)) :
                               qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(entry + 8));
    const quint64 end = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(entry + 40)) :
                             start + qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(entry + 12)) - 1;
    if (!check(start == imageSize / 512 && end == targetSize / 512 - (gpt ? 34 : 1), "Wrong recording partition bounds") ||
        !check(block.mid(gpt ? 1024 : 446, gpt ? 128 : 16) == originalBlock.mid(gpt ? 1024 : 446, gpt ? 128 : 16),
               "Provisioning changed config partition geometry")) return false;
    file->seek(start * 512);
    QByteArray boot(512, 0); std::size_t read = 0;
    file->readSequential(reinterpret_cast<quint8 *>(boot.data()), 512, read);
    if (!check(boot.mid(71, 11) == "RECORDINGS " &&
               qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(boot.constData() + 28)) == start,
               "Recording filesystem label or hidden sectors incorrect")) return false;
    if (gpt) {
        file->seek(targetSize - 512);
        QByteArray backup(512, 0);
        file->readSequential(reinterpret_cast<quint8 *>(backup.data()), 512, read);
        if (!check(backup.left(8) == "EFI PART" && backup.mid(88, 4) == block.mid(512 + 88, 4),
                   "GPT backup omitted modified entry CRC")) return false;
        QByteArray primary = block.mid(512, 92);
        const quint32 crc = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(primary.constData() + 16));
        std::memset(primary.data() + 16, 0, 4);
        if (!check(openhd_provisioning::crc32(primary.data(), primary.size()) == crc, "Bad primary GPT CRC")) return false;
    }
    // Existing fully sized recordings must be preserved on a repeated call.
    const QByteArray finished = block;
    if (!check(DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), *file, targetSize, targetSize, &error) && block == finished,
               "Already provisioned storage was changed")) return false;
    std::size_t written = 0;
    file->seek(0); file->writeSequential(reinterpret_cast<const quint8 *>(block.constData()), block.size(), written);
    file->flush(); file->close();
    disk.open(QIODevice::ReadOnly); disk.seek(8192 * 512);
    if (!check(disk.read(65536) == configBefore, "Provisioning overwrote config filesystem")) return false;
    disk.close();
    const QString exportDirectory = qEnvironmentVariable("OPENHD_STORAGE_TEST_OUTPUT");
    if (!exportDirectory.isEmpty()) {
        QDir().mkpath(exportDirectory);
        const QString exported = QDir(exportDirectory).filePath(gpt ? "gpt.img" : "mbr.img");
        QFile exporter(path);
        if (!check(exporter.copy(exported), "Could not export storage verification fixture: " + exporter.errorString() + " to " + exported)) return false;
    }
    // Growing an existing recording volume must keep its start and config data.
    const quint64 largerSize = targetSize + 64ULL * 1024 * 1024;
    disk.open(QIODevice::ReadWrite); disk.resize(largerSize); disk.close();
    file->openDevice(path, true);
    QByteArray grown = finished;
    if (!check(DiskFormatter::prepareOpenHDStorage(grown.data(), grown.size(), *file, targetSize, largerSize, &error),
               "Could not grow existing recording storage: " + error)) return false;
    const char *grownEntry = grown.constData() + (gpt ? 1024 + 128 : 462);
    const quint64 grownStart = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(grownEntry + 32)) :
                                    qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(grownEntry + 8));
    const quint64 grownEnd = gpt ? qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(grownEntry + 40)) :
                                  grownStart + qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(grownEntry + 12)) - 1;
    if (!check(grownStart == start && grownEnd == largerSize / 512 - (gpt ? 34 : 1),
               "Existing recording growth moved the partition start or used the wrong end")) return false;
    file->close();
    disk.open(QIODevice::ReadOnly); disk.seek(8192 * 512);
    if (!check(disk.read(65536) == configBefore, "Recording growth changed configuration data")) return false;
    disk.close();
    // An arbitrary FAT image must never acquire OpenHD recordings storage.
    disk.open(QIODevice::ReadWrite); disk.seek(8192LL * 512 + 71); disk.write("OTHER      ", 11); disk.close();
    file->openDevice(path, true);
    block = originalBlock;
    if (!check(DiskFormatter::prepareOpenHDStorage(block.data(), block.size(), *file, imageSize, targetSize, &error) && block == originalBlock,
               "An unrelated image was provisioned")) return false;
    file->close();
    return true;
}

bool testExternalImagePartitionPreview()
{
    const QString imagePath = qEnvironmentVariable("OPENHD_STORAGE_TEST_IMAGE");
    if (imagePath.isEmpty())
        return true;

    class ReadOnlyImage final : public FileOperations
    {
    public:
        explicit ReadOnlyImage(const QString &path) : image(path) { image.open(QIODevice::ReadOnly); }
        FileError openDevice(const QString &, bool) override { return FileError::AccessDenied; }
        FileError adoptNativeHandle(qintptr, bool, bool) override { return FileError::AccessDenied; }
        FileError close() override { image.close(); return FileError::Success; }
        bool isOpen() const override { return image.isOpen(); }
        qintptr nativeHandle() const override { return -1; }
        FileError writeSequential(const quint8 *, std::size_t, std::size_t &count) override { count = 0; return FileError::AccessDenied; }
        FileError readSequential(quint8 *data, std::size_t size, std::size_t &count) override {
            const qint64 n = image.read(reinterpret_cast<char *>(data), qint64(size));
            count = n < 0 ? 0 : std::size_t(n);
            return n < 0 ? FileError::IoError : FileError::Success;
        }
        FileError seek(quint64 position) override { return image.seek(qint64(position)) ? FileError::Success : FileError::IoError; }
        quint64 position() const override { return quint64(image.pos()); }
        FileError size(quint64 &count) const override { count = quint64(image.size()); return FileError::Success; }
        FileError flush() override { return FileError::AccessDenied; }
        void cancel() override {}
        void resetCancellation() override {}
        // Exposed only to this fixture for reading the source's first block.
        QFile image;
    } image(imagePath);

    if (!check(image.isOpen(), "Cannot open OPENHD_STORAGE_TEST_IMAGE read-only")) return false;
    QByteArray first = image.image.read(1024 * 1024);
    const QByteArray original = first;
    const quint64 imageSize = quint64(image.image.size());
    const QString targetPath = qEnvironmentVariable("OPENHD_STORAGE_TEST_TARGET");
    quint64 targetSize = 61504880640ULL; // The SanDisk's known capacity; this path is read-only preview only.
    if (!targetPath.isEmpty()) {
        QFile targetInfo(targetPath);
        if (!check(targetInfo.open(QIODevice::ReadOnly), "Cannot open OPENHD_STORAGE_TEST_TARGET read-only")) return false;
        targetSize = quint64(targetInfo.size());
        targetInfo.close();
    }
    const quint64 recordingsSize = qEnvironmentVariable("OPENHD_STORAGE_TEST_RECORDINGS_BYTES").toULongLong();
    QStringList plan;
    QString error;
    const bool ok = DiskFormatter::prepareOpenHDStorage(first.data(), first.size(), image,
        imageSize, targetSize, &error, &plan, true, recordingsSize);
    const QRegularExpression recordingRange(QStringLiteral("RECORDINGS \\(FAT32\\): [0-9.]+ GiB, sectors (\\d+)-(\\d+)"));
    const auto recordings = recordingRange.match(plan.join("\n"));
    if (!check(ok, "Selected image partition preview failed: " + error) ||
        !check(first == original, "Selected image preview modified the source image") ||
        !check(recordings.hasMatch(), "Selected image preview omitted recordings storage"))
        return false;

    // Optional full image-stream and finalization test against a sparse file.
    // No physical disk is opened; callers must explicitly provide the target.
    if (recordingsSize) {
        const quint64 start = recordings.captured(1).toULongLong();
        const quint64 end = recordings.captured(2).toULongLong();
        if (!check((end - start + 1) * 512 == recordingsSize,
                   "Selected image preview used the wrong recordings size")) return false;
    }
    if (targetPath.isEmpty()) return true;
    std::unique_ptr<FileOperations> target = FileOperations::create();
    if (!check(target->openDevice(targetPath, false) == FileError::Success,
               "Cannot open sparse test target through FileOperations")) return false;
    if (!check(image.image.seek(1024 * 1024) && target->seek(1024 * 1024) == FileError::Success,
               "Cannot seek for image stream simulation")) return false;
    QByteArray chunk(1024 * 1024, 0);
    while (true) {
        const qint64 n = image.image.read(chunk.data(), chunk.size());
        if (n == 0) break;
        if (!check(n > 0, "Could not read selected image during stream simulation")) return false;
        std::size_t written = 0;
        const FileError writeError = target->writeSequential(
            reinterpret_cast<const quint8 *>(chunk.constData()), std::size_t(n), written);
        if (!check(writeError == FileError::Success && written == std::size_t(n),
                   "Could not stream image into sparse test target: " +
                       fileErrorMessage(writeError) + " " + target->lastErrorDetail() +
                       QStringLiteral(" bytes=%1/%2").arg(written).arg(n)))
            return false;
    }
    if (!check(target->flush() == FileError::Success, "Could not flush simulated image body")) return false;
    QByteArray committed = original;
    if (!check(DiskFormatter::prepareOpenHDStorage(committed.data(), committed.size(), *target,
                 imageSize, targetSize, &error, nullptr, false, recordingsSize), "Full image provisioning failed: " + error))
        return false;
    // prepareOpenHDStorage publishes both GPT copies as part of the same
    // operation once the recordings filesystem has been verified.
    std::size_t written = 0;
    if (!check(target->seek(0) == FileError::Success &&
               target->writeSequential(reinterpret_cast<const quint8 *>(committed.constData()),
                                       std::size_t(committed.size()), written) == FileError::Success &&
               written == std::size_t(committed.size()) && target->flush() == FileError::Success,
               "Could not commit simulated image partition map")) return false;
    QByteArray readback(committed.size(), 0);
    std::size_t read = 0;
    if (!check(target->seek(0) == FileError::Success &&
               target->readSequential(reinterpret_cast<quint8 *>(readback.data()),
                                      std::size_t(readback.size()), read) == FileError::Success &&
               read == std::size_t(readback.size()) && readback == committed,
               "Simulated image partition map readback failed")) return false;
    QByteArray recordingsBoot(512, 0);
    const quint64 recordingsStart = recordings.captured(1).toULongLong() * 512;
    if (!check(target->seek(recordingsStart) == FileError::Success &&
               target->readSequential(reinterpret_cast<quint8 *>(recordingsBoot.data()), 512, read) == FileError::Success &&
               read == 512 && recordingsBoot.mid(71, 11) == QByteArray("RECORDINGS "),
               "Simulated recordings FAT32 volume is missing")) return false;

    return true;
}

bool testGptRelocation()
{
    QTemporaryDir temporaryDirectory;
    const QString path = temporaryDirectory.filePath(QStringLiteral("gpt_target.img"));
    QFile file(path);
    const quint64 targetSize = 8ULL * 1024 * 1024; // 8 MB target disk = 16384 sectors
    if (!check(file.open(QIODevice::ReadWrite) && file.resize(targetSize),
               "Could not create GPT test scratch image"))
        return false;
    file.close();

    std::unique_ptr<FileOperations> fileOps = FileOperations::create();
    if (!check(fileOps->openDevice(path, true) == FileError::Success,
               "Could not open GPT test scratch image via FileOperations"))
        return false;

    // Build a mock 4 MB GPT image (8192 sectors) in firstBlock buffer
    QByteArray firstBlock(1024 * 1024, 0);

    // 1. Protective MBR at LBA 0 (offset 446)
    firstBlock[450] = static_cast<char>(0xEE); // partition type
    qToLittleEndian<quint32>(1, reinterpret_cast<uchar *>(firstBlock.data() + 454)); // firstLba = 1
    qToLittleEndian<quint32>(8191, reinterpret_cast<uchar *>(firstBlock.data() + 458)); // sectorCount = 8191
    firstBlock[510] = static_cast<char>(0x55);
    firstBlock[511] = static_cast<char>(0xAA);

    // 2. Dummy partition entries at LBA 2 (offset 1024)
    QByteArray partitionEntries(128 * 128, 0);
    const QByteArray typeGuid = QByteArray::fromHex("a2a0d0ebe5b9334487c068b6b72699c7");
    std::memcpy(partitionEntries.data(), typeGuid.constData(), 16);
    std::memcpy(partitionEntries.data() + 16, typeGuid.constData(), 16);
    qToLittleEndian<quint64>(2048, reinterpret_cast<uchar *>(partitionEntries.data() + 32));
    qToLittleEndian<quint64>(4096, reinterpret_cast<uchar *>(partitionEntries.data() + 40));
    std::memcpy(firstBlock.data() + 1024, partitionEntries.constData(), partitionEntries.size());

    const quint32 entriesCrc = openhd_provisioning::crc32(partitionEntries.constData(), partitionEntries.size());

    // 3. Primary GPT Header at LBA 1 (offset 512)
    char *hdr = firstBlock.data() + 512;
    std::memcpy(hdr, "EFI PART", 8);
    qToLittleEndian<quint32>(0x00010000, reinterpret_cast<uchar *>(hdr + 8)); // Revision 1.0
    qToLittleEndian<quint32>(92, reinterpret_cast<uchar *>(hdr + 12)); // HeaderSize = 92
    qToLittleEndian<quint64>(1, reinterpret_cast<uchar *>(hdr + 24)); // MyLBA = 1
    qToLittleEndian<quint64>(8191, reinterpret_cast<uchar *>(hdr + 32)); // AlternateLBA = 8191
    qToLittleEndian<quint64>(34, reinterpret_cast<uchar *>(hdr + 40)); // FirstUsableLBA = 34
    qToLittleEndian<quint64>(8158, reinterpret_cast<uchar *>(hdr + 48)); // LastUsableLBA = 8158
    std::memcpy(hdr + 56, typeGuid.constData(), 16); // DiskGUID
    qToLittleEndian<quint64>(2, reinterpret_cast<uchar *>(hdr + 72)); // PartitionEntryLBA = 2
    qToLittleEndian<quint32>(128, reinterpret_cast<uchar *>(hdr + 80)); // NumberOfPartitionEntries = 128
    qToLittleEndian<quint32>(128, reinterpret_cast<uchar *>(hdr + 84)); // SizeOfPartitionEntry = 128
    qToLittleEndian<quint32>(entriesCrc, reinterpret_cast<uchar *>(hdr + 88)); // PartitionEntryArrayCRC32

    const quint32 primaryCrc = openhd_provisioning::crc32(hdr, 92);
    qToLittleEndian<quint32>(primaryCrc, reinterpret_cast<uchar *>(hdr + 16));

    // Call relocateGptBackup to scale it to 8 MB targetSize (16384 sectors)
    const bool relocated = DiskFormatter::relocateGptBackup(firstBlock.data(), firstBlock.size(),
                                                           *fileOps, targetSize);
    if (!check(relocated, "DiskFormatter::relocateGptBackup failed"))
        return false;

    // Verify firstBlock updates
    const quint64 newAltLba = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(hdr + 32));
    const quint64 newLastUsableLba = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(hdr + 48));
    const quint32 newMbrSectors = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(firstBlock.data() + 458));
    if (!check(newAltLba == 16383, "relocateGptBackup set wrong AlternateLBA in primary header") ||
        !check(newLastUsableLba == 16350, "relocateGptBackup set wrong LastUsableLBA in primary header") ||
        !check(newMbrSectors == 16383, "relocateGptBackup set wrong sector count in protective MBR"))
        return false;

    // Verify primary header CRC
    QByteArray checkedHdr(hdr, 92);
    std::memset(checkedHdr.data() + 16, 0, 4);
    const quint32 expectedPrimaryCrc = openhd_provisioning::crc32(checkedHdr.constData(), 92);
    const quint32 actualPrimaryCrc = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(hdr + 16));
    if (!check(actualPrimaryCrc == expectedPrimaryCrc, "relocateGptBackup produced invalid primary header CRC"))
        return false;

    // Verify backup header and partition entries on the file
    if (!check(fileOps->seek(16383 * 512) == FileError::Success, "Could not seek to backup header"))
        return false;
    QByteArray diskBackupHdr(512, 0);
    std::size_t bytesRead = 0;
    if (!check(fileOps->readSequential(reinterpret_cast<quint8 *>(diskBackupHdr.data()), 512, bytesRead) == FileError::Success && bytesRead == 512,
               "Could not read backup GPT header from file"))
        return false;

    if (!check(diskBackupHdr.left(8) == "EFI PART", "Backup GPT header missing EFI PART signature"))
        return false;

    const quint64 backupMyLba = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(diskBackupHdr.constData() + 24));
    const quint64 backupAltLba = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(diskBackupHdr.constData() + 32));
    const quint64 backupPeLba = qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(diskBackupHdr.constData() + 72));
    if (!check(backupMyLba == 16383, "Backup GPT header has wrong MyLBA") ||
        !check(backupAltLba == 1, "Backup GPT header has wrong AlternateLBA") ||
        !check(backupPeLba == 16351, "Backup GPT header has wrong PartitionEntryLBA"))
        return false;

    // Verify backup header CRC
    QByteArray checkedBackupHdr(diskBackupHdr.constData(), 92);
    std::memset(checkedBackupHdr.data() + 16, 0, 4);
    const quint32 expectedBackupCrc = openhd_provisioning::crc32(checkedBackupHdr.constData(), 92);
    const quint32 actualBackupCrc = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(diskBackupHdr.constData() + 16));
    if (!check(actualBackupCrc == expectedBackupCrc, "Backup GPT header CRC is invalid"))
        return false;

    // Verify backup partition entries at LBA 16351
    if (!check(fileOps->seek(16351 * 512) == FileError::Success, "Could not seek to backup partition entries"))
        return false;
    QByteArray diskBackupEntries(128 * 128, 0);
    bytesRead = 0;
    if (!check(fileOps->readSequential(reinterpret_cast<quint8 *>(diskBackupEntries.data()), diskBackupEntries.size(), bytesRead) == FileError::Success && bytesRead == diskBackupEntries.size(),
               "Could not read backup partition entries from file"))
        return false;

    if (!check(diskBackupEntries == partitionEntries, "Backup partition entries do not match primary partition entries"))
        return false;

    fileOps->close();
    return true;
}

bool testRockchipFirmwareLayoutDiscovery()
{
    QTemporaryDir nxpArtifact;
    QString nxpScript, nxpArchive, nxpError;
    const QString wrapped = nxpArtifact.filePath("OpenHD-ORQA.zip");
    if (!writeFile(wrapped, "archive fixture") ||
        !NxpFirmwareLayout::locate(nxpArtifact.path(), nxpScript, nxpArchive, nxpError) ||
        !check(nxpScript.isEmpty() && nxpArchive == wrapped,
               "Wrapped NXP artifact did not select its firmware ZIP")) return false;
    if (!writeFile(nxpArtifact.filePath("second.zip"), "ambiguous archive") ||
        !check(!NxpFirmwareLayout::locate(nxpArtifact.path(), nxpScript, nxpArchive, nxpError),
               "Ambiguous NXP firmware archives were accepted")) return false;
    const QString direct = nxpArtifact.filePath("uuu.auto");
    if (!writeFile(direct, "uuu_version 1.4.193\n") ||
        !NxpFirmwareLayout::locate(nxpArtifact.path(), nxpScript, nxpArchive, nxpError) ||
        !check(nxpScript == direct && nxpArchive.isEmpty(),
               "Direct NXP firmware script was not selected")) return false;
    QDir().mkpath(nxpArtifact.filePath("another"));
    if (!writeFile(nxpArtifact.filePath("another/uuu.auto"), "ambiguous script") ||
        !check(!NxpFirmwareLayout::locate(nxpArtifact.path(), nxpScript, nxpArchive, nxpError),
               "Ambiguous NXP scripts were accepted")) return false;
    QTemporaryDir temporaryDirectory;
    const QString nestedFirmware = temporaryDirectory.filePath("bundle/output/firmware");
    if (!QDir().mkpath(nestedFirmware) ||
        !writeFile(QDir(nestedFirmware).filePath("parameter.txt"), "CMDLINE:mtdparts=rk29xxnand:0x20@0x40(boot)\n") ||
        !writeFile(QDir(nestedFirmware).filePath("boot.img"), QByteArray(512, '\0')))
        return check(false, "Could not create nested firmware fixture");

    QString detected;
    QString error;
    if (!check(findRockchipFirmwareDirectory(temporaryDirectory.path(), detected, &error),
               "ImageBuilder output/firmware layout was not detected") ||
        !check(QDir(detected).absolutePath() == QDir(nestedFirmware).absolutePath(),
               "Wrong nested firmware directory was selected"))
        return false;

    QTemporaryDir flatPackage;
    writeFile(flatPackage.filePath("parameter.txt"), "CMDLINE:mtdparts=rk29xxnand:0x20@0x40(boot)\n");
    writeFile(flatPackage.filePath("boot.img"), QByteArray(512, '\0'));
    if (!check(findRockchipFirmwareDirectory(flatPackage.path(), detected, &error),
               "Flat Rockchip package was no longer detected") ||
        !check(QDir(detected).absolutePath() == QDir(flatPackage.path()).absolutePath(),
               "Flat firmware root was not selected"))
        return false;

    const QByteArray x21Parameter =
        "TYPE: GPT\r\nCMDLINE: mtdparts=:0x100@0x5a000(slotconfig),"
        "0x20000@0x5a100(rootfs_a),0x32000@0x9a100(ohd)\r\n";
    if (!writeFile(flatPackage.filePath("parameter.txt"), x21Parameter))
        return check(false, "Could not create X21 firmware metadata fixture");
    QByteArray parameterData;
    const auto x21 = readRockchipPartitions(flatPackage.path(), parameterData, &error);
    if (!check(x21.size() == 3 && x21.last().offset == 0x9a100 && x21.last().size == 0x32000,
               "X21 partition metadata was parsed incorrectly") ||
        !check(isRockchipGptParameter(parameterData), "X21 GPT metadata was treated as legacy PARM"))
        return false;

    constexpr quint32 sectors = 0xffc00;
    QByteArray primaryGpt, backupGpt;
    if (!check(makeRockchipGpt(x21, sectors, primaryGpt, backupGpt),
               "Could not build an X21 GPT for the target NAND size") ||
        !check(primaryGpt.size() == 34 * 512 && backupGpt.size() == 33 * 512 &&
               primaryGpt.mid(1024) == backupGpt.left(32 * 512),
               "X21 primary and backup GPT entry arrays differ"))
        return false;
    const auto headerMatches = [](QByteArray header, quint64 lba, quint64 alternate, quint64 entriesLba) {
        const auto stored = qFromLittleEndian<quint32>(header.constData() + 16);
        std::memset(header.data() + 16, 0, 4);
        return header.startsWith("EFI PART") &&
               qFromLittleEndian<quint64>(header.constData() + 24) == lba &&
               qFromLittleEndian<quint64>(header.constData() + 32) == alternate &&
               qFromLittleEndian<quint64>(header.constData() + 72) == entriesLba &&
               openhd_provisioning::crc32(header.constData(), header.size()) == stored;
    };
    if (!check(headerMatches(primaryGpt.mid(512, 92), 1, sectors - 1, 2) &&
               headerMatches(backupGpt.mid(32 * 512, 92), sectors - 1, 1, sectors - 33),
               "X21 GPT header LBAs or checksums are incorrect") ||
        !check(!makeRockchipGpt(x21, 0xa0000, primaryGpt, backupGpt),
               "An X21 layout beyond the end of NAND was accepted"))
        return false;

    QTemporaryDir incompletePackage;
    writeFile(incompletePackage.filePath("parameter.txt"), "partition table only");
    if (!check(!findRockchipFirmwareDirectory(incompletePackage.path(), detected, &error),
               "A firmware directory without partition images was accepted"))
        return false;

    QTemporaryDir luckfoxPackage;
    const QString luckfoxFirmware = luckfoxPackage.filePath("release/Luckfox_Aura_Buildroot_eMMC_260606");
    const QByteArray environment =
            "blkdevparts=mmcblk0:32K(env),512K@32K(idblock),4M(uboot),11M(boot),"
            "1G(userdata),2G(oem),-(rootfs)\n";
    if (!QDir().mkpath(luckfoxFirmware) ||
        !writeFile(QDir(luckfoxFirmware).filePath(".env.txt"), environment) ||
        !writeFile(QDir(luckfoxFirmware).filePath("boot.img"), QByteArray(512, '\0')))
        return check(false, "Could not create Luckfox firmware fixture");

    if (!check(findRockchipFirmwareDirectory(luckfoxPackage.path(), detected, &error),
               "Nested Luckfox .env.txt layout was not detected") ||
        !check(QDir(detected).absolutePath() == QDir(luckfoxFirmware).absolutePath(),
               "Wrong Luckfox firmware directory was selected"))
        return false;

    const QList<RockchipPartition> partitions = parseBlockDeviceParts(environment);
    QFile nandMetadata(":/pico-mini-nand.env.txt");
    if (!nandMetadata.open(QIODevice::ReadOnly)) return false;
    const auto nand = parseBlockDeviceParts(nandMetadata.readAll());
    if (!check(nand.size() == 7 && nand[6].offset == 83968 && nand[6].size == 161792,
               "Pico NAND partition offsets are wrong")) return false;
    const QString ubiPath = luckfoxPackage.filePath("userdata.img");
    QByteArray original(131072, char(0xff));
    original.replace(0, 4, "UBI#");
    if (!writeFile(ubiPath, original) ||
        !check(!padRockchipNandUbiImage(ubiPath, 65536, &error),
               "Oversized NAND UBI image was accepted") ||
        !padRockchipNandUbiImage(ubiPath, 3 * 131072, &error)) return false;
    QFile padded(ubiPath);
    if (!padded.open(QIODevice::ReadOnly)) return false;
    const QByteArray fullPartition = padded.readAll();
    padded.close();
    // A previous flash can leave a consumed-capsule marker past the short
    // userdata image. The new write must cover that location with erased bytes.
    QByteArray oldFlash(3 * 131072, char(0));
    oldFlash.replace(2 * 131072, 7, "OHDCFG1");
    oldFlash.replace(0, fullPartition.size(), fullPartition);
    if (!check(fullPartition == original + QByteArray(2 * 131072, char(0xff)) &&
               !oldFlash.contains("OHDCFG1"), "NAND userdata tail retained stale provisioning") ||
        !padRockchipNandUbiImage(ubiPath, 3 * 131072, &error)) return false;
    return check(partitions.size() == 7, "Luckfox partition metadata was not parsed") &&
           check(partitions.at(0).name == "env" && partitions.at(0).offset == 0 &&
                     partitions.at(0).size == 0x40,
                 "Luckfox env partition geometry is wrong") &&
           check(partitions.at(1).name == "idblock" && partitions.at(1).offset == 0x40 &&
                     partitions.at(1).size == 0x400,
                 "Luckfox explicit partition offset is wrong") &&
           check(partitions.at(3).name == "boot" && partitions.at(3).offset == 0x2440,
                 "Luckfox implicit partition offsets are wrong") &&
           check(partitions.at(6).name == "rootfs" && partitions.at(6).offset == 0x607c40 &&
                     partitions.at(6).size == 0,
                 "Luckfox trailing rootfs partition geometry is wrong");
}

} // namespace

bool testInitialConfigurationSnapshot()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("initial.ini"),QSettings::IniFormat);
    settings.setValue("bootType","Air"); settings.setValue("platform","rpi4"); settings.setValue("sbc","rpi");
    settings.setValue("camera","IMX219"); settings.setValue("fleetcontrol_signed_in",true);
    settings.setValue("fleetcontrol_username","user"); settings.setValue("fleetcontrol_password","secret"); settings.setValue("token","secret");
    settings.setValue("initialParameterDefaults",R"({"version":1,"components":{"100":{"AIR_RECORDING_E":2,"STREAMING_E":0},"101":{"STREAMING_E":0}}})");
    const auto snapshot=OpenHDImageCustomizer::initialConfiguration(settings);
    const auto file=snapshot.value("settings").toObject();
    const auto components=file.value("parameter_defaults").toObject().value("components").toObject();
    if (!check(!components.value("100").toObject().contains("STREAMING_E") &&
               !components.value("101").toObject().contains("STREAMING_E"),
               "Legacy streaming override survived flash configuration export")) return false;
    return check(snapshot.value("version").toInt()==1,"Snapshot version missing") &&
      check(!file.contains("token") && !file.contains("fleetcontrol_password") && !file.contains("fleetcontrol_username"),"Snapshot leaked login credentials") &&
      check(file.value("platform").toString()=="rpi4" && file.value("camera").toString()=="31","Snapshot lost hardware selections") &&
      check(file.value("parameter_defaults").toObject().value("components").toObject().value("100").toObject().value("AIR_RECORDING_E").toInt()==2,"Snapshot lost initial defaults");
}

bool testPicoCameraSettings()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("pico.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Air");
    settings.setValue("sbc", "rockchip-rv");
    settings.setValue("camera", "SC3336");
    settings.setValue("cameraResolution", "1280x720@30");
    const auto selected = OpenHDImageCustomizer::buildSettings(settings);
    settings.remove("camera");
    const auto automatic = OpenHDImageCustomizer::buildSettings(settings);
    return check(selected.value("camera").toString() == "153" &&
                     selected.value("camera_resolution_fps").toString() == "1280x720@30",
                 "Pico SC3336 selection was not written") &&
           check(!automatic.contains("camera") && !automatic.contains("camera_resolution_fps"),
                 "Pico automatic camera detection received a manual setting");
}

bool testPicoEthernetOnlySettings()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("pico.ini"), QSettings::IniFormat);
    settings.setValue("picoUsbEthernetOnly", true);
    settings.setValue("camera", "IMX219");
    settings.setValue("bootType", "Ground");
    settings.setValue("token", "old-token");
    settings.setValue("offlineMapPackagePath", "missing-map-from-another-image");
    settings.setValue("initialParameterDefaults", R"({"version":1,"components":{"100":{"AIR_RECORDING_E":2}}})");
    const auto selected = OpenHDImageCustomizer::buildSettings(settings);
    if (!check(selected.size() == 1 && selected.value("disable_ethernet_link").isBool() && !selected.value("disable_ethernet_link").toBool(),
               "Pico Ethernet selection overwrote factory settings")) return false;
    return check(OpenHDImageCustomizer::apply(directory.filePath("staged"), settings).succeeded(),
                 "Stale configuration assets blocked Pico Ethernet-only provisioning");
}

bool testFatImageCustomization()
{
    QTemporaryDir temporary;
    const QString imagePath = temporary.filePath("config.img");
    QByteArray image(4 * 1024 * 1024, '\0');
    auto *boot = reinterpret_cast<uchar *>(image.data());
    boot[0] = 0xeb; boot[1] = 0x3c; boot[2] = 0x90;
    qToLittleEndian<quint16>(512, boot + 11);
    boot[13] = 1;
    qToLittleEndian<quint16>(1, boot + 14);
    boot[16] = 2;
    qToLittleEndian<quint16>(512, boot + 17);
    qToLittleEndian<quint16>(8192, boot + 19);
    boot[21] = 0xf8;
    qToLittleEndian<quint16>(32, boot + 22);
    boot[38] = 0x29;
    memcpy(boot + 43, "OPENHD     ", 11);
    memcpy(boot + 54, "FAT16   ", 8);
    boot[510] = 0x55; boot[511] = 0xaa;
    for (int sector : {1, 33}) {
        qToLittleEndian<quint16>(0xfff8, boot + sector * 512);
        qToLittleEndian<quint16>(0xffff, boot + sector * 512 + 2);
    }
    if (!writeFile(imagePath, image)) return false;
    const auto manifest = QJsonDocument::fromJson(R"({"schema_version":1,"partitions":[
        {"name":"config","filesystem":"vfat","first_lba":8388608,"last_lba":8396799}]})").object();
    const QByteArray script("uuu_version 1.5.0\r\nFB: flash -raw2sparse config config.img\r\nFB: done\r\n");
    const QByteArray orqa("FB[-t 30000]: flash -raw2sparse config config.img\n");
    if (!check(NxpFirmwareLayout::supportsConfigImage(manifest, image.size(), script) &&
               NxpFirmwareLayout::supportsConfigImage(manifest, image.size(), orqa) &&
               !NxpFirmwareLayout::supportsConfigImage(manifest, image.size() - 512, script) &&
               !NxpFirmwareLayout::supportsConfigImage(manifest, image.size(), "# " + script.mid(script.indexOf("FB:"))),
               "NXP config geometry or script validation failed"))
        return false;
    QDir staging(temporary.filePath("staged"));
    if (!staging.mkpath("openhd/maps")) return false;
    QSettings settings(temporary.filePath("selected.ini"), QSettings::IniFormat);
    settings.setValue("bootType", "Ground");
    settings.setValue("sbc", "nxp-imx8");
    settings.setValue("displayForceMode", true);
    settings.setValue("displayForceHotplug", true);
    settings.setValue("displayWidth", 1280);
    settings.setValue("displayHeight", 720);
    settings.setValue("displayRefreshHz", 120);
    const auto customization = OpenHDImageCustomizer::apply(staging.path(), settings);
    const QByteArray payload(130000, 'x');
    if (!writeFile(staging.filePath(QStringLiteral("openhd/maps/m\u00fcnchen.glidemap")), payload)) return false;
    QString error;
    if (!check(customization.succeeded() && FatImageWriter::install(imagePath, staging.path(), &error),
               "FAT config install/readback failed: " + error)) return false;
    // Replacement must truncate a former longer file and preserve unrelated image files.
    if (!writeFile(staging.filePath(QStringLiteral("openhd/maps/m\u00fcnchen.glidemap")), "short")) return false;
    if (!check(FatImageWriter::install(imagePath, staging.path(), &error), "FAT replacement failed: " + error)) return false;
    QFile updated(imagePath);
    if (!updated.open(QIODevice::ReadOnly)) return false;
    const auto contents = updated.readAll();
    const QByteArray beforeCancel = contents;
    if (!check(contents.contains("\"role\": \"ground\"") &&
               contents.contains("\"display_force_hotplug\": true") &&
               contents.contains("\"display_refresh_hz\": 120"),
               "Ground HDMI settings missing from the NXP FAT image") ||
        !check(!FatImageWriter::install(imagePath, staging.path(), &error, [] { return true; }), "Cancelled FAT preparation succeeded")) return false;
    QTemporaryDir invalid;
    const QString invalidPath = invalid.filePath("invalid.img");
    if (!writeFile(invalidPath, QByteArray(4096, '\0'))) return false;
    const bool rejected = !FatImageWriter::install(invalidPath, staging.path(), &error);
    QFile afterCancel(imagePath);
    if (!check(afterCancel.open(QIODevice::ReadOnly) && afterCancel.readAll() == beforeCancel,
               "Cancellation changed the partition image")) return false;
    afterCancel.close();
    if (!testRockchipConfiguration(imagePath, staging.path())) return false;
    // Space exhaustion must fail during local preparation, before any USB writes.
    if (!writeFile(staging.filePath("openhd/oversized.bin"), QByteArray(5 * 1024 * 1024, 'z'))) return false;
    return check(rejected, "Non-FAT partition was accepted") &&
           check(!FatImageWriter::install(imagePath, staging.path(), &error), "Full FAT partition was accepted");
}

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);
    // Used for independent fsck/mtools validation against a real image artifact.
    if (argc == 4 && (application.arguments().at(1) == "--install-fat-image" ||
                     application.arguments().at(1) == "--install-rockchip-disk" ||
                     application.arguments().at(1) == "--install-rockchip-ubi" ||
                     application.arguments().at(1) == "--install-pico-ubi")) {
        QString error;
        const auto command = application.arguments().at(1);
        if (command == "--install-pico-ubi") {
            const bool ok = RockchipConfiguration::installUbi(application.arguments().at(2), application.arguments().at(3), &error, {}, RockchipConfiguration::UbiProfile::PicoRootfs);
            if (!ok) qCritical().noquote() << error;
            return ok ? 0 : 1;
        }
        const bool ok = command == "--install-rockchip-disk" ? RockchipConfiguration::installDisk(application.arguments().at(2), application.arguments().at(3), &error) :
            command == "--install-rockchip-ubi" ? RockchipConfiguration::installUbi(application.arguments().at(2), application.arguments().at(3), &error) :
            FatImageWriter::install(application.arguments().at(2), application.arguments().at(3), &error);
        if (!ok) qCritical().noquote() << error;
        return ok ? 0 : 1;
    }
    int failures = 0;
    failures += testFatImageCustomization() ? 0 : 1;
    failures += testInitialConfigurationSnapshot() ? 0 : 1;
    failures += testPicoEthernetOnlySettings() ? 0 : 1;
    failures += testPicoCameraSettings() ? 0 : 1;
    failures += testGroundSettingsAndCameraMapping() ? 0 : 1;
    failures += testZero3wImx708Provisioning() ? 0 : 1;
    failures += testZero3wImx519Provisioning() ? 0 : 1;
    failures += testZero3wHdmiProvisioning() ? 0 : 1;
    failures += testImageNameRoleOverrides() ? 0 : 1;
    failures += testCustomizationInstall() ? 0 : 1;
    failures += testBootSplashPreparation() ? 0 : 1;
    failures += testPiGroundHdmiConfiguration() ? 0 : 1;
    failures += testRockchipGroundHdmiConfiguration() ? 0 : 1;
    failures += testGroundOfflineMapInstall() ? 0 : 1;
    failures += testInvalidCertificateRejected() ? 0 : 1;
    failures += testStorageSelection() ? 0 : 1;
    failures += testPlatformFileOperations() ? 0 : 1;
    failures += testRingBufferFlowAndBackpressure() ? 0 : 1;
    failures += testBlockBatching() ? 0 : 1;
    failures += testWriteProgressWatchdog() ? 0 : 1;
    failures += testCurlRetryPolicy() ? 0 : 1;
    failures += testArchivePathValidation() ? 0 : 1;
    failures += testDriveSafetyPolicy() ? 0 : 1;
    failures += testDiskFormatter() ? 0 : 1;
    failures += testSizedRecordingCard() ? 0 : 1;
    failures += testGptRelocation() ? 0 : 1;
    failures += testOfflineStorageProvisioning(false) ? 0 : 1;
    failures += testOfflineStorageProvisioning(true) ? 0 : 1;
    failures += testExternalImagePartitionPreview() ? 0 : 1;
    failures += testRockchipFirmwareLayoutDiscovery() ? 0 : 1;

    if (failures == 0)
        qInfo() << "All OpenHD backend characterization tests passed";
    return failures == 0 ? 0 : 1;
}
