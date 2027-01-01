#include "F4ApplicationIcon.h"
#include "F4PackageIconProvider.h"
#include "F4GalleryBridge.h"
#include "F4IconProvider.h"
#include <QBuffer>
#include "NavigationBenchmarkTrace.h"
#include "QtMediaClient.h"
#include "QtShellController.h"
#include <ZoinGallery/GallerySession.h>
#include "F4ThemePersistence.h"
#include "F4TextRenderingPolicy.h"
#include "F4WorktreeIdentity.h"
#include "WindowGeometryPersistence.h"

#if defined(Q_OS_MACOS)
#include "MacApplicationMenu.h"
#include "MacPlatformServices.h"
#include "MacScrollDiagnostics.h"
#endif

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QKeySequence>
#include <QProcess>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QShortcut>
#include <QStringList>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>

#include <memory>

#if defined(Q_OS_WIN)
#include "WindowsTerminalZoomShortcut.h"
#include <qt_windows.h>
#endif

#if defined(__USE_QWK)
#include <QWKQuick/qwkquickglobal.h>
#if defined(Q_OS_MACOS)
#include "MacSystemButtonLayout.h"
#endif
#else
#include "DummyQWK.h"
#endif

namespace
{
void configurePortableLinuxFontconfig()
{
#if defined(F4_PORTABLE_STATIC_LINUX)
    // Conan's static Fontconfig library remembers its build prefix. That
    // prefix does not exist after the host is extracted from the portable f4
    // binary, so explicitly select the Linux installation's standard config
    // before QGuiApplication initializes the font database. Preserve any
    // caller-supplied Fontconfig configuration.
    const QByteArray systemConfig = QByteArrayLiteral("/etc/fonts/fonts.conf");
    if (!qEnvironmentVariableIsSet("FONTCONFIG_FILE")
        && !qEnvironmentVariableIsSet("FONTCONFIG_PATH")
        && QFileInfo(QString::fromLatin1(systemConfig)).isFile()) {
        qputenv("FONTCONFIG_FILE", systemConfig);
        qputenv("FONTCONFIG_PATH", QByteArrayLiteral("/etc/fonts"));
    }
#endif
}

void configureFfmpegMediaBackend()
{
#if defined(F4_QT_USE_FFMPEG_PLUGIN)
    // Qt Multimedia can silently fall back to Media Foundation when its
    // FFmpeg plugin cannot initialize. The embedded gallery must only claim
    // playback when the configured FFmpeg backend is actually selected.
    // Set this before QGuiApplication and before any thumbnail/player object
    // asks Qt Multimedia to create its integration.
    qputenv("QT_MEDIA_BACKEND", QByteArrayLiteral("ffmpeg"));
#endif
}

void configureMacBundleRuntime(int argc, char *argv[])
{
#if defined(Q_OS_MACOS)
    if (argc == 0 || argv == nullptr || argv[0] == nullptr) {
        return;
    }

    // A self-contained F4.app keeps Qt's dynamic runtime below
    // Contents/Resources.  Qt's qt.conf lookup is intentionally not relied on
    // here: LaunchServices and direct executable invocation do not resolve the
    // bundle resource directory identically.  Set the paths before creating
    // QGuiApplication so both launch modes use the same private runtime.
    QDir executableDir = QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteDir();
    if (executableDir.dirName() != QStringLiteral("MacOS")
        || !executableDir.cdUp()
        || executableDir.dirName() != QStringLiteral("Contents")) {
        return;
    }

    const QDir resources(executableDir.filePath(QStringLiteral("Resources")));
    const QString plugins = resources.filePath(QStringLiteral("plugins"));
    const QString qml = resources.filePath(QStringLiteral("qml"));
    if (!QFileInfo(plugins).isDir() || !QFileInfo(qml).isDir()) {
        return;
    }

    qputenv("QT_PLUGIN_PATH", QFile::encodeName(plugins));
    qputenv("QML_IMPORT_PATH", QFile::encodeName(qml));
    qputenv("QML2_IMPORT_PATH", QFile::encodeName(qml));
#else
    Q_UNUSED(argc);
    Q_UNUSED(argv);
#endif
}

QString renderedFontFamily(const QFont &font, const QString &fallback)
{
    const QString renderedFamily = QFontInfo(font).family().trimmed();
    if (!renderedFamily.isEmpty()) {
        return renderedFamily;
    }
    const QString requestedFamily = font.family().trimmed();
    return requestedFamily.isEmpty() ? fallback : requestedFamily;
}

int launchCoreShortcut(int argc, char *argv[])
{
    // Resolving the executable directory through QCoreApplication keeps this
    // path reliable when the host was found through PATH or started from a
    // different working directory. In particular, do not construct the much
    // heavier QGuiApplication in this short-lived launcher process.
    QCoreApplication launcher(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("f4 Qt Host"));
    QCoreApplication::setOrganizationName(QStringLiteral("f4"));

#if defined(Q_OS_WIN)
    const QString coreFileName = QStringLiteral("f4.exe");
#else
    const QString coreFileName = QStringLiteral("f4");
#endif
    QDir applicationDir(QCoreApplication::applicationDirPath());
    QString corePath = applicationDir.filePath(coreFileName);
#if defined(Q_OS_MACOS)
    if (!QFileInfo::exists(corePath)) {
        // Installed macOS trees place f4 beside f4-qt-host.app, not inside
        // Contents/MacOS. Walk from MacOS -> Contents -> .app -> bin.
        QDir bundleParent(applicationDir);
        if (bundleParent.cdUp() && bundleParent.cdUp()
            && bundleParent.cdUp()) {
            const QString siblingCore = bundleParent.filePath(coreFileName);
            if (QFileInfo::exists(siblingCore)) {
                applicationDir = bundleParent;
                corePath = siblingCore;
            }
        }
    }
#endif
    if (!QFileInfo::exists(corePath)) {
        qCritical().noquote()
            << "Unable to find the f4 core next to the Qt host:" << corePath;
        return 2;
    }

    QProcess coreProcess;
    coreProcess.setProgram(corePath);
    coreProcess.setArguments({QStringLiteral("--gui=qt"),
                              QStringLiteral("--attached")});
    coreProcess.setWorkingDirectory(applicationDir.absolutePath());
#if defined(Q_OS_WIN)
    // --attached deliberately prevents f4 from spawning its own hidden
    // replacement process. Preserve the GUI launcher's no-console behaviour
    // while avoiding that second Go process.
    coreProcess.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *arguments) {
            arguments->flags |= CREATE_NO_WINDOW;
        });
