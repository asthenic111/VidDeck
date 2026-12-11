#include "application_log.h"
#include "gui_stall_watchdog.h"
#include "addon_package.h"
#include "addon_runtime_guidance.h"
#include "controller_settings.h"
#include "video_output_settings.h"
#include "gpu_configuration.h"
#include "controller_scaling.h"
#include "controller_window_scaling.h"
#include "controller_fullscreen.h"
#include "language_manager.h"
#include "language_text.h"
#include "main_controller.h"
#include "product_identity.h"
#include "skins/controller_skin.h"
#include "settings_style.h"
#include "user_info.h"

#include <QApplication>
#include <QAbstractNativeEventFilter>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QMessageBox>
#include <QProcess>
#include <QDir>
#include <QStandardPaths>
#include <QStyleHints>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QWindow>

#include <gst/gst.h>

#include <string>
#include <algorithm>

#include <windows.h>

#include "process_exit.h"

namespace {

// Keep this on the GUI thread: execution state belongs to the calling thread.
// This guard neither changes Windows settings nor overrides lock policies.
class DisplayActivityGuard final : public QAbstractNativeEventFilter
{
public:
    explicit DisplayActivityGuard(QApplication &application)
        : application_(application)
    {
        previousState_ = SetThreadExecutionState(
            ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
        if (previousState_ == 0) {
            qWarning() << "DISPLAY_ACTIVITY failed to request display/system wakefulness";
        }
        application_.installNativeEventFilter(this);
    }

    ~DisplayActivityGuard() override
    {
        application_.removeNativeEventFilter(this);
        if (previousState_ != 0) {
            SetThreadExecutionState(previousState_ | ES_CONTINUOUS);
        }
    }

    bool nativeEventFilter(const QByteArray &eventType, void *message,
                           qintptr *result) override
    {
        if (eventType != "windows_generic_MSG" || !message) {
            return false;
        }
        const auto *nativeMessage = static_cast<const MSG *>(message);
        // Windows sends this to the foreground application's window. Other
        // foreground apps and policy-enforced screen savers are outside our
        // control; sleep inhibition alone does not inhibit screen savers.
        if (nativeMessage->message == WM_SYSCOMMAND
            && (nativeMessage->wParam & 0xfff0) == SC_SCREENSAVE) {
            if (result) {
                *result = 0;
            }
            return true;
        }
        return false;
    }

private:
    QApplication &application_;
    EXECUTION_STATE previousState_ = 0;
};

bool configureGStreamerDllSearchPath()
{
    const auto hasRuntime = [](const std::wstring &binDirectory) {
        const std::wstring libraryPath = binDirectory + L"/gstreamer-1.0-0.dll";
        return GetFileAttributesW(libraryPath.c_str()) != INVALID_FILE_ATTRIBUTES;
    };

    std::wstring binDirectory;
    const QDir executable(QCoreApplication::applicationDirPath());
    const bool distributed = vtrpon::isDistributionDirectory(executable.absolutePath());
    if (distributed) {
        const QString binPath = executable.filePath(QStringLiteral("gstreamer/bin"));
        binDirectory = binPath.toStdWString();
        const QString plugins = executable.filePath(
            QStringLiteral("gstreamer/lib/gstreamer-1.0"));
        const QString scanner = executable.filePath(
            QStringLiteral("gstreamer/libexec/gstreamer-1.0/gst-plugin-scanner.exe"));
        SetEnvironmentVariableW(L"GST_PLUGIN_SYSTEM_PATH_1_0",
                                plugins.toStdWString().c_str());
        SetEnvironmentVariableW(L"GST_PLUGIN_PATH_1_0", L"");
        SetEnvironmentVariableW(L"GST_PLUGIN_SCANNER",
                                scanner.toStdWString().c_str());
        const QString originalPath = qEnvironmentVariable("PATH");
        const QString localPath = binPath + QLatin1Char(';') + originalPath;
        SetEnvironmentVariableW(L"PATH", localPath.toStdWString().c_str());
    }
    wchar_t environmentRoot[32768] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"GSTREAMER_1_0_ROOT_MSVC_X86_64", environmentRoot,
        static_cast<DWORD>(std::size(environmentRoot)));
    if (!distributed && length > 0 && length < std::size(environmentRoot)) {
        binDirectory = std::wstring(environmentRoot, length) + L"/bin";
    }

