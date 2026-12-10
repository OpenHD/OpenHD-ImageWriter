/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

#include "offlinemaps/offlinemapbuilder.h"
#include "offlinemaps/vectormapcatalog.h"
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QIcon>
#include <QDebug>
#include <QTextStream>
#include "imagewriter.h"
#include "drivelistmodel.h"
#include "networkaccessmanagerfactory.h"
#include "cli.h"
#include <QMessageLogContext>
#include <QQuickWindow>
#include <QTranslator>
#include <QLocale>
#include <QScreen>
#include <QSettings>
#include "appupdater.h"
#include "diagnosticreporter.h"
#include <QTimer>
#include <QFont>
#include <QFontDatabase>
#ifndef QT_NO_WIDGETS
#include <QtWidgets/QApplication>
#endif
#ifdef Q_OS_DARWIN
#include <CoreFoundation/CoreFoundation.h>
#endif

static QTextStream cerr(stderr);

/* Newer Qt versions throw warnings if using ::endl instead of Qt::endl
   Older versions lack Qt::endl */
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
//using Qt::endl;
#define endl  Qt::endl
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>

static void consoleMsgHandler(QtMsgType, const QMessageLogContext &, const QString &str) {
    cerr << str << endl;
}

static void enableDarkTitleBar(QWindow *window)
{
    if (!window)
        return;

    const BOOL enabled = TRUE;
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    constexpr DWORD immersiveDarkMode = 20;
    if (FAILED(DwmSetWindowAttribute(handle, immersiveDarkMode, &enabled, sizeof(enabled))))
    {
        // Windows 10 builds before 20H1 used attribute 19.
        constexpr DWORD legacyImmersiveDarkMode = 19;
        DwmSetWindowAttribute(handle, legacyImmersiveDarkMode, &enabled, sizeof(enabled));
    }
}

static void activateForegroundWindow(QWindow *window)
{
    if (!window)
        return;

    window->show();
    window->raise();
    window->requestActivate();

    const HWND handle = reinterpret_cast<HWND>(window->winId());
    if (IsIconic(handle))
        ShowWindow(handle, SW_RESTORE);

    // Bring it to the front as a normal window. HWND_TOP is intentionally
    // used instead of HWND_TOPMOST so ImageWriter does not stay always-on-top.
    SetWindowPos(handle, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(handle);
    SetForegroundWindow(handle);
    SetActiveWindow(handle);
}
#endif


int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--cli") == 0)
        {
            /* CLI mode */
            Cli cli(argc, argv);
            return cli.main();
        }
    }

    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#ifdef Q_OS_WIN
    // prefer ANGLE (DirectX) over desktop OpenGL
    QCoreApplication::setAttribute(Qt::AA_UseOpenGLES);
#endif
#ifdef QT_NO_WIDGETS
    {
        QGuiApplication tmp(argc, argv);
        int h = QGuiApplication::primaryScreen()->geometry().height();
        if (h > 720)
        {
            qputenv("QT_SCALE_FACTOR", QByteArray::number(h / 720.0, 'f', 2));
        }
    }

    QGuiApplication app(argc, argv);

    /* Set default font */
    QStringList fontList = QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(":/fonts/Roboto-Regular.ttf"));
    QGuiApplication::setFont(QFont(fontList.first(), 10));
    if (QFile::exists("/usr/share/fonts/truetype/droid/DroidSansFallback.ttf"))
            QFontDatabase::addApplicationFont("/usr/share/fonts/truetype/droid/DroidSansFallback.ttf");

    QLocale::Language l = QLocale::system().language();
    if (l == QLocale::AnyLanguage || l == QLocale::C)
        QLocale::setDefault(QLocale("en"));
#else
    QApplication app(argc, argv);