#endif
    if (!coreProcess.startDetached()) {
        qCritical().noquote() << "Unable to start the f4 core:" << corePath;
        return 2;
    }
    return 0;
}

void refreshMacSystemButtonsAfterShow(QQuickWindow *window)
{
#if defined(__USE_QWK) && defined(Q_OS_MACOS)
    scheduleMacSystemButtonLayout(window);
#else
    Q_UNUSED(window);
#endif
}
}

int main(int argc, char *argv[])
{
    // A protocol-free launch is a user-facing shortcut. Start the sibling f4
    // core in Qt mode; the core will then start this executable again with the
    // ExtUI connection arguments below. This branch must precede all GUI/Qt
    // Quick initialization because the launcher exits immediately.
    if (argc == 1) {
        return launchCoreShortcut(argc, argv);
    }

    configurePortableLinuxFontconfig();
    configureMacBundleRuntime(argc, argv);
    configureFfmpegMediaBackend();

#if defined(F4_PORTABLE_STATIC_LINUX)
    // Prefer the session-native Wayland plugin and retain XCB as a fallback.
    // This must be selected before QGuiApplication loads a platform plugin.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")
        && qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("wayland;xcb"));
    }
#endif

    QGuiApplication app(argc, argv);
    // main.qml deliberately starts hidden so the first native presentation is
    // an already-composed semantic frame. Keep the process alive during that
    // bounded startup interval; otherwise Qt can quit before the first store
    // update gets a chance to reveal the only top-level window.
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, &app, []() {
        qInfo("[FIX:gui-exit] Qt: last window closed");
    });
    F4NavigationBenchmarkTrace::event(
        QStringLiteral("qt.startup.process.ready"), {}, {
            {QStringLiteral("benchmarkTarget"),
             qEnvironmentVariable("F4_NAV_BENCHMARK_TARGET")},
        });
    // f4 currently ships one deliberately dark UI. Do not let the desktop
    // color scheme make Qt Quick controls and ZoinGallery's shared style pick
    // light-theme (black) title-bar icons on that dark surface.
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    // Qt's built-in TextInput caret timer otherwise requests scene-graph
    // frames forever. f4 supplies an activity-bounded custom caret where a
    // blink cue is useful, and leaves every other input with a solid caret.
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    QGuiApplication::setApplicationName(QStringLiteral("f4 Qt Host"));
    QGuiApplication::setOrganizationName(QStringLiteral("f4"));
    // On macOS this is deliberately a no-op: LaunchServices must keep the
    // adaptive Icon Composer asset from the application bundle authoritative.
    F4ApplicationIcon::installRuntimeFallback();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Qt/QML sidecar renderer for f4"));
    parser.addHelpOption();
    const QCommandLineOption connectOption(QStringLiteral("f4-ext-connect"), QStringLiteral("Host:port to connect back to."), QStringLiteral("address"));
    const QCommandLineOption nonceOption(QStringLiteral("f4-ext-nonce"), QStringLiteral("One-time handshake nonce."), QStringLiteral("nonce"));
    const QCommandLineOption colsOption(QStringLiteral("f4-ext-cols"), QStringLiteral("Initial grid columns."), QStringLiteral("cols"), QStringLiteral("100"));
    const QCommandLineOption rowsOption(QStringLiteral("f4-ext-rows"), QStringLiteral("Initial grid rows."), QStringLiteral("rows"), QStringLiteral("30"));
    const QCommandLineOption iconSetOption(QStringLiteral("f4-icon-set"), QStringLiteral("QML icon set: lucide, system, or zoin."), QStringLiteral("icon-set"), QStringLiteral("zoin"));
    const QCommandLineOption fontFamilyOption(QStringLiteral("f4-font-family"), QStringLiteral("GUI monospace font family or font-file path."), QStringLiteral("family"));
