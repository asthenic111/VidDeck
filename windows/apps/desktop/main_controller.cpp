#include "media_library_panel.h"
#include "clip_removal_confirm.h"
#include "power_resume_monitor.h"
#include "gpu_configuration.h"
#include <QProcess>
#include "multi_output_window.h"
#include "playlist_item_delegate.h"
#include "audio_channel_window.h"
#include "audio_output_settings.h"
#include "controller_settings.h"
#include "test_pattern_store.h"
#include "program_gpu_compositor.h"
#include "main_controller.h"
#include "display_recommendation.h"
#include "macro_editor_window.h"
#include "macro_runner.h"
#include "application_log.h"
#include "addon_package.h"
#include "settings_style.h"
#include "about_window.h"
#include "application_shutdown_deadline.h"
#include "background_io_queue.h"
#include "media_thumbnailer.h"
#include "audio_output_coordinator.h"
#include <QJsonDocument>

#include "controller_numpad_entry.h"
#include "controller_shortcuts.h"
#include "large_dialog.h"
#include "midi_control_input.h"
#include "streamdeck_controller.h"
#include "streamdeck_device.h"
#include <QElapsedTimer>
#include <QScopeGuard>
#include <cmath>
#include "controller_operations.h"
#include "controller_settings_dialog.h"
#include "controller_settings_io.h"
#include "skins/controller_skin.h"
#include <QApplication>
#include <QMessageBox>
#include <QKeySequence>
#include "edit_panel.h"
#include "edit_session_controller.h"
#include "image_add_dialog.h"
#include "image_add_registration.h"
#include "media_import_queue.h"
#include "network_time_clock.h"
#include "system_load_widget.h"
#include "playlist_document_io.h"
#include "playlist_item.h"
#include "playlist_model.h"
#include "playlist_thumbnail_store.h"
#include "playlist_panel.h"
#include "program_panel.h"
#include "program_playout_controller.h"
#include "switcher_control.h"
#include "sync_runtime.h"
#include "footer_tooltip.h"
#include <QFontMetrics>
#include "user_info.h"
#include "playout_resources.h"
#include "sync_settings_page.h"
#include "user_info.h"
#include "network_video.h"
#include "view_menu_controller.h"
#include "controller_scaling.h"
#include "language_manager.h"
#include "language_text.h"
#include "preview_guides.h"
#include "ndi_outputs.h"
#include "preview_output.h"
#include "preview_output_settings_page.h"
#include "project_store.h"

#include <QAction>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>
#include <QHBoxLayout>
#include <QHash>
#include <QMenu>
#include <QMenuBar>
#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyleOptionButton>
#include <QSettings>
#include <QSet>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QScreen>
#include <QWindow>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>

namespace {

class SettingsButton final : public QPushButton {
public:
  explicit SettingsButton(QWidget *parent) : QPushButton(parent) {
    setObjectName(QStringLiteral("controllerSettingsButton"));
    setFocusPolicy(Qt::TabFocus);
    setFixedSize(vtrpon::scalePx(32), vtrpon::scalePx(24));
    setCursor(Qt::PointingHandCursor);
  }

protected:
  void paintEvent(QPaintEvent *event) override {
    QPushButton::paintEvent(event);
    QStyleOptionButton option;
    initStyleOption(&option);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(rect().center() + QPointF(0.5, 0.5));
    const qreal scale = vtrpon::scalePx(18) / 20.0;
    painter.scale(scale, scale);
    QPainterPath gear;
    constexpr qreal pi = 3.14159265358979323846;
    for (int point = 0; point < 32; ++point) {
      const qreal angle = (point - 0.5) * pi / 16.0;
      const qreal radius = point % 4 < 2 ? 9.5 : 7.0;
      const QPointF vertex(radius * std::cos(angle), radius * std::sin(angle));
      if (point == 0) gear.moveTo(vertex);
      else gear.lineTo(vertex);
    }
    gear.closeSubpath();
    gear.addEllipse(QPointF(0, 0), 3.2, 3.2);
    gear.setFillRule(Qt::OddEvenFill);
    painter.fillPath(gear, option.palette.buttonText());
  }
};

enum class PlaylistRestoreSource {
  ManualImport,
  PreviousSession,
  Project,     // VidDeck: open a project file
  NewProject,  // VidDeck: start an empty project and save it
};

QString previousSessionFilePath() {
  const QString dataDirectory =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return dataDirectory.isEmpty()
             ? QString()
             : QDir(dataDirectory).filePath(
                   QStringLiteral("previous-session.json"));
}

} // namespace