#endif
    app.setOrganizationName("OpenHd");
    app.setOrganizationDomain("openhdfpv.org");
    app.setApplicationName("Image writer");
    app.setWindowIcon(QIcon(":/icons/openhdimagewriter.ico"));
    ImageWriter imageWriter;
    OfflineMapBuilder offlineMapBuilder;
    VectorMapCatalog vectorMapCatalog;
    NetworkAccessManagerFactory namf;
    QQmlApplicationEngine engine;
    QString customQm;
    QSettings settings;

    /* Parse commandline arguments (if any) */
    QString customRepo;
    QUrl url;
    QStringList args = app.arguments();
    for (int i=1; i < args.size(); i++)
    {
        if (!args[i].startsWith("-") && url.isEmpty())
        {
            if (args[i].startsWith("http:", Qt::CaseInsensitive) || args[i].startsWith("https:", Qt::CaseInsensitive))
            {
                url = args[i];
            }
            else
            {
                QFileInfo fi(args[i]);

                if (fi.isFile())
                {
                    url = QUrl::fromLocalFile(args[i]);
                }
                else
                {
                    cerr << "Argument ignored because it is not a regular file: " << args[i] << endl;;
                }
            }
        }
        else if (args[i] == "--repo")
        {
            if (args.size()-i < 2 || args[i+1].startsWith("-"))
            {
                cerr << "Missing URL after --repo" << endl;
                return 1;
            }

            customRepo = args[++i];
            if (customRepo.startsWith("http://") || customRepo.startsWith("https://"))
            {
                imageWriter.setCustomOsListUrl(customRepo);
            }
            else
            {
                QFileInfo fi(customRepo);
                if (!fi.isFile())
                {
                    cerr << "Custom repository file does not exist or is not a regular file: " << customRepo << endl;
                    return 1;
                }

                imageWriter.setCustomOsListUrl(QUrl::fromLocalFile(customRepo));
            }
        }
        else if (args[i] == "--qm")
        {
            if (args.size()-i < 2 || args[i+1].startsWith("-"))
            {
                cerr << "Missing QM file after --qm" << endl;
                return 1;
            }
            customQm = args[++i];

            QFileInfo fi(customQm);
            if (!fi.isFile())
            {
                cerr << "Custom QM file does not exist or is not a regular file: " << customQm << endl;
                return 1;
            }
        }
        else if (args[i] == "--debug")
        {
#ifdef Q_OS_WIN
            /* Allocate console for debug messages on Windows */
            if (::AttachConsole(ATTACH_PARENT_PROCESS) || ::AllocConsole())
            {
                freopen("CONOUT$", "w", stdout);
                freopen("CONOUT$", "w", stderr);
                qInstallMessageHandler(consoleMsgHandler);
            }
#endif
        }
        else if (args[i] == "--help")
        {
            cerr << args[0] << " [--debug] [--version] [--repo <repository URL>] [--qm <custom qm translation file>] [<image file to write>]" << endl;
            cerr << "-OR- " << args[0] << " --cli [--disable-verify] [--sha256 <expected hash>] [--debug] [--quiet] <image file to write> <destination drive device>" << endl;
            return 0;
        }
        else if (args[i] == "--version")
        {
            cerr << args[0] << " version " << imageWriter.constantVersion() << endl;
            cerr << "Repository: " << imageWriter.constantOsListUrl().toString() << endl;
            return 0;
        }
        else if (args[i] == "--disable-telemetry" || args[i] == "--enable-telemetry")
        {
            /* Nothing is sent any more; accepted so existing scripts keep working */
        }
        else
        {
            cerr << "Ignoring unknown argument: " << args[i] << endl;
        }
    }

    if (customQm.isEmpty())
    {
#ifdef Q_OS_DARWIN
        QString langcode = "en_GB";
        CFArrayRef prefLangs = CFLocaleCopyPreferredLanguages();
        if (CFArrayGetCount(prefLangs))
        {
            char buf[32] = {0};
            CFStringRef strRef = (CFStringRef) CFArrayGetValueAtIndex(prefLangs, 0);
            CFStringGetCString(strRef, buf, sizeof(buf), kCFStringEncodingUTF8);
            langcode = buf;
            langcode.replace('-', '_');
            qDebug() << "OSX most preferred language:" << langcode;
        }

        CFRelease(prefLangs);
        QLocale::setDefault(QLocale(langcode));
#endif
        QLocale::setDefault(QLocale("en"));
    }
    else
    {
        QTranslator *translator = new QTranslator;
        if (translator->load(customQm))
            imageWriter.replaceTranslator(translator);
        else
            delete translator;
    }

    if (customQm.isEmpty())
    {
        QString savedLanguage = settings.value("language").toString();
        if (!savedLanguage.isEmpty() && savedLanguage != imageWriter.getCurrentLanguage())
        {
            imageWriter.changeLanguage(savedLanguage);
        }
    }

    if (!url.isEmpty())
        imageWriter.setSrc(url);
    imageWriter.setEngine(&engine);
    engine.setNetworkAccessManagerFactory(&namf);
    engine.rootContext()->setContextProperty("imageWriter", &imageWriter);
    AppUpdater appUpdater;
    appUpdater.setBusy([&imageWriter]() { return imageWriter.isBusy(); });
    engine.rootContext()->setContextProperty("appUpdater", &appUpdater);
    // After the arguments: --debug installs its own handler, which then keeps getting the messages too
    DiagnosticReporter::installLogCapture();
    DiagnosticReporter diagnosticReporter;
    engine.rootContext()->setContextProperty("diagnosticReporter", &diagnosticReporter);
    engine.rootContext()->setContextProperty("_offlineMapBuilder", &offlineMapBuilder);
    engine.rootContext()->setContextProperty("_vectorMapCatalog", &vectorMapCatalog);
    engine.rootContext()->setContextProperty("driveListModel", imageWriter.getDriveList());
    engine.load(QUrl(QStringLiteral("qrc:/main.qml")));

    if (engine.rootObjects().isEmpty())
        return -1;

    QObject *qmlwindow = engine.rootObjects().value(0);