#if defined(Q_OS_MACOS)
    const QString defaultFontSize = QStringLiteral("17");
#else
    const QString defaultFontSize = QStringLiteral("16");
#endif
    const QCommandLineOption fontSizeOption(QStringLiteral("f4-font-size"), QStringLiteral("GUI monospace font pixel size."), QStringLiteral("size"), defaultFontSize);
    const QCommandLineOption windowGeometryFileOption(
        QStringLiteral("f4-window-geometry-file"),
        QStringLiteral("INI file used to persist the main-window geometry."),
        QStringLiteral("path"));
    const QCommandLineOption worktreeBranchOption(
        QStringLiteral("f4-worktree-branch"),
        QStringLiteral("Current Git worktree branch name."),
        QStringLiteral("branch"));
    const QCommandLineOption legacyConnectOption(QStringLiteral("f4-qt-connect"), QStringLiteral("Legacy host:port option."), QStringLiteral("address"));
    const QCommandLineOption legacyNonceOption(QStringLiteral("f4-qt-nonce"), QStringLiteral("Legacy nonce option."), QStringLiteral("nonce"));
    const QCommandLineOption legacyColsOption(QStringLiteral("f4-qt-cols"), QStringLiteral("Legacy initial grid columns."), QStringLiteral("cols"));
    const QCommandLineOption legacyRowsOption(QStringLiteral("f4-qt-rows"), QStringLiteral("Legacy initial grid rows."), QStringLiteral("rows"));
    parser.addOptions({connectOption,
                       nonceOption,
                       colsOption,
                       rowsOption,
                       iconSetOption,
                       fontFamilyOption,
                       fontSizeOption,
                       windowGeometryFileOption,
                       worktreeBranchOption,
                       legacyConnectOption,
                       legacyNonceOption,
                       legacyColsOption,
                       legacyRowsOption});
    parser.process(app);

    const auto optionValue = [&parser](const QCommandLineOption &primary, const QCommandLineOption &fallback) {
        const QString primaryValue = parser.value(primary);
        return primaryValue.isEmpty() ? parser.value(fallback) : primaryValue;
    };

    const QString connectAddress = optionValue(connectOption, legacyConnectOption);
    const QString nonce = optionValue(nonceOption, legacyNonceOption);
    if (connectAddress.isEmpty() || nonce.isEmpty()) {
        qCritical("f4-qt-host requires --f4-ext-connect and --f4-ext-nonce");
        return 2;
    }

    // Portable Windows CI validates the complete native/QML graph separately
    // with the test suite. Keep its disconnected smoke probe before QML/window
    // creation: headless Windows can terminate inside the platform plugin
    // before the expected handshake failure is reported.
    if (qEnvironmentVariableIsSet("F4_QT_HOST_STARTUP_SMOKE_ONLY")) {
        return 2;
    }

    bool colsOk = false;
    bool rowsOk = false;
    const int cols = optionValue(colsOption, legacyColsOption).toInt(&colsOk);
    const int rows = optionValue(rowsOption, legacyRowsOption).toInt(&rowsOk);
    if (!colsOk || !rowsOk || cols <= 0 || rows <= 0) {
        qCritical("Invalid initial terminal size");
        return 2;
    }

    bool fontSizeOk = false;
    const int guiFontSize = parser.value(fontSizeOption).toInt(&fontSizeOk);
    if (!fontSizeOk || guiFontSize < 6 || guiFontSize > 72) {
        qCritical("Invalid GUI font size");
        return 2;
    }
    QString guiFontFamily = parser.value(fontFamilyOption).trimmed();
    const QFileInfo fontFile(guiFontFamily);
    if (!guiFontFamily.isEmpty() && fontFile.isFile()) {
        const int fontId = QFontDatabase::addApplicationFont(fontFile.absoluteFilePath());
        const QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (families.isEmpty()) {
            qWarning().noquote() << "Unable to load GUI font file:" << fontFile.absoluteFilePath();
        } else {
            guiFontFamily = families.constFirst();
        }
    }
    const QString systemUiFontFamily = renderedFontFamily(
        QGuiApplication::font(), QStringLiteral("sans-serif"));
    const QString systemMonospaceFontFamily = renderedFontFamily(
        QFontDatabase::systemFont(QFontDatabase::FixedFont),
        QStringLiteral("monospace"));
    if (qEnvironmentVariableIsSet("VTUI_DEBUG")) {
        qInfo().noquote()
            << "[FIX:native-font-policy]"
            << "configured="
            << (guiFontFamily.isEmpty() ? QStringLiteral("<system>")
                                        : guiFontFamily)
            << "ui=" << systemUiFontFamily
            << "fixed=" << systemMonospaceFontFamily;
    }

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    // Cocoa composites the native HDR video layer through an aperture in
    // the Qt surface. The ordinary window background still clears to opaque.