class MainController::Impl final : public QObject {
public:
  Impl(QWidget *videoWindow, QWidget *controlWindow, bool use4kProgramOutput,
       vtrpon::UiLanguageManager *languageManager)
      : videoWindow_(videoWindow), controlWindow_(controlWindow),
        languageManager_(languageManager),
        operations_(new ControllerOperations(this)),
        userInfoCenter_(new UserInfoCenter(this)),
        playlistModel_(new PlaylistModel(this)),
        mediaImports_(new MediaImportQueue(playlistModel_, this)),
        editPanel_(new EditPanel(userInfoCenter_, controlWindow, operations_)),
        playlistPanel_(new PlaylistPanel(playlistModel_, controlWindow, true,
                                         userInfoCenter_, true, operations_)),
        programPanel_(new ProgramPanel(controlWindow, operations_)),
        editController_(new EditSessionController(editPanel_, playlistPanel_,
                                                   playlistModel_, this)),
        programController_(new ProgramPlayoutController(
            videoWindow, programPanel_, playlistPanel_, playlistModel_,
            userInfoCenter_, use4kProgramOutput, this)),
        switcherController_(new vtrpon::SwitcherController(
            programController_, this)) {

    fileIo_ = new BackgroundIoQueue(this);
    // VidDeck 1.39.0: NDI destinations are one list (Settings > NDI). The
    // first start moves the names of 1.38 into it, before the outputs read
    // their settings.
    vtrpon::savedNdiOutputs();
    // VidDeck 1.16.1: a clip open in EDIT that goes ON AIR is applied and
    // released from EDIT first, so ON AIR plays what EDIT showed.
    programController_->setBeforeOnAirHook([this](quint64 itemId) {
      return editController_ && editController_->applyBeforeOnAir(itemId);
    });
    // VidDeck 1.14.1: keep CPU / GPU / memory for playout (Settings > GPU).
    vtrpon::applyPlayoutResourcePolicy(
        vtrpon::readPrioritizePlayout(vtrpon::makeControllerSettings()));
    // VidDeck redundancy (off until enabled in Settings > Redundancy).
    sync_ = new SyncRuntime({operations_, playlistModel_, playlistPanel_, programController_,
                             switcherController_, userInfoCenter_}, this);
    // VidDeck 1.23.0: the secondary follows the primary's Audio Only mode.
    sync_->audioOnlyProvider = [this] { return projectAudioOnly_; };
    connect(sync_, &SyncRuntime::peerAudioOnlyReceived, this,
            [this](bool audioOnly) { setProjectAudioOnly(audioOnly); });
    // VidDeck 1.26: the secondary follows the primary's MULTI mode (its own
    // OUT 2 / OUT 3 outputs play the rows with the row clock).
    sync_->multiProvider = [this] { return multiViewActive(); };
    connect(sync_, &SyncRuntime::peerMultiReceived, this, [this](bool multi) {
      if (closing_) return;
      if (!multi && !multiOutputWindow_) return;
      ensureMultiOutputWindow();
      if (!multiOutputWindow_ || multiOutputWindow_->multiDeckMode() == multi) return;
      qInfo() << "SYNC MULTI mode from the primary:" << multi;
      multiOutputWindow_->setMultiDeckMode(multi);
      updateVideoOutputModeButtons();
    });
    connect(sync_, &SyncRuntime::projectReplaced, this, [this] {
      // The other PC's project: Save must not overwrite this PC's file.
      currentProjectPath_.clear();
      updateProjectTitle();
    });
    QTimer::singleShot(0, sync_, [this] { sync_->applySettings(); });
    // VidDeck 1.23.2: no project to the other PC before the startup project
    // is loaded (released by finishStartupOpen; 30 s at the latest).
    sync_->setProjectHold(true);
    QTimer::singleShot(30000, this, [this] { if (sync_) sync_->setProjectHold(false); });
    // Only content changes invalidate a pending import. Playback references are
    // rechecked separately immediately before the model commit.
    const auto edited = [this] {
      ++playlistRevision_;
      scheduleProjectTitleUpdate();
      if (sync_) sync_->projectEdited();
    };
    connect(playlistModel_, &PlaylistModel::itemAdded, this, edited);
    connect(playlistModel_, &PlaylistModel::itemRemoved, this, edited);
    connect(playlistModel_, &PlaylistModel::itemMoved, this, edited);
    connect(playlistModel_, &PlaylistModel::itemMovedToPlaylist, this, edited);
    connect(playlistModel_, &PlaylistModel::itemChanged, this, edited);
    connect(playlistModel_, &PlaylistModel::playlistAdded, this, edited);
    connect(playlistModel_, &PlaylistModel::playlistRemoved, this, edited);
    connect(playlistModel_, &PlaylistModel::playlistNameChanged, this, edited);
    connect(playlistModel_, &PlaylistModel::activePlaylistChanged, this, edited);
    connect(playlistModel_, &PlaylistModel::modelReset, this, edited);
    connect(playlistModel_, &PlaylistModel::macrosChanged, this, edited);
    connect(mediaImports_, &MediaImportQueue::importsFailed, this,
            [this](const QStringList &failures) {
      userInfoCenter_->showWarning(QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.add_media.some_failed"),
          failures.join(QLatin1Char('\n')));
    });
    videoWindow_->installEventFilter(this);
    controlWindow_->installEventFilter(this);

    auto *windowLayout = new QVBoxLayout(controlWindow_);
    windowLayout->setContentsMargins(0, 0, 0, 0);
    windowLayout->setSpacing(0);

    auto *menuBar = new QMenuBar(controlWindow_);
    menuBar->setObjectName(QStringLiteral("applicationMenuBar"));
    fileMenu_ = menuBar->addMenu(QString());
    fileMenu_->setObjectName(QStringLiteral("fileMenu"));

    // VidDeck projects.
    newProjectAction_ = fileMenu_->addAction(QString());
    newProjectAction_->setObjectName(QStringLiteral("newProjectAction"));
    newProjectAction_->setShortcut(QKeySequence::New);
    openProjectAction_ = fileMenu_->addAction(QString());
    openProjectAction_->setObjectName(QStringLiteral("openProjectAction"));
    openProjectAction_->setShortcut(QKeySequence::Open);
    saveProjectAction_ = fileMenu_->addAction(QString());
    saveProjectAction_->setObjectName(QStringLiteral("saveProjectAction"));
    saveProjectAction_->setShortcut(QKeySequence::Save);
    saveProjectAsAction_ = fileMenu_->addAction(QString());
    saveProjectAsAction_->setObjectName(QStringLiteral("saveProjectAsAction"));
    saveProjectAsAction_->setShortcut(QKeySequence::SaveAs);
    projectFolderAction_ = fileMenu_->addAction(QString());
    projectFolderAction_->setObjectName(QStringLiteral("projectFolderAction"));
    connect(newProjectAction_, &QAction::triggered, this, [this] { requestNewProject(); });
    connect(openProjectAction_, &QAction::triggered, this, [this] { showProjectLauncher(false); });
    connect(saveProjectAction_, &QAction::triggered, this, [this] { (void)saveProject(); });
    connect(saveProjectAsAction_, &QAction::triggered, this, [this] { (void)saveProjectAs(); });
    connect(projectFolderAction_, &QAction::triggered, this,
            [this] { (void)vtrpon::chooseProjectFolder(controlWindow_); });
    fileMenu_->addSeparator();
    addFileAction_ = fileMenu_->addAction(QString());
    fileMenu_->addSeparator();
    exportPlaylistAction_ = fileMenu_->addAction(QString());
    exportPlaylistAction_->setObjectName(
        QStringLiteral("exportPlaylistAction"));
    importPlaylistAction_ = fileMenu_->addAction(QString());
    importPlaylistAction_->setObjectName(
        QStringLiteral("importPlaylistAction"));
    restorePreviousSessionAction_ = fileMenu_->addAction(QString());
    restorePreviousSessionAction_->setObjectName(
        QStringLiteral("restorePreviousSessionAction"));
    fileMenu_->addSeparator();
    exportSettingsAction_ = fileMenu_->addAction(QString());
    exportSettingsAction_->setObjectName(QStringLiteral("exportSettingsAction"));
    importSettingsAction_ = fileMenu_->addAction(QString());
    importSettingsAction_->setObjectName(QStringLiteral("importSettingsAction"));
    connect(exportSettingsAction_, &QAction::triggered, this, [this] { exportSettings(); });
    connect(importSettingsAction_, &QAction::triggered, this, [this] { importSettings(); });
    fileMenu_->addSeparator();
    settingsAction_ = fileMenu_->addAction(QString());
    settingsAction_->setObjectName(QStringLiteral("settingsAction"));
    settingsAction_->setAutoRepeat(false);
    fileMenu_->addSeparator();
    exitAction_ = fileMenu_->addAction(QString());
    operations_->bindMember(ControllerOperations::Action::AddFilesDialog, this,
                            &Impl::registerPlaylistItems);
    operations_->bindMember(ControllerOperations::Action::Exit, controlWindow,
                            &QWidget::close);
    operations_->setGuard<>(ControllerOperations::Action::OpenSettings, this,
        [this] { return controlWindow_ && !closing_ && !activeSettingsDialog_; });
    operations_->bind<>(ControllerOperations::Action::OpenSettings, this,
        [this] { showSettings(); });
    connect(addFileAction_, &QAction::triggered, this, [this] {
      (void)operations_->executeFrom("Menu", ControllerOperations::Action::AddFilesDialog);
    });
    connect(exportPlaylistAction_, &QAction::triggered, this,
            &Impl::exportPlaylist);
    connect(importPlaylistAction_, &QAction::triggered, this,
            &Impl::importPlaylist);
    connect(restorePreviousSessionAction_, &QAction::triggered, this,
            &Impl::restorePreviousSession);
    connect(settingsAction_, &QAction::triggered, this,
            [this] { (void)operations_->executeFrom("Menu", ControllerOperations::Action::OpenSettings); });
    connect(exitAction_, &QAction::triggered, this, [this] {
      (void)operations_->executeFrom("Menu", ControllerOperations::Action::Exit);
    });
    createEditMenu(menuBar);
    menuBar->addMenu(playlistPanel_->bulkOperationsMenu());
    createOnAirMenu(menuBar);
    viewMenuController_ = new vtrpon::ViewMenuController(
        menuBar, videoWindow_, controlWindow_, this);
    viewMenuController_->bindOperations(operations_);
    viewMenuController_->refuseDisplayChange = [this] {
      return rejectWhileOnAir("output.on_air.no_display_change");
    };
    {
      // VidDeck 1.29: View > Fullscreen has a submenu per output while
      // multi-output runs.
      vtrpon::AuxOutputMenuHooks hooks;
      hooks.active = [this] { return multiOutputWindow_ && multiOutputWindow_->multiModeActive(); };
      hooks.enabled = [this](int deck) { return multiOutputWindow_ && multiOutputWindow_->deckEnabled(deck); };
      hooks.target = [this](int deck) {
        return multiOutputWindow_ ? multiOutputWindow_->deckTargetLabel(deck) : QString();
      };
      hooks.monitor = [this](int deck) {
        return multiOutputWindow_
            && multiOutputWindow_->config().aux[size_t(deck)].target == vtrpon::AuxOutputTarget::Monitor;
      };
      hooks.screen = [this](int deck) {
        return multiOutputWindow_ ? multiOutputWindow_->config().aux[size_t(deck)].screenName : QString();
      };
      hooks.setScreen = [this](int deck, const QString &screen) {
        if (multiOutputWindow_) multiOutputWindow_->setAuxScreen(deck, screen);
      };
      hooks.fitAspect = [this](int deck) {
        return multiOutputWindow_ && multiOutputWindow_->config().aux[size_t(deck)].fitAspect;
      };
      hooks.setFitAspect = [this](int deck, bool fit) {
        if (multiOutputWindow_) multiOutputWindow_->setAuxFitAspect(deck, fit);
      };
      hooks.window = [this](int deck) -> QWidget * {
        return multiOutputWindow_ ? multiOutputWindow_->deck(deck)->outputWindow() : nullptr;
      };
      viewMenuController_->setAuxOutputMenuHooks(std::move(hooks));
    }
    previewGuides_ = new vtrpon::PreviewGuideController(
        menuBar->findChild<QMenu *>(QStringLiteral("viewMenu")),
        editPanel_->findChild<QWidget *>(QStringLiteral("editMonitor")),
        programPanel_->findChild<QWidget *>(QStringLiteral("onAirMonitor")),
        this);
    // VidDeck 1.29: OUT 2 / OUT 3 of the 4-split view show the ON AIR guides.
    for (const char *name : {"onAirAuxMonitor2", "onAirAuxMonitor3"})
      previewGuides_->addProgramMonitor(programPanel_->findChild<QWidget *>(QString::fromLatin1(name)));
    // VidDeck 1.36.12: TC / remaining / total / REMAIN TIMER on the ON AIR preview.
    // VidDeck 1.38.0: preview output (screens / NDI) with the same counters.
    previewOutput_ = new vtrpon::PreviewOutputController(
        controlWindow_,
        [this](const std::vector<vtrpon::PreviewOutputTarget> &targets) {
          std::vector<DualDeckPlayer::PreviewOutputWindow> windows;
          for (const auto &target : targets) windows.push_back({target.window, target.guides});
          if (programController_) programController_->setPreviewOutputTargets(windows);
        },
        this);
    connect(programPanel_, &ProgramPanel::previewCountersChanged, this, [this] {
      const auto counters = programPanel_->previewCounters();
      if (previewGuides_) previewGuides_->setProgramCounters(counters);
      if (previewOutput_) previewOutput_->setCounters(counters);
    });
    previewGuides_->setGuidesChanged([this] {
      if (previewOutput_) previewOutput_->setGuides(previewGuides_->guideFlags());
    });
    previewOutput_->setGuides(previewGuides_->guideFlags());
    // VidDeck 1.39.0: a destination chosen or renamed anywhere reaches
    // ON AIR, Preview Output and OUT 2 / OUT 3 at once.
    connect(vtrpon::NdiOutputsNotifier::instance(), &vtrpon::NdiOutputsNotifier::changed, this, [this] {
      vtrpon::applyNetworkVideoSettings(vtrpon::savedNetworkVideoSettings());
      if (previewOutput_) previewOutput_->applySettings(vtrpon::savedPreviewOutputSettings());
      if (multiOutputWindow_) multiOutputWindow_->reloadNdiDestinations();
    });
    previewGuides_->setCounterKindsChanged(
        [this](int kinds) { programPanel_->setPreviewCounterKinds(kinds); });
    retranslateUi();
    // VidDeck 1.29: no Tools menu. Audio Channels, Keystone and
    // Multi-Output are pages of Settings; clock sync is in Settings > Time.
    initializeMacros();
    testPatternMenu_ = menuBar->addMenu(vtrpon::uiText("menu.tools.test_pattern"));
    testPatternMenu_->setObjectName(QStringLiteral("testPatternMenu"));
    rebuildTestPatternMenu();
    // Outputs 2/3 and the ON AIR keystone must run from startup.
    QTimer::singleShot(0, this, [this] { ensureMultiOutputWindow(); });
    setupMediaLibrary();
    connect(programPanel_, &ProgramPanel::channelMixerRequested, this, [this] {
      showSettings(QStringLiteral("audio_channels"), 0);
    });
    updateAudioChannelModeButtons(vtrpon::savedAudioRoutingConfig().multichannel);
    connect(programPanel_, &ProgramPanel::videoOutputRequested, this, [this] {
      showSettings(QStringLiteral("multi_output"));
    });

    helpMenu_ = menuBar->addMenu(QString());
    helpMenu_->setObjectName(QStringLiteral("helpMenu"));
    vtrpon::installLogViewer(helpMenu_, controlWindow, languageManager_, fileIo_);
    // VidDeck 1.22.0: the bilingual (English / Japanese) user manual, a PDF
    // installed next to viddeck.exe and opened in the default PDF viewer.
    manualAction_ = helpMenu_->addAction(QString());
    manualAction_->setObjectName(QStringLiteral("manualAction"));
    connect(manualAction_, &QAction::triggered, this, [this] {
      const QString path = QDir(QCoreApplication::applicationDirPath())
                               .filePath(QStringLiteral("manual/VidDeck-Manual.pdf"));
      if (!QFileInfo::exists(path) ||
          !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        QMessageBox::warning(controlWindow_, vtrpon::uiText("menu.help.manual"),
                             vtrpon::uiText("about.open_failed").arg(QDir::toNativeSeparators(path)));
    });
    aboutAction_ = helpMenu_->addAction(QString());
    aboutAction_->setObjectName(QStringLiteral("aboutAction"));
    connect(aboutAction_, &QAction::triggered, this, [this] {
      if (!aboutWindow_) aboutWindow_ = new vtrpon::AboutWindow(controlWindow_);
      aboutWindow_->retranslate();
      aboutWindow_->show();
      aboutWindow_->raise();
      aboutWindow_->activateWindow();
    });
    retranslateUi();
    savedProjectContent_.reset();  // start untitled; dirty once it has content
    updateProjectTitle();
    // VidDeck: offer the project list once the Controller is on screen,
    // unless a project was given (the restart after sleep reopens it).
    // VidDeck 1.23.2: with redundancy, no list: the leading PC's project
    // or the last project (see decideStartupProject).
    QTimer::singleShot(400, this, [this] {
      // VidDeck 1.18: warn first when the Controller's display is not the
      // recommended 1920x1080 at 100 % (the UI has been shrunk to fit).
      vtrpon::showControllerDisplayRecommendation(controlWindow_);
      QElapsedTimer waited;
      waited.start();
      continueStartupProject(waited);
    });

    operations_->setLogContextProvider([this] {
      return QStringLiteral(
                 "playlist=%1 selected=%2 onAir=%3 edit=%4 dsk=%5")
          .arg(playlistModel_->activePlaylistNumber())
          .arg(playlistPanel_ ? playlistPanel_->selectedItemId() : 0)
          .arg(playlistModel_->onAirItemId())
          .arg(playlistModel_->editItemId())
          .arg(playlistModel_->dskItemId());
    });
    const auto logItem = [this](quint64 id) {
      const auto item = playlistModel_->itemState(id);
      if (!item)
        return;
      const auto &v = item->settings;
      qInfo() << "ITEM" << id << item->filePath << item->displayName
              << "playlist=" << item->playlistNumber << "inMs=" << v.inPointMs
              << "outMs=" << v.outPointMs.value_or(-1)
              << "startMode=" << static_cast<int>(v.startMode)
              << "endMode=" << static_cast<int>(v.endMode)
              << "repeat=" << v.repeatCount
              << "repeatEnd=" << static_cast<int>(v.repeatEndMode)
              << "goto=" << v.gotoTargetItemId
              << "volumeTenthsDb=" << v.nominalVolumeTenthsDb
              << "fadeIn=" << v.fadeInEnabled << v.fadeInDurationMs
              << "fadeOut=" << v.fadeOutEnabled << v.fadeOutDurationMs
              << "crossfade=" << v.endCrossfadeEnabled
              << v.endCrossfadeDurationMs;
    };
    connect(playlistModel_, &PlaylistModel::itemAdded, this, logItem);
    connect(playlistModel_, &PlaylistModel::itemReplaced, this, logItem);
    connect(playlistModel_, &PlaylistModel::itemSettingsChanged, this,
            [this, logItem](quint64 id, const PlaylistItemSettings &) {
              // Collapse slider updates and preserve the final settings for
              // each item.
              auto *&timer = itemLogTimers_[id];
              if (!timer) {
                timer = new QTimer(this);
                timer->setSingleShot(true);
                connect(timer, &QTimer::timeout, this,
                        [logItem, id] { logItem(id); });
              }
              timer->start(250);
            });
    connect(playlistModel_, &PlaylistModel::itemRemoved, this,
            [this](quint64 id, int) { delete itemLogTimers_.take(id); });
    const auto logInventory = [this, logItem] {
      const auto snapshot = playlistModel_->snapshot();
      for (const auto &item : snapshot.items)
        logItem(item.id);
    };
    connect(playlistModel_, &PlaylistModel::modelReset, this, logInventory);
    connect(menuBar->findChild<QAction *>("debugModeAction"), &QAction::toggled,
            this, [this, logInventory](bool enabled) {
              if (!enabled)
                return;
              qInfo().noquote()
                  << "DEBUG snapshot"
                  << QStringLiteral("onAir=%1 cue=%2 edit=%3 dsk=%4")
                         .arg(playlistModel_->onAirItemId())
                         .arg(playlistModel_->cueItemId())
                         .arg(playlistModel_->editItemId())
                         .arg(playlistModel_->dskItemId());
              logInventory();
              qInfo() << "OUTPUT device="
                      << programController_->appliedProgramOutputDevice()
                      << "status="
                      << programController_->programOutputDeviceStatusKey();
            });
    const auto logState = [this](const char *name, quint64 previous,
                                 quint64 current) {
      qInfo() << "STATE" << name << "previous=" << previous
              << "current=" << current
              << "cueState=" << static_cast<int>(playlistModel_->cueState());
    };
    connect(playlistModel_, &PlaylistModel::onAirStateChanged, this,
            [logState](quint64 before, quint64 after) {
              logState("ON_AIR", before, after);
            });
    connect(playlistModel_, &PlaylistModel::cueStateChanged, this,
            [logState](quint64 before, quint64 after) {
              logState("CUE", before, after);
            });
    connect(playlistModel_, &PlaylistModel::editStateChanged, this,
            [logState](quint64 before, quint64 after) {
              logState("EDIT", before, after);
            });
    connect(playlistModel_, &PlaylistModel::dskStateChanged, this,
            [logState](quint64 before, quint64 after) {
              logState("DSK", before, after);
            });
    connect(playlistModel_, &PlaylistModel::itemAdded, this,
            [this](quint64 id) {
              const auto item = playlistModel_->itemState(id);
              if (item)
                qInfo() << "ITEM added" << id << item->filePath
                        << "playlist=" << item->playlistNumber;
            });
    connect(playlistModel_, &PlaylistModel::itemRemoved, this,
            [](quint64 id, int row) {
              qInfo() << "ITEM removed" << id << "row=" << row;
            });
    connect(playlistModel_, &PlaylistModel::itemReplaced, this,
            [](quint64 id) { qInfo() << "ITEM replaced" << id; });
    for (auto *action : menuBar->findChildren<QAction *>()) {
      connect(action, &QAction::triggered, this, [action](bool checked) {
        qInfo() << "MENU" << action->objectName() << vtrpon::menuActionPlainText(action)
                << "checked=" << checked;
      });
    }

    auto *settingsLogTimer = new QTimer(this);
    settingsLogTimer->setInterval(500);
    const auto logSettings = [last = QJsonObject{}]() mutable {
      QSettings settings = vtrpon::makeControllerSettings();
      const auto current = vtrpon::controllerSettingsSnapshot(settings);
      if (current != last) {
        qInfo().noquote() << "SETTINGS"
                          << QJsonDocument(current).toJson(
                                 QJsonDocument::Compact);
        last = current;
      }
    };
    connect(settingsLogTimer, &QTimer::timeout, this, logSettings);
    connect(qApp, &QCoreApplication::aboutToQuit, this, logSettings);
    connect(settingsLogTimer, &QTimer::timeout, this,
            [this, lastError = QString()]() mutable {
              const auto error = vtrpon::applicationLogError();
              if (!error.isEmpty() && error != lastError) {
                lastError = error;
                userInfoCenter_->showWarning(
                    QStringLiteral("SYSTEM"),
                    vtrpon::uiText("logs.failed").arg(error));
              }
            });
    settingsLogTimer->start();
    windowLayout->setMenuBar(menuBar);

    auto *layout = new QHBoxLayout;
    layout->setAlignment(Qt::AlignHCenter);
    layout->setContentsMargins(vtrpon::scalePx(12), vtrpon::scalePx(12),
                               vtrpon::scalePx(12), vtrpon::scalePx(10));
    layout->setSpacing(vtrpon::scalePx(12));
    auto *editColumn = new QVBoxLayout;
    editColumn->setContentsMargins(0, 0, 0, 0);
    editColumn->setSpacing(vtrpon::scalePx(8));
    editColumn->addWidget(editPanel_);
    layout->addLayout(editColumn);
    layout->addWidget(playlistPanel_);
    layout->addWidget(programPanel_);
    windowLayout->addLayout(layout);
    createMacroStatus(windowLayout);
    createResumeBanner(windowLayout);

    auto *woodTrim = new QWidget(controlWindow_);
    woodTrim->setObjectName(QStringLiteral("controllerWoodTrim"));
    woodTrim->setAttribute(Qt::WA_StyledBackground, true);
    woodTrim->setFixedHeight(vtrpon::scalePx(24));
    woodTrim->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *footerLayout = new QHBoxLayout(woodTrim);
    footerLayout->setContentsMargins(0, 0, vtrpon::scalePx(12), 0);
    footerLayout->setSpacing(0);
    // VidDeck 1.36.1: word clock follow of the ON AIR audio output. Red band
    // while it is not following a device or is still pulling in after the
    // device started (a clip taken then can be heard); green text once settled.
    auto *wordClockLabel = new QLabel(woodTrim);
    wordClockLabel->setObjectName(QStringLiteral("wordClockStatus"));
    wordClockLabel->setToolTip(vtrpon::uiText("wordclock.tooltip"));
    footerLayout->addSpacing(vtrpon::scalePx(8));
    footerLayout->addWidget(wordClockLabel);
    // VidDeck 1.39.5: a fixed width per WC state (lamp only once synced, the
    // widest bar while syncing or ✖) and its place kept while hidden, so a
    // changing number never moves PRI / SEC beside it.
    {
      QSizePolicy keepPlace = wordClockLabel->sizePolicy();
      keepPlace.setRetainSizeWhenHidden(true);
      wordClockLabel->setSizePolicy(keepPlace);
      wordClockLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
      vtrpon::installFooterTooltip(wordClockLabel);
    }
    auto *wordClockTimer = new QTimer(wordClockLabel);
    // VidDeck 1.36.2: 500 ms ticks for the blinking pilot lamp.
    wordClockTimer->setInterval(500);
    // Once synced: a pilot lamp. Green blinking slowly = in step; yellow
    // blinking = the error is growing; red steady = close to the 25 ms limit
    // where it pulls in again (and then the syncing bar is back).
    enum class Lamp { Green, Yellow, Red };
    auto lampState = std::make_shared<Lamp>(Lamp::Green);
    const auto refreshWordClock = [controller = QPointer(programController_), wordClockLabel,
                                   lampState] {
      const auto status = controller ? controller->programWordClockStatus()
                                     : DualDeckPlayer::WordClockStatus{};
      if (!status.available) {
        wordClockLabel->hide();
        return;
      }
      const QString values = vtrpon::uiText("wordclock.values")
                                 .arg(status.ppm, 0, 'f', 1)
                                 .arg(status.errorMs, 0, 'f', 2);
      // VidDeck 1.36.1: a note icon and a mark keep the footer short; the
      // full wording and the values are in the tooltip.
      static const QString note = QStringLiteral("WC");
      QString text;
      QString detail;
      QString style;
      if (status.synced) {
        // Hysteresis so the lamp does not flicker at a threshold. The reading
        // itself wanders a few ms; the jump limit is 25 ms, the rate 1000 ppm.
        const double error = std::abs(status.errorMs);
        const double ppm = std::abs(status.ppm);
        Lamp &lamp = *lampState;
        if (error >= 15.0 || ppm >= 900.0) lamp = Lamp::Red;
        else if (lamp == Lamp::Red && (error >= 12.0 || ppm >= 800.0)) lamp = Lamp::Red;
        else if (error >= 8.0 || ppm >= 500.0) lamp = Lamp::Yellow;
        else if (lamp != Lamp::Green && (error >= 6.0 || ppm >= 400.0)) lamp = Lamp::Yellow;
        else lamp = Lamp::Green;
        // Green: 1 s on, 1 s dim. Yellow: 0.5 s on, 0.5 s dim. Red: steady.
        // VidDeck 1.36.5: phase from the wall clock, so WC and the
        // redundancy lamps (sync_runtime.cpp) blink together.
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const bool bright = lamp == Lamp::Red ? true
            : lamp == Lamp::Yellow ? (nowMs / 500) % 2 == 0 : (nowMs / 1000) % 2 == 0;
        const QString color = lamp == Lamp::Red ? QStringLiteral("#ff3b30")
            : lamp == Lamp::Yellow ? (bright ? QStringLiteral("#ffd60a") : QStringLiteral("#6b5a00"))
            : (bright ? QStringLiteral("#3ddc68") : QStringLiteral("#1f5f33"));
        // Only the lamp blinks; the note stays steady.
        text = note + QStringLiteral(" <span style=\"color:%1\">●</span>").arg(color);
        detail = lamp == Lamp::Red ? vtrpon::uiText("wordclock.near_limit").arg(values)
            : lamp == Lamp::Yellow ? vtrpon::uiText("wordclock.caution").arg(values)
            : vtrpon::uiText("wordclock.synced").arg(values);
        style = QStringLiteral("QLabel { color: #c8ccd2; font-weight: bold; padding: 0 %1px; }")
                    .arg(vtrpon::scalePx(4));
      } else {
        *lampState = Lamp::Green;
        // VidDeck 1.36.2: the share of the 3 minute limit; jumps to synced
        // (green) as soon as the loop settles.
        text = status.active ? note + QLatin1Char(' ') + vtrpon::uiText("wordclock.short.syncing")
                                   + QStringLiteral(" %1%").arg(int(status.progress * 100.0))
                             : note + QStringLiteral(" ✖");
        detail = status.active ? vtrpon::uiText("wordclock.syncing").arg(values)
                               : vtrpon::uiText("wordclock.not_synced");
        // While syncing the band is a bar: bright red up to the progress.
        const double done = status.active ? std::clamp(status.progress, 0.0, 0.99) : 1.0;
        const QString background = status.active
            ? QStringLiteral("qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #c62828, stop:%1 #c62828, "
                             "stop:%2 #5c1a1a, stop:1 #5c1a1a)")
                  .arg(done, 0, 'f', 3).arg(done + 0.001, 0, 'f', 3)
            : QStringLiteral("#c62828");
        style = QStringLiteral("QLabel { color: white; background: %3; font-weight: bold; "
                               "border: 1px solid #c62828; border-radius: %1px; padding: 0 %2px; }")
                    .arg(vtrpon::scalePx(3)).arg(vtrpon::scalePx(6)).arg(background);
      }
      const QString tip = vtrpon::footerTooltip(vtrpon::uiText("footer.tip.wordclock"), {detail},
                                                vtrpon::uiText("wordclock.tooltip"));
      {
        // Synced: just "WC ●", so PRI / SEC sits right beside it. Syncing or
        // ✖: room for the widest bar, so the percentage never moves PRI / SEC.
        QFont bold = wordClockLabel->font();
        bold.setBold(true);
        const int width = status.synced
            ? QFontMetrics(bold).horizontalAdvance(note + QStringLiteral(" ●")) +
                  2 * vtrpon::scalePx(4) + vtrpon::scalePx(2)
            : QFontMetrics(bold).horizontalAdvance(
                  note + QLatin1Char(' ') + vtrpon::uiText("wordclock.short.syncing") +
                  QStringLiteral(" 100%")) +
                  2 * vtrpon::scalePx(6) + vtrpon::scalePx(6);
        if (wordClockLabel->minimumWidth() != width || wordClockLabel->maximumWidth() != width)
          wordClockLabel->setFixedWidth(width);
      }
      if (wordClockLabel->text() != text) wordClockLabel->setText(text);
      if (wordClockLabel->toolTip() != tip) wordClockLabel->setToolTip(tip);
      if (wordClockLabel->styleSheet() != style) wordClockLabel->setStyleSheet(style);
      wordClockLabel->show();
    };
    connect(wordClockTimer, &QTimer::timeout, wordClockLabel, refreshWordClock);
    refreshWordClock();
    wordClockTimer->start();
    // VidDeck 1.39.5: PRI / SEC beside WC, then one message area for every
    // message (redundancy warnings, the messages that were under the
    // playlist, the redundancy state), then the load values.
    footerLayout->addWidget(sync_->createFooterLabel(woodTrim));
    {
      auto *messages = new QWidget(woodTrim);
      messages->setObjectName(QStringLiteral("footerMessageArea"));
      messages->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
      messages->setMinimumWidth(0);
      auto *messageRow = new QHBoxLayout(messages);
      messageRow->setContentsMargins(vtrpon::scalePx(4), 0, vtrpon::scalePx(8), 0);
      messageRow->setSpacing(vtrpon::scalePx(6));
      messageRow->addWidget(sync_->createBanner(messages), 0, Qt::AlignVCenter);
      messageRow->addWidget(sync_->createFooterMessageLabel(messages));
      if (auto *bar = qobject_cast<UserInfoBar *>(playlistPanel_->takeUserInfoBar())) {
        bar->setParent(messages);
        bar->setCompact(true);
        messageRow->addWidget(bar, 1, Qt::AlignVCenter);
      } else {
        messageRow->addStretch(1);
      }
      footerLayout->addWidget(messages, 1);
    }
    auto *systemLoad = new SystemLoadWidget(woodTrim);
    footerLayout->addWidget(systemLoad);
    auto *fullscreenStatsTimer = new QTimer(systemLoad);
    fullscreenStatsTimer->setInterval(1000);
    const auto refreshFullscreenStats =
        [this, controller = QPointer(programController_), systemLoad] {
      const auto stats = controller ? controller->fullscreenOutputStats()
                                    : DualDeckPlayer::FullscreenOutputStats{};
      systemLoad->setFullscreenOutput(stats.presentedFrames, stats.resolution);
      systemLoad->setPreviewFrames(programMonitorFramesShown(),
                                   playlistModel_ && playlistModel_->onAirItemId() != 0);
      // VidDeck playout health. The video path (60 Hz compositor tick plus
      // one present) is about 25 ms; audio is the PROGRAM pipeline latency
      // plus the configured delays.
      constexpr int kVideoPathMs = 25;
      SystemLoadWidget::PlayoutHealth health;
      const quint64 onAirItem = playlistModel_ ? playlistModel_->onAirItemId() : 0;
      health.onAir = onAirItem != 0;
      const quint64 dropTotal = stats.onAirDroppedFrames + stats.latePresents;
      if (onAirItem != healthItemId_) {
        healthItemId_ = onAirItem;
        healthDropBase_ = dropTotal;
      }
      health.droppedFrames = dropTotal >= healthDropBase_ ? dropTotal - healthDropBase_ : 0;
      if (stats.audioLatencyMs >= 0) {
        const int audio = int(stats.audioLatencyMs) + stats.audioDelayMs;
        health.avOffsetMs = audio - kVideoPathMs;
        health.detail = vtrpon::uiText("system_load.av_detail")
                            .arg(stats.audioLatencyMs).arg(stats.audioDelayMs).arg(kVideoPathMs);
        if (!stats.extraOutputDelaysMs.isEmpty()) {
          int lowest = stats.audioDelayMs, highest = stats.audioDelayMs;
          for (int delay : stats.extraOutputDelaysMs) {
            lowest = std::min(lowest, delay);
            highest = std::max(highest, delay);
          }
          health.outputSpreadMs = highest - lowest;
        }
      }
      systemLoad->setPlayoutHealth(health);
    };
    connect(fullscreenStatsTimer, &QTimer::timeout, systemLoad, refreshFullscreenStats);
    refreshFullscreenStats();
    fullscreenStatsTimer->start();
    auto *settingsButton = new SettingsButton(woodTrim);
    const auto updateSettingsLabel = [this, settingsButton] {
      settingsButton->setToolTip(vtrpon::footerTooltip(vtrpon::menuActionPlainText(settingsAction_), {},
                                                       vtrpon::uiText("footer.tip.settings")));
      settingsButton->setAccessibleName(vtrpon::menuActionPlainText(settingsAction_));
      settingsButton->setEnabled(settingsAction_->isEnabled());
    };
    connect(settingsAction_, &QAction::changed, settingsButton, updateSettingsLabel);
    updateSettingsLabel();
    connect(settingsButton, &QPushButton::clicked, settingsAction_, &QAction::trigger);
    vtrpon::installFooterTooltip(settingsButton);
    footerLayout->addWidget(settingsButton);
    windowLayout->addWidget(woodTrim);

    applyPlaylistSettings(
        ControllerSettingsDialog::savedPlaylistEditActivationMode(),
        ControllerSettingsDialog::savedAutoSelectNextItemAfterOnAir(),
        ControllerSettingsDialog::savedPreferAudioAlbumArt());
    applyOnAirSettings(
        ControllerSettingsDialog::savedAllowSameItemOnAirRetake(),
        ControllerSettingsDialog::savedShowPlaybackRateControls(),
        ControllerSettingsDialog::savedDisableFtbButton(),
        ControllerSettingsDialog::savedOnAirToggleMode());
    applyPlayerBackgroundSettings();
    connect(programPanel_, &ProgramPanel::playerBackgroundRequested, this,
        [this](const QColor &color) {
      QSettings settings = vtrpon::makeControllerSettings();
      auto values = vtrpon::controllerSettingsSnapshot(settings);
      values.insert(QStringLiteral("player/backgroundColor"), color.name());
      if (!vtrpon::replaceControllerSettings(settings, values)) {
        settingsResult(false, "settings.manage.failed");
        return;
      }
      applyPlayerBackgroundSettings();
      if (activeSettingsDialog_) activeSettingsDialog_->reloadSavedSettings();
    });
    connectPlaylistControls();
    connectEditControls();
    connectProgramControls();
    shortcuts_ = std::make_unique<ControllerShortcuts>(
        controlWindow_, playlistPanel_, programPanel_, operations_,
        addFileAction_, exitAction_, viewMenuController_);
    // VidDeck 1.20.0: keypad row number + keypad Enter (standby / ON AIR).
    new ControllerNumpadEntry(operations_, controlWindow_, userInfoCenter_, this);
    midiInput_ = std::make_unique<vtrpon::MidiControlInput>(operations_, [this](const QString &id) {
      if (!closing_ && shortcuts_) (void)shortcuts_->triggerAction(id, "MIDI");
    });
    midiInput_->setVolumeValueProvider([this](const QString &id) {
      if (id == QLatin1StringView("SetEditVolume")) return editPanel_->nominalVolumeValue();
      const double gain = id == QLatin1StringView("SetItemVolume") ? programPanel_->itemGain()
          : programPanel_->masterGain();
      return gain <= 0 ? -960 : int(std::lround(200.0 * std::log10(gain)));
    });
    // VidDeck 1.15: Stream Deck over USB HID, same action ids as MIDI.
    streamDeck_ = std::make_unique<vtrpon::StreamDeckController>(
        vtrpon::streamDeck::createHidBackend(),
        vtrpon::StreamDeckController::Hooks{
            [this] { return streamDeckState(); },
            [this](const QString &id) {
              if (closing_ || !shortcuts_) return;
              if (!shortcuts_->triggerAction(id, "STREAMDECK"))
                qWarning().noquote() << "STREAMDECK unknown action" << id;
            },
            [this](const QString &dial, int steps) { turnStreamDeckDial(dial, steps); },
            [this](const QString &dial) { resetStreamDeckDial(dial); }});
    streamDeck_->reload();
    switcherController_->setOperations(operations_);
    connect(controlWindow_, &QObject::destroyed, this,
            [this] { shutdownPlayers(); });
    connect(videoWindow_, &QObject::destroyed, this,
            [this] { shutdownPlayers(); });

    editController_->refreshWindowHandle();
    programController_->refreshWindowHandles();
    if (!programController_->isAvailable()) {
      userInfoCenter_->showError(
          QStringLiteral("SYSTEM"),
          vtrpon::LocalizedText("startup.playbin_creation_failed"));
    }
    connect(userInfoCenter_, &UserInfoCenter::audioSettingsRequested,
            this, [this] { showSettings(QStringLiteral("audio_output")); });
    audioOutputs_ = new AudioOutputCoordinator(
        playlistModel_, editController_, programController_, userInfoCenter_, this);
    connect(audioOutputs_, &AudioOutputCoordinator::savedAudioOutputsChanged,
            this, [this] {
      if (activeSettingsDialog_) activeSettingsDialog_->refreshSavedAudioOutputs();
    });
    // VidDeck 1.23.1: the ON AIR audio device was lost or moved to a new
    // Windows default device; the same restart banner (after the GPU one).
    connect(audioOutputs_, &AudioOutputCoordinator::programAudioDeviceChanged, this,
            [this](bool followed) {
      if (closing_ || !resumeBanner_) return;
      qWarning().noquote() << "AUDIO_DEVICE restart offered, followed=" << followed;
      resumeLater_ = false;
      resumeForAudio_ = true;
      resumeAudioFollowed_ = followed;
      updateResumeBanner();
      resumeBanner_->show();
    });
    setupMasterClipLimit();
    playlistPanel_->focusAddFilesButton();
  }

  ~Impl() override {
    vtrpon::armApplicationShutdownDeadline();
    if (macroRunner_) macroRunner_->stop();
    delete macroEditor_.data();
    mediaImports_->cancelAll();
    savePreviousSession();
    shortcuts_.reset();
    shutdownPlayers();
    delete editPanel_.data();
    delete playlistPanel_.data();
    delete programPanel_.data();
  }

  ControllerOperations *operations() const { return operations_; }

  bool isAvailable() const {
    return programController_ && programController_->isAvailable();
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (event->type() == QEvent::LanguageChange && watched == controlWindow_) {
      retranslateUi();
      if (userInfoCenter_) {
        userInfoCenter_->retranslate();
      }
    }
    if (event->type() == QEvent::Close && (watched == videoWindow_ || watched == controlWindow_)) {
      // VidDeck 1.35.6: Ctrl+Q / Alt+F4 / X while ON AIR asks first
      // (No is the default).
      if (!closeReady_ && !closing_ && !confirmQuitWhileOnAir()) {
        event->ignore();
        return true;
      }
      if (!closeReady_ && !closing_ && !confirmDiscardProjectChanges()) {
        event->ignore();
        return true;
      }
      if (!closeReady_) {
        event->ignore();
        beginClose();
        return true;
      }
    }
    return QObject::eventFilter(watched, event);
  }

private:
  bool confirmQuitWhileOnAir() {
    if (!playlistModel_ || playlistModel_->onAirItemId() == 0) return true;
    return vtrpon::largeMessageBox(controlWindow_, QMessageBox::Warning,
               vtrpon::uiText("quit.on_air.title"), vtrpon::uiText("quit.on_air.question"),
               QMessageBox::Yes | QMessageBox::No, QMessageBox::No,
               vtrpon::uiText("quit.on_air.detail"), QMessageBox::No) == QMessageBox::Yes;
  }
  void beginClose() {
    if (closing_) return;
    // Arm before any cancellation/save/teardown can enter an external call.
    vtrpon::armApplicationShutdownDeadline();
    closing_ = true;
    // VidDeck 1.14.1: stop redundancy first, so the peer cannot merge a
    // project or correct playout while players are shutting down.
    if (sync_) sync_->shutdown();
    if (midiInput_) midiInput_->stop();
    if (streamDeck_) streamDeck_->stop();
    if (macroRunner_) macroRunner_->stop();
    audioOutputs_->requestShutdown();
    ++restoreGeneration_;
    if (restoreCancellation_) restoreCancellation_->store(true);
    operations_->disable();
    if (controlWindow_) controlWindow_->setEnabled(false);
    mediaImports_->requestShutdown();
    playlistModel_->requestShutdown();
    if (controlWindow_) {
      for (auto *thumbnailer : controlWindow_->findChildren<MediaThumbnailer *>()) {
        thumbnailersClosing_.append(thumbnailer);
        thumbnailer->requestShutdown();
      }
    }
    if (previewOutput_) previewOutput_->shutdown();  // VidDeck 1.38.0
    networkVideoRuntime_.requestShutdown();
    switcherController_->requestShutdown();
    savePreviousSession();
    closePoll_.setInterval(25);
    connect(&closePoll_, &QTimer::timeout, this, [this] { advanceClose(); });
    closePoll_.start();
  }

  void advanceClose() {
    fileIo_->requestShutdown();
    if (!playersClosing_) {
      playersClosing_ = true;
      programController_->requestShutdown();
      editController_->requestShutdown();
    }
    if (!programController_->shutdownComplete() || !editController_->shutdownComplete()) return;
    if (!networkVideoRuntime_.shutdownComplete()
        || !audioOutputs_->shutdownComplete()
        || !switcherController_->isShutdownComplete() || !mediaImports_->shutdownComplete()
        || !playlistModel_->shutdownComplete() || !fileIo_->shutdownComplete()) return;
    for (const auto &thumbnailer : std::as_const(thumbnailersClosing_))
      if (thumbnailer && !thumbnailer->shutdownComplete()) return;
    vtrpon::requestApplicationLogShutdown();
    if (!vtrpon::applicationLogShutdownComplete()) return;
    closePoll_.stop();
    closeReady_ = true;
    if (restartAfterClose_) launchRestartedInstance();
    if (videoWindow_) videoWindow_->hide();
    if (controlWindow_) controlWindow_->close();
  }

  void createOnAirMenu(QMenuBar *menuBar) {
    using A = ControllerOperations::Action;
    onAirMenu_ = menuBar->addMenu(vtrpon::uiText("menu.on_air"));
    onAirMenu_->setObjectName(QStringLiteral("onAirMenu"));
    const auto add = [this](const char *id, A operation) {
      auto *action = onAirMenu_->addAction(vtrpon::uiText(
          (QByteArray("menu.on_air.") + id).constData()));
      action->setObjectName(QStringLiteral("onAirMenu") + QString::fromLatin1(id));
      action->setProperty("onAirTextId", QByteArray("menu.on_air.") + id);
      connect(action, &QAction::triggered, this, [this, operation] {
        (void)operations_->executeFrom("Menu", operation);
      });
    };
    add("TakeOnAir", A::TakeSelectedOnAir);
    add("OffAir", A::OffAir);
    add("ToggleFtb", A::ToggleFtb);
    add("ToggleOnAirPlayback", A::ProgramTogglePlayback);
    onAirMenu_->addSeparator();
    add("MasterFadeIn", A::MasterFadeIn);
    add("MasterFadeOut", A::MasterFadeOut);
    add("ItemFadeIn", A::ItemFadeIn);
    add("ItemFadeOut", A::ItemFadeOut);
    // VidDeck: DSK is retired and cannot be used, so it has no menu item.
  }

  void createEditMenu(QMenuBar *menuBar) {
    using A = ControllerOperations::Action;
    editMenu_ = menuBar->addMenu(vtrpon::uiText("menu.edit"));
    editMenu_->setObjectName(QStringLiteral("editMenu"));
    const auto add = [this](const char *id, A operation, const QVariantList &arguments = {}) {
      auto *action = editMenu_->addAction(vtrpon::uiText(
          (QByteArray("settings.shortcuts.") + id).constData()));
      action->setObjectName(QStringLiteral("editMenu") + QString::fromLatin1(id));
      action->setProperty("editTextId", QByteArray("settings.shortcuts.") + id);
      connect(action, &QAction::triggered, this, [this, operation, arguments] {
        ControllerOperations::InputScope inputScope("Menu");
        (void)operations_->dispatch(operation, arguments);
      });
      return action;
    };
    add("EditToggleStartMode", A::EditToggleStartMode);
    editMenu_->addSeparator();
    const auto end = [&add](const char *id, PlaylistEndMode mode) {
      auto *action = add(id, A::EditEndMode, {QVariant::fromValue(mode)});
      action->setCheckable(true);
      action->setProperty("editEndMode", static_cast<int>(mode));
    };
    end("EditEndStop", PlaylistEndMode::Stop);
    end("EditEndPause", PlaylistEndMode::Pause);
    end("EditEndRepeat", PlaylistEndMode::Repeat);
    end("EditEndNext", PlaylistEndMode::Next);
    auto *fade = add("EditToggleFadeOut", A::EditToggleFadeOut);
    fade->setCheckable(true);
    editMenu_->addSeparator();
    add("EditReset", A::EditReset);
    editMenu_->addSeparator();
    add("EditSetIn", A::EditSetIn);
    add("EditSetOut", A::EditSetOut);
    connect(editMenu_, &QMenu::aboutToShow, this, [this, fade] {
      // VidDeck 1.16: the EDIT settings, including the unapplied draft.
      const auto settings = editController_ ? editController_->editorSettings() : std::nullopt;
      fade->setChecked(settings && settings->fadeOutEnabled);
      for (auto *action : editMenu_->actions()) {
        const auto mode = action->property("editEndMode");
        if (mode.isValid()) action->setChecked(settings &&
            static_cast<int>(settings->endMode) == mode.toInt());
      }
    });
  }

  QString macroText(const char *english, const char *japanese) const {
    return QString::fromUtf8(languageManager_ &&
        languageManager_->currentLanguage() == vtrpon::UiLanguage::Japanese ? japanese : english);
  }

  void initializeMacros() {
    auto *clock = playlistPanel_->networkTimeClock();
    macroRunner_ = new MacroRunner(playlistModel_, operations_,
        {[clock = QPointer<vtrpon::NetworkTimeClock>(clock)] {
          return clock ? clock->currentLocalDateTime() : QDateTime::currentDateTime();
        }, {}}, this);
    using A = ControllerOperations::Action;
    operations_->bind<quint64, quint64>(A::MacroCue, this, [this](quint64 request, quint64 id) {
      return programController_->requestMacroCue(request, id);
    });
    operations_->bind<quint64, quint64, bool, bool, qint64>(A::MacroTake, this,
        [this](quint64 request, quint64 id, bool ready, bool crossfade, qint64 duration) {
      return programController_->requestMacroTake(request, id, ready, crossfade, duration);
    });
    operations_->bind<>(A::CancelMacroRequests, this,
        [this] { programController_->cancelMacroRequests(); });
    operations_->bind<quint64, QJsonObject>(A::MacroItemSettings, this,
        [this](quint64 id, const QJsonObject &patch) {
      const auto item = playlistModel_->itemState(id);
      PlaylistItemSettings settings;
      if (!item || !MacroDocumentIo::applySettingsPatch(item->settings, patch, &settings)) return false;
      return playlistModel_->updateItemSettings(id, settings);
    });
    operations_->bind<QString, double>(A::MacroRuntimeSetting, this,
        [this](const QString &operation, double value) {
      if (!std::isfinite(value)) return false;
      using A = ControllerOperations::Action;
      if (operation == QLatin1String("playbackRate"))
        return programController_->setMacroPlaybackRate(value);
      if (operation == QLatin1String("mute"))
        return (value == 0.0 || value == 1.0) &&
            operations_->executeFrom("Macro", A::MasterMute, value == 1.0).invoked();
      if (value != std::floor(value) || value < -960 || value > 60) return false;
      if (operation == QLatin1String("masterVolume"))
        return operations_->executeFrom("Macro", A::SetMasterVolume, int(value)).invoked();
      if (operation == QLatin1String("itemVolume"))
        return operations_->executeFrom("Macro", A::SetItemVolume, int(value)).invoked();
      return false;
    });
    operations_->bind<quint64, QString>(A::MacroTransport, this, [this](quint64 request, const QString &operation) {
      return programController_->requestMacroTransport(request, operation);
    });
    connect(programController_, &ProgramPlayoutController::macroRequestFinished,
            macroRunner_, &MacroRunner::finishRequest);
    connect(programController_, &ProgramPlayoutController::macroIntervention,
            macroRunner_, &MacroRunner::interrupt);
    connect(programController_, &ProgramPlayoutController::macroReservationFailed,
            macroRunner_, &MacroRunner::fail);
    connect(macroRunner_, &MacroRunner::stateChanged, this, [this] {
      updateMacroStatus();
      if (macroRunner_->state() == MacroRunner::State::Error)
        userInfoCenter_->showWarning(QStringLiteral("MACRO"),
            vtrpon::LocalizedText::fromRaw(macroRunner_->statusText()));
    });
    connect(macroRunner_, &MacroRunner::progressChanged, this, &Impl::updateMacroStatus);
  }

  void showMacroEditor() {
    if (closing_) return;
    if (!macroEditor_) {
      macroEditor_ = new MacroEditorWindow(playlistModel_, macroRunner_, controlWindow_);
      macroEditor_->setLanguageManager(languageManager_);
      macroEditor_->setClock(playlistPanel_->networkTimeClock());
      connect(macroEditor_, &MacroEditorWindow::saveRequested, this, &Impl::exportPlaylist);
      connect(macroEditor_, &MacroEditorWindow::addFilesRequested, this, [this](int playlist) {
        const auto playlists = playlistModel_->playlists();
        if (macroRunner_->isActive() || std::none_of(playlists.cbegin(), playlists.cend(),
            [playlist](const PlaylistState &state) { return state.number == playlist; })) return;
        const auto paths = QFileDialog::getOpenFileNames(macroEditor_,
            vtrpon::uiText("file_dialog.add_files.title"),
            vtrpon::makeControllerSettings().value("fileDialog/lastMediaDirectory").toString(),
            playlistMediaFileFilter());
        if (!paths.isEmpty() && !macroRunner_->isActive()) registerPlaylistPathsImpl(paths, true, playlist);
      });
    }
    macroEditor_->show();
    macroEditor_->raise();
    macroEditor_->activateWindow();
  }

  // ---- VidDeck 1.11: restart after sleep / hibernation ------------------
  // Shown only when Windows resumes from sleep or hibernation: decoders and
  // audio devices do not recover reliably, so the operator restarts.
  void createResumeBanner(QVBoxLayout *layout) {
    resumeBanner_ = new QWidget(controlWindow_);
    resumeBanner_->setObjectName(QStringLiteral("resumeBanner"));
    resumeBanner_->setAttribute(Qt::WA_StyledBackground, true);
    resumeBanner_->setStyleSheet(QStringLiteral(
        "#resumeBanner { background: #3a2a08; border-bottom: 2px solid #f0a020; }"));
    auto *row = new QHBoxLayout(resumeBanner_);
    row->setContentsMargins(vtrpon::scalePx(14), vtrpon::scalePx(6),
                            vtrpon::scalePx(14), vtrpon::scalePx(6));
    row->setSpacing(vtrpon::scalePx(10));
    auto *icon = new QLabel(QStringLiteral("\u26A0"), resumeBanner_);
    icon->setStyleSheet(QStringLiteral(
        "color: #f0a020; font-size: %1px; font-weight: 700; background: transparent;")
        .arg(vtrpon::scalePx(18)));
    resumeBannerLabel_ = new QLabel(resumeBanner_);
    resumeBannerLabel_->setStyleSheet(QStringLiteral(
        "color: #ffd98a; font-size: %1px; font-weight: 600; background: transparent;")
        .arg(vtrpon::scalePx(14)));
    resumeRestartButton_ = new QPushButton(resumeBanner_);
    resumeRestartButton_->setObjectName(QStringLiteral("resumeRestartButton"));
    resumeRestartButton_->setCursor(Qt::PointingHandCursor);
    resumeRestartButton_->setStyleSheet(QStringLiteral(
        "QPushButton { background: #f0a020; color: #141a22; border: none; border-radius: 3px;"
        " font-size: %1px; font-weight: 700; padding: %2px %3px; }"
        "QPushButton:hover { background: #ffb840; }"
        "QPushButton:pressed { background: #c98410; }")
        .arg(vtrpon::scalePx(13)).arg(vtrpon::scalePx(4)).arg(vtrpon::scalePx(18)));
    resumeLaterButton_ = new QPushButton(resumeBanner_);
    resumeLaterButton_->setObjectName(QStringLiteral("resumeLaterButton"));
    resumeLaterButton_->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; color: #ffd98a; border: 1px solid #8a6a2a;"
        " border-radius: 3px; font-size: %1px; padding: %2px %3px; }"
        "QPushButton:hover { background: #4a3810; }")
        .arg(vtrpon::scalePx(13)).arg(vtrpon::scalePx(3)).arg(vtrpon::scalePx(14)));
    row->addWidget(icon);
    row->addWidget(resumeBannerLabel_, 1);
    row->addWidget(resumeRestartButton_);
    row->addWidget(resumeLaterButton_);
    connect(resumeRestartButton_, &QPushButton::clicked, this, [this] { requestResumeRestart(); });
    connect(resumeLaterButton_, &QPushButton::clicked, this, [this] {
      resumeLater_ = true;
      qInfo() << "POWER restart postponed";
      updateResumeBanner();
    });
    layout->insertWidget(0, resumeBanner_);
    resumeBanner_->hide();
    updateResumeBanner();