#ifdef Q_OS_WIN
    enableDarkTitleBar(qobject_cast<QWindow *>(qmlwindow));
#endif
    qmlwindow->connect(&imageWriter, SIGNAL(downloadProgress(QVariant,QVariant)), qmlwindow, SLOT(onDownloadProgress(QVariant,QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(writeProgress(QVariant,QVariant)), qmlwindow, SLOT(onWriteProgress(QVariant,QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(verifyProgress(QVariant,QVariant)), qmlwindow, SLOT(onVerifyProgress(QVariant,QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(preparationStatusUpdate(QVariant)), qmlwindow, SLOT(onPreparationStatusUpdate(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(error(QVariant)), qmlwindow, SLOT(onError(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(success()), qmlwindow, SLOT(onSuccess()));
    qmlwindow->connect(&imageWriter, SIGNAL(updateUploadProgress(QVariant)), qmlwindow, SLOT(onUpdateUploadProgress(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(updateUploadStatus(QVariant)), qmlwindow, SLOT(onUpdateUploadStatus(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(updateUploadError(QVariant)), qmlwindow, SLOT(onUpdateUploadError(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(updateUploadSuccess()), qmlwindow, SLOT(onUpdateUploadSuccess()));
    qmlwindow->connect(&imageWriter, SIGNAL(fileSelected(QVariant)), qmlwindow, SLOT(onFileSelected(QVariant)));
    qmlwindow->connect(&imageWriter, SIGNAL(cancelled()), qmlwindow, SLOT(onCancelled()));
    qmlwindow->connect(&imageWriter, SIGNAL(finalizing()), qmlwindow, SLOT(onFinalizing()));
    qmlwindow->connect(&imageWriter, SIGNAL(networkOnline()), qmlwindow, SLOT(fetchOSlist()));

#ifndef QT_NO_WIDGETS
    /* Center each desktop launch in the primary screen's usable work area. */
    const QRect screenGeometry = app.primaryScreen()->availableGeometry();
    qmlwindow->setProperty("minimumWidth", qMin(qmlwindow->property("minimumWidth").toInt(), screenGeometry.width()));
    qmlwindow->setProperty("minimumHeight", qMin(qmlwindow->property("minimumHeight").toInt(), screenGeometry.height()));
    const int w = qMin(qmlwindow->property("width").toInt(), screenGeometry.width());
    const int h = qMin(qmlwindow->property("height").toInt(), screenGeometry.height());
    qmlwindow->setProperty("width", w);
    qmlwindow->setProperty("height", h);
    int x = screenGeometry.x() + qMax(0, (screenGeometry.width() - w) / 2);
    int y = screenGeometry.y() + qMax(0, (screenGeometry.height() - h) / 2);

    qmlwindow->setProperty("x", x);
    qmlwindow->setProperty("y", y);
#endif

    QWindow *mainWindow = qobject_cast<QWindow *>(qmlwindow);
    QTimer::singleShot(0, &app, [mainWindow]() {
#ifdef Q_OS_WIN
        activateForegroundWindow(mainWindow);
#else
        if (mainWindow)
        {
            mainWindow->show();
            mainWindow->raise();
            mainWindow->requestActivate();
        }
#endif
    });

    int rc = app.exec();

    return rc;
}