#if defined(Q_OS_MACOS)
    QQuickWindow::setDefaultAlphaBuffer(true);
#else
    QQuickWindow::setDefaultAlphaBuffer(false);
#endif

    // Resolve GUI-owned preferences before the handshake: the first Go scene
    // must already evaluate the saved icon theme's complete group set.
    const QString guiSettingsPath = parser.value(windowGeometryFileOption).isEmpty()
        ? QDir(QCoreApplication::applicationDirPath()).filePath("gui_theme.ini")
        : QDir(QFileInfo(parser.value(windowGeometryFileOption)).absolutePath()).filePath("gui_theme.ini");
    F4ThemePersistence themePersistence(guiSettingsPath,
        QDir(QCoreApplication::applicationDirPath()).filePath("gui_theme.ini"));
    const QVariantMap savedTheme = themePersistence.loadTheme();
    F4IconSet iconSet;
    iconSet.setName(savedTheme.value(QStringLiteral("iconSet")).toString());
    QtShellController controller(connectAddress, nonce, cols, rows, &app, iconSet.name());
    controller.setNativeImageExtensions(ZoinGallery::GallerySession::supportedImageExtensions());
    QObject::connect(&iconSet, &F4IconSet::iconSetChanged, &controller,
                     [&controller, &iconSet]() { controller.setFileGroupIconTheme(iconSet.name()); });
#if defined(Q_OS_MACOS)
    MacPlatformServices macPlatformServices(
        [&controller](const QVariantMap &message) {
            controller.sendPlatformMessage(message);
        });
    controller.setPlatformRequestHandler(
        [&macPlatformServices](const QVariantMap &message) {
            macPlatformServices.handleMessage(message);
        });
#endif
    int fatalExitCode = 0;
    QObject::connect(&controller, &QtShellController::fatalError, &app,
                     [&app, &fatalExitCode](const QString &message) {
        qCritical().noquote() << message;
        // QCoreApplication::exit() has no effect before app.exec(). Preserve
        // the requested status separately so a failure delivered while QML
        // is loading cannot be consumed before the event loop starts.
        fatalExitCode = 2;
        QCoreApplication::exit(fatalExitCode);
    });

    const auto startupFailureExitCode = [&controller, &fatalExitCode]() {
        if (fatalExitCode != 0) {
            return fatalExitCode;
        }
        if (controller.startupError().isEmpty()) {
            return 0;
        }
        qCritical().noquote() << controller.startupError();
        fatalExitCode = 2;
        return fatalExitCode;
    };

    // The core cannot initialize until it receives our hello. Use the same
    // two-second deadline as the asynchronous controller guard, but finish it
    // before GalleryRuntime or QML creates worker/render infrastructure. A
    // healthy loopback connection still returns immediately, so Go SetupUI
    // remains concurrent with the subsequent QML construction.
    controller.completeInitialHandshake();
    if (const int exitCode = startupFailureExitCode(); exitCode != 0) {
        return exitCode;
    }

    QObject::connect(&app, &QGuiApplication::applicationStateChanged,
                     &controller, [&controller](Qt::ApplicationState state) {
        controller.sendApplicationFocus(state == Qt::ApplicationActive);
    });
    controller.sendApplicationFocus(
        app.applicationState() == Qt::ApplicationActive);

    // The engine owns the package icon workers. Drain them before destroying their client.
    QtMediaClient mediaClient;
    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral(":/"));

    const bool iconTestPatternEnabled =
        qEnvironmentVariableIntValue("F4_QT_ICON_TEST_PATTERN") != 0;
    auto *iconProvider = new F4IconProvider({}, iconTestPatternEnabled);
    engine.addImageProvider(iconSet.providerId(), iconProvider);
    engine.addImageProvider(F4MenuBitmapProvider::providerId(), new F4MenuBitmapProvider());

#if defined(__USE_QWK)
    qDebug() << "Using QWK";
    QWK::registerTypes(&engine);
