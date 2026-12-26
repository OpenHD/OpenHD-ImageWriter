#include "storageerase.h"
#include "imagewriter.h"
#include "nxpflashthread.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#ifndef QT_NO_WIDGETS
#include <QFileDialog>
#endif

QString ImageWriter::chooseStorageLoader(bool nxp)
{
#ifndef QT_NO_WIDGETS
    return QFileDialog::getOpenFileName(nullptr, tr("Select the loader from the extracted board firmware"),
        QString(), nxp ? tr("ORQA loader (bootloader.img)") : tr("Luckfox loader (MiniLoaderAll.bin download.bin)"));
#else
    Q_UNUSED(nxp)
    return {};
#endif
}

namespace {
QString findTool(bool nxp)
{
    QString tool = nxp ? NxpFlashThread::findUuuExecutable() :
        QStandardPaths::findExecutable("upgrade_tool", {QCoreApplication::applicationDirPath()});
    const QString name = nxp ? "uuu" : "upgrade_tool";
    if (tool.isEmpty()) tool = QStandardPaths::findExecutable(name);
    if (tool.isEmpty()) tool = QStandardPaths::findExecutable(name,
        {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin"});
    return tool;
}

QString runTool(const QString &tool, const QStringList &args, const QString &directory,
                int timeout, QString &output)
{
    QProcess process;
    process.setWorkingDirectory(directory);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(tool, args);
    if (!process.waitForStarted(5000)) return process.errorString();
    if (!process.waitForFinished(timeout)) {
        process.kill();
        process.waitForFinished();
        return QObject::tr("Tool timed out. Check the board before retrying.");
    }
    output = QString::fromLocal8Bit(process.readAll()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return QObject::tr("Device tool failed. %1").arg(output.right(350));
    return {};
}

struct Result { QString target, error; };

Result boardOperation(bool nxp, const QString &loader, const QString &confirmed)
{
    QTemporaryDir dir;
    if (!dir.isValid()) return {{}, QObject::tr("Cannot create working directory.")};
    const QString tool = findTool(nxp);
    if (tool.isEmpty())
        return {{}, QObject::tr("Install %1 in PATH or beside ImageWriter.").arg(nxp ? "uuu" : "upgrade_tool")};

    QFile file(loader);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 512 || file.size() > 32*1024*1024)
        return {{}, QObject::tr("Select a valid loader from the extracted firmware.")};
    const QByteArray data = file.readAll();
    if (data.size() != file.size() || (nxp ?
            (QFileInfo(loader).fileName() != "bootloader.img" || !data.contains("U-Boot") ||
             !data.contains("mmc") || !data.contains("fastboot")) :
            !rockchipLoaderMatchesDevice(data, 0x2207, 0x110c)))
        return {{}, QObject::tr("The loader does not match the selected device family.")};

    QString output, target;
    if (nxp) {
        const auto error = runTool(tool, {"-lsusb"}, dir.path(), 10000, output);
        if (!error.isEmpty()) return {{}, error};
        target = StorageErase::nxpPort(output);
    } else {
        target = StorageErase::luckfoxTarget(listRockchipUsbDevices());
    }
    if (target.isEmpty() || (!confirmed.isEmpty() && confirmed != target))
        return {{}, QObject::tr("Connect only the requested board in ROM mode. Check the USB port and scan again.")};
    if (confirmed.isEmpty()) return {target, {}};

    const QString name = nxp ? "bootloader.img" : "MiniLoaderAll.bin";
    QFile copy(dir.filePath(name));
    if (!copy.open(QIODevice::WriteOnly) || copy.write(data) != data.size() || !copy.flush())
        return {{}, QObject::tr("Could not stage the loader.")};
    copy.close();
    QStringList args;
    if (nxp) {
        QFile script(dir.filePath("erase.auto"));
        const auto commands = StorageErase::orqaScript();
        if (!script.open(QIODevice::WriteOnly) || script.write(commands) != commands.size() || !script.flush())
            return {{}, QObject::tr("Could not stage the erase script.")};
        script.close();
        args << "-m" << target << "-t" << "10" << "-T" << "30" << "erase.auto";
    } else {
        // EF delegates NAND erase and bad-block handling to the Rockchip loader.
        args << "EF" << name;
    }
    return {target, runTool(tool, args, dir.path(), 1500000, output)};
}
}

bool ImageWriter::storageBoardOperation(bool nxp, const QString &loader, const QString &confirmed)
{
    if (isBusy() || loader.isEmpty()) return false;
    _storageToolBusy = true;
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        _storageToolBusy = false;
        emit storageBoardFinished(result.target, result.error);
    });
    watcher->setFuture(QtConcurrent::run([nxp, loader, confirmed] {
        return boardOperation(nxp, loader, confirmed);
    }));
    return true;
}