    if (!distributed && !hasRuntime(binDirectory)) {
        binDirectory = VTRPON_GSTREAMER_BIN_DIR;
    }
    return hasRuntime(binDirectory) && SetDllDirectoryW(binDirectory.c_str()) != FALSE;
}

QScreen *fullscreenScreen()
{
    QScreen *mainScreen = QGuiApplication::primaryScreen();
    for (QScreen *screen : QGuiApplication::screens()) {
        if (screen != mainScreen) {
            return screen;
        }
    }
    return mainScreen;
}

void placeWindow(QWidget *window, QScreen *screen, const QRect &geometry)
{
    if (!screen) {
        return;
    }

    window->winId();
    if (QWindow *windowHandle = window->windowHandle()) {
        windowHandle->setScreen(screen);
        windowHandle->setGeometry(geometry);
    }
    window->setGeometry(geometry);
}

void showFullscreenOnScreen(QWidget *window, QScreen *screen)
{
    if (!screen) {
        window->showFullScreen();
        return;
    }

    const QRect geometry = screen->geometry();
    placeWindow(window, screen, geometry);
    window->show();
    placeWindow(window, screen, geometry);
    window->raise();
}

void showControllerOnMainScreen(QWidget *window)
{
    QScreen *mainScreen = QGuiApplication::primaryScreen();
    window->adjustSize();
    window->resize(window->sizeHint().expandedTo(window->minimumSizeHint()));
    if (mainScreen) {
        const QRect available = mainScreen->availableGeometry();
        QRect geometry(QPoint(0, 0), window->size());
        geometry.moveCenter(available.center());
        placeWindow(window, mainScreen, geometry);
    }
    window->showMaximized();
}

qreal controllerScaleForScreen(QScreen *screen)
{
    if (!screen) {
        return 1.0;
    }
    const bool scaleWithResolution = vtrpon::makeControllerSettings()
        .value(QLatin1String(vtrpon::kControllerScaleWithResolutionKey), false).toBool();
    return vtrpon::controllerScaleForGeometry(
        screen->geometry().size(), screen->availableGeometry().size(),
        scaleWithResolution);
}

} // namespace