#else
    qDebug() << "Using dummy QWK";
    DummyQWK::registerTypes(&engine);
#endif

    engine.addImageProvider(QStringLiteral("f4package"), new F4PackageIconProvider(
        [&mediaClient](const QString &resource, const std::function<bool()> &canceled) {
            return mediaClient.packageIconBlocking(resource, canceled);
        }));
    F4IconSet panelIconSet;
    auto updatePanelIconSet = [&controller, &iconSet, &panelIconSet] {
        const QString catalog = controller.chromeState()->fileGroupIconCatalog();
        panelIconSet.setName(catalog.isEmpty() ? iconSet.name() : catalog);
    };
    updatePanelIconSet();
    QObject::connect(controller.chromeState(), &ChromeStateStore::fileGroupIconCatalogChanged,
                     &panelIconSet, updatePanelIconSet);
    QObject::connect(&iconSet, &F4IconSet::iconSetChanged,
                     &panelIconSet, updatePanelIconSet);
    F4GalleryBridge galleryBridge(&engine, &engine, &panelIconSet, &mediaClient);
    const QPointer<QtMediaClient> mediaClientGuard(&mediaClient);
    controller.setMediaAdvertisementHandler(
        [mediaClientGuard](const QVariantMap &advertisement) {
            if (mediaClientGuard) {
                mediaClientGuard->configure(advertisement);
            }
        });
    QObject::connect(&mediaClient, &QtMediaClient::transportError,
                     &app, [](const QString &message) {
        qWarning().noquote() << "f4 media channel:" << message;
    });
    QObject::connect(&controller, &QtShellController::panelActivationChanged,
                     &galleryBridge,
                     &F4GalleryBridge::synchronizePanelActivation);
    QObject::connect(&controller, &QtShellController::compactMessageApplying,
                     &galleryBridge,
                     &F4GalleryBridge::beginCompactProtocolMessage);
    QObject::connect(&controller, &QtShellController::compactMessageApplied,
                     &galleryBridge,
                     &F4GalleryBridge::handleCompactProtocolMessage);
    QObject::connect(&controller, &QtShellController::messageReceived,
                     &galleryBridge, &F4GalleryBridge::handleDragPrepared);
    QObject::connect(&controller, &QtShellController::panelCatalogChanged,
                     &galleryBridge,
                     &F4GalleryBridge::synchronizePanelCatalog);
    QObject::connect(&controller, &QtShellController::panelCatalogAppendChanged,
                     &galleryBridge,
                     &F4GalleryBridge::synchronizePanelCatalogAppend);
    QObject::connect(&controller, &QtShellController::panelStateChanged,
                     &galleryBridge,
                     &F4GalleryBridge::synchronizePanelState);
    QObject::connect(&galleryBridge, &F4GalleryBridge::uiActionRequested,
                     &controller, &QtShellController::sendUiAction);
    QObject::connect(
        &galleryBridge, &F4GalleryBridge::panelCatalogMetadataRequested,
        &controller, &QtShellController::sendPanelCatalogMetadataRequest);
    QObject::connect(
        &galleryBridge, &F4GalleryBridge::panelCatalogRowsRequested,
        &controller, &QtShellController::sendPanelCatalogRowsRequest);
    QObject::connect(
        &galleryBridge, &F4GalleryBridge::panelGroupPageRequested,
        &controller, &QtShellController::sendPanelGroupPageRequest);
    QObject::connect(&controller, &QtShellController::panelCatalogRowsReceived,
                     &galleryBridge,
                     &F4GalleryBridge::handlePanelCatalogRowsMessage);
    QObject::connect(&controller, &QtShellController::panelGroupPageReceived,
                     &galleryBridge,
                     &F4GalleryBridge::handlePanelGroupPageMessage);
    QObject::connect(
        &controller, &QtShellController::panelCatalogMetadataReceived,
        &galleryBridge,
        &F4GalleryBridge::handlePanelCatalogMetadataMessage);

    // Handshake processing may finish before bridge signal connections are
    // installed. Replay only the two bounded panel streams; never reconstruct
    // or hand the bridge a complete application scene.
    for (int side = 0; side < 2; ++side) {
        const QVariantMap panel = controller.panelCatalogSnapshot(side);
        if (!panel.isEmpty()) {
            galleryBridge.synchronizePanelCatalog(panel);
        }
    }
    F4TextRenderingPolicy textRenderingPolicy;
    if (qEnvironmentVariableIsSet("VTUI_DEBUG"))
        qInfo() << "[FIX:zoin-default] GUI icon theme:" << iconSet.name();
    const QString savedRenderType = savedTheme.value(
        QStringLiteral("fontRenderType")).toString();
    if (!savedRenderType.isEmpty())
        textRenderingPolicy.setRenderTypeByName(savedRenderType);

    WindowGeometryPersistence dialogGeometry(nullptr, parser.value(windowGeometryFileOption));