    powerResume_ = new vtrpon::PowerResumeMonitor(controlWindow_, this);
    connect(powerResume_, &vtrpon::PowerResumeMonitor::resumed, this, [this](const QString &) {
      if (closing_ || !resumeBanner_) return;
      resumeLater_ = false;  // a new resume asks again
      resumeForDisplay_ = false;
      updateResumeBanner();
      resumeBanner_->show();
    });
    // VidDeck 1.23.1: a display connected / removed or a resolution change
    // (e.g. HDMI unplugged) leaves video outputs unstable; same banner.
    connect(powerResume_, &vtrpon::PowerResumeMonitor::displayChanged, this,
            [this](const QString &) {
      if (closing_ || !resumeBanner_) return;
      // A sleep-resume message already on screen stays as it is.
      if (resumeBanner_->isVisible() && !resumeForDisplay_ && !resumeLater_) return;
      resumeLater_ = false;
      resumeForDisplay_ = true;
      updateResumeBanner();
      resumeBanner_->show();
      checkGpuLoss();
    });
    connect(powerResume_, &vtrpon::PowerResumeMonitor::resumed, this, [this] { checkGpuLoss(); });
    // The GPU used for the Program output was reset or removed (driver
    // update / TDR / external GPU unplugged): cheap DXGI check.
    auto *gpuLossTimer = new QTimer(this);
    gpuLossTimer->setInterval(10000);
    connect(gpuLossTimer, &QTimer::timeout, this, [this] { checkGpuLoss(); });
    gpuLossTimer->start();
  }

  // VidDeck 1.23.1: once, when the Program output's GPU was lost. Takes
  // priority over the resume / display messages.
  void checkGpuLoss() {
    if (closing_ || !resumeBanner_) return;
    const QString detail = vtrpon::takeGpuLossDetail();
    if (detail.isEmpty()) return;
    qWarning().noquote() << "GPU lost, restart offered:" << detail;
    resumeLater_ = false;
    resumeForGpu_ = true;
    updateResumeBanner();
    resumeBanner_->show();
  }

  void updateResumeBanner() {
    if (!resumeBanner_) return;
    resumeBannerLabel_->setText(vtrpon::uiText(resumeLater_        ? "resume.banner.later_message"
                                               : resumeForGpu_     ? "resume.banner.gpu_message"
                                               : resumeForAudio_   ? (resumeAudioFollowed_
                                                                          ? "resume.banner.audio_message"
                                                                          : "resume.banner.audio_lost_message")
                                               : resumeForDisplay_ ? "resume.banner.display_message"
                                                                   : "resume.banner.message"));
    resumeRestartButton_->setText(vtrpon::uiText("resume.banner.restart"));
    resumeLaterButton_->setText(vtrpon::uiText("resume.banner.later"));
    resumeRestartButton_->setVisible(!resumeLater_);
    resumeLaterButton_->setVisible(!resumeLater_);
  }

  void requestResumeRestart() {
    if (closing_ || !playlistModel_) return;
    const bool live = playlistModel_->onAirItemId() != 0;
    if (live && QMessageBox::warning(controlWindow_, vtrpon::uiText("resume.restart.title"),
                                     vtrpon::uiText("resume.restart.on_air"),
                                     QMessageBox::Yes | QMessageBox::No,
                                     QMessageBox::No) != QMessageBox::Yes)
      return;
    // Save / Don't save / Cancel when the project has changes.
    if (!confirmDiscardProjectChanges()) return;
    restartAfterClose_ = true;
    qInfo().noquote() << "POWER restart requested, project:" << currentProjectPath_;
    beginClose();
  }

  // Started just before the window closes; the new process waits for this
  // one to exit (--wait-pid) before it opens devices.
  void launchRestartedInstance() {
    QStringList arguments;
    const QStringList original = QCoreApplication::arguments().mid(1);
    for (qsizetype i = 0; i < original.size(); ++i) {
      const QString &argument = original.at(i);
      if (argument == QLatin1String("--wait-pid") || argument == QLatin1String("--open-project")) {
        ++i;
        continue;
      }
      if (argument.startsWith(QLatin1String("--addon-restart")) ||
          argument.startsWith(QLatin1String("--open-project=")) ||
          argument.startsWith(QLatin1String("--wait-pid=")))
        continue;
      arguments << argument;
    }
    arguments << QStringLiteral("--wait-pid") << QString::number(QCoreApplication::applicationPid());
    if (!currentProjectPath_.isEmpty())
      arguments << QStringLiteral("--open-project") << currentProjectPath_;
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments,
                                 QDir::currentPath())) {
      qWarning() << "POWER restart could not start" << QCoreApplication::applicationFilePath();
      QMessageBox::warning(nullptr, vtrpon::uiText("resume.restart.title"),
                           vtrpon::uiText("resume.restart.failed"));
    }
  }

  void createMacroStatus(QVBoxLayout *layout) {
    macroStatus_ = new QWidget(controlWindow_);
    macroStatus_->setObjectName(QStringLiteral("macroStatusBar"));
    auto *row = new QHBoxLayout(macroStatus_);
    row->setContentsMargins(vtrpon::scalePx(12), 2, vtrpon::scalePx(12), 2);
    macroStatusLabel_ = new QLabel(macroStatus_);
    macroStatusLabel_->setWordWrap(true);
    macroStopButton_ = new QPushButton(macroStatus_);
    macroStopButton_->setObjectName(QStringLiteral("macroStopButton"));
    row->addWidget(macroStatusLabel_, 1);
    row->addWidget(macroStopButton_);
    connect(macroStopButton_, &QPushButton::clicked, macroRunner_, &MacroRunner::stop);
    layout->addWidget(macroStatus_);
    updateMacroStatus();
  }

  void updateMacroStatus() {
    if (!macroStatus_) return;
    macroStopButton_->setText(macroText("Stop Macro", "マクロ停止"));
    macroStatusLabel_->setText(QStringLiteral("%1 — %2 (#%3)  %4 s")
        .arg(macroRunner_->activeMacroName(), macroRunner_->statusText())
        .arg(macroRunner_->currentStepIndex() + 1)
        .arg(macroRunner_->remainingMs() / 1000.0, 0, 'f', 1));
    macroStopButton_->setEnabled(macroRunner_->isActive());
    macroStatus_->setVisible(macroRunner_->isActive() || macroRunner_->state() == MacroRunner::State::Error);
  }

  bool macroBlocksRestore() {
    if (!macroRunner_ || !macroRunner_->isActive()) return false;
    userInfoCenter_->showWarning(QStringLiteral("MACRO"), vtrpon::LocalizedText::fromRaw(
        macroText("Stop the macro before importing or restoring a playlist.",
                  "プレイリストの読込・復元前にマクロを停止してください。")));
    return true;
  }

  void retranslateUi() {
    if (!fileMenu_) {
      return;
    }
    fileMenu_->setTitle(vtrpon::uiText("menu.file"));
    if (multiOutputWindow_) multiOutputWindow_->retranslateUi();
    if (mediaLibrary_) mediaLibrary_->retranslateUi();
    if (audioChannelWindow_) audioChannelWindow_->retranslateUi();
    if (helpMenu_) helpMenu_->setTitle(vtrpon::uiText("menu.help"));
    if (manualAction_) manualAction_->setText(vtrpon::uiText("menu.help.manual"));
    if (aboutAction_) aboutAction_->setText(vtrpon::uiText("menu.help.about"));
    if (aboutWindow_) aboutWindow_->retranslate();
    updateMacroStatus();
    updateResumeBanner();
    if (testPatternMenu_) {
      testPatternMenu_->setTitle(vtrpon::uiText("menu.tools.test_pattern"));
      rebuildTestPatternMenu();
    }
    if (editMenu_) {
      editMenu_->setTitle(vtrpon::uiText("menu.edit"));
      for (auto *action : editMenu_->actions()) {
        const auto id = action->property("editTextId").toByteArray();
        if (!id.isEmpty()) action->setText(vtrpon::uiText(id.constData()));
      }
    }
    if (onAirMenu_) {
      onAirMenu_->setTitle(vtrpon::uiText("menu.on_air"));
      for (auto *action : onAirMenu_->actions()) {
        const auto id = action->property("onAirTextId").toByteArray();
        if (!id.isEmpty()) action->setText(vtrpon::uiText(id.constData()));
      }
    }
    newProjectAction_->setText(vtrpon::uiText("menu.file.new_project"));
    openProjectAction_->setText(vtrpon::uiText("menu.file.open_project"));
    saveProjectAction_->setText(vtrpon::uiText("menu.file.save_project"));
    saveProjectAsAction_->setText(vtrpon::uiText("menu.file.save_project_as"));
    projectFolderAction_->setText(vtrpon::uiText("menu.file.project_folder"));
    updateProjectTitle();
    addFileAction_->setText(vtrpon::uiText("menu.file.add"));
    exportPlaylistAction_->setText(
        vtrpon::uiText("menu.file.export_playlist"));
    importPlaylistAction_->setText(
        vtrpon::uiText("menu.file.import_playlist"));
    restorePreviousSessionAction_->setText(
        vtrpon::uiText("menu.file.restore_previous_session"));
    settingsAction_->setText(vtrpon::uiText("menu.file.settings"));
    exportSettingsAction_->setText(vtrpon::uiText("menu.file.export_settings"));
    importSettingsAction_->setText(vtrpon::uiText("menu.file.import_settings"));
    exitAction_->setText(vtrpon::uiText("menu.file.exit"));
    viewMenuController_->retranslate();
    if (previewGuides_) previewGuides_->retranslate();
  }

  void settingsResult(bool success, const char *message) {
    if (activeSettingsDialog_)
      activeSettingsDialog_->setSettingsFileStatus(
          vtrpon::uiText(success ? message : "settings.manage.failed"));
    if (success) userInfoCenter_->showSuccess(QStringLiteral("SETTINGS"), vtrpon::LocalizedText(message));
    else userInfoCenter_->showError(QStringLiteral("SETTINGS"), vtrpon::LocalizedText("settings.manage.failed"));
  }

  void exportSettings() {
    QWidget *parent = activeSettingsDialog_ ? activeSettingsDialog_.data() : controlWindow_.data();
    QFileDialog dialog(parent, vtrpon::uiText("menu.file.export_settings"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setNameFilter(vtrpon::uiText("settings.manage.filter"));
    dialog.setDefaultSuffix(QStringLiteral("json"));
    dialog.selectFile(QStringLiteral("viddeck-settings-%1.json")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
    const QString path = dialog.selectedFiles().constFirst();
    QSettings settings = vtrpon::makeControllerSettings();
    settings.sync();
    settingsResult(vtrpon::exportControllerSettings(settings, path), "settings.export.succeeded");
  }

  void importSettings() {
    QWidget *parent = activeSettingsDialog_ ? activeSettingsDialog_.data() : controlWindow_.data();
    const QString path = QFileDialog::getOpenFileName(parent,
        vtrpon::uiText("menu.file.import_settings"), QString(), vtrpon::uiText("settings.manage.filter"));
    if (path.isEmpty()) return;
    QSettings settings = vtrpon::makeControllerSettings();
    if (!vtrpon::importControllerSettings(settings, path)) {
      settingsResult(false, "settings.import.succeeded");
      return;
    }
    const bool applied = applySavedSettings();
    if (activeSettingsDialog_) activeSettingsDialog_->reloadSavedSettings();
    if (applied) settingsResult(true, "settings.import.succeeded");
  }

  void applyPlayerBackgroundSettings() {
    const QColor color = ControllerSettingsDialog::savedPlayerBackgroundColor();
    programController_->setBackgroundColor(color);
    programPanel_->setPlayerBackground(color);
  }

  bool applySavedSettings() {
    rebuildTestPatternMenu();
    // VidDeck 1.30.0: reset / import may change output 1 display "None".
    if (viewMenuController_) viewMenuController_->reloadSavedOutputOneDisabled();
    // VidDeck 1.39.0: an import / reset set ON AIR's NDI keys; the NDI
    // list (and everything shown from it) follows.
    vtrpon::reconcileNdiOnAirWithSettings();
    vtrpon::applyNetworkVideoSettings(vtrpon::savedNetworkVideoSettings());
    playlistPanel_->applyTimeSettings();
    programPanel_->applyTimeSettings();
    if (shortcuts_) shortcuts_->reloadSavedSettings();
    if (midiInput_) midiInput_->reload();
    if (streamDeck_) streamDeck_->reload();
    applyPlayerBackgroundSettings();
    QString error;
    const bool skinApplied = vtrpon::applyControllerSkin(*qApp, vtrpon::configuredControllerSkinKey(), &error);
    const bool languageApplied = !languageManager_ || languageManager_->initialize(&error);
    applyPlaylistSettings(ControllerSettingsDialog::savedPlaylistEditActivationMode(),
                           ControllerSettingsDialog::savedAutoSelectNextItemAfterOnAir(),
                           ControllerSettingsDialog::savedPreferAudioAlbumArt());
    applyOnAirSettings(ControllerSettingsDialog::savedAllowSameItemOnAirRetake(),
                       ControllerSettingsDialog::savedShowPlaybackRateControls(),
                       ControllerSettingsDialog::savedDisableFtbButton(),
        ControllerSettingsDialog::savedOnAirToggleMode());
    applySwitcherSettings(ControllerSettingsDialog::savedSwitcherControlSettings());
    audioOutputs_->applySavedSettings();
    if (!skinApplied || !languageApplied) settingsResult(false, "settings.import.succeeded");
    return skinApplied && languageApplied;
  }

  // page: navigation id of the page to show (empty = the first page); tab:
  // the Audio Channels tab.
  void showSettings(const QString &page = {}, int tab = -1) {
    if (!controlWindow_ || activeSettingsDialog_) {
      return;
    }
    QElapsedTimer settingsOpenTimer;
    settingsOpenTimer.start();
    if (midiInput_) midiInput_->setConfigurationMode(true);
    const auto midiPreparationMs = settingsOpenTimer.elapsed();
    ControllerSettingsDialog dialog(
        switcherController_, languageManager_, controlWindow_);
    dialog.setMidiInput(midiInput_.get());
    dialog.setStreamDeck(streamDeck_.get());
    const auto dialogConstructionMs = settingsOpenTimer.elapsed() - midiPreparationMs;
    connect(&dialog, &ControllerSettingsDialog::addonRestartRequested, &dialog,
        [this, &dialog] {
          if (closing_) return;
          QString error;
          if (!vtrpon::addons::requestRestart(QCoreApplication::applicationDirPath(),
                  QCoreApplication::arguments().mid(1), QDir::currentPath(), &error)) {
            QMessageBox message(QMessageBox::Warning,
                vtrpon::uiText("settings.addons.restart_title"),
                vtrpon::uiText("settings.addons.restart_failed").arg(error),
                QMessageBox::Ok, &dialog);
            message.setObjectName(QStringLiteral("addonRestartErrorDialog"));
            message.setPalette(vtrpon::controllerSkinPalette(
                *qApp, vtrpon::ControllerSkinPalette::VtrPonClasic));
            message.setStyleSheet(vtrpon::settingsStyleSheet(message.objectName()));
            message.exec();
            return;
          }
          dialog.accept();
          QTimer::singleShot(0, this, [this] {
            if (controlWindow_) controlWindow_->close();
          });
        });
    connect(&dialog, &ControllerSettingsDialog::timeSettingsChanged, this, [this](bool remainingChanged) {
      playlistPanel_->applyTimeSettings();
      if (remainingChanged) programPanel_->applyTimeSettings();
    });
    auto *clock = playlistPanel_->networkTimeClock();
    dialog.setTimeSynchronizationState(clock->isSynchronizationInProgress());
    connect(&dialog, &ControllerSettingsDialog::timeSynchronizationRequested, clock, &vtrpon::NetworkTimeClock::synchronize);
    connect(clock, &vtrpon::NetworkTimeClock::synchronizationStarted, &dialog, [&dialog] {
      dialog.setTimeSynchronizationState(true);
    });
    connect(clock, &vtrpon::NetworkTimeClock::synchronizationFinished, &dialog, [&dialog, clock](bool ok) {
      dialog.setTimeSynchronizationState(false, vtrpon::uiText(ok ? "clock.sync.succeeded" :
          clock->isNetworkSynchronized() ? "clock.sync.failed_keep_time" : "clock.sync.failed_local_time"));
    });
    connect(&dialog, &ControllerSettingsDialog::testPatternsChanged,
            this, [this] { rebuildTestPatternMenu(); });
    dialog.addVideoOutputControls(viewMenuController_->createSettingsWidget(dialog.videoOutputPage()));
    dialog.setAudioOnlyProject(projectAudioOnly_);
    // VidDeck 1.29: Audio Channels, Multi-Output and Keystone (formerly
    // windows of the Tools menu) are pages of Settings while it is open.
    ensureMultiOutputWindow();
    struct HostedWindow {
      QPointer<QWidget> widget;
      QPointer<QWidget> parent;
      Qt::WindowFlags flags;
    };
    std::vector<HostedWindow> hosted;
    const auto host = [&hosted, &dialog](QWidget *widget, const char *id, const char *textId,
                                         const char *after) {
      if (!widget) return;
      hosted.push_back({widget, widget->parentWidget(), widget->windowFlags()});
      widget->hide();
      dialog.addHostedPage(QString::fromLatin1(id), textId, widget, QString::fromLatin1(after));
    };
    host(ensureAudioChannelWindow(), "audio_channels", "settings.navigation.audio_channels", "audio_output");
    host(multiOutputWindow_, "multi_output", "settings.navigation.multi_output", "video_output");
    host(multiOutputWindow_ ? multiOutputWindow_->keystoneWidget() : nullptr, "keystone",
         "settings.navigation.keystone", "multi_output");
    // VidDeck 1.38.0: preview output (a fresh page each time; owned by the dialog).
    if (previewOutput_)
      dialog.addHostedPage(QStringLiteral("preview_output"), "settings.navigation.preview_output",
                           new vtrpon::PreviewOutputSettingsPage(previewOutput_, &dialog),
                           QStringLiteral("keystone"));
    if (tab >= 0 && audioChannelWindow_) audioChannelWindow_->showTab(tab);
    if (page == QStringLiteral("audio_output")) dialog.showAudioOutputPage();
    else if (!page.isEmpty()) dialog.showPage(page);
    connect(&dialog, &ControllerSettingsDialog::shortcutsChanged,
            this, [this] { if (shortcuts_) shortcuts_->reloadSavedSettings(); });
    connect(&dialog, &ControllerSettingsDialog::midiSettingsChanged,
            this, [this] { if (midiInput_) midiInput_->reload(); });
    connect(&dialog, &ControllerSettingsDialog::streamDeckSettingsChanged,
            this, [this] { if (streamDeck_) streamDeck_->reload(); });
    connect(&dialog, &ControllerSettingsDialog::exportSettingsRequested,
            this, [this] { exportSettings(); });
    connect(&dialog, &ControllerSettingsDialog::importSettingsRequested,
            this, [this] { importSettings(); });
    connect(&dialog, &ControllerSettingsDialog::settingsReplaced,
            this, [this] { applySavedSettings(); });
    connect(&dialog, &ControllerSettingsDialog::programOutputDeviceChanged,
            audioOutputs_, &AudioOutputCoordinator::programOutputSelectionChanged);
    connect(&dialog, &ControllerSettingsDialog::editPflOutputDeviceChanged,
            audioOutputs_, &AudioOutputCoordinator::pflOutputSelectionChanged);
    QTimer outputStateTimer;
    outputStateTimer.setInterval(100);
    const auto refreshOutputState = [this, &dialog] {
      dialog.setProgramOutputState(programController_->appliedProgramOutputDevice(),
                                   programController_->programOutputDeviceStatusKey());
    };
    connect(&outputStateTimer, &QTimer::timeout, &dialog, refreshOutputState);
    refreshOutputState();
    outputStateTimer.start();
    connect(&dialog,
            &ControllerSettingsDialog::audioThumbnailPreferenceChanged,
            playlistPanel_, &PlaylistPanel::setPreferAudioAlbumArt);
    connect(&dialog,
            &ControllerSettingsDialog::switcherControlSettingsChanged,
            this, [this](const vtrpon::SwitcherControlSettings &settings) {
              applySwitcherSettings(settings);
            });
    if (auto *syncPage = dialog.syncSettingsPage()) {
      syncPage->setStatusProvider([this] { return sync_->statusLine(); });
      connect(syncPage, &SyncSettingsPage::settingsApplied, sync_, &SyncRuntime::applySettings);
    }
    activeSettingsDialog_ = &dialog;
    qInfo() << "SETTINGS_OPEN_TIMING midiMs=" << midiPreparationMs
            << "dialogMs=" << dialogConstructionMs << "totalMs=" << settingsOpenTimer.elapsed();
    (void)dialog.exec();
    activeSettingsDialog_.clear();
    dialog.releaseHostedPages();
    for (const HostedWindow &window : hosted) {
      if (!window.widget) continue;
      window.widget->setParent(window.parent, window.flags);
      window.widget->hide();
    }
    if (midiInput_) midiInput_->setConfigurationMode(false);
    applyPlaylistSettings(dialog.playlistEditActivationMode(),
                           dialog.autoSelectNextItemAfterOnAir(),
                           dialog.preferAudioAlbumArt());
    applyOnAirSettings(dialog.allowSameItemOnAirRetake(),
                       dialog.showPlaybackRateControls(),
                       dialog.disableFtbButton(), dialog.onAirToggleMode());
    applySwitcherSettings(dialog.switcherControlSettings());
  }

  void applyPlaylistSettings(PlaylistEditActivationMode editActivationMode,
                              bool autoSelectNextItemAfterOnAir,
                              bool preferAudioAlbumArt) {
    if (playlistPanel_) {
      playlistPanel_->setEditActivationMode(editActivationMode);
      playlistPanel_->setPreferAudioAlbumArt(preferAudioAlbumArt);
    }
    if (programController_) {
      programController_->setAutoSelectNextItemAfterOnAir(
          autoSelectNextItemAfterOnAir);
    }
    if (playlistPanel_) playlistPanel_->setAutoNextChecked(autoSelectNextItemAfterOnAir);
    if (!autoNextConnected_ && playlistPanel_) {
      autoNextConnected_ = true;
      // The check box next to CROSSFADE and Settings > Playlist share the key.
      connect(playlistPanel_, &PlaylistPanel::autoNextToggled, this, [this](bool enabled) {
        QSettings settings = vtrpon::makeControllerSettings();
        settings.setValue(QStringLiteral("playlist/autoSelectNextItemAfterOnAir"), enabled);
        if (programController_) programController_->setAutoSelectNextItemAfterOnAir(enabled);
        qInfo().noquote() << QStringLiteral("NEXT STANDBY %1").arg(enabled ? "on" : "off");
      });
    }
  }
  bool autoNextConnected_ = false;

  void applyOnAirSettings(bool allowSameItemOnAirRetake,
                          bool showPlaybackRateControls,
                          bool disableFtbButton, bool toggleMode) {
    if (playlistPanel_) playlistPanel_->setOnAirToggleMode(toggleMode);
    if (programPanel_) programPanel_->setOffAirButtonVisible(!toggleMode);
    if (programController_) {
      programController_->setAllowSameItemOnAirRetake(
          allowSameItemOnAirRetake);
    }
    if (programPanel_) {
      programPanel_->setPlaybackRateControlsVisible(
          showPlaybackRateControls);
      programPanel_->setFtbControlsVisible(!disableFtbButton);
    }
  }

  void applySwitcherSettings(
      const vtrpon::SwitcherControlSettings &settings) {
    if (switcherController_) {
      // VidDeck 1.23.0: no switcher integration in an Audio Only project.
      // The saved settings are kept and come back with a normal project.
      auto effective = settings;
      if (projectAudioOnly_) effective.rolandV8HdEnabled = false;
      switcherController_->applySettings(effective);
    }
  }

  // ---- VidDeck 1.23.0: Audio Only projects ----------------------------------
  // The mode of the open project (an untitled session is normal). On the
  // redundancy secondary it follows the primary. Nothing here is saved to
  // the user's settings: every output keeps its saved configuration and gets
  // it back when a normal project is opened.
  void setProjectAudioOnly(bool audioOnly) {
    if (projectAudioOnly_ == audioOnly) return;
    projectAudioOnly_ = audioOnly;
    qInfo() << "PROJECT audioOnly=" << audioOnly;
    applyExternalVideoSuppression();
    updateProjectTitle();
    if (sync_) sync_->projectEdited();  // the leading PC sends the new mode
  }

  void applyExternalVideoSuppression() {
    const bool suppressed = projectAudioOnly_;
    vtrpon::setNetworkVideoOutputSuppressed(suppressed);
    if (previewOutput_) previewOutput_->setSuppressed(suppressed);
    // ON AIR fullscreen window and the return (operator) monitor.
    if (viewMenuController_) viewMenuController_->setExternalVideoSuppressed(suppressed);
    if (multiOutputWindow_) multiOutputWindow_->setExternalVideoSuppressed(suppressed);
    if (programPanel_) programPanel_->setVideoOutputAvailable(!suppressed);
    updateVideoOutputModeButtons();
    applySwitcherSettings(ControllerSettingsDialog::savedSwitcherControlSettings());
    if (audioChannelWindow_) audioChannelWindow_->refreshDeviceLists();
    if (activeSettingsDialog_) activeSettingsDialog_->setAudioOnlyProject(suppressed);
  }

  void connectPlaylistControls() {
    using A = ControllerOperations::Action;
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::addRequested, A::AddFilesDialog);
    // VidDeck 1.35.4: no moving and no removing while ON AIR (any clip);
    // copies (duplicate, add to Filler Content) and EDIT stay available.
    operations_->bind<quint64, int>(A::MoveItem, this, [this](quint64 id, int offset) {
      if (rejectWhileOnAir("playlist.on_air.no_move")) return false;
      return playlistModel_->moveItem(id, offset);
    });
    operations_->bind<quint64, int>(A::MoveItemToRow, this, [this](quint64 id, int row) {
      if (rejectWhileOnAir("playlist.on_air.no_move")) return false;
      return playlistModel_->moveItemTo(id, row);
    });
    operations_->bind<quint64, int, int, bool>(A::TransferItem, this,
        [this](quint64 id, int playlist, int row, bool copy) {
      // VidDeck MAL: rows dragged between the MAL and a playlist are copied.
      if (const auto source = playlistModel_->itemState(id); source
          && playlistModel_->isLibraryPlaylist(source->playlistNumber) != playlistModel_->isLibraryPlaylist(playlist))
        copy = true;
      if (!copy && rejectWhileOnAir("playlist.on_air.no_move")) return false;
      if (copy) {
        if (!playlistPanel_->allowItemAction(id, PlaylistItemAction::CopyItem)) return false;
        return playlistModel_->copyItemToPlaylist(id, playlist, row) != 0;
      }
      return playlistModel_->moveItemToPlaylist(id, playlist, row);
    });
    connect(playlistPanel_, &PlaylistPanel::moveUpRequested, this,
            [this](quint64 id) { (void)operations_->execute(A::MoveItem, id, -1); });
    connect(playlistPanel_, &PlaylistPanel::moveDownRequested, this,
            [this](quint64 id) { (void)operations_->execute(A::MoveItem, id, 1); });
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::moveRequested, A::MoveItemToRow);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::itemDropRequested, A::TransferItem);
    // VidDeck: duplicate a row directly below itself (same file and settings),
    // so the same material can be used again in sequence.
    operations_->bind<quint64>(A::DuplicateItem, this, [this](quint64 id) {
      const auto state = playlistModel_->itemState(id);
      if (!state || !playlistPanel_->allowItemAction(id, PlaylistItemAction::CopyItem)) return false;
      const quint64 copied = playlistModel_->copyItemToPlaylist(
          id, state->playlistNumber, state->itemNumber);
      if (copied == 0) return false;
      // VidDeck 1.24: the row's OUT2 / OUT3 clips are duplicated with it.
      for (int output = 2; output <= 3; ++output) {
        const quint64 cell = playlistModel_->auxItemForRow(output, id);
        const int pool = playlistModel_->auxPlaylistNumber(output);
        if (!cell || !pool) continue;
        if (const quint64 copy = playlistModel_->copyItemToPlaylist(cell, pool, playlistModel_->itemCount(pool)))
          (void)playlistModel_->setItemRowItemId(copy, copied);
      }
      if (state->playlistNumber == playlistModel_->activePlaylistNumber())
        (void)operations_->execute(A::SelectItem, copied);
      return true;
    });
    operations_->bind<>(A::DuplicateSelectedItem, this, [this] {
      const quint64 id = playlistPanel_->selectedItemId();
      return id != 0 && operations_->execute(A::DuplicateItem, id).invoked();
    });
    operations_->bindMember(A::AddFiles, this, &Impl::registerPlaylistPaths);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::filesDropped, A::AddFiles);
    operations_->bindMember(A::RemoveItem, this, &Impl::removePlaylistItem);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::removeRequested, A::RemoveItem);
    operations_->bindMember(A::PlaylistBulk, this, &Impl::applyPlaylistBulkOperation);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::bulkOperationRequested, A::PlaylistBulk);
    connect(playlistModel_, &PlaylistModel::bulkUndoAvailableChanged,
            playlistPanel_, &PlaylistPanel::setBulkUndoAvailable);
  }

  bool clearPlaylist(int playlistNumber) {
    QList<quint64> itemIds;
    itemIds.reserve(playlistModel_->itemCount(playlistNumber));
    for (int row = 0; row < playlistModel_->itemCount(playlistNumber); ++row) {
      itemIds.append(playlistModel_->itemIdAt(playlistNumber, row));
    }

    for (const quint64 itemId : itemIds) {
      if (!programController_->canRemoveItem(itemId)) {
        return false;
      }
    }
    for (const quint64 itemId : itemIds) {
      if (!editController_->prepareForItemRemoval(itemId)) {
        return false;
      }
    }
    for (const quint64 itemId : itemIds) {
      if (!programController_->prepareForItemRemoval(itemId)) {
        return false;
      }
    }
    for (const quint64 itemId : itemIds) {
      if (!playlistModel_->removeItem(itemId)) {
        return false;
      }
    }
    return true;
  }

  void undoPlaylistBulkOperation() {
    if (!playlistModel_->hasBulkUndo()) {
      playlistPanel_->setBulkUndoAvailable(false);
      return;
    }
    if (hasPendingImports()) {
      userInfoCenter_->showWarning(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.bulk.pending_imports"));
      return;
    }

    if (playlistModel_->onAirItemId() != 0 ||
        playlistModel_->dskItemId() != 0) {
      userInfoCenter_->showWarning(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.bulk.undo.playout_active"));
      return;
    }
    QString errorDetail;
    bool keptLaterChanges = false;
    if (!playlistModel_->undoBulkOperation(&errorDetail, &keptLaterChanges)) {
      userInfoCenter_->showError(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.bulk.undo.failed"), errorDetail);
      return;
    }
    if (keptLaterChanges) {
      userInfoCenter_->showSuccess(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.bulk.undo.kept_later_changes"));
    }
  }

  void applyPlaylistBulkOperation(PlaylistBulkOperation operation) {
    if (!playlistModel_ || !playlistPanel_ || !editController_ ||
        !programController_) {
      return;
    }
    if (operation == PlaylistBulkOperation::Undo) {
      undoPlaylistBulkOperation();
      return;
    }
    if (hasPendingImports()) {
      userInfoCenter_->showWarning(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.bulk.pending_imports"));
      return;
    }

    if ((operation == PlaylistBulkOperation::Clear ||
         operation == PlaylistBulkOperation::DeletePlaylist) &&
        rejectWhileOnAir("playlist.on_air.no_remove"))
      return;
    // VidDeck 1.35.6: Shuffle reorders and Play once / Repeat all rewrite the
    // END mode of every clip (the ON AIR one too): not while ON AIR.
    if ((operation == PlaylistBulkOperation::Shuffle ||
         operation == PlaylistBulkOperation::PlayOnce ||
         operation == PlaylistBulkOperation::RepeatAll) &&
        rejectWhileOnAir("playlist.on_air.no_bulk"))
      return;
    const int playlistNumber = playlistModel_->activePlaylistNumber();
    const PlaylistModelSnapshot before = playlistModel_->snapshot();
    const bool deletePlaylist = operation == PlaylistBulkOperation::DeletePlaylist;
    if (deletePlaylist && playlistModel_->userPlaylistCount() <= 1) return;
    if (operation == PlaylistBulkOperation::Clear || deletePlaylist) {
      for (int row = 0; row < playlistModel_->itemCount(playlistNumber); ++row) {
        const auto id = playlistModel_->itemIdAt(playlistNumber, row);
        if (!programController_->canRemoveItem(id)) return;
      }
      for (int row = 0; row < playlistModel_->itemCount(playlistNumber); ++row) {
        const auto id = playlistModel_->itemIdAt(playlistNumber, row);
        if (editController_->deferItemRemoval(id, [this, playlistNumber, deletePlaylist] {
              if (hasPendingImports()) return;
              if (deletePlaylist && playlistModel_->userPlaylistCount() <= 1) return;
              const auto before = playlistModel_->snapshot();
              if (clearPlaylist(playlistNumber) &&
                  (!deletePlaylist || playlistModel_->removeEmptyPlaylist(playlistNumber)))
                playlistModel_->rememberBulkOperation(before, playlistNumber);
            })) return;
      }
    }
    bool succeeded = false;
    switch (operation) {
    case PlaylistBulkOperation::PlayOnce:
      succeeded = playlistModel_->applyBulkPlaybackOperation(
          playlistNumber, PlaylistBulkPlaybackOperation::PlayOnce);
      break;
    case PlaylistBulkOperation::RepeatAll:
      succeeded = playlistModel_->applyBulkPlaybackOperation(
          playlistNumber, PlaylistBulkPlaybackOperation::RepeatAll);
      break;
    case PlaylistBulkOperation::Shuffle:
      succeeded = playlistModel_->applyBulkPlaybackOperation(
          playlistNumber, PlaylistBulkPlaybackOperation::Shuffle);
      break;
    case PlaylistBulkOperation::StartPlayAll:
      succeeded = playlistModel_->applyBulkPlaybackOperation(
          playlistNumber, PlaylistBulkPlaybackOperation::StartPlayAll);
      break;
    case PlaylistBulkOperation::Clear:
      succeeded = clearPlaylist(playlistNumber);
      break;
    case PlaylistBulkOperation::DeletePlaylist:
      succeeded = clearPlaylist(playlistNumber) &&
                  playlistModel_->removeEmptyPlaylist(playlistNumber);
      break;
    case PlaylistBulkOperation::Undo:
      break;
    }
    if (!succeeded) {
      if (operation != PlaylistBulkOperation::Clear && !deletePlaylist) {
        userInfoCenter_->showWarning(
            QStringLiteral("PLAYLIST"),
            vtrpon::LocalizedText("playlist.bulk.failed"));
      }
      return;
    }
    playlistModel_->rememberBulkOperation(before, playlistNumber);
  }

  void connectEditControls() {
    using A = ControllerOperations::Action;
    // EDIT transport owns its separate player. Only explicit item-setting
    // operations write to the shared playlist model; no EDIT action calls the
    // Program controller.
    operations_->bindMember(A::EditLoadSelected, editController_, &EditSessionController::loadSelectedItem);
    operations_->bindMember(A::EditToggleStartMode, editController_, &EditSessionController::toggleStartMode);
    operations_->bindMember(A::EditToggleFadeOut, editController_, &EditSessionController::toggleFadeOut);
    operations_->bindMember(A::EditReset, editController_, &EditSessionController::resetEditor);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::editRequested, A::EditLoadSelected);
    connect(playlistPanel_.data(), &PlaylistPanel::editItemRequested, this,
            [this](quint64 itemId) { if (editController_) editController_->loadItemById(itemId); });
    operations_->bindMember(A::EditPlay, editController_, &EditSessionController::play);
    operations_->connectInput(editPanel_.data(), &EditPanel::playRequested, A::EditPlay);
    operations_->bindMember(A::EditPause, editController_, &EditSessionController::pause);
    operations_->connectInput(editPanel_.data(), &EditPanel::pauseRequested, A::EditPause);
    operations_->bindMember(A::EditStop, editController_, &EditSessionController::stopPlayback);
    operations_->connectInput(editPanel_.data(), &EditPanel::stopRequested, A::EditStop);
    operations_->bindMember(A::EditJumpStart, editController_, &EditSessionController::jumpToStart);
    operations_->connectInput(editPanel_.data(), &EditPanel::jumpToStartRequested, A::EditJumpStart);
    operations_->bindMember(A::EditJumpIn, editController_, &EditSessionController::jumpToIn);
    operations_->connectInput(editPanel_.data(), &EditPanel::jumpToInRequested, A::EditJumpIn);
    operations_->bindMember(A::EditScanBackward, editController_, &EditSessionController::startScanBackward);
    operations_->connectInput(editPanel_.data(), &EditPanel::scanBackwardRequested, A::EditScanBackward);
    operations_->bindMember(A::EditScanForward, editController_, &EditSessionController::startScanForward);
    operations_->connectInput(editPanel_.data(), &EditPanel::scanForwardRequested, A::EditScanForward);
    operations_->bindMember(A::EditScanStop, editController_, &EditSessionController::stopScan);
    operations_->connectInput(editPanel_.data(), &EditPanel::scanStopRequested, A::EditScanStop);
    operations_->bindMember(A::EditJumpOut, editController_, &EditSessionController::jumpToOut);
    operations_->connectInput(editPanel_.data(), &EditPanel::jumpToOutRequested, A::EditJumpOut);
    operations_->bindMember(A::EditJumpEnd, editController_, &EditSessionController::jumpToEnd);
    operations_->connectInput(editPanel_.data(), &EditPanel::jumpToEndRequested, A::EditJumpEnd);
    operations_->bindMember(A::EditSetIn, editController_, &EditSessionController::setInPoint);
    operations_->connectInput(editPanel_.data(), &EditPanel::setInRequested, A::EditSetIn);
    operations_->bindMember(A::EditSetOut, editController_, &EditSessionController::setOutPoint);
    operations_->connectInput(editPanel_.data(), &EditPanel::setOutRequested, A::EditSetOut);
    operations_->bindMember(A::EditInTime, editController_, &EditSessionController::setInPointTime);
    operations_->connectInput(editPanel_.data(), &EditPanel::inPointTimeRequested, A::EditInTime);
    operations_->bindMember(A::EditOutTime, editController_, &EditSessionController::setOutPointTime);
    operations_->connectInput(editPanel_.data(), &EditPanel::outPointTimeRequested, A::EditOutTime);
    operations_->bindMember(A::EditStartMode, editController_, &EditSessionController::setStartMode);
    operations_->connectInput(editPanel_.data(), &EditPanel::startModeRequested, A::EditStartMode);
    operations_->bindMember(A::EditEndMode, editController_, &EditSessionController::setEndMode);
    operations_->connectInput(editPanel_.data(), &EditPanel::endModeRequested, A::EditEndMode);
    operations_->bindMember(A::EditGoto, editController_, &EditSessionController::setGotoTarget);
    operations_->connectInput(editPanel_.data(), &EditPanel::gotoTargetRequested, A::EditGoto);
    operations_->bindMember(A::EditRepeat, editController_, &EditSessionController::setRepeatOptions);
    operations_->connectInput(editPanel_.data(), &EditPanel::repeatOptionsRequested, A::EditRepeat);
    operations_->bindMember(A::EditFadeIn, editController_, &EditSessionController::setFadeIn);
    operations_->connectInput(editPanel_.data(), &EditPanel::fadeInRequested, A::EditFadeIn);
    operations_->bindMember(A::EditFadeOut, editController_, &EditSessionController::setFadeOut);
    operations_->connectInput(editPanel_.data(), &EditPanel::fadeOutRequested, A::EditFadeOut);
    operations_->bindMember(A::EditEndCrossfade, editController_, &EditSessionController::setEndCrossfade);
    operations_->connectInput(editPanel_.data(), &EditPanel::endCrossfadeRequested, A::EditEndCrossfade);
    connect(editPanel_, &EditPanel::nominalVolumeRequested, editController_,
            &EditSessionController::setNominalVolume);
    connect(editPanel_, &EditPanel::nominalDelayRequested, editController_,
            &EditSessionController::setNominalDelayFrames);
    connect(editPanel_, &EditPanel::aspectModeRequested, editController_,
            &EditSessionController::setAspectMode);
    connect(editPanel_, &EditPanel::rowTimingRequested, editController_,
            &EditSessionController::setRowTiming);
    connect(editPanel_, &EditPanel::rowStartRequested, editController_,
            &EditSessionController::setRowStart);
    connect(editPanel_, &EditPanel::rowLengthRequested, editController_,
            &EditSessionController::setRowLength);
    connect(editPanel_, &EditPanel::applyRequested, editController_,
            &EditSessionController::applySettings);
    connect(editPanel_, &EditPanel::audioChannelEnabledRequested, editController_,
            &EditSessionController::setAudioChannelEnabled);
    connect(editPanel_, &EditPanel::thumbnailCurrentRequested, editController_,
            &EditSessionController::setThumbnailCurrent);
    connect(editPanel_, &EditPanel::thumbnailPositionRequested, editController_,
            &EditSessionController::setThumbnailPosition);
    connect(editPanel_, &EditPanel::thumbnailAutoRequested, editController_,
            &EditSessionController::setThumbnailAuto);
    // VidDeck 1.17 ShowTime.
    connect(editPanel_, &EditPanel::showPointCurrentRequested, editController_,
            [this](bool start) { editController_->setShowTimePoint(start, std::nullopt, false); });
    connect(editPanel_, &EditPanel::showPointTimeRequested, editController_,
            [this](bool start, qint64 positionMs) {
              editController_->setShowTimePoint(start, positionMs, false);
            });
    connect(editPanel_, &EditPanel::showPointResetRequested, editController_,
            [this](bool start) { editController_->setShowTimePoint(start, std::nullopt, true); });
    operations_->bindMember(A::EditSeek, editController_, &EditSessionController::seek);
    operations_->connectInput(editPanel_.data(), &EditPanel::seekRequested, A::EditSeek);
    operations_->bindMember(A::EditStepFrames, editController_, &EditSessionController::stepFrames);
    operations_->connectInput(editPanel_.data(), &EditPanel::frameStepRequested, A::EditStepFrames);
    operations_->bind<>(A::EditFrameBack, this, [this] {
      return operations_->execute(A::EditStepFrames, -1).invoked();
    });
    operations_->bind<>(A::EditFrameForward, this, [this] {
      return operations_->execute(A::EditStepFrames, 1).invoked();
    });
  }

  void connectProgramControls() {
    using A = ControllerOperations::Action;
    operations_->bindMember(A::TakeSelectedOnAir, programController_, &ProgramPlayoutController::takeSelectedPlaylistItemOnAir);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::onAirRequested, A::TakeSelectedOnAir);
    operations_->connectInput(playlistPanel_.data(), &PlaylistPanel::offAirRequested, A::OffAir);
    operations_->bindMember(A::OffAir, programController_, &ProgramPlayoutController::clearOnAir);
    operations_->connectInput(programPanel_.data(), &ProgramPanel::offAirRequested, A::OffAir);
    operations_->bindMember(A::ToggleFtb, programController_, &ProgramPlayoutController::toggleFtb);
    operations_->connectInput(programPanel_.data(), &ProgramPanel::ftbRequested, A::ToggleFtb);
    // VidDeck: DSK retired (the MAL replaces it); ToggleDsk / DskPlay /
    // DskPause stay unbound so old shortcuts, MIDI or macros do nothing.
    operations_->bindMember(A::ProgramPause, programController_, &ProgramPlayoutController::pauseOnAir);
    operations_->connectInput(programPanel_.data(), &ProgramPanel::pauseRequested, A::ProgramPause);
    operations_->bindMember(A::ProgramPlay, programController_, &ProgramPlayoutController::playOnAir);
    operations_->connectInput(programPanel_.data(), &ProgramPanel::playRequested, A::ProgramPlay);
    operations_->bindMember(A::ProgramTogglePlayback, programController_, &ProgramPlayoutController::togglePlayback);
  }

  vtrpon::streamDeck::DeckState streamDeckState() const {
    vtrpon::streamDeck::DeckState state;
    if (closing_ || !programPanel_ || !playlistPanel_) return state;
    state.onAir = programPanel_->hasOnAirMedia();
    state.playing = programPanel_->onAirPlaying();
    state.ftb = programPanel_->ftbActive();
    state.itemMuted = programPanel_->itemMuted();
    state.onAirName = state.onAir ? programPanel_->onAirFileName() : QString();
    state.remainingMs = state.onAir ? programPanel_->remainingMs() : -1;
    state.itemVolume = programPanel_->itemFaderValue();
    state.masterVolume = programPanel_->masterFaderValue();
    state.editVolume = editPanel_ ? editPanel_->nominalVolumeValue() : 0;
    if (const auto selected = playlistPanel_->selectedItemState()) {
      state.selectedName = selected->displayName.isEmpty()
          ? QFileInfo(selected->filePath).fileName() : selected->displayName;
      state.standbyReady = playlistModel_->cueItemId() == selected->id &&
                           playlistModel_->cueState() == PlaylistCueState::Ready;
    }
    return state;
  }

  // One dial detent: 1 dB, or 3 dB below -20 dB so a fader at the bottom
  // comes up in a reasonable number of turns.
  void turnStreamDeckDial(const QString &dial, int steps) {
    if (closing_ || steps == 0 || !programPanel_) return;
    using A = ControllerOperations::Action;
    std::optional<A> action;
    int current = 0;
    if (dial == QLatin1StringView("ItemVolume")) { action = A::AdjustItemVolume; current = programPanel_->itemFaderValue(); }
    else if (dial == QLatin1StringView("MasterVolume")) { action = A::AdjustMasterVolume; current = programPanel_->masterFaderValue(); }
    else if (dial == QLatin1StringView("EditVolume") && editPanel_) { action = A::AdjustEditVolume; current = editPanel_->nominalVolumeValue(); }
    if (!action) return;
    const int step = current < -200 ? 30 : 10;
    (void)operations_->executeFrom("STREAMDECK", *action, steps * step);
  }

  void resetStreamDeckDial(const QString &dial) {
    if (closing_) return;
    using A = ControllerOperations::Action;
    if (dial == QLatin1StringView("ItemVolume")) (void)operations_->executeFrom("STREAMDECK", A::ResetItemVolume);
    else if (dial == QLatin1StringView("MasterVolume")) (void)operations_->executeFrom("STREAMDECK", A::ResetMasterVolume);
    else if (dial == QLatin1StringView("EditVolume")) (void)operations_->executeFrom("STREAMDECK", A::ResetEditVolume);
  }

  void shutdownPlayers() {
    // Window destruction can bypass beginClose; keep the same total deadline.
    vtrpon::armApplicationShutdownDeadline();
    if (macroRunner_) macroRunner_->stop();
    if (sync_) sync_->shutdown();
    operations_->disable();
    if (midiInput_) midiInput_->stop();
    if (streamDeck_) streamDeck_->stop();
    if (audioOutputs_) audioOutputs_->requestShutdown();
    if (previewOutput_) previewOutput_->shutdown();  // VidDeck 1.38.0
    programController_->shutdown();
    editController_->shutdown();
  }

  void registerPlaylistItems() {
    QSettings settings = vtrpon::makeControllerSettings();
    const QString initialDirectory =
        settings.value(QStringLiteral("fileDialog/lastMediaDirectory"))
            .toString();
    const QStringList paths = QFileDialog::getOpenFileNames(
        controlWindow_, vtrpon::uiText("file_dialog.add_files.title"),
        initialDirectory,
        playlistMediaFileFilter());
    if (!paths.isEmpty()) {
      registerPlaylistPaths(paths);
    }
  }

  QString playlistMediaFileFilter() const {
    return vtrpon::uiText("file_dialog.media.filter");
  }

  void exportPlaylist() {
    if (!playlistModel_) {
      return;
    }
    if (hasPendingImports()) {
      showImportOperationUnavailable("menu.file.export_playlist");
      return;
    }
    QSettings settings = vtrpon::makeControllerSettings();
    const QString initialDirectory =
        settings.value(QStringLiteral("fileDialog/lastPlaylistDirectory"))
            .toString();
    QString suggestedPath =
        QStringLiteral("viddeck-export-%1.json")
            .arg(QDateTime::currentDateTime().toString(
                QStringLiteral("yyyyMMddHHmm")));
    if (!initialDirectory.isEmpty()) {
      suggestedPath = QDir(initialDirectory).filePath(suggestedPath);
    }
    QString filePath = QFileDialog::getSaveFileName(
        controlWindow_, vtrpon::uiText("file_dialog.export_playlist.title"),
        suggestedPath, vtrpon::uiText("file_dialog.playlist.filter"));
    if (filePath.isEmpty()) {
      return;
    }
    if (QFileInfo(filePath).suffix().isEmpty()) {
      filePath += QStringLiteral(".json");
    }

    const PlaylistModelSnapshot snapshot = playlistModel_->snapshot();
    const auto error = std::make_shared<QString>();
    fileIo_->enqueue([filePath, snapshot, error] {
      (void)PlaylistDocumentIo::writeFile(filePath, snapshot, error.get());
    }, [this, filePath, snapshot, error](const QString &workerError) {
      const auto detail = workerError.isEmpty() ? *error : workerError;
      if (!detail.isEmpty()) {
        userInfoCenter_->showError(QStringLiteral("PLAYLIST"),
            vtrpon::LocalizedText("playlist.export.failed"), detail);
        return;
      }
      auto settings = vtrpon::makeControllerSettings();
      settings.setValue(QStringLiteral("fileDialog/lastPlaylistDirectory"), QFileInfo(filePath).absolutePath());
      userInfoCenter_->showSuccess(QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.export.succeeded").arg(snapshot.playlists.size()).arg(snapshot.items.size()));
    });
  }

  void importPlaylist() {
    if (macroBlocksRestore()) return;
    if (sync_ && !sync_->allowProjectChange()) return;  // VidDeck 1.23.2
    if (!playlistModel_ || !editController_ || !programController_) {
      return;
    }
    if (hasPendingImports()) {
      showImportOperationUnavailable("menu.file.import_playlist");
      return;
    }
    QSettings settings = vtrpon::makeControllerSettings();
    const QString initialDirectory =
        settings.value(QStringLiteral("fileDialog/lastPlaylistDirectory"))
            .toString();
    const QString filePath = QFileDialog::getOpenFileName(
        controlWindow_, vtrpon::uiText("file_dialog.import_playlist.title"),
        initialDirectory, vtrpon::uiText("file_dialog.playlist.filter"));
    if (filePath.isEmpty()) {
      return;
    }

    if (!restorePlaylistFile(filePath, PlaylistRestoreSource::ManualImport)) {
      return;
    }
    settings.setValue(QStringLiteral("fileDialog/lastPlaylistDirectory"),
                      QFileInfo(filePath).absolutePath());
  }

  void restorePreviousSession() {
    if (macroBlocksRestore()) return;
    if (sync_ && !sync_->allowProjectChange()) return;  // VidDeck 1.23.2
    if (hasPendingImports()) {
      showImportOperationUnavailable(
          "menu.file.restore_previous_session");
      return;
    }
    const QString filePath = previousSessionFilePath();
    if (filePath.isEmpty()) {
      userInfoCenter_->showError(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.restore_previous.failed"),
          QStringLiteral(
              "The local application data directory is unavailable."));
      return;
    }
    (void)restorePlaylistFile(filePath,
                              PlaylistRestoreSource::PreviousSession);
  }

  struct PendingPlaylistRestore {
    QString path;
    PlaylistRestoreSource source;
    quint64 generation;
    quint64 revision;
    std::optional<PlaylistDocumentIo::PreparedRestore> result;
    QString error;
  };

  bool restorePlaylistFile(const QString &filePath, PlaylistRestoreSource source) {
    if (macroBlocksRestore()) return false;
    if (closing_ || hasPendingImports()) return false;
    if (restoreCancellation_) restoreCancellation_->store(true);
    restoreCancellation_ = std::make_shared<std::atomic_bool>(false);
    const auto cancellation = restoreCancellation_;
    auto request = std::make_shared<PendingPlaylistRestore>();
    request->path = filePath;
    request->source = source;
    request->generation = ++restoreGeneration_;
    request->revision = playlistRevision_;
    return fileIo_->enqueue([request, cancellation] {
      request->result = PlaylistDocumentIo::readForRestore(request->path, &request->error, cancellation.get());
    }, [this, request](const QString &error) {
      if (!error.isEmpty()) request->error = error;
      finishPlaylistRestore(request);
    });
  }

  void finishPlaylistRestore(const std::shared_ptr<PendingPlaylistRestore> &request) {
    // VidDeck 1.23.2: the project opened automatically at startup. When it
    // is done (or dropped) the project may go to the other PC; when this PC
    // follows the other PC meanwhile, the other PC's project wins silently.
    const bool startupOpen =
        startupRestoreGeneration_ != 0 && request->generation == startupRestoreGeneration_;
    auto startupDone = qScopeGuard([this, startupOpen] {
      if (startupOpen) finishStartupOpen();
    });
    if (startupOpen && sync_ && sync_->followingPeer()) {
      qInfo() << "SYNC startup: this PC follows the other PC; its project is used instead of"
              << request->path;
      return;
    }
    if (closing_ || request->generation != restoreGeneration_) return;
    if (macroBlocksRestore()) return;
    const bool previousSession = request->source == PlaylistRestoreSource::PreviousSession;
    const bool project = request->source == PlaylistRestoreSource::Project ||
                         request->source == PlaylistRestoreSource::NewProject;
    const char *failedTextId = project ? "project.open_failed"
        : previousSession ? "playlist.restore_previous.failed" : "playlist.import.failed";
    if (!request->result || !request->error.isEmpty()) {
      userInfoCenter_->showError(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(failedTextId), request->error);
      return;
    }
    if (startupOpen && request->revision != playlistRevision_) {
      qInfo() << "SYNC startup: the playlist changed while" << request->path
              << "was read (the other PC's project); not opened";
      return;
    }
    if (hasPendingImports() || request->revision != playlistRevision_) {
      userInfoCenter_->showError(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(failedTextId),
          QStringLiteral("The playlist changed while the file was being read. Please import it again."));
      return;
    }
    if (playlistModel_->onAirItemId() != 0 || playlistModel_->dskItemId() != 0) {
      userInfoCenter_->showWarning(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(previousSession
          ? "playlist.restore_previous.playout_active" : "playlist.import.playout_active"));
      return;
    }
    const auto cueId = playlistModel_->cueItemId();
    if (cueId && !programController_->prepareForItemRemoval(cueId)) return;
    const auto editId = playlistModel_->editItemId();
    if (editController_->deferItemRemoval(editId, [] {})) {
      // Main retains the latest restore independently of EDIT's coalesced
      // removal continuation. A newer restore must not be lost behind an old one.
      startupDone.dismiss();  // finished on the retry
      QTimer::singleShot(25, this, [this, request] { finishPlaylistRestore(request); });
      return;
    }
    if (editId && !editController_->prepareForItemRemoval(editId)) return;
    QString error;
    const auto &prepared = *request->result;
    if (!playlistModel_->restoreSnapshot(prepared.snapshot, &error, &prepared.offlineItems)) {
      userInfoCenter_->showError(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(failedTextId), error);
      return;
    }
    if (request->source == PlaylistRestoreSource::NewProject) {
      if (multiOutputWindow_) multiOutputWindow_->clearRows();
      setProjectAudioOnly(prepared.options.audioOnly);
      (void)writeProjectFile(request->path);
      return;
    }
    if (request->source == PlaylistRestoreSource::Project) {
      setProjectAudioOnly(prepared.options.audioOnly);
      currentProjectPath_ = request->path;
      if (multiOutputWindow_) multiOutputWindow_->projectChanged();
      markProjectSaved();
      vtrpon::setLastProjectPath(request->path);
      updateProjectTitle();
      userInfoCenter_->showSuccess(QStringLiteral("PROJECT"),
          vtrpon::LocalizedText("project.opened").arg(vtrpon::projectNameFromPath(request->path)));
      return;
    }
    userInfoCenter_->showSuccess(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(previousSession
        ? "playlist.restore_previous.succeeded" : "playlist.import.succeeded")
        .arg(prepared.snapshot.playlists.size()).arg(prepared.snapshot.items.size()));
  }

  // ---- VidDeck projects -------------------------------------------------
  // Content comparison: ON AIR / CUE / EDIT state, play counts and the
  // selected playlist tab are not project content and must not mark it dirty.
  static PlaylistModelSnapshot projectContent(PlaylistModelSnapshot snapshot) {
    snapshot.activePlaylistNumber = 0;
    return snapshot;
  }
  bool projectModified() const {
    if (!playlistModel_) return false;
    const PlaylistModelSnapshot current = projectContent(playlistModel_->snapshot());
    if (!savedProjectContent_)
      return std::any_of(current.items.cbegin(), current.items.cend(), [this](const PlaylistItemState &item) {
               return !playlistModel_->isHiddenPlaylist(item.playlistNumber); })
           || playlistModel_->userPlaylistCount() > 1;
    return current != *savedProjectContent_;
  }
  void markProjectSaved() {
    savedProjectContent_ = projectContent(playlistModel_->snapshot());
  }

  void scheduleProjectTitleUpdate() {
    if (projectTitleUpdatePending_) return;
    projectTitleUpdatePending_ = true;
    QTimer::singleShot(0, this, [this] {
      projectTitleUpdatePending_ = false;
      updateProjectTitle();
    });
  }

  void updateProjectTitle() {
    if (!controlWindow_) return;
    QString name = currentProjectPath_.isEmpty()
        ? vtrpon::uiText("project.untitled")
        : vtrpon::projectNameFromPath(currentProjectPath_);
    if (projectAudioOnly_)
      name += QLatin1Char(' ') + vtrpon::uiText("project.audio_only_marker");
    controlWindow_->setWindowTitle(
        QStringLiteral("%1 \u2014 %2%3").arg(vtrpon::uiText("window.controller.title"),
            name, projectModified() ? QStringLiteral(" *") : QString()));
  }

  bool writeProjectFile(const QString &path) {
    QString error;
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) ||
        !PlaylistDocumentIo::writeFile(path, playlistModel_->snapshot(), &error,
                                       PlaylistDocumentIo::ProjectOptions{projectAudioOnly_})) {
      userInfoCenter_->showError(QStringLiteral("PROJECT"),
          vtrpon::LocalizedText("project.save_failed"),
          error.isEmpty() ? QDir::toNativeSeparators(path) : error);
      return false;
    }
    currentProjectPath_ = path;
    if (multiOutputWindow_) multiOutputWindow_->projectSaved(path);
    markProjectSaved();
    vtrpon::setLastProjectPath(path);
    updateProjectTitle();
    userInfoCenter_->showSuccess(QStringLiteral("PROJECT"),
        vtrpon::LocalizedText("project.saved").arg(vtrpon::projectNameFromPath(path)));
    return true;
  }

  bool saveProject() {
    if (!playlistModel_ || hasPendingImports()) return false;
    if (currentProjectPath_.isEmpty()) return saveProjectAs();
    return writeProjectFile(currentProjectPath_);
  }

  bool saveProjectAs() {
    if (!playlistModel_ || hasPendingImports()) return false;
    const QString name = vtrpon::askProjectName(controlWindow_,
        vtrpon::uiText("menu.file.save_project_as"),
        vtrpon::projectNameFromPath(currentProjectPath_));
    if (name.isEmpty()) return false;
    const QString path = vtrpon::projectPathForName(vtrpon::projectFolder(), name);
    if (QFileInfo::exists(path) && QDir::cleanPath(path) != QDir::cleanPath(currentProjectPath_) &&
        vtrpon::largeMessageBox(controlWindow_, QMessageBox::Question,
            vtrpon::uiText("menu.file.save_project_as"), vtrpon::uiText("project.overwrite").arg(name),
            QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
      return false;
    return writeProjectFile(path);
  }

  // True when it is fine to replace or close the current project.
  bool confirmDiscardProjectChanges() {
    if (!playlistModel_ || !projectModified()) return true;
    // An untitled session without any item has nothing worth saving.
    if (currentProjectPath_.isEmpty() && playlistModel_->snapshot().items.isEmpty())
      return true;
    QMessageBox box(QMessageBox::Question, vtrpon::uiText("project.unsaved_title"),
        vtrpon::uiText("project.unsaved_question").arg(currentProjectPath_.isEmpty()
            ? vtrpon::uiText("project.untitled")
            : vtrpon::projectNameFromPath(currentProjectPath_)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, controlWindow_);
    box.setDefaultButton(QMessageBox::Save);
    vtrpon::makeLargeDialog(&box);
    const int answer = box.exec();
    if (answer == QMessageBox::Save) return saveProject();
    return answer == QMessageBox::Discard;
  }

  void openProjectPath(const QString &path) {
    if (path.isEmpty()) return;
    if (!QFileInfo::exists(path)) {
      userInfoCenter_->showError(QStringLiteral("PROJECT"),
          vtrpon::LocalizedText("project.open_failed"), QDir::toNativeSeparators(path));
      return;
    }
    (void)restorePlaylistFile(path, PlaylistRestoreSource::Project);
  }

  void newProject(const QString &name, bool audioOnly) {
    const QString path = vtrpon::projectPathForName(vtrpon::projectFolder(), name);
    if (path.isEmpty() || closing_ || hasPendingImports()) return;
    PlaylistModelSnapshot empty;
    empty.playlists = {PlaylistState{1, QString()}};
    empty.activePlaylistNumber = 1;
    auto request = std::make_shared<PendingPlaylistRestore>();
    request->path = path;
    request->source = PlaylistRestoreSource::NewProject;
    request->generation = ++restoreGeneration_;
    request->revision = playlistRevision_;
    request->result = PlaylistDocumentIo::PreparedRestore{
        empty, {}, PlaylistDocumentIo::ProjectOptions{audioOnly}};
    finishPlaylistRestore(request);
  }

  // VidDeck 1.23.2: the startup project (see vtrpon::decideStartupProject).
  void continueStartupProject(QElapsedTimer waited) {
    if (closing_) return;
    const QString startupProject = qApp->property("viddeckStartupProject").toString();
    const QString lastProject = vtrpon::lastProjectPath();
    vtrpon::StartupProjectInputs in;
    in.startupProjectExists = !startupProject.isEmpty() && QFileInfo::exists(startupProject);
    in.syncEnabled = sync_ && sync_->active();
    if (sync_) sync_->startupPeerState(&in.peerDecided, &in.peerLeads);
    in.waitedMs = waited.elapsed();
    in.lastProjectExists = !lastProject.isEmpty() && QFileInfo::exists(lastProject);
    const auto action = vtrpon::decideStartupProject(in);
    if (action == vtrpon::StartupProjectAction::WaitForPeer) {
      QTimer::singleShot(100, this, [this, waited] { continueStartupProject(waited); });
      return;
    }
    if (in.syncEnabled)
      qInfo().noquote() << "SYNC startup:" << vtrpon::startupProjectActionName(action)
                        << "after" << in.waitedMs << "ms (peer decided:" << in.peerDecided
                        << "peer leads:" << in.peerLeads << ")";
    switch (action) {
    case vtrpon::StartupProjectAction::OpenStartupProject:
    case vtrpon::StartupProjectAction::OpenLastProject: {
      const QString path = action == vtrpon::StartupProjectAction::OpenStartupProject
                               ? startupProject
                               : lastProject;
      const quint64 before = restoreGeneration_;
      openProjectPath(path);
      if (restoreGeneration_ != before)
        startupRestoreGeneration_ = restoreGeneration_;  // released when it finished
      else
        finishStartupOpen();  // nothing started
      break;
    }
    case vtrpon::StartupProjectAction::ShowLauncher:
      finishStartupOpen();
      showProjectLauncher(true);
      break;
    case vtrpon::StartupProjectAction::FollowPeer:
    case vtrpon::StartupProjectAction::WaitForPeer:
      finishStartupOpen();  // the sync session brings the leading PC's project
      break;
    }
  }

  // VidDeck 1.23.2: the leading PC sends its project only once the startup
  // project is loaded (not the empty model first).
  void finishStartupOpen() {
    startupRestoreGeneration_ = 0;
    if (sync_) sync_->setProjectHold(false);
  }

  void showProjectLauncher(bool startup) {
    if (closing_ || !controlWindow_) return;
    if (!startup && sync_ && !sync_->allowProjectChange()) return;  // VidDeck 1.23.2
    if (!startup && !confirmDiscardProjectChanges()) return;
    vtrpon::ProjectLauncherDialog dialog(controlWindow_, startup);
    dialog.exec();
    switch (dialog.choice()) {
    case vtrpon::ProjectLauncherDialog::Choice::Open:
      openProjectPath(dialog.selectedPath());
      break;
    case vtrpon::ProjectLauncherDialog::Choice::New:
      if (!startup && rejectNewProjectWhileOnAir()) break;
      newProject(dialog.newProjectName(), dialog.newProjectAudioOnly());
      break;
    case vtrpon::ProjectLauncherDialog::Choice::Empty:
      break;
    }
  }

  // VidDeck 1.35.9: a new project replaces the whole playlist, which is
  // refused while a clip is ON AIR. Say so before any dialog. (DSK is
  // retired in VidDeck; its id is still checked as the restore does.)
  bool rejectNewProjectWhileOnAir() {
    if (!playlistModel_ || (playlistModel_->onAirItemId() == 0 && playlistModel_->dskItemId() == 0))
      return false;
    vtrpon::largeMessageBox(controlWindow_, QMessageBox::Warning,
                            vtrpon::uiText("menu.file.new_project"),
                            vtrpon::uiText("project.new_on_air"));
    return true;
  }

  // VidDeck 1.35.9: before New, always ask whether to save the open project
  // (also when nothing changed). An untitled empty session is not asked.
  bool confirmSaveBeforeNewProject() {
    if (!playlistModel_) return true;
    if (projectModified()) return confirmDiscardProjectChanges();
    if (currentProjectPath_.isEmpty() && playlistModel_->snapshot().items.isEmpty()) return true;
    QMessageBox box(QMessageBox::Question, vtrpon::uiText("menu.file.new_project"),
        vtrpon::uiText("project.new_save_question").arg(currentProjectPath_.isEmpty()
            ? vtrpon::uiText("project.untitled")
            : vtrpon::projectNameFromPath(currentProjectPath_)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, controlWindow_);
    box.setDefaultButton(QMessageBox::Save);
    vtrpon::makeLargeDialog(&box);
    const int answer = box.exec();
    if (answer == QMessageBox::Save) return saveProject();
    return answer == QMessageBox::Discard;
  }

  void requestNewProject() {
    if (sync_ && !sync_->allowProjectChange()) return;  // VidDeck 1.23.2
    if (rejectNewProjectWhileOnAir()) return;
    if (!confirmSaveBeforeNewProject()) return;
    const auto request = vtrpon::askNewProject(controlWindow_,
        vtrpon::uiText("menu.file.new_project"));
    if (!request) return;
    const QString path = vtrpon::projectPathForName(vtrpon::projectFolder(), request->name);
    if (QFileInfo::exists(path)) {
      vtrpon::largeMessageBox(controlWindow_, QMessageBox::Warning,
                              vtrpon::uiText("menu.file.new_project"),
                              vtrpon::uiText("project.exists").arg(request->name));
      return;
    }
    newProject(request->name, request->audioOnly);
  }


  void savePreviousSession() {
    if (previousSessionSaveAttempted_ || !playlistModel_) return;
    previousSessionSaveAttempted_ = true;
    const QString path = previousSessionFilePath();
    const auto snapshot = playlistModel_->snapshot();
    const auto error = std::make_shared<QString>();
    fileIo_->enqueue([path, snapshot, error] {
      if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) {
        *error = QStringLiteral("Could not create the previous-session directory.");
        return;
      }
      (void)PlaylistDocumentIo::writeFile(path, snapshot, error.get());
    }, [error](const QString &workerError) {
      const auto detail = workerError.isEmpty() ? *error : workerError;
      if (!detail.isEmpty()) qWarning().noquote() << "Could not save the previous session:" << detail;
    });
  }

  bool hasPendingImports() const {
    return mediaImports_->hasPendingImports();
  }

  void showImportOperationUnavailable(const char *actionTextId) {
    if (!userInfoCenter_) {
      return;
    }
    userInfoCenter_->showWarning(
        QStringLiteral("PLAYLIST"),
        vtrpon::LocalizedText(
            "playlist.conversion.playlist_action_unavailable")
            .arg(vtrpon::uiText(actionTextId)));
  }

  void rebuildTestPatternMenu() {
    if (!testPatternMenu_) return;
    testPatternMenu_->clear();
    for (const auto &entry : vtrpon::testPatterns::load()) {
      const QString path = vtrpon::testPatterns::path(entry);
      auto *action = testPatternMenu_->addAction(
          QFileInfo(path).fileName().replace(QLatin1Char('&'), QStringLiteral("&&")));
      action->setToolTip(QDir::toNativeSeparators(path));
      connect(action, &QAction::triggered, this, [this, path] {
        registerPlaylistPathsImpl({path}, false);
      });
    }
    if (testPatternMenu_->isEmpty()) {
      auto *empty = testPatternMenu_->addAction(vtrpon::uiText("test_patterns.empty"));
      empty->setEnabled(false);
    }
  }
  void registerPlaylistPaths(const QStringList &paths) {
    registerPlaylistPathsImpl(paths, true);
  }

  // The image duration for a still (asks once unless remembered); false =
  // the user cancelled.
  bool imageAddSettingsFor(const QString &path, std::optional<ImageAddSettings> *result) {
    *result = std::nullopt;
      if (isPngOrJpegImagePath(path)) {
        ImageAddSettings addSettings;
        if (rememberedImageAddSettings_) {
          addSettings = *rememberedImageAddSettings_;
        } else {
          ImageAddDialog dialog;
          if (QWidget *owner = controlWindow_.data()) {
            QWidget *const ownerWindow = owner->window();
            (void)dialog.winId();
            if (ownerWindow && ownerWindow->windowHandle() &&
                dialog.windowHandle()) {
              dialog.windowHandle()->setTransientParent(
                  ownerWindow->windowHandle());
            }
            dialog.adjustSize();
            dialog.move(ownerWindow->frameGeometry().center() -
                        dialog.rect().center());
          }
          if (dialog.exec() != QDialog::Accepted) {
            return false;
          }
          addSettings = dialog.settings();
          if (addSettings.rememberForSession) {
            rememberedImageAddSettings_ = addSettings;
          }
        }
        *result = addSettings;
      }
    return true;
  }

  // VidDeck 1.24: one file into a playlist (the OUT2 / OUT3 cells).
  quint64 importPlaylistFile(const QString &path, int playlistNumber, bool interactive) {
    if (!playlistModel_ || !mediaImports_) return 0;
    std::optional<ImageAddSettings> image;
    if (isPngOrJpegImagePath(path) && !interactive) image = rememberedImageAddSettings_.value_or(ImageAddSettings{});
    else if (!imageAddSettingsFor(path, &image)) return 0;
    return mediaImports_->enqueue(path, playlistNumber,
        image ? std::optional<qint64>(image->displayDurationMs) : std::nullopt);
  }

  void registerPlaylistPathsImpl(const QStringList &paths,
                                 bool rememberMediaDirectory, int explicitPlaylist = 0) {
    if (!playlistModel_ || paths.isEmpty()) {
      return;
    }

    const int targetPlaylistNumber = explicitPlaylist > 0
        ? explicitPlaylist : playlistModel_->activePlaylistNumber();
    QSettings settings = vtrpon::makeControllerSettings();
    if (rememberMediaDirectory) {
      settings.setValue(QStringLiteral("fileDialog/lastMediaDirectory"),
                        QFileInfo(paths.constFirst()).absolutePath());
    }

    QStringList failures;
    for (const QString &path : paths) {
      const QFileInfo fileInfo(path);
      std::optional<ImageAddSettings> imageAddSettings = std::nullopt;
      if (!imageAddSettingsFor(path, &imageAddSettings)) continue;
      if (!mediaImports_->enqueue(path, targetPlaylistNumber,
              imageAddSettings
                  ? std::optional<qint64>(imageAddSettings->displayDurationMs)
                  : std::nullopt)) {
        failures.append(QStringLiteral("%1: The media item could not be queued.")
                            .arg(fileInfo.fileName()));
      }
    }
    if (!failures.isEmpty()) {
      userInfoCenter_->showWarning(
          QStringLiteral("PLAYLIST"),
          vtrpon::LocalizedText("playlist.add_media.some_failed"),
          failures.join(QLatin1Char('\n')));
    }
  }

  // VidDeck 1.35.4: clips are not moved or removed while ON AIR.
  bool rejectWhileOnAir(const char *messageId) {
    if (!playlistModel_ || playlistModel_->onAirItemId() == 0) return false;
    if (userInfoCenter_)
      userInfoCenter_->showWarning(QStringLiteral("PLAYLIST"), vtrpon::LocalizedText(messageId));
    return true;
  }

  void removePlaylistItem(quint64 itemId) {
    if (!playlistModel_ || !editController_ || !programController_) {
      return;
    }
    if (rejectWhileOnAir("playlist.on_air.no_remove")) return;
    // Check PROGRAM first without mutating it. An EDIT unload failure must not
    // clear or otherwise alter the current PROGRAM CUE/DSK state.
    if (!programController_->canRemoveItem(itemId)) {
      return;
    }
    if (editController_->deferItemRemoval(itemId, [this, itemId] {
          removePlaylistItem(itemId);
        })) return;
    if (!editController_->prepareForItemRemoval(itemId)) {
      return;
    }
    if (!programController_->prepareForItemRemoval(itemId)) {
      return;
    }
    (void)playlistModel_->removeItem(itemId);
  }

  QPointer<QWidget> videoWindow_;
  QPointer<QWidget> controlWindow_;
  BackgroundIoQueue *fileIo_ = nullptr;
  QTimer closePoll_;
  QList<QPointer<MediaThumbnailer>> thumbnailersClosing_;
  quint64 playlistRevision_ = 0;
  // VidDeck projects.
  QString currentProjectPath_;
  bool projectAudioOnly_ = false;  // VidDeck 1.23.0
  std::optional<PlaylistModelSnapshot> savedProjectContent_;
  bool projectTitleUpdatePending_ = false;
  QAction *newProjectAction_ = nullptr;
  QAction *openProjectAction_ = nullptr;
  QAction *saveProjectAction_ = nullptr;
  QAction *saveProjectAsAction_ = nullptr;
  QAction *projectFolderAction_ = nullptr;
  quint64 restoreGeneration_ = 0;
  std::shared_ptr<std::atomic_bool> restoreCancellation_;
  bool closing_ = false;
  bool playersClosing_ = false;
  bool closeReady_ = false;
  vtrpon::UiLanguageManager *languageManager_ = nullptr;
  QMenu *fileMenu_ = nullptr;
  QPointer<vtrpon::MultiOutputWindow> multiOutputWindow_;

  void ensureMultiOutputWindow() {
    if (multiOutputWindow_ || !programController_ || !playlistModel_) return;
    vtrpon::MultiOutputHooks hooks;
    hooks.mainRows = [this] {
      QList<vtrpon::MultiOutputHooks::Row> rows;
      const int playlist = playlistModel_->activePlaylistNumber();
      for (int row = 0; row < playlistModel_->itemCount(playlist); ++row) {
        const quint64 id = playlistModel_->itemIdAt(playlist, row);
        const auto state = playlistModel_->itemState(id);
        rows.append({id, state ? state->displayName : QString()});
      }
      return rows;
    };
    hooks.onAirItemId = [this] { return playlistModel_->onAirItemId(); };
    hooks.onAirPlaying = [this] { return programController_ && programController_->onAirPlaying(); };
    hooks.onAirPositionMs = [this] {
      // The player position, not the seek bar (that is only updated every 100 ms).
      if (!programController_) return qint64(-1);
      const qint64 position = programController_->onAirMediaPositionMs();
      return position >= 0 ? position : (programPanel_ ? programPanel_->timelinePosition() : qint64(-1));
    };
    hooks.itemInPointMs = [this](quint64 id) {
      const auto state = playlistModel_->itemState(id);
      return state ? state->settings.inPointMs : qint64(0);
    };
    hooks.setMainKeystone = [this](const std::array<float, 9> &h, bool enabled) {
      if (programController_) programController_->setOutputKeystone(h, enabled);
    };
    hooks.setMainCrosshatch = [this](bool enabled) {
      if (programController_) programController_->setOutputCrosshatch(enabled);
    };
    hooks.setProgramOutputKeystone = [this](int output, const std::array<float, 9> &h, bool enabled) {
      if (programController_) programController_->setExtraOutputKeystone(output, h, enabled);
    };
    hooks.setProgramOutputCrosshatch = [this](int output, bool enabled) {
      if (programController_) programController_->setExtraOutputCrosshatch(output, enabled);
    };
    hooks.programScreenName = [this] {
      QWindow *handle = videoWindow_ ? videoWindow_->windowHandle() : nullptr;
      QScreen *screen = handle ? handle->screen() : nullptr;
      return screen ? screen->name() : QString();
    };
    hooks.projectPath = [this] { return currentProjectPath_; };
    hooks.selectedItemId = [this] { return playlistPanel_ ? playlistPanel_->selectedItemId() : quint64(0); };
    hooks.itemFilePath = [this](quint64 id) {
      const auto state = playlistModel_->itemState(id);
      return state && state->sourceType == PlaylistSourceType::File ? state->filePath : QString();
    };
    hooks.assignmentsChanged = [this] {
      if (playlistPanel_) playlistPanel_->repaintItems();
      updateVideoOutputModeButtons();
    };
    hooks.model = playlistModel_;
    hooks.importFile = [this](const QString &path, int playlist, bool interactive) {
      return importPlaylistFile(path, playlist, interactive);
    };
    hooks.removeItem = [this](quint64 id) {
      removePlaylistItem(id);
      return !playlistModel_->itemState(id).has_value();
    };
    hooks.multiModeChanged = [this](bool) {
      updateVideoOutputModeButtons();
      // VidDeck 1.26: the other PC follows the mode (sent with the project).
      if (sync_) sync_->projectEdited();
    };
    // VidDeck 1.25: row timeline.
    hooks.clipDurationMs = [this](quint64 id) { return clipDurationMs(id); };
    hooks.onAirRowTimeMs = [this] { return programController_ ? programController_->onAirRowTimeMs() : qint64(-1); };
    hooks.onAirRowPlaying = [this] { return programController_ && programController_->onAirRowPlaying(); };
    // VidDeck 1.26: the next row (CUE / selection, else END MODE NEXT / GOTO).
    hooks.upcomingItemId = [this]() -> quint64 {
      if (!programController_) return 0;
      const quint64 onAir = playlistModel_->onAirItemId();
      if (const quint64 cue = playlistModel_->cueItemId(); cue && cue != onAir) return cue;
      if (const quint64 next = programController_->nextTransitionItemId(); next && next != onAir) return next;
      const quint64 selected = playlistPanel_ ? playlistPanel_->selectedItemId() : 0;
      return selected != onAir ? selected : 0;
    };
    multiOutputWindow_ = new vtrpon::MultiOutputWindow(std::move(hooks), controlWindow_);
    // VidDeck 1.1: assign outputs 2/3 from the main window. VidDeck 1.24:
    // the 3-column playlist replaces the assignment bar.
    if (playlistPanel_) {
      const QPointer<vtrpon::MultiOutputWindow> window(multiOutputWindow_);
      vtrpon::setPlaylistBadgeProvider([window](quint64 itemId) {
        return window ? window->assignmentBadges(itemId) : QStringList{};
      });
      playlistPanel_->repaintItems();
    }
    multiOutputWindow_->setExternalVideoSuppressed(projectAudioOnly_);
    // VidDeck 1.26: OUT 2 / OUT 3 follow a TAKE at once.
    connect(programController_, &ProgramPlayoutController::onAirChanged, multiOutputWindow_,
            [window = QPointer<vtrpon::MultiOutputWindow>(multiOutputWindow_)](bool) {
              if (window) window->syncNow();
            });
    setupMultiRowUi();
    updateVideoOutputModeButtons();
  }
  // VidDeck 1.24: MULTI = the 3-column playlist and the quad ON AIR monitor.
  bool multiViewActive() const {
    return multiOutputWindow_ && multiOutputWindow_->multiDeckMode() && !projectAudioOnly_;
  }
  void updateVideoOutputModeButtons() {
    const bool multi = multiViewActive();
    if (programPanel_) {
      // VidDeck 1.28: the MULTI | SINGLE switch only once output 2 or 3 is
      // enabled in the Multi-Output settings (or while MULTI is on).
      bool configured = multi;
      if (!configured) {
        const auto config = multiOutputWindow_ ? multiOutputWindow_->config() : vtrpon::savedMultiOutputConfig();
        for (const auto &aux : config.aux) configured = configured || (config.enabled && aux.enabled);
      }
      programPanel_->setVideoOutputModeSwitchVisible(configured);
      programPanel_->setVideoOutputMode(multi);
      programPanel_->setMultiView(multi);
      // VidDeck 1.29: OUT 1 in the 4-split view at the 100 ms of OUT 2 / OUT 3.
      setProgramMonitorFrameRate(multi ? 10 : 15);
    }
    if (playlistPanel_) {
      const QPointer<vtrpon::MultiOutputWindow> window(multiOutputWindow_);
      playlistPanel_->setMultiRowMode(multi, [this, window](int column) -> QString {
        if (!window) return {};
        if (column == 0) {
          QWindow *handle = videoWindow_ ? videoWindow_->windowHandle() : nullptr;
          QScreen *screen = handle ? handle->screen() : nullptr;
          const int index = screen ? int(QGuiApplication::screens().indexOf(screen)) : -1;
          return index >= 0 ? QStringLiteral("DISPLAY%1").arg(index + 1) : QStringLiteral("PGM");
        }
        return window->deckEnabled(column - 1) ? window->deckTargetLabel(column - 1)
                                               : QStringLiteral("OFF");
      });
    }
    if (multiViewTimer_) {
      if (multi) multiViewTimer_->start();
      else multiViewTimer_->stop();
      if (multiViewFrameTimer_) {
        if (multi) multiViewFrameTimer_->start();
        else multiViewFrameTimer_->stop();
      }
    }
    refreshEditRowTiming();
  }

  // VidDeck 1.25: MULTI ROW section of EDIT (the longest other clip of the
  // EDIT clip's row); hidden in SINGLE or when the row has no OUT 2 / 3 clip.
  void refreshEditRowTiming() {
    if (!editPanel_) return;
    std::optional<EditPanel::RowContext> context;
    const quint64 id = editController_ ? editController_->editItemId() : 0;
    const auto state = id && playlistModel_ ? playlistModel_->itemState(id) : std::nullopt;
    if (state && multiViewActive()) {
      const quint64 row = state->rowItemId ? state->rowItemId : id;
      const vtrpon::RowTimeline timeline = multiOutputWindow_->rowTimeline(row);
      if (timeline.active) {
        qint64 longest = 0;
        for (int column = 0; column < 3; ++column) {
          const vtrpon::RowClipTiming &clip = timeline.clips[size_t(column)];
          const quint64 clipId = column == 0 ? row : multiOutputWindow_->auxItem(column - 1, row);
          if (clip.present && clipId != id) longest = (std::max)(longest, clip.durationMs);
        }
        EditPanel::RowContext row_context;
        row_context.othersLongestMs = longest;
        row_context.mainClip = state->rowItemId == 0;
        row_context.out1Length = timeline.out1Length;
        row_context.out1Ms = timeline.clips[0].durationMs;
        context = row_context;
      }
    }
    editPanel_->setRowTimingContext(context);
  }

  // VidDeck 1.25: IN -> OUT of a clip (-1 = media length not known yet).
  qint64 clipDurationMs(quint64 id) const {
    const auto state = playlistModel_ ? playlistModel_->itemState(id) : std::nullopt;
    if (!state) return -1;
    std::optional<qint64> out = state->settings.outPointMs;
    if (!out && playlistPanel_ && playlistPanel_->thumbnailStore())
      out = playlistPanel_->thumbnailStore()->sourceDurationMs(id);
    return out ? (std::max)(qint64{0}, *out - state->settings.inPointMs) : qint64(-1);
  }

  // ---- VidDeck 1.24 multi-row playlist and quad monitor --------------------
  QTimer *multiViewTimer_ = nullptr;
  QTimer *multiViewFrameTimer_ = nullptr;          // VidDeck 1.31.0
  std::array<bool, 2> auxPreviewPresent_{};        // VidDeck 1.31.0
  QSet<quint64> auxThumbnailRequests_;
  int multiViewTicks_ = 0;

  static QString clockText(qint64 ms) {
    ms = (std::max)(qint64{0}, ms);
    const qint64 s = ms / 1000;
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
  }

  // IN / OUT / DUR / VOL / RES / TYPE / AUDIO / FILE of a clip.
  QStringList clipDetailLines(quint64 id) const {
    QStringList lines;
    const auto state = playlistModel_ ? playlistModel_->itemState(id) : std::nullopt;
    if (!state) return lines;
    PlaylistThumbnailStore *store = playlistPanel_ ? playlistPanel_->thumbnailStore() : nullptr;
    const std::optional<qint64> media = store ? store->sourceDurationMs(id) : std::nullopt;
    const std::optional<qint64> out = state->settings.outPointMs ? state->settings.outPointMs : media;
    lines << QStringLiteral("IN  %1    OUT  %2").arg(playlist_view::formatPlaylistPoint(state->settings.inPointMs),
                                                    out ? playlist_view::formatPlaylistPoint(*out) : QStringLiteral("--"));
    const QString volume = QStringLiteral("%1%2 dB").arg(state->settings.nominalVolumeTenthsDb >= 0 ? QStringLiteral("+") : QString())
                               .arg(state->settings.nominalVolumeTenthsDb / 10.0, 0, 'f', 2);
    lines << QStringLiteral("DUR  %1    VOL  %2").arg(out ? playlist_view::formatPlaylistPoint((std::max)(qint64{0}, *out - state->settings.inPointMs))
                                                        : QStringLiteral("--"), volume);
    if (store) {
      const QSize size = store->sourceSize(id);
      const QString codec = store->sourceCodec(id);
      QString res = size.isValid() ? QStringLiteral("%1x%2 %3").arg(size.width()).arg(size.height()).arg(store->sourceScan(id)).trimmed()
                                   : QStringLiteral("--");
      lines << QStringLiteral("RES  %1    TYPE  %2%3").arg(res, playlist_view::mediaTypeName(state->mediaType),
                                                        codec.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(codec));
      const int channels = store->sourceAudioChannels(id);
      lines << QStringLiteral("AUDIO  %1").arg(channels > 0 ? QStringLiteral("%1 ch").arg(channels)
                                                 : channels == 0 ? vtrpon::uiText("playlist.item.audio_none") : QStringLiteral("--"));
    }
    lines << QStringLiteral("FILE  %1").arg(QDir::toNativeSeparators(state->filePath));
    return lines;
  }

  void addMenuDetails(QMenu *menu, int column, quint64 row, quint64 clip) {
    const auto rowState = playlistModel_->itemState(row);
    const auto clipState = clip ? playlistModel_->itemState(clip) : std::nullopt;
    QAction *title = menu->addAction(vtrpon::uiText("multi_output.menu.title")
        .arg(column + 1).arg(rowState ? rowState->itemNumber : 0)
        .arg(clipState ? clipState->displayName : vtrpon::uiText("multi_output.cell.empty")));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    title->setEnabled(false);
    if (clip) {
      for (const QString &line : clipDetailLines(clip)) {
        QAction *detail = menu->addAction(line);
        detail->setEnabled(false);
      }
    }
    menu->addSeparator();
  }

  void showCellMenu(quint64 row, int column, const QPoint &globalPosition) {
    vtrpon::MultiOutputWindow *window = multiOutputWindow_;
    if (!window || column < 1 || column > 2) return;
    const int deck = column - 1;
    const quint64 clip = window->auxItem(deck, row);
    QMenu menu(playlistPanel_);
    menu.setObjectName(QStringLiteral("playlistMultiRowCellMenu"));
    addMenuDetails(&menu, column, row, clip);
    if (!window->deckEnabled(deck)) {
      QAction *off = menu.addAction(vtrpon::uiText("multi_output.menu.output_off").arg(column + 1));
      off->setEnabled(false);
    }
    if (clip) {
      menu.addAction(vtrpon::uiText("multi_output.menu.edit"), this, [this, clip] {
        if (editController_) editController_->loadItemById(clip);
      });
      QAction *solo = menu.addAction(vtrpon::uiText("multi_output.menu.solo"), this,
                                     [window, deck, row] { window->soloPlay(deck, row); });
      solo->setEnabled(window->deckEnabled(deck));
    }
    if (window->soloRow(deck))
      menu.addAction(vtrpon::uiText("multi_output.menu.solo_stop"), this, [window, deck] { window->soloStop(deck); });
    menu.addSeparator();
    menu.addAction(vtrpon::uiText("multi_output.menu.replace"), this, [window, deck, row] { window->chooseFile(deck, row); });
    const auto rowState = playlistModel_->itemState(row);
    QAction *same = menu.addAction(vtrpon::uiText("multi_output.menu.same"), this, [window, deck, row, this] {
      if (const auto state = playlistModel_->itemState(row)) window->assignFile(deck, row, state->filePath);
    });
    same->setEnabled(rowState && rowState->sourceType == PlaylistSourceType::File);
    QAction *clear = menu.addAction(vtrpon::uiText("multi_output.menu.clear"), this,
                                    [window, deck, row] { window->assignFile(deck, row, {}); });
    clear->setEnabled(clip != 0);
    menu.addSeparator();
    using A = ControllerOperations::Action;
    menu.addAction(vtrpon::uiText("multi_output.menu.duplicate_row"), this,
                   [this, row] { (void)operations_->execute(A::DuplicateItem, row); });
    QAction *removeRow = menu.addAction(vtrpon::uiText("multi_output.menu.remove_row"), this,
                   [this, row] {
                     // VidDeck 1.35.4: ask before removing the row.
                     if (!vtrpon::confirmClipRemoval(controlWindow_, vtrpon::clipRemovalName(playlistModel_, row)))
                       return;
                     (void)operations_->execute(A::RemoveItem, row);
                   });
    removeRow->setEnabled(playlistModel_->onAirItemId() == 0);  // VidDeck 1.35.4
    menu.exec(globalPosition);
  }

  void setupMultiRowUi() {
    vtrpon::MultiOutputWindow *window = multiOutputWindow_;
    if (!window || !playlistPanel_ || !programPanel_) return;
    PlaylistThumbnailStore *store = playlistPanel_->thumbnailStore();
    const QPointer<vtrpon::MultiOutputWindow> guard(window);
    vtrpon::setMultiRowCellProvider([this, guard, store](quint64 row, int column) {
      vtrpon::MultiRowCell cell;
      if (!guard || column < 1 || column > 2) return cell;
      const int deck = column - 1;
      if (guard->soloRow(deck) == row) {
        cell.solo = true;
        const qint64 position = guard->deck(deck)->positionMs();
        cell.soloText = position >= 0 ? QStringLiteral("SOLO %1").arg(clockText(position)) : QStringLiteral("SOLO");
      }
      const quint64 id = guard->auxItem(deck, row);
      if (!id) return cell;
      cell.present = true;
      cell.offline = playlistModel_->itemMediaOffline(id);
      cell.loading = !cell.offline && store && !store->contains(id);
      cell.edit = playlistModel_->editItemId() == id;
      if (store) {
        if (!store->contains(id) && !auxThumbnailRequests_.contains(id)) {
          auxThumbnailRequests_.insert(id);
          store->request(id);
        }
        cell.thumbnail = store->thumbnail(id);
      }
      return cell;
    });
    if (store) {
      connect(store, &PlaylistThumbnailStore::thumbnailChanged, this, [this](quint64 id) {
        auxThumbnailRequests_.remove(id);
        if (playlistPanel_ && playlistPanel_->multiRowMode()) playlistPanel_->repaintItems();
      });
    }
    connect(playlistPanel_.data(), &PlaylistPanel::cellEditRequested, this, [this, guard](quint64 row, int column) {
      if (!guard || column < 1 || column > 2) return;
      if (const quint64 clip = guard->auxItem(column - 1, row)) {
        if (editController_) editController_->loadItemById(clip);
      } else {
        guard->chooseFile(column - 1, row);
      }
    });
    connect(playlistPanel_.data(), &PlaylistPanel::cellContextMenuRequested, this,
            [this](quint64 row, int column, const QPoint &position) { showCellMenu(row, column, position); });
    // The OUT1 cell keeps the row menu, with its details and SOLO on top.
    playlistPanel_->setContextMenuPrefix([this, guard](QMenu *menu, quint64 row) {
      if (!guard || !playlistPanel_ || !playlistPanel_->multiRowMode()) return;
      addMenuDetails(menu, 0, row, row);
      menu->addAction(vtrpon::uiText("multi_output.menu.edit"), this, [this, row] {
        if (editController_) editController_->loadItemById(row);
      });
      menu->addAction(vtrpon::uiText("multi_output.menu.solo_out1"), this, [this, guard, row] {
        if (!guard) return;
        using A = ControllerOperations::Action;
        guard->holdAuxOnNextTake();
        if (operations_->execute(A::SelectItem, row).invoked())
          (void)operations_->execute(A::TakeSelectedOnAir);
      });
      menu->addSeparator();
    });
    connect(programPanel_, &ProgramPanel::videoOutputModeRequested, this, [this, guard](bool multi) {
      if (!guard) return;
      guard->setMultiDeckMode(multi);
      updateVideoOutputModeButtons();
      // No output 2 / 3 configured yet: open the settings.
      if (multi && !guard->deckEnabled(0) && !guard->deckEnabled(1)) {
        guard->show();
        guard->raise();
        guard->activateWindow();
      }
    });
    connect(programPanel_, &ProgramPanel::auxFrameStepRequested, this, [guard](int deck, int frames) {
      if (guard && deck >= 0 && deck < vtrpon::kAuxOutputCount) guard->deck(deck)->stepFrames(frames);
    });
    if (programController_) {
      programController_->setRowTimelineProvider([guard](quint64 row) {
        return guard ? guard->rowTimeline(row) : vtrpon::RowTimeline{};
      });
      // VidDeck 1.32.0: FTB fades outputs 2 / 3 (picture and sound) with OUT 1.
      connect(programController_, &ProgramPlayoutController::ftbCoverageChanged, this,
              [this, guard](qreal coverage) {
        if (guard)
          for (int deck = 0; deck < vtrpon::kAuxOutputCount; ++deck) guard->deck(deck)->setFtbCoverage(coverage);
        if (programPanel_) programPanel_->setAuxFtbCoverage(coverage);
      });
    }
    // VidDeck 1.32.0: master MUTE silences outputs 2 / 3 too.
    connect(programPanel_, &ProgramPanel::masterMuteChanged, this, [guard](bool muted) {
      if (!guard) return;
      for (int deck = 0; deck < vtrpon::kAuxOutputCount; ++deck) guard->deck(deck)->setMasterMuted(muted);
    });
    // VidDeck 1.31.0: OUT 2 / OUT 3 frames of the 4-split view are picked up
    // within 20 ms of being shown (they change on the same 100 ms clock
    // slots as OUT 1), not at the next 100 ms tick.
    multiViewFrameTimer_ = new QTimer(this);
    multiViewFrameTimer_->setTimerType(Qt::PreciseTimer);
    multiViewFrameTimer_->setInterval(20);
    connect(multiViewFrameTimer_, &QTimer::timeout, this, [this, guard] {
      if (!guard || !programPanel_) return;
      for (int deck = 0; deck < vtrpon::kAuxOutputCount; ++deck) {
        if (!auxPreviewPresent_[size_t(deck)]) continue;
        vtrpon::AuxOutputDeck *output = guard->deck(deck);
        programPanel_->setAuxPreview(deck, output->previewFrame(),
                                     output->state() == vtrpon::AuxOutputDeck::State::Playing);
      }
    });
    multiViewTimer_ = new QTimer(this);
    multiViewTimer_->setInterval(100);
    connect(multiViewTimer_, &QTimer::timeout, this, [this, guard] {
      if (!guard || !programPanel_) return;
      const quint64 onAir = playlistModel_->onAirItemId();
      const vtrpon::RowTimeline onAirTimeline = onAir ? guard->rowTimeline(onAir) : vtrpon::RowTimeline{};
      const qint64 rowTime = programController_ ? programController_->onAirRowTimeMs() : qint64(-1);
      programPanel_->setOut1OnAir(onAir && programController_ && programController_->onAirPlaying());
      for (int deck = 0; deck < vtrpon::kAuxOutputCount; ++deck) {
        vtrpon::AuxOutputDeck *output = guard->deck(deck);
        ProgramPanel::AuxTimerState state;
        state.enabled = guard->deckEnabled(deck);
        state.solo = guard->soloRow(deck) != 0;
        const quint64 row = state.solo ? guard->soloRow(deck) : onAir;
        const quint64 clip = row ? guard->auxItem(deck, row) : 0;
        const auto clipState = clip ? playlistModel_->itemState(clip) : std::nullopt;
        const auto rowState = row ? playlistModel_->itemState(row) : std::nullopt;
        const bool running = output->state() == vtrpon::AuxOutputDeck::State::Playing
            || output->state() == vtrpon::AuxOutputDeck::State::Paused
            || output->state() == vtrpon::AuxOutputDeck::State::Ended;
        state.present = state.enabled && clipState && running;
        // VidDeck 1.32.0: a clip that could not be played shows ERROR (OUT 1 too).
        if (state.enabled && clipState && output->state() == vtrpon::AuxOutputDeck::State::Error) {
          state.fault = true;
          state.clip = QStringLiteral("%1  %2").arg(rowState ? rowState->itemNumber : 0).arg(clipState->displayName);
          state.faultDetail = output->errorText();
        }
        if (state.present) {
          state.filePath = output->currentPath();
          state.clip = QStringLiteral("%1  %2").arg(rowState ? rowState->itemNumber : 0).arg(clipState->displayName);
          const qint64 in = clipState->settings.inPointMs;
          const qint64 media = output->durationMs();
          const qint64 out = clipState->settings.outPointMs.value_or(media);
          state.durationMs = out > in ? out - in : -1;
          const qint64 position = output->positionMs();
          state.positionMs = position >= 0 ? position - in : -1;
          state.mediaPositionMs = position;
          if (playlistShowTimeActive(clipState->settings) && out > in)
            state.showTime = playlistShowTimeRange(clipState->settings, out);
          if (!state.solo && rowTime >= 0 && onAirTimeline.clips[size_t(deck + 1)].present) {
            // VidDeck 1.25: the clip's own span in the row (before its start
            // the counter is negative, like ShowTime; Repeat counts the row).
            const vtrpon::RowClipPlacement place = vtrpon::placeRowClip(onAirTimeline, deck + 1, rowTime);
            if (place.spanDurationMs > 0) {
              state.durationMs = place.spanDurationMs;
              state.positionMs = place.loops || !place.visible || position < 0 ? place.spanPositionMs
                                                                                : position - in;
              // A repeating clip counts the row: no ShowTime of its own.
              if (place.loops) state.showTime.reset();
            }
          }
        }
        programPanel_->setAuxTimer(deck, state);
        auxPreviewPresent_[size_t(deck)] = state.present;
        programPanel_->setAuxPreview(deck, state.present ? output->previewFrame() : QImage(),
                                     state.present && output->state() == vtrpon::AuxOutputDeck::State::Playing);
      }
      if (multiViewTicks_ % 5 == 0) refreshEditRowTiming();
      // SOLO badges count up in the playlist.
      if (++multiViewTicks_ % 5 == 0 && (guard->soloRow(0) || guard->soloRow(1))) playlistPanel_->repaintItems();
    });
  }
  // ---- VidDeck audio clip limit (master) -----------------------------------
  void setupMasterClipLimit() {
    QSettings settings = vtrpon::makeControllerSettings();
    const bool enabled = settings.value(QStringLiteral("audio/masterClipLimit"), true).toBool();
    const double ceiling = settings.value(QStringLiteral("audio/masterClipLimitCeilingDb"), -1.0).toDouble();
    programPanel_->setMasterClipLimit(enabled, ceiling);
    programController_->setMasterClipLimit(enabled, ceiling);
    connect(programPanel_, &ProgramPanel::masterClipLimitChanged, this, [this](bool on, double db) {
      QSettings s = vtrpon::makeControllerSettings();
      s.setValue(QStringLiteral("audio/masterClipLimit"), on);
      s.setValue(QStringLiteral("audio/masterClipLimitCeilingDb"), db);
      programController_->setMasterClipLimit(on, db);
      qInfo().noquote() << QStringLiteral("AUDIO CLIP LIMIT %1 ceiling=%2 dBFS").arg(on ? "on" : "off").arg(db);
    });
    auto *timer = new QTimer(programPanel_);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [this] {
      if (programController_ && programPanel_)
        programPanel_->setMasterClipLimiting(programController_->masterClipLimitReductionDb() > 0.1);
    });
    timer->start();
  }

  // ---- VidDeck MAL (Media Asset Library) --------------------------------
  QPointer<vtrpon::MediaLibraryPanel> mediaLibrary_;
  void setupMediaLibrary() {
    playlistModel_->enableLibraryPlaylist();
    mediaLibrary_ = new vtrpon::MediaLibraryPanel(playlistModel_, playlistPanel_->thumbnailStore(), programPanel_);
    programPanel_->setLibraryWidget(mediaLibrary_);
    const auto library = [this] { return playlistModel_->libraryPlaylistNumber(); };
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::takeRequested, this,
            [this](quint64 id) { (void)sync_->libraryTake(id); });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::returnRequested, this,
            [this] { (void)sync_->libraryReturn(); });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::editRequested, this,
            [this](quint64 id) { editController_->loadItemById(id); });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::filesDropped, this,
            [this, library](const QStringList &paths) { if (library()) registerPlaylistPathsImpl(paths, true, library()); });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::addFilesRequested, this, [this, library] {
      if (!library()) return;
      const auto paths = QFileDialog::getOpenFileNames(controlWindow_,
          vtrpon::uiText("file_dialog.add_files.title"),
          vtrpon::makeControllerSettings().value("fileDialog/lastMediaDirectory").toString(),
          playlistMediaFileFilter());
      if (!paths.isEmpty()) registerPlaylistPathsImpl(paths, true, library());
    });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::playlistItemDropped, this, [this, library](quint64 id) {
      if (!library()) return;
      (void)operations_->execute(ControllerOperations::Action::TransferItem, id, library(),
                                 playlistModel_->itemCount(library()), true);
    });
    // Row context menu: multi-output assignment, then "Add to MAL".
    playlistPanel_->setContextMenuExtension([this, library](QMenu *menu, quint64 itemId) {
      if (multiOutputWindow_) multiOutputWindow_->populateContextMenu(menu, itemId);
      const auto item = playlistModel_->itemState(itemId);
      if (!item || !library() || item->sourceType != PlaylistSourceType::File) return;
      menu->addSeparator();
      QAction *add = menu->addAction(vtrpon::uiText("mal.context.add_row"));
      add->setObjectName(QStringLiteral("playlistAddToMalAction"));
      connect(add, &QAction::triggered, this, [this, itemId, library] {
        if (!library()) return;
        (void)operations_->execute(ControllerOperations::Action::TransferItem, itemId, library(),
                                   playlistModel_->itemCount(library()), true);
      });
    });
    connect(mediaLibrary_, &vtrpon::MediaLibraryPanel::removeRequested, this, [this](quint64 id) {
      // VidDeck 1.35.4: ask before removing from Filler Content.
      if (!vtrpon::confirmClipRemoval(controlWindow_, vtrpon::clipRemovalName(playlistModel_, id), true))
        return;
      (void)operations_->execute(ControllerOperations::Action::RemoveItem, id);
    });
    const auto refresh = [this] {
      if (!mediaLibrary_) return;
      mediaLibrary_->setTakeState(programController_->libraryItemOnAir(), playlistModel_->onAirItemId(),
                                  programController_->libraryPendingTakeItemId());
    };
    connect(programController_, &ProgramPlayoutController::libraryStateChanged, this, refresh);
    connect(playlistModel_, &PlaylistModel::onAirStateChanged, this, refresh);
    connect(playlistModel_, &PlaylistModel::modelReset, this, refresh);
    refresh();
  }

  quint64 healthItemId_ = 0;
  quint64 healthDropBase_ = 0;
  QPointer<vtrpon::AudioChannelWindow> audioChannelWindow_;

  // tab: 0 = 16CH mixer, 1 = routing, -1 = keep the current tab.
  void updateAudioChannelModeButtons(bool multichannel) {
    if (programPanel_) programPanel_->setAudioChannelMode(multichannel);
  }

  vtrpon::AudioChannelWindow *ensureAudioChannelWindow() {
    if (!audioChannelWindow_) {
      vtrpon::AudioChannelHooks hooks;
      hooks.editTrims = [this] {
        return editController_ ? editController_->channelTrims() : std::nullopt;
      };
      hooks.editTrimsEditable = [this] {
        return editController_ && editController_->channelTrimsEditable();
      };
      hooks.setEditTrim = [this](int channel, int tenthsDb) {
        const bool changed = editController_ && editController_->setChannelTrim(channel, tenthsDb);
        // The item may also be ON AIR: its saved trims apply there too.
        if (changed && programController_) programController_->refreshOnAirChannelTrims();
        return changed;
      };
      hooks.editPeaks = [this] {
        return editController_ ? editController_->channelPeaksDb() : std::array<double, 16>{};
      };
      hooks.editSourceChannels = [this] { return editController_ ? editController_->sourceChannels() : 0; };
      hooks.onAirPeaks = [this] {
        return programController_ ? programController_->onAirChannelPeaks() : std::array<double, 16>{};
      };
      hooks.onAirSourceChannels = [this] {
        return programController_ ? programController_->onAirSourceChannels() : 0;
      };
      hooks.applyRouting = [this](const vtrpon::AudioRoutingConfig &config) {
        if (programController_) programController_->applyAudioRouting(config);
        if (editController_) editController_->applyAudioRouting(config);
        updateAudioChannelModeButtons(config.multichannel);
      };
      hooks.programOutputName = [] { return vtrpon::savedProgramOutputDeviceId(); };
      hooks.ndiOutputAvailable = [this] { return !projectAudioOnly_; };
      audioChannelWindow_ = new vtrpon::AudioChannelWindow(std::move(hooks), controlWindow_);
    }
    return audioChannelWindow_;
  }
  QMenu *helpMenu_ = nullptr;
  QAction *manualAction_ = nullptr;
  QAction *aboutAction_ = nullptr;
  QPointer<vtrpon::AboutWindow> aboutWindow_;
  QMenu *testPatternMenu_ = nullptr;
  QMenu *editMenu_ = nullptr;
  QMenu *onAirMenu_ = nullptr;
  QAction *addFileAction_ = nullptr;
  QAction *exportPlaylistAction_ = nullptr;
  QAction *importPlaylistAction_ = nullptr;
  QAction *restorePreviousSessionAction_ = nullptr;
  QAction *settingsAction_ = nullptr;
  QAction *exportSettingsAction_ = nullptr;
  QAction *importSettingsAction_ = nullptr;
  QAction *exitAction_ = nullptr;
  MacroRunner *macroRunner_ = nullptr;
  QPointer<MacroEditorWindow> macroEditor_;
  QPointer<QWidget> macroStatus_;
  QPointer<QWidget> resumeBanner_;
  QLabel *resumeBannerLabel_ = nullptr;
  QPushButton *resumeRestartButton_ = nullptr;
  QPushButton *resumeLaterButton_ = nullptr;
  vtrpon::PowerResumeMonitor *powerResume_ = nullptr;
  bool resumeLater_ = false;
  bool resumeForDisplay_ = false;  // banner shown for a display change
  bool resumeForGpu_ = false;      // the Program output GPU was lost
  bool resumeForAudio_ = false;    // the ON AIR audio device was lost / moved
  bool resumeAudioFollowed_ = false; // audio continues on the new default
  bool restartAfterClose_ = false;
  QPointer<QLabel> macroStatusLabel_;
  QPointer<QPushButton> macroStopButton_;
  vtrpon::ViewMenuController *viewMenuController_ = nullptr;
  vtrpon::PreviewGuideController *previewGuides_ = nullptr;
  vtrpon::PreviewOutputController *previewOutput_ = nullptr;
  ControllerOperations *operations_ = nullptr;
  UserInfoCenter *userInfoCenter_ = nullptr;
  PlaylistModel *playlistModel_ = nullptr;
  MediaImportQueue *mediaImports_ = nullptr;
  vtrpon::NetworkVideoRuntime networkVideoRuntime_;
  AudioOutputCoordinator *audioOutputs_ = nullptr;
  QPointer<ControllerSettingsDialog> activeSettingsDialog_;
  QPointer<EditPanel> editPanel_;
  QPointer<PlaylistPanel> playlistPanel_;
  QPointer<ProgramPanel> programPanel_;
  EditSessionController *editController_ = nullptr;
  ProgramPlayoutController *programController_ = nullptr;
  vtrpon::SwitcherController *switcherController_ = nullptr;
  SyncRuntime *sync_ = nullptr;
  quint64 startupRestoreGeneration_ = 0;  // VidDeck 1.23.2
  std::unique_ptr<ControllerShortcuts> shortcuts_;
  std::unique_ptr<vtrpon::MidiControlInput> midiInput_;
  std::unique_ptr<vtrpon::StreamDeckController> streamDeck_;
  std::optional<ImageAddSettings> rememberedImageAddSettings_ = std::nullopt;
  QHash<quint64, QTimer *> itemLogTimers_;
  bool previousSessionSaveAttempted_ = false;
};

MainController::MainController(QWidget *videoWindow, QWidget *controlWindow,
                               bool use4kProgramOutput,
                               vtrpon::UiLanguageManager *languageManager)
    : impl_(std::make_unique<Impl>(videoWindow, controlWindow,
                                  use4kProgramOutput, languageManager)) {}

MainController::~MainController() = default;

bool MainController::isAvailable() const { return impl_->isAvailable(); }

ControllerOperations *MainController::operations() const { return impl_->operations(); }