static int runVidDeck(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // VidDeck 1.18: always dark, whatever Windows uses (light, dark or
    // automatic). Without this the Windows 11 style drew menus, check boxes,
    // scroll bars, title bars and some dialogs light, with unreadable text.
    // Requested before any window or palette exists, so nothing flips later.
    app.styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    // VidDeck 1.11: restart after sleep / hibernation. The previous process
    // still owns the decks, audio devices and the log until it has exited.
    {
        const QStringList arguments = app.arguments();
        const qsizetype waitIndex = arguments.indexOf(QStringLiteral("--wait-pid"));
        bool validPid = false;
        const DWORD pid = waitIndex >= 0 && waitIndex + 1 < arguments.size()
            ? arguments.at(waitIndex + 1).toULong(&validPid) : 0;
        if (validPid && pid != 0) {
            if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
                WaitForSingleObject(process, 60000);
                CloseHandle(process);
            }
        }
    }
    QIcon appIcon;
    for (const int size : {16, 32, 48, 64, 128, 256}) {
        appIcon.addFile(QStringLiteral(":/vtrpon/assets/icons/viddeck/windows/png/VidDeck_%1x%1.png")
                            .arg(size));
    }
    app.setWindowIcon(appIcon);
    vtrpon::initializeProductIdentity();
    app.setApplicationDisplayName(QStringLiteral("VidDeck"));
    app.setApplicationVersion(QStringLiteral(VTRPON_APP_VERSION));
    vtrpon::initializeControllerSettingsLocation();
    const QString cacheDirectory = vtrpon::productCacheDirectory();
    if (QDir().mkpath(cacheDirectory)) {
        const QString registry = QDir(cacheDirectory).filePath(
            QStringLiteral("gstreamer-registry.bin"));
        SetEnvironmentVariableW(L"GST_REGISTRY_1_0", registry.toStdWString().c_str());
        // A GPU or driver change makes the cached decoder list stale.
        vtrpon::refreshGstRegistryForGpuChanges(registry);
    }
    vtrpon::freezeGpuPreferences();
    vtrpon::startApplicationLog();
    // VidDeck 1.31.0: record call stacks and a dump if the GUI freezes.
    vtrpon::startGuiStallWatchdog(QDir(vtrpon::productLocalDataDirectory()).filePath(QStringLiteral("logs")));
    vtrpon::logGpuEnvironment();
    struct LogLifetime {
      ~LogLifetime() { vtrpon::stopApplicationLog(); }
    } logLifetime;
    vtrpon::UiLanguageManager languageManager(&app);
    QString languageError;
    if (!languageManager.initialize(&languageError)) {
        qWarning().noquote() << languageError;
    }
    vtrpon::setUiTextSize(vtrpon::makeControllerSettings().value("accessibility/textSize", 0).toInt());
    vtrpon::setUiScale(controllerScaleForScreen(app.primaryScreen()));
    // Menus and other controls without an explicit QSS font use the app font.
    QFont controllerFont = app.font();
    if (controllerFont.pointSizeF() > 0) {
        controllerFont.setPointSizeF(controllerFont.pointSizeF() * vtrpon::uiScale() * vtrpon::uiTextScale());
    } else {
        controllerFont.setPixelSize(vtrpon::scaleTextPx(controllerFont.pixelSize()));
    }
    app.setFont(controllerFont);
    if (const QScreen *screen = app.primaryScreen()) {
        qInfo() << "CONTROLLER_SCALE logicalScreen=" << screen->geometry().size()
                << "available=" << screen->availableGeometry().size()
                << "devicePixelRatio=" << screen->devicePixelRatio()
                << "uiScale=" << vtrpon::uiScale();
    }
    QString skinError;
    if (!vtrpon::applyControllerSkin(
            app, vtrpon::configuredControllerSkinKey(), &skinError)) {
        qWarning().noquote() << skinError;
    }
    // Windows supplies separate class fonts for menus.
    app.setFont(controllerFont, "QMenuBar");
    app.setFont(controllerFont, "QMenu");

    const QString addonState = vtrpon::addons::stateDirectory(
        QCoreApplication::applicationDirPath());
    const bool addonJobPending = !vtrpon::addons::pendingJobs(
        QCoreApplication::applicationDirPath()).isEmpty();
    const auto showAddonStartupMessage = [&app](QMessageBox::Icon icon, const QString &text) {
        QMessageBox message(icon, vtrpon::uiText("settings.addons.title"), text, QMessageBox::Ok);
        message.setObjectName(QStringLiteral("addonStartupDialog"));
        message.setPalette(vtrpon::controllerSkinPalette(
            app, vtrpon::ControllerSkinPalette::VtrPonClasic));
        message.setStyleSheet(vtrpon::settingsStyleSheet(message.objectName()));
        message.exec();
    };
    QString addonRestartError;
    const QString errorPrefix = QStringLiteral("--addon-restart-error=");
    for (const auto &argument : app.arguments()) {
        if (argument.startsWith(errorPrefix)) addonRestartError = argument.sliced(errorPrefix.size());
    }
    if (!addonRestartError.isEmpty()) {
        showAddonStartupMessage(QMessageBox::Warning,
            vtrpon::uiText("settings.addons.restart_failed").arg(addonRestartError));
        if (addonJobPending) return 1;
    } else if (addonJobPending ||
               (!app.arguments().contains(QStringLiteral("--addon-restart-complete")) &&
                vtrpon::addons::restartInProgress(QCoreApplication::applicationDirPath()))) {
        QString error;
        const bool launched = vtrpon::addons::requestRestart(
            QCoreApplication::applicationDirPath(), app.arguments().mid(1), QDir::currentPath(), &error);
        showAddonStartupMessage(launched ? QMessageBox::Information : QMessageBox::Warning,
            launched ? vtrpon::uiText("settings.addons.startup_resuming") :
                vtrpon::uiText("settings.addons.restart_failed").arg(error + QStringLiteral("\n") + addonState));
        return launched ? 0 : 1;
    }

    if (!configureGStreamerDllSearchPath()) {
        QWidget startupErrorWindow;
        startupErrorWindow.setObjectName(
            QStringLiteral("controllerWindow"));
        startupErrorWindow.setAttribute(Qt::WA_StyledBackground, true);
        startupErrorWindow.setWindowTitle(
            vtrpon::uiText("window.controller.title"));
        startupErrorWindow.setMinimumWidth(vtrpon::scalePx(760));

        UserInfoCenter userInfoCenter(&startupErrorWindow);
        auto *layout = new QVBoxLayout(&startupErrorWindow);
        layout->setContentsMargins(vtrpon::scalePx(10),
                                   vtrpon::scalePx(10),
                                   vtrpon::scalePx(10),
                                   vtrpon::scalePx(10));
        layout->addWidget(new UserInfoBar(&userInfoCenter,
                                          &startupErrorWindow));
        userInfoCenter.showError(
            QStringLiteral("SYSTEM"),
            vtrpon::LocalizedText("startup.gstreamer_runtime_missing"));
        showControllerOnMainScreen(&startupErrorWindow);
        const int exitCode = app.exec();
        vtrpon::stopGuiStallWatchdog();
        return exitCode;
    }

    gst_init(&argc, &argv);
    vtrpon::attachGStreamerLog();
    QCommandLineParser commandLine;
    commandLine.setApplicationDescription(
        vtrpon::uiText("application.description"));
    commandLine.addHelpOption();
    QCommandLineOption addonRestartComplete(QStringLiteral("addon-restart-complete"));
    addonRestartComplete.setFlags(QCommandLineOption::HiddenFromHelp);
    commandLine.addOption(addonRestartComplete);
    QCommandLineOption addonRestartFailure(QStringLiteral("addon-restart-error"), QString(), QStringLiteral("detail"));
    addonRestartFailure.setFlags(QCommandLineOption::HiddenFromHelp);
    commandLine.addOption(addonRestartFailure);
    QCommandLineOption waitPidOption(QStringLiteral("wait-pid"), QString(), QStringLiteral("pid"));
    waitPidOption.setFlags(QCommandLineOption::HiddenFromHelp);
    commandLine.addOption(waitPidOption);
    QCommandLineOption openProjectOption(QStringLiteral("open-project"),
        QStringLiteral("Open this VidDeck project instead of showing the project list."),
        QStringLiteral("path"));
    commandLine.addOption(openProjectOption);
    const QCommandLineOption output4kOption(
        QStringLiteral("program-output-4k"),
        vtrpon::uiText("application.option.program_output_4k"));
    commandLine.addOption(output4kOption);
    commandLine.process(app);
    // Read by MainController at startup.
    app.setProperty("viddeckStartupProject", commandLine.value(openProjectOption));
    const bool use4kProgramOutput = vtrpon::initializeProgramOutputResolution(
        commandLine.isSet(output4kOption));

    DisplayActivityGuard displayActivityGuard(app);

    QWidget videoWindow;
    videoWindow.setWindowTitle(vtrpon::uiText("window.player.title"));
    videoWindow.setWindowFlag(Qt::FramelessWindowHint, true);
    videoWindow.setObjectName(QStringLiteral("programVideoWindow"));
    videoWindow.setCursor(Qt::BlankCursor);
    videoWindow.setAttribute(Qt::WA_NativeWindow, true);
    videoWindow.winId();

    auto *controlWindow = new QWidget;
    controlWindow->setObjectName(QStringLiteral("controllerWindow"));
    controlWindow->setAttribute(Qt::WA_StyledBackground, true);
    controlWindow->setAttribute(Qt::WA_DeleteOnClose, true);
    controlWindow->setWindowTitle(vtrpon::uiText("window.controller.title"));
    controlWindow->setMinimumWidth(vtrpon::scalePx(664));

    if (vtrpon::currentExternalVideoOutputDisabled()) {
        // VidDeck 1.30.0 "Do not output": place the ON AIR window on its
        // display without showing it. It appears there when output is
        // turned on again.
        if (QScreen *screen = fullscreenScreen()) placeWindow(&videoWindow, screen, screen->geometry());
        videoWindow.setProperty("viddeckShowWhenOutputEnabled", true);
    } else {
        showFullscreenOnScreen(&videoWindow, fullscreenScreen());
    }
    MainController controller(&videoWindow, controlWindow,
                              use4kProgramOutput, &languageManager);
    if (!controller.isAvailable()) {
        videoWindow.hide();
    }

    QObject::connect(controlWindow, &QObject::destroyed, &app, &QApplication::quit);
    QObject::connect(
        &languageManager, &vtrpon::UiLanguageManager::languageChanged,
        controlWindow, [&videoWindow, controlWindow] {
            videoWindow.setWindowTitle(vtrpon::uiText("window.player.title"));
            // VidDeck: the Controller title (with the project name) is set
            // by MainController on language change.
        });

    showControllerOnMainScreen(controlWindow);
    // VidDeck 1.36.5: fullscreen Controller (Settings > Appearance), and F11
    // to switch it for now.
    if (vtrpon::savedControllerFullscreen()) controlWindow->showFullScreen();
    auto *fullscreenShortcut = new QShortcut(QKeySequence(Qt::Key_F11), controlWindow);
    fullscreenShortcut->setContext(Qt::WindowShortcut);
    fullscreenShortcut->setAutoRepeat(false);
    QObject::connect(fullscreenShortcut, &QShortcut::activated, controlWindow, [controlWindow] {
        vtrpon::setControllerFullscreen(controlWindow, !controlWindow->isFullScreen());
    });
    // Windows delivers the maximized client geometry after showMaximized().
    QTimer::singleShot(0, controlWindow, [controlWindow] {
        new vtrpon::ControllerWindowScaling(controlWindow);
    });
    vtrpon::logStartupSnapshot(QStringLiteral("controller-ready"));
    new vtrpon::AddonRuntimeStartupWarning(controlWindow);
    const int exitCode = app.exec();
    vtrpon::stopGuiStallWatchdog();
    return exitCode;
}

int main(int argc, char *argv[])
{
    // Every window, deck and the QApplication are gone when runVidDeck
    // returns. VidDeck 1.36.9: skip the DLL unload, where a GPU driver could
    // crash after a clean shutdown (process_exit.h).
    vtrpon::endProcessWithoutDriverTeardown(runVidDeck(argc, argv));
}