#if defined(Q_OS_WIN)
    WindowsTerminalZoomShortcut terminalZoomShortcut;
    engine.rootContext()->setContextProperty(QStringLiteral("f4WindowsTerminalZoomShortcut"),
                                             &terminalZoomShortcut);
#endif
    engine.rootContext()->setContextProperty(QStringLiteral("qtDialogGeometry"), &dialogGeometry);
    engine.rootContext()->setContextProperty(QStringLiteral("qtTheme"), &themePersistence);
    engine.rootContext()->setContextProperty(QStringLiteral("qtTextRendering"),
                                              &textRenderingPolicy);
    engine.rootContext()->setContextProperty(QStringLiteral("qtShell"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("qtOfficeMedia"), &mediaClient);
    engine.rootContext()->setContextProperty(QStringLiteral("qtGallery"), &galleryBridge);
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4SlowViewerTransition"),
        qEnvironmentVariable("F4_QT_SLOW_VIEWER_TRANSITION") == QStringLiteral("1"));
    engine.rootContext()->setContextProperty(QStringLiteral("qtIcons"), &iconSet);
    engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontFamily"), guiFontFamily);
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4SystemUiFontFamily"), systemUiFontFamily);
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4SystemMonospaceFontFamily"),
        systemMonospaceFontFamily);
    engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontPixelSize"), guiFontSize);
    engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontSizeExplicit"), parser.isSet(fontSizeOption));
#if defined(Q_OS_MACOS)
    // QFontInfo resolves point-sized native fonts to Qt logical pixels.
    // Display scaling is applied by Qt separately; never multiply by DPR.
    const auto publishSystemFontSizes = [&engine]() {
        const QFont baseFont = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
        const int basePixelSize = QFontInfo(baseFont).pixelSize();
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4SystemUiFontFamily"),
            renderedFontFamily(baseFont, QStringLiteral("sans-serif")));
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4SystemUiFontPixelSize"),
            basePixelSize);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4SystemMonospaceFontPixelSize"),
            basePixelSize);
        if (qEnvironmentVariableIsSet("VTUI_DEBUG"))
            qInfo() << "[FIX:monospace-base-size] default UI/monospace px="
                    << basePixelSize;
    };
    publishSystemFontSizes();
    QObject::connect(&textRenderingPolicy, &F4TextRenderingPolicy::platformFontChanged, &engine,
                    publishSystemFontSizes);
    if (!parser.isSet(fontSizeOption)) {
        engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontPixelSize"),
            QFontInfo(QFontDatabase::systemFont(QFontDatabase::GeneralFont)).pixelSize());
    }
#endif
    QStringList monospaceFamilies;
    for (const QString &family : QFontDatabase::families()) {
        if (QFontDatabase::isFixedPitch(family))
            monospaceFamilies.append(family);
    }
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4MonospaceFontFamilies"), monospaceFamilies);
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4WorktreeBranchName"),
        parser.value(worktreeBranchOption).trimmed());
    engine.rootContext()->setContextProperty(
        QStringLiteral("f4WorktreeBranch"),
        F4WorktreeIdentity::resolveActiveWorktreeBranch(
            {QDir::currentPath(), QCoreApplication::applicationDirPath()}));
#if defined(__USE_QWK)
    const QString platformName = QGuiApplication::platformName();
    const bool useQwkAtRuntime = platformName != QStringLiteral("offscreen")
        && platformName != QStringLiteral("minimal");
    engine.rootContext()->setContextProperty(QStringLiteral("f4UsesQwk"), useQwkAtRuntime);
#else
    engine.rootContext()->setContextProperty(QStringLiteral("f4UsesQwk"), false);
#endif

    const QUrl url(QStringLiteral("qrc:/F4QtHost/qml/main.qml"));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app, [url](QObject *object, const QUrl &objectUrl) {
        if (!object && objectUrl == url) {
            QCoreApplication::exit(3);
        }
    }, Qt::QueuedConnection);

    engine.load(url);
    F4NavigationBenchmarkTrace::event(
        QStringLiteral("qt.startup.qml.loaded"), {}, {
            {QStringLiteral("rootObjectCount"), engine.rootObjects().size()},
        });

    // QQmlApplicationEngine may process platform/socket events while building
    // the object graph. Do not enter app.exec() if that exposed a startup
    // connection error during the synchronous load.
    if (const int exitCode = startupFailureExitCode(); exitCode != 0) {
        return exitCode;
    }

    QQuickWindow *rootWindow = nullptr;
    std::unique_ptr<WindowGeometryPersistence> windowGeometry;
#if defined(Q_OS_MACOS)
    std::unique_ptr<MacApplicationMenu> macApplicationMenu;
#endif
    QTimer startupShowFallback;
    if (!engine.rootObjects().isEmpty()) {
        rootWindow = qobject_cast<QQuickWindow *>(
            engine.rootObjects().constFirst());
        if (rootWindow) {
            windowGeometry =
                std::make_unique<WindowGeometryPersistence>(
                    rootWindow, parser.value(windowGeometryFileOption));
#if defined(Q_OS_MACOS)
            const QPointer<QQuickWindow> settingsWindow(rootWindow);
            MacScrollDiagnostics::start(rootWindow, qEnvironmentVariable("F4_SCROLL_TRACE"));
            const auto showApplicationSettings = [settingsWindow]() {
                if (!settingsWindow) {
                    return;
                }
                if (!QMetaObject::invokeMethod(
                        settingsWindow,
                        "showApplicationSettings",
                        Qt::QueuedConnection)) {
                    qWarning() << "Unable to invoke the QML settings window";
                }
            };
            macApplicationMenu = std::make_unique<MacApplicationMenu>(
                showApplicationSettings, [&controller](const QVariantMap &action) {
                    QTimer::singleShot(0, &controller, [&controller, action]() {
                        controller.sendUiAction(action);
                    });
                }, [iconProvider, &iconSet](const QString &name) {
                    // Use the same bundled glyph renderer as the path dropdown.
                    const auto source = iconSet.rasterizedLucideSource(name, 16, 2.0);
                    const auto image = iconProvider->requestImage(F4IconProvider::routeId(source), nullptr, {});
                    QByteArray png;
                    QBuffer buffer(&png);
                    buffer.open(QIODevice::WriteOnly);
                    image.save(&buffer, "PNG");
                    return png;
                });
            const auto synchronizeMacMenus = [menu = macApplicationMenu.get(), &controller]() {
                menu->synchronize(controller.overlayState()->menuBar());
            };
            QObject::connect(controller.overlayState(), &OverlayStateStore::menuBarChanged,
                             rootWindow, synchronizeMacMenus);
            auto *settingsShortcut = new QShortcut(
                QKeySequence::Preferences, rootWindow);
            QObject::connect(settingsShortcut, &QShortcut::activated,
                             rootWindow, showApplicationSettings);
            const auto installMacApplicationMenu =
                [menu = macApplicationMenu.get(), synchronizeMacMenus]() {
                    if (!menu->install()) {
                        qWarning()
                            << "Unable to install the macOS Settings menu item";
                    }
                    synchronizeMacMenus();
                };
            installMacApplicationMenu();
            // Qt's Cocoa integration finalizes the default application menu
            // when the native event loop starts. Reapply its native metadata
            // after that pass and whenever macOS activates f4 again. The
            // QShortcut above owns keyboard dispatch even if Cocoa rebuilds
            // the application menu around this custom item.
            QTimer::singleShot(0, rootWindow, installMacApplicationMenu);
            QObject::connect(
                &app, &QGuiApplication::applicationStateChanged,
                rootWindow,
                [installMacApplicationMenu](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationActive) {
                        installMacApplicationMenu();
                    }
                });
#endif
            // main.qml starts hidden. Restore its screen, normal geometry and
            // intended window state without presenting the empty shell.
            windowGeometry->restoreDeferred();
            if (F4NavigationBenchmarkTrace::enabled()) {
                const auto traceFrame = [rootWindow](auto signal, const QString &stage) {
                    QObject::connect(rootWindow, signal, rootWindow, [stage]() {
                        F4NavigationBenchmarkTrace::event(stage);
                    }, Qt::DirectConnection);
                };
                traceFrame(&QQuickWindow::beforeFrameBegin, QStringLiteral("qt.frame.begin"));
                traceFrame(&QQuickWindow::beforeSynchronizing, QStringLiteral("qt.frame.sync.begin"));
                traceFrame(&QQuickWindow::afterSynchronizing, QStringLiteral("qt.frame.sync.end"));
                traceFrame(&QQuickWindow::beforeRendering, QStringLiteral("qt.frame.render.begin"));
                traceFrame(&QQuickWindow::afterRendering, QStringLiteral("qt.frame.render.end"));
                traceFrame(&QQuickWindow::afterFrameEnd, QStringLiteral("qt.frame.end"));
            }
            // Request after the catalog transaction has returned to the event
            // loop, including commits that arrive while a frame is finishing.
            QObject::connect(&galleryBridge, &F4GalleryBridge::renderFrameRequested,
                             rootWindow, &QQuickWindow::update, Qt::QueuedConnection);
            QObject::connect(rootWindow, &QQuickWindow::afterSynchronizing,
                             &galleryBridge,
                             &F4GalleryBridge::notifyRenderSynchronized,
                             Qt::DirectConnection);
            QObject::connect(rootWindow, &QQuickWindow::frameSwapped,
                             &galleryBridge,
                             &F4GalleryBridge::captureFrameSwapped,
                             Qt::DirectConnection);

            auto shown = std::make_shared<bool>(false);
            const QPointer<QQuickWindow> guardedWindow(rootWindow);
            const QPointer<WindowGeometryPersistence> guardedGeometry(
                windowGeometry.get());
            const QPointer<QTimer> guardedFallback(&startupShowFallback);
            const auto revealWindow =
                [shown, guardedWindow, guardedGeometry,
                 guardedFallback, &controller,
                 &fatalExitCode](const QString &reason) {
                if (*shown || fatalExitCode != 0
                    || !controller.startupError().isEmpty()
                    || !guardedWindow || !guardedGeometry) {
                    return;
                }
                *shown = true;
                if (guardedFallback)
                    guardedFallback->stop();
                QGuiApplication::setQuitOnLastWindowClosed(true);
                guardedWindow->requestUpdate();
                guardedGeometry->showRestored();
                refreshMacSystemButtonsAfterShow(guardedWindow);
                if (F4NavigationBenchmarkTrace::enabled()) {
                    F4NavigationBenchmarkTrace::event(
                        QStringLiteral("qt.startup.window.shown"), {}, {
                            {QStringLiteral("reason"), reason},
                            {QStringLiteral("visibility"),
                             int(guardedWindow->visibility())},
                        });
                }
            };
            const auto revealAfterSemanticScene =
                [rootWindow, revealWindow, &controller]() {
                if (!controller.initialStateReadyForDisplay()) {
                    return;
                }
                // Store signals are synchronous. Queue one turn so QML's
                // bindings, retained-surface capture and Loader activation
                // finish before the native window becomes visible.
                QTimer::singleShot(0, rootWindow,
                                   [revealWindow]() {
                    revealWindow(QStringLiteral("semantic-scene"));
                });
            };
            QObject::connect(controller.chromeState(),
                             &ChromeStateStore::presentationChanged,
                             rootWindow, revealAfterSemanticScene);
            QObject::connect(controller.surfaceRegistry(),
                             &SurfaceRegistry::shellChanged,
                             rootWindow, revealAfterSemanticScene);
            QObject::connect(controller.surfaceRegistry(),
                             &SurfaceRegistry::documentChanged,
                             rootWindow, revealAfterSemanticScene);
            QObject::connect(controller.surfaceRegistry(),
                             &SurfaceRegistry::operationsQueueChanged,
                             rootWindow, revealAfterSemanticScene);
            QObject::connect(&controller,
                             &QtShellController::panelCatalogChanged,
                             rootWindow,
                             [revealAfterSemanticScene](const QVariantMap &) {
                                 revealAfterSemanticScene();
                             });
            QObject::connect(&controller,
                             &QtShellController::compactPresentationChanged,
                             rootWindow,
                             [revealAfterSemanticScene](const QVariantMap &) {
                                 revealAfterSemanticScene();
                             });

            startupShowFallback.setSingleShot(true);
            // A failed loopback connection has its own 2 s fatal deadline.
            // Keep the visual fallback later so an unreachable core never
            // flashes an empty shell before the process reports the error.
            startupShowFallback.setInterval(3000);
            QObject::connect(&startupShowFallback, &QTimer::timeout,
                             rootWindow, [revealWindow]() {
                // A protocol/version error must not leave a healthy process
                // permanently invisible. The normal path cancels this by
                // making revealWindow idempotent.
                revealWindow(QStringLiteral("timeout"));
            });
            startupShowFallback.start();

            // A very fast core may have published its first scene during QML
            // construction. Handle that race using the same queued reveal.
            revealAfterSemanticScene();
        }
    }

    if (const int exitCode = startupFailureExitCode(); exitCode != 0) {
        return exitCode;
    }
    F4NavigationBenchmarkTrace::event(
        QStringLiteral("qt.startup.event-loop.enter"));
    const int exitCode = app.exec();
    qInfo("[FIX:gui-exit] Qt: event loop returned with exit code %d", exitCode);
    F4NavigationBenchmarkTrace::event(
        QStringLiteral("qt.startup.event-loop.exit"), {}, {
            {QStringLiteral("exitCode"), exitCode},
        });

    if (windowGeometry) {
        windowGeometry->save();
        windowGeometry.reset();
    }

    // Tear down QML while the context objects are still alive. Otherwise the
    // engine reevaluates bindings against null qtShell/qtGallery objects while
    // unwinding the stack, which produces misleading shutdown warnings.
    const auto rootObjects = engine.rootObjects();
    for (QObject *rootObject : rootObjects) {
        delete rootObject;
    }

    return exitCode;
}
