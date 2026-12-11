#include "sync_runtime.h"

#include "controller_scaling.h"
#include "language_text.h"
#include "playlist_document_io.h"
#include "playlist_model.h"
#include "playlist_panel.h"
#include "program_playout_controller.h"
#include "settings_style.h"
#include "skins/controller_skin.h"
#include "switcher_control.h"
#include "user_info.h"
#include "footer_tooltip.h"

#include <QApplication>
#include <QDebug>
#include <QMessageBox>
#include <QPushButton>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QDateTime>
#include <QLabel>
#include <QMetaEnum>
#include <QScopedValueRollback>
#include <QTimer>
#include <QWidget>
#include <cmath>

using namespace vtrpon::sync;
using A = ControllerOperations::Action;

namespace {
QString actionName(A action) {
  const char *key = QMetaEnum::fromType<A>().valueToKey(int(action));
  return key ? QString::fromLatin1(key) : QString();
}

bool fileSource(const PlaylistItemState &item) {
  return item.sourceType == PlaylistSourceType::File;
}

bool samePath(const QString &a, const QString &b) {
  return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}
}  // namespace

SyncRuntime::SyncRuntime(const Dependencies &dependencies, QObject *parent)
    : QObject(parent),
      deps_(dependencies),
      coordinator_(this, &link_),
      transfer_(&link_,
                SyncMediaTransfer::Callbacks{
                    [this] { return settings_.syncRoot; },
                    [this] { return projectMediaPaths(); },
                    [this] { return deps_.model && deps_.model->onAirItemId() != 0; },
                    [this](const QString &path) { return pathOnAir(path); }}) {
  operationsGuard_ = deps_.operations;
  deps_.operations->setGlobalGuard(
      [this](A action, const char *source) { return allowTopLevel(action, source); });
  connect(deps_.operations, &ControllerOperations::operationAboutToExecute, this,
          [this](A, const QVariantList &, const QString &source) {
            if (!deps_.operations->insideOperation() && source != QStringLiteral("Sync"))
              pendingContext_ = operationContext();
          });
  connect(deps_.operations, &ControllerOperations::operationExecuted, this,
          [this](A action, const QVariantList &arguments, const QString &source, bool topLevel) {
            if (!topLevel || source == QStringLiteral("Sync") || !settings_.enabled) return;
            coordinator_.localOperation(actionName(action), arguments, pendingContext_);
          });
  connect(deps_.program, &ProgramPlayoutController::ftbChanged, this,
          [this](bool active) { ftb_ = active; });
  if (deps_.switcher)
    connect(deps_.switcher, &vtrpon::SwitcherController::remoteTakeRequested, this,
            [this] { if (settings_.enabled) coordinator_.requestRemoteTake(); });
  connect(deps_.program, &ProgramPlayoutController::onAirChanged, this, [this](bool onAir) {
    if (!settings_.enabled) return;
    coordinator_.onAirChanged(onAir);
    if (!onAir) transfer_.refresh();  // transfers wait while ON AIR
  });
  // VidDeck 1.18: the standby (selected) item is replicated, so the
  // follower has the same clip CUEd and starts with the leader on TAKE.
  if (deps_.playlistPanel)
    connect(deps_.playlistPanel, &PlaylistPanel::selectionChanged, this, [this] {
      if (settings_.enabled && deps_.playlistPanel)
        coordinator_.localStandby(deps_.playlistPanel->selectedItemId());
    });
  // VidDeck 1.18: back in the foreground while the secondary leads -> ask
  // the primary operator whether to lead again.
  connect(qApp, &QGuiApplication::applicationStateChanged, this,
          [this](Qt::ApplicationState state) {
            if (state != Qt::ApplicationActive) {
              appInactiveSeen_ = true;
              return;
            }
            if (!appInactiveSeen_) return;
            appInactiveSeen_ = false;
            takeBackOffered_ = false;
            QTimer::singleShot(0, this, [this] { maybeOfferTakeBack(); });
          });
  connect(&coordinator_, &SyncCoordinator::modeChanged, this, [this](SyncCoordinator::Mode mode) {
    if (mode == SyncCoordinator::Mode::Recovering) {
      takeBackOffered_ = false;
      if (QGuiApplication::applicationState() == Qt::ApplicationActive)
        QTimer::singleShot(0, this, [this] { maybeOfferTakeBack(); });
    }
  });
  connect(&coordinator_, &SyncCoordinator::modeChanged, this, [this] { updateIndicators(); });
  connect(&coordinator_, &SyncCoordinator::statusChanged, this, [this] { updateIndicators(); });
  // VidDeck 1.35.4: the offset and the SEEK mark change between status
  // changes (SEEK disappears after a few seconds).
  auto *footerRefresh = new QTimer(this);
  footerRefresh->setInterval(500);
  connect(footerRefresh, &QTimer::timeout, this, [this] {
    if (footerLabel_ && settings_.enabled) updateFooter();
  });
  footerRefresh->start();
  connect(&coordinator_, &SyncCoordinator::notice, this, [this](const QString &text, bool warning) {
    if (!deps_.userInfo) return;
    if (warning) deps_.userInfo->showWarning(QStringLiteral("SYNC"), text);
    else deps_.userInfo->showSuccess(QStringLiteral("SYNC"), text);
  });
  // VidDeck 1.23.2: takeover for a failed ON AIR output, readiness.
  connect(&coordinator_, &SyncCoordinator::leaderFailure, this,
          [this](const QString &problemId, bool tookOver) {
            if (deps_.userInfo) {
              const QString peer = vtrpon::uiText(settings_.role == Role::Primary
                                                      ? "settings.sync.role.secondary"
                                                      : "settings.sync.role.primary");
              deps_.userInfo->showWarning(
                  QStringLiteral("SYNC"),
                  vtrpon::uiText(tookOver ? "sync.health.took_over" : "sync.health.not_followed")
                      .arg(peer, problemText(problemId)));
            }
            updateIndicators();
          });
  connect(&coordinator_, &SyncCoordinator::demotedByPeer, this, [this](const QString &) {
    if (deps_.userInfo) deps_.userInfo->showWarning(QStringLiteral("SYNC"), demotedText());
    updateIndicators();
  });
  connect(&coordinator_, &SyncCoordinator::readinessChanged, this, [this] { updateIndicators(); });
  connect(&link_, &SyncLink::peerConnected, this, [this] {
    peerWasConnected_ = true;
    updateIndicators();
  });
  connect(&link_, &SyncLink::peerLost, this, [this] { updateIndicators(); });
  connect(&link_, &SyncLink::mediaChannelChanged, this, [this] { transfer_.refresh(); });
  connect(&transfer_, &SyncMediaTransfer::progressChanged, this, [this] { updateIndicators(); });
  connect(&transfer_, &SyncMediaTransfer::fileReady, this, [this](const QString &path) {
    qInfo().noquote() << "SYNC media ready" << QDir::toNativeSeparators(path);
    if (deps_.model) deps_.model->refreshMediaAvailability();
  });
  connect(&transfer_, &SyncMediaTransfer::transferError, this,
          [this](const QString &path, const QString &detail) {
            if (deps_.userInfo)
              deps_.userInfo->showWarning(QStringLiteral("SYNC"),
                                          QStringLiteral("Media transfer failed: %1")
                                              .arg(QFileInfo(path).fileName()),
                                          detail);
          });
}

SyncRuntime::~SyncRuntime() { shutdown(); }

void SyncRuntime::shutdown() {
  // VidDeck 1.14.1: runs from shutdownPlayers() and again from the
  // destructor, when ControllerOperations may already be destroyed (that
  // use-after-free crashed VidDeck on exit). Only the first call works,
  // and only on a living ControllerOperations.
  if (shutDown_) return;
  shutDown_ = true;
  if (operationsGuard_) operationsGuard_->setGlobalGuard({});
  // ~SyncMediaTransfer emits progressChanged after the label pointers are
  // gone; cut every member connection first.
  link_.disconnect(this);
  coordinator_.disconnect(this);
  transfer_.disconnect(this);
  transfer_.stop();
  coordinator_.disable();
  link_.stop();
}

void SyncRuntime::applySettings() {
  const SyncSettings previous = settings_;
  settings_ = loadSyncSettings();
  const QByteArray key = loadSyncKey();
  const bool keyChanged = key != appliedKey_;
  appliedKey_ = key;
  if (previous == settings_ && settings_.enabled == link_.running() && !keyChanged) {
    updateIndicators();
    return;
  }
  transfer_.stop();
  coordinator_.disable();
  link_.stop();
  peerWasConnected_ = false;
  applySwitcherRedundancy();
  if (!settings_.enabled) {
    setFollowerLock(false);
    qInfo() << "SYNC disabled";
    updateIndicators();
    return;
  }
  LinkSettings link;
  link.role = settings_.role;
  link.peerHost = settings_.peerHost;
  link.port = settings_.port;
  link.pskKey = key;
  QString error;
  if (!QDir().mkpath(settings_.syncRoot) || !link_.start(link, &error)) {
    qWarning().noquote() << "SYNC could not start:" << error;
    if (deps_.userInfo)
      deps_.userInfo->showError(QStringLiteral("SYNC"),
                                QStringLiteral("Redundancy could not start."), error);
    settings_.enabled = false;
    applySwitcherRedundancy();
    updateIndicators();
    return;
  }
  transfer_.setRole(settings_.role);
  transfer_.setSettings(mediaTransferSettings(settings_));
  coordinator_.enable(settings_.role);
  qInfo().noquote() << "SYNC enabled role=" << roleId(settings_.role) << "peer="
                    << settings_.peerHost << "port=" << settings_.port;
  updateIndicators();
}

// --- local operations ------------------------------------------------------------
bool SyncRuntime::allowTopLevel(A action, const char *source) {
  if (!settings_.enabled) return true;
  const QString name = actionName(action);
  const QString from = QString::fromUtf8(source);
  if (coordinator_.allowLocalOperation(name, from)) return true;
  const qint64 now = monotonicMs();
  if (deps_.userInfo && now - lastLockNoticeMs_ > 2000) {
    lastLockNoticeMs_ = now;
    if (coordinator_.demoted())
      deps_.userInfo->showWarning(QStringLiteral("SYNC"), demotedText());
    else
      deps_.userInfo->showWarning(QStringLiteral("SYNC"), vtrpon::LocalizedText("sync.locked"));
  }
  qInfo().noquote() << "SYNC refused local operation" << name << "source=" << from;
  return false;
}

QJsonObject SyncRuntime::operationContext() const {
  const quint64 selected = deps_.playlistPanel ? deps_.playlistPanel->selectedItemId() : 0;
  return {{QStringLiteral("selected"), QString::number(selected)}};
}

void SyncRuntime::projectEdited() {
  if (!settings_.enabled || applyingProject_) return;
  coordinator_.projectChanged();
}

bool SyncRuntime::libraryTake(quint64 itemId) {
  if (settings_.enabled && !coordinator_.allowLocalOperation(QStringLiteral("LibraryTake"),
                                                             QStringLiteral("UI"))) {
    (void)allowTopLevel(A::TakeSelectedOnAir, "UI");  // shows why
    return false;
  }
  if (!deps_.program->takeLibraryItem(itemId)) return false;
  if (settings_.enabled)
    coordinator_.localOperation(QStringLiteral("LibraryTake"),
                                {QVariant::fromValue(itemId)}, {});
  return true;
}

bool SyncRuntime::libraryReturn() {
  if (settings_.enabled && !coordinator_.allowLocalOperation(QStringLiteral("LibraryReturn"),
                                                             QStringLiteral("UI"))) {
    (void)allowTopLevel(A::OffAir, "UI");
    return false;
  }
  if (!deps_.program->returnFromLibrary()) return false;
  if (settings_.enabled) coordinator_.localOperation(QStringLiteral("LibraryReturn"), {}, {});
  return true;
}

// --- 1.23.2: project lock, startup, texts -------------------------------------------
bool SyncRuntime::allowProjectChange() {
  if (!settings_.enabled || !coordinator_.demoted()) return true;
  const auto mode = coordinator_.mode();
  if (mode != SyncCoordinator::Mode::Following && mode != SyncCoordinator::Mode::Recovering &&
      mode != SyncCoordinator::Mode::HandingOver)
    return true;
  qInfo() << "SYNC refused a project change: the other PC leads after a takeover";
  if (deps_.userInfo)
    deps_.userInfo->showWarning(QStringLiteral("SYNC"),
                                vtrpon::uiText("sync.demoted.project_locked"), demotedText());
  return false;
}

bool SyncRuntime::followingPeer() const {
  if (!settings_.enabled) return false;
  const auto mode = coordinator_.mode();
  return mode == SyncCoordinator::Mode::Following || mode == SyncCoordinator::Mode::Recovering;
}

void SyncRuntime::startupPeerState(bool *decided, bool *peerLeads) const {
  *decided = true;
  *peerLeads = false;
  if (!settings_.enabled) return;
  switch (coordinator_.mode()) {
  case SyncCoordinator::Mode::Following:
  case SyncCoordinator::Mode::Recovering:
    *peerLeads = true;
    return;
  case SyncCoordinator::Mode::Leading:
  case SyncCoordinator::Mode::HandingOver:
    return;
  case SyncCoordinator::Mode::Disabled:
  case SyncCoordinator::Mode::Standalone:
    *decided = false;
    return;
  }
}

QString SyncRuntime::problemText(const QString &problemId) const {
  if (problemId == QStringLiteral("stalled")) return vtrpon::uiText("sync.health.stalled");
  if (problemId == QStringLiteral("frozen")) return vtrpon::uiText("sync.health.frozen");
  if (problemId == QStringLiteral("jumping")) return vtrpon::uiText("sync.health.jumping");
  return problemId;
}

QString SyncRuntime::demotedText() const {
  return vtrpon::uiText(settings_.role == Role::Primary ? "sync.demoted.primary"
                                                        : "sync.demoted.secondary");
}

QString SyncRuntime::readinessText() const {
  if (!settings_.enabled) return {};
  const TakeoverReadiness readiness = coordinator_.readiness();
  if (!readiness.known) return {};
  if (readiness.ready()) return vtrpon::uiText("sync.readiness.ok");
  static const std::pair<quint32, const char *> texts[] = {
      {TakeoverReadiness::PeerMissing, "sync.readiness.peer"},
      {TakeoverReadiness::Project, "sync.reason.project"},
      {TakeoverReadiness::Media, "sync.reason.media"},
      {TakeoverReadiness::Standby, "sync.readiness.standby"},
      {TakeoverReadiness::OnAir, "sync.reason.on_air"},
      {TakeoverReadiness::Switcher, "sync.readiness.switcher"},
      {TakeoverReadiness::Render, "sync.readiness.render"},
      {TakeoverReadiness::Audio, "sync.readiness.audio"},
      {TakeoverReadiness::Demoted, "sync.readiness.demoted"}};
  QStringList reasons;
  for (const auto &[bit, id] : texts)
    if (readiness.issues & bit) reasons.append(vtrpon::uiText(id));
  return vtrpon::uiText("sync.readiness.not_ready").arg(reasons.join(QStringLiteral(", ")));
}

// --- SyncHost ----------------------------------------------------------------------
PlayoutState SyncRuntime::playoutState() const {
  PlayoutState state;
  state.onAirItemId = deps_.model->onAirItemId();
  // VidDeck 1.23.2: the frame actually presented (stops when the picture
  // stops); the pipeline position only when that is unknown.
  state.positionMs = deps_.program->onAirPresentedPositionMs();
  if (state.positionMs < 0) state.positionMs = deps_.program->onAirMediaPositionMs();
  state.playing = deps_.program->onAirPlaying();
  state.rate = deps_.program->playbackRate();
  state.ftb = ftb_;
  state.selectedItemId = deps_.playlistPanel ? deps_.playlistPanel->selectedItemId() : 0;
  state.cueReady = state.selectedItemId != 0 && deps_.program->selectedItemCueReady();
  state.pendingMedia = transfer_.pendingFiles();
  state.mediaPercent = transfer_.currentPercent();
  // VidDeck 1.23.2: output health and takeover readiness.
  state.timelineEpoch = deps_.program->onAirTimelineEpoch();
  bool timed = false;
  if (state.onAirItemId) {
    const auto item = deps_.model->itemState(state.onAirItemId);
    timed = item && fileSource(*item) &&
            (item->mediaType == PlaylistMediaType::Video ||
             item->mediaType == PlaylistMediaType::Audio ||
             item->mediaType == PlaylistMediaType::Unknown);
  }
  // Not judged while the clip is ending / preparing: after EOS the
  // pipeline may stay PLAYING on the last frame (End Mode Next without a
  // prepared clip) and must not look frozen to the other PC.
  state.mediaTimed = timed && deps_.program->onAirTimelineJudgeable();
  state.outputStalled = deps_.program->programOutputStalled();
  // An Audio Only project has no video output to judge.
  state.renderAlive = projectAudioOnly() || deps_.program->programRenderAlive();
  // Only an explicit failure counts (the same test as the audio warning).
  state.audioReady = deps_.program->programAudioOutputReady() ||
                     deps_.program->programOutputDeviceStatusKey() !=
                         QStringLiteral("settings.output.failed");
  state.switcherReady = switcherReadyForTakeover();
  // VidDeck 1.26 (MULTI): a row longer than its OUT 1 clip runs on the
  // row's clock (OUT 1 may wait in black, loop or end early); both PCs
  // compare and correct that clock, which OUT 2 / OUT 3 follow.
  if (projectMulti()) {
    const bool rowClock = state.onAir() && deps_.program->onAirRowExtendedLengthMs() > 0;
    state.rowClock = rowClock;
    if (rowClock) {
      state.positionMs = deps_.program->onAirRowTimeMs();
      state.playing = deps_.program->onAirRowPlaying();
    }
  }
  // VidDeck 1.35.4: the leader shows SEEK when this follower seeked.
  if (const qint64 age = coordinator_.msSinceLastCorrection(); age >= 0) state.seekAgeMs = age;
  return state;
}

QByteArray SyncRuntime::projectJson() const {
  return PlaylistDocumentIo::toJson(deps_.model->snapshot());
}

bool SyncRuntime::applyProjectJson(const QByteArray &json, QString *error) {
  auto snapshot = PlaylistDocumentIo::fromJson(json, error);
  if (!snapshot) return false;
  {
    // The merge emits model signals; they must not echo the project back.
    QScopedValueRollback<bool> applying(applyingProject_, true);
    if (!deps_.model->mergeSnapshot(*snapshot, error)) return false;
  }
  // VidDeck 1.18.1: only the secondary forgets its project file. The
  // primary takes the secondary's project only while recovering after a
  // failover; it is the same show with the primary's own media paths, so
  // Save (and the save on exit) keeps overwriting the primary's file
  // instead of asking for a new name.
  if (!projectReplacedOnce_ && settings_.role == Role::Secondary) {
    projectReplacedOnce_ = true;
    emit projectReplaced();
  }
  deps_.model->refreshMediaAvailability();
  transfer_.refresh();
  return true;
}

bool SyncRuntime::run(A action, const QVariantList &arguments) {
  ControllerOperations::InputScope scope("Sync");
  return deps_.operations->dispatch(action, arguments).invoked();
}

bool SyncRuntime::selectItem(quint64 itemId) {
  const auto state = deps_.model->itemState(itemId);
  if (!state) return false;
  if (deps_.playlistPanel && deps_.playlistPanel->selectedItemId() == itemId) return true;
  if (deps_.model->activePlaylistNumber() != state->playlistNumber &&
      !deps_.model->setActivePlaylistNumber(state->playlistNumber))
    return false;
  return run(A::SelectItem, {QVariant::fromValue(itemId)});
}

bool SyncRuntime::executeOperation(const QString &action, const QVariantList &arguments,
                                   const QJsonObject &context) {
  if (action == QStringLiteral("LibraryTake"))
    return !arguments.isEmpty() && deps_.program->takeLibraryItem(arguments.at(0).toULongLong());
  if (action == QStringLiteral("LibraryReturn")) return deps_.program->returnFromLibrary();
  bool known = false;
  const int value = QMetaEnum::fromType<A>().keyToValue(action.toLatin1().constData(), &known);
  if (!known || value < 0 || value >= int(A::Count)) return false;
  const auto operation = A(value);
  if (operation == A::TakeSelectedOnAir) {
    const quint64 selected = context.value(QStringLiteral("selected")).toString().toULongLong();
    if (!selected || !selectItem(selected)) {
      qWarning() << "SYNC cannot select item" << selected << "for TAKE";
      return false;
    }
  }
  return run(operation, arguments);
}

void SyncRuntime::applyStandby(quint64 itemId) {
  if (!deps_.playlistPanel || deps_.playlistPanel->selectedItemId() == itemId) return;
  const auto state = deps_.model->itemState(itemId);
  if (!state || deps_.model->isHiddenPlaylist(state->playlistNumber)) return;
  if (!selectItem(itemId))
    qInfo() << "SYNC could not make item" << itemId << "the standby item yet";
}

void SyncRuntime::correctPlayout(const PlayoutState &target) {
  const PlayoutState local = playoutState();
  if (target.ftb != local.ftb) (void)run(A::ToggleFtb);
  if (!target.onAir()) {
    if (local.onAir()) {
      if (deps_.program->libraryItemOnAir()) (void)deps_.program->returnFromLibrary();
      if (deps_.model->onAirItemId()) (void)run(A::OffAir);
    }
    return;
  }
  if (target.onAirItemId != local.onAirItemId) {
    const auto state = deps_.model->itemState(target.onAirItemId);
    if (!state) return;  // the project has not arrived yet
    if (deps_.model->isLibraryPlaylist(state->playlistNumber))
      (void)deps_.program->takeLibraryItem(target.onAirItemId);
    else if (selectItem(target.onAirItemId))
      (void)run(A::TakeSelectedOnAir);
    return;  // position follows on a later heartbeat, once it plays
  }
  if (std::abs(target.rate - local.rate) > 0.001)
    (void)run(A::ProgramPlaybackRate, {QVariant::fromValue(target.rate)});
  const bool targetRow = target.rowClock.value_or(false);
  const bool localRow = local.rowClock.value_or(false);
  if (targetRow != localRow) {
    // Different clocks (one PC not in MULTI yet, or the row not started
    // here): no seek; the state above is still followed.
  } else if (target.positionMs >= 0 && local.positionMs >= 0 &&
             std::abs(target.positionMs - local.positionMs) > 40) {
    if (targetRow) (void)deps_.program->seekOnAirRow(target.positionMs);
    else (void)run(A::ProgramSeek, {QVariant::fromValue(qint64(target.positionMs))});
  }
  if (target.playing != local.playing) (void)run(target.playing ? A::ProgramPlay : A::ProgramPause);
}

void SyncRuntime::setFollowerLock(bool locked) {
  locked_ = locked;
  if (deps_.switcher) deps_.switcher->setSyncFollower(locked);
  updateIndicators();
}

void SyncRuntime::remoteSwitcherTake() {
  if (!deps_.operations) return;
  const bool executed = deps_.operations->executeFrom(
      "Switcher", ControllerOperations::Action::TakeSelectedOnAir).invoked();
  qInfo() << "SYNC switcher take from the secondary" << (executed ? "executed" : "blocked");
}

// VidDeck 1.23.2: false only when this PC is the one that switches the
// switcher on a takeover (auto control on, redundancy secondary) and the
// switcher is not connected.
bool SyncRuntime::switcherReadyForTakeover() const {
  if (!settings_.enabled || !settings_.autoSwitcher || !deps_.switcher) return true;
  if (deps_.switcher->redundancyRole() != vtrpon::SwitcherController::RedundancyRole::Secondary)
    return true;
  return deps_.switcher->switcherReady();
}

// 1.18.1: only the secondary connects to the Roland switcher.
void SyncRuntime::applySwitcherRedundancy() {
  if (!deps_.switcher) return;
  using R = vtrpon::SwitcherController::RedundancyRole;
  if (!settings_.enabled) { deps_.switcher->setRedundancyRole(R::None); return; }
  if (settings_.role == Role::Primary) { deps_.switcher->setRedundancyRole(R::Primary); return; }
  deps_.switcher->setRedundancyRole(
      R::Secondary, settings_.autoSwitcher ? settings_.primarySwitcherInput : 0,
      settings_.autoSwitcher ? settings_.secondarySwitcherInput : 0);
}

void SyncRuntime::selectSwitcherInput(Role active) {
  if (!settings_.autoSwitcher || !deps_.switcher) return;
  if (deps_.switcher->redundancyRole() == vtrpon::SwitcherController::RedundancyRole::Primary) {
    qInfo() << "SYNC switcher input: the secondary PC controls the switcher";
    return;
  }
  const int input = active == Role::Primary ? settings_.primarySwitcherInput
                                            : settings_.secondarySwitcherInput;
  const bool sent = deps_.switcher->selectProgramInput(input);
  qInfo().noquote() << "SYNC switcher input" << input << (sent ? "requested" : "not available");
}

// --- media ---------------------------------------------------------------------------
QStringList SyncRuntime::projectMediaPaths() const {
  QStringList paths;
  if (!deps_.model) return paths;
  for (const PlaylistItemState &item : deps_.model->snapshot().items)
    if (fileSource(item) && !item.filePath.isEmpty()) paths.append(item.filePath);
  return paths;
}

bool SyncRuntime::pathOnAir(const QString &path) const {
  const quint64 id = deps_.model->onAirItemId();
  if (!id) return false;
  const auto state = deps_.model->itemState(id);
  return state && samePath(state->filePath, path);
}

// --- indicators ------------------------------------------------------------------------
QString SyncRuntime::statusLine() const {
  if (!settings_.enabled) return vtrpon::uiText("sync.status.disabled");
  QString key;
  switch (coordinator_.mode()) {
  case SyncCoordinator::Mode::Disabled: key = QStringLiteral("sync.status.disabled"); break;
  case SyncCoordinator::Mode::Standalone: key = QStringLiteral("sync.status.standalone"); break;
  case SyncCoordinator::Mode::Leading: key = QStringLiteral("sync.status.leading"); break;
  case SyncCoordinator::Mode::Following: key = QStringLiteral("sync.status.following"); break;
  case SyncCoordinator::Mode::Recovering: key = QStringLiteral("sync.status.recovering"); break;
  case SyncCoordinator::Mode::HandingOver: key = QStringLiteral("sync.status.handing_over"); break;
  }
  QString text = vtrpon::uiText(key.toLatin1().constData());
  text += QStringLiteral(" (%1)").arg(vtrpon::uiText(settings_.role == Role::Primary
                                                         ? "settings.sync.role.primary"
                                                         : "settings.sync.role.secondary"));
  bool warning = false;
  const QString detail = syncDetail(&warning);
  if (!detail.isEmpty()) text += QStringLiteral("  |  ") + detail;
  const QString readiness = readinessText();
  if (!readiness.isEmpty()) text += QStringLiteral("  |  ") + readiness;
  return text;
}

// VidDeck 1.35.4: the footer is short (the full line squeezed the rest of
// the status bar): mode and role, then "OK" when everything is in step and
// takeover is ready, else only what is not. The full line is the tooltip
// and stays on the settings page (statusLine).
QString SyncRuntime::footerText() const {
  if (!settings_.enabled) return vtrpon::uiText("sync.status.disabled");
  // VidDeck 1.36.5: pilot lamps like WC, one per PC: "PRI ● SEC ● +3ms",
  // then a message only while something needs attention. Green blinking
  // slowly = in step; yellow blinking = catching up (not in step, SEEK,
  // takeover not ready, or more than 2 frames apart); red steady = not
  // connected or ON AIR differs. The full state is in the tooltip.
  enum class Lamp { Green, Yellow, Red };
  const auto mode = coordinator_.mode();
  const auto sync = coordinator_.peerSync();
  const TakeoverReadiness readiness = coordinator_.readiness();
  const bool sessionMode = mode == SyncCoordinator::Mode::Leading ||
                           mode == SyncCoordinator::Mode::HandingOver ||
                           mode == SyncCoordinator::Mode::Following ||
                           mode == SyncCoordinator::Mode::Recovering;
  const bool connected = sessionMode && sync.known;
  // 2 frames of the 60 Hz output.
  constexpr qint64 kApartMs = 33;
  const bool apart = sync.known && sync.offsetKnown && std::abs(sync.offsetMs) > kApartMs;
  Lamp self = Lamp::Green;
  Lamp peer = Lamp::Green;
  if (!connected) {
    peer = Lamp::Red;
  } else {
    const bool changing = mode == SyncCoordinator::Mode::Recovering ||
                          mode == SyncCoordinator::Mode::HandingOver;
    const Lamp follower = coordinator_.asyncOnAir() ? Lamp::Red
        : changing || !sync.inSync() || recentSeek() || apart ||
                  (readiness.known && !readiness.ready())
            ? Lamp::Yellow
            : Lamp::Green;
    if (changing) self = peer = follower == Lamp::Red ? Lamp::Red : Lamp::Yellow;
    else if (mode == SyncCoordinator::Mode::Leading) peer = follower;
    else self = follower;
  }
  const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
  const auto lampHtml = [nowMs](Lamp lamp) {
    const bool bright = lamp == Lamp::Red ? true
        : lamp == Lamp::Yellow ? (nowMs / 500) % 2 == 0 : (nowMs / 1000) % 2 == 0;
    const char *color = lamp == Lamp::Red ? "#ff3b30"
        : lamp == Lamp::Yellow ? (bright ? "#ffd60a" : "#6b5a00")
        : (bright ? "#3ddc68" : "#1f5f33");
    return QStringLiteral("<span style=\"color:%1\">●</span>").arg(QLatin1String(color));
  };
  const bool primary = settings_.role == Role::Primary;
  const Lamp primaryLamp = primary ? self : peer;
  const Lamp secondaryLamp = primary ? peer : self;
  QString text = vtrpon::uiText("sync.footer.role_primary").toHtmlEscaped() + QLatin1Char(' ') +
                 lampHtml(primaryLamp) + QStringLiteral(" ") +
                 vtrpon::uiText("sync.footer.role_secondary").toHtmlEscaped() + QLatin1Char(' ') +
                 lampHtml(secondaryLamp);
  // How far the secondary is from the primary (+ = ahead), 1 ms steps.
  if (connected && sync.offsetKnown)
    text += QStringLiteral(" %1%2ms")
                .arg(sync.offsetMs > 0 ? QStringLiteral("+")
                     : sync.offsetMs < 0 ? QStringLiteral("−") : QStringLiteral("±"))
                .arg(std::abs(sync.offsetMs));
  return text;
}

// VidDeck 1.39.5: the messages that used to follow the lamps; they now share
// the footer message area with the banner and the info messages.
QStringList SyncRuntime::footerMessages() const {
  QStringList messages;
  if (!settings_.enabled) return messages;
  const auto mode = coordinator_.mode();
  const auto sync = coordinator_.peerSync();
  const TakeoverReadiness readiness = coordinator_.readiness();
  const bool sessionMode = mode == SyncCoordinator::Mode::Leading ||
                           mode == SyncCoordinator::Mode::HandingOver ||
                           mode == SyncCoordinator::Mode::Following ||
                           mode == SyncCoordinator::Mode::Recovering;
  const bool connected = sessionMode && sync.known;
  if (recentSeek()) messages.append(vtrpon::uiText("sync.footer.seek"));
  if (coordinator_.asyncOnAir()) messages.append(vtrpon::uiText("sync.footer.async"));
  if (connected) {
    if (!sync.project) messages.append(vtrpon::uiText("sync.footer.project_wait"));
    if (sync.pendingMedia > 0)
      messages.append(sync.mediaPercent >= 0
                          ? vtrpon::uiText("sync.footer.media_wait").arg(sync.pendingMedia).arg(sync.mediaPercent)
                          : vtrpon::uiText("sync.footer.media_wait_plain").arg(sync.pendingMedia));
    if (!sync.standby) messages.append(vtrpon::uiText("sync.footer.standby_wait"));
  } else if (sessionMode) {
    messages.append(vtrpon::uiText("sync.footer.waiting_peer"));
  } else if (transfer_.pendingFiles() > 0) {
    messages.append(vtrpon::uiText("sync.status.transfer").arg(transfer_.pendingFiles()));
  }
  if (readiness.known && !readiness.ready()) messages.append(vtrpon::uiText("sync.footer.takeover_ng"));
  return messages;
}

// VidDeck 1.35.4: the secondary seeked to the primary within the last few
// seconds (this PC as follower, or the follower's report on the leader).
bool SyncRuntime::recentSeek() const {
  constexpr qint64 kSeekShownMs = 3000;
  if (!settings_.enabled) return false;
  const qint64 own = coordinator_.msSinceLastCorrection();
  if (own >= 0 && own < kSeekShownMs) return true;
  const auto sync = coordinator_.peerSync();
  return sync.known && sync.peerSeekAgeMs >= 0 && sync.peerSeekAgeMs < kSeekShownMs;
}

// VidDeck 1.18: what is still being synchronised, for the footer.
QString SyncRuntime::syncDetail(bool *warning) const {
  QStringList parts;
  const auto sync = coordinator_.peerSync();
  const bool sessionMode = coordinator_.mode() == SyncCoordinator::Mode::Leading ||
                           coordinator_.mode() == SyncCoordinator::Mode::HandingOver ||
                           coordinator_.mode() == SyncCoordinator::Mode::Following ||
                           coordinator_.mode() == SyncCoordinator::Mode::Recovering;
  *warning = false;
  if (coordinator_.asyncOnAir()) {
    parts.append(vtrpon::uiText("sync.footer.async"));
    *warning = true;
  }
  if (sessionMode && sync.known) {
    parts.append(vtrpon::uiText(sync.project ? "sync.footer.project_ok" : "sync.footer.project_wait"));
    if (sync.pendingMedia <= 0)
      parts.append(vtrpon::uiText("sync.footer.media_ok"));
    else if (sync.mediaPercent >= 0)
      parts.append(vtrpon::uiText("sync.footer.media_wait")
                       .arg(sync.pendingMedia)
                       .arg(sync.mediaPercent));
    else
      parts.append(vtrpon::uiText("sync.footer.media_wait_plain").arg(sync.pendingMedia));
    parts.append(vtrpon::uiText(sync.standby ? "sync.footer.standby_ok" : "sync.footer.standby_wait"));
  } else if (sessionMode) {
    parts.append(vtrpon::uiText("sync.footer.waiting_peer"));
  } else if (transfer_.pendingFiles() > 0) {
    parts.append(vtrpon::uiText("sync.status.transfer").arg(transfer_.pendingFiles()));
  }
  return parts.join(QStringLiteral(" \u00b7 "));
}

QString SyncRuntime::asyncReasons() const {
  const auto sync = coordinator_.peerSync();
  QStringList reasons;
  if (!sync.project) reasons.append(vtrpon::uiText("sync.reason.project"));
  if (sync.pendingMedia > 0) reasons.append(vtrpon::uiText("sync.reason.media"));
  if (!sync.onAir) reasons.append(vtrpon::uiText("sync.reason.on_air"));
  return reasons.join(QStringLiteral(", "));
}

void SyncRuntime::maybeOfferTakeBack(bool requested) {
  if (!settings_.enabled || (takeBackOffered_ && !requested) || takeBackDialogOpen_ ||
      !coordinator_.canTakeBack() || coordinator_.takeBackRequested())
    return;
  // 1.23.2: after a takeover for this PC's failed output the question is
  // asked only when the operator presses "Return to primary".
  const bool demoted = coordinator_.demoted();
  if (demoted && !requested) return;
  takeBackOffered_ = true;
  QWidget *parent = banner_ ? banner_->window() : nullptr;
  QMessageBox question(QMessageBox::Question, vtrpon::uiText("sync.takeback.title"),
                       vtrpon::uiText("sync.takeback.question"), QMessageBox::NoButton, parent);
  question.setObjectName(QStringLiteral("syncTakeBackDialog"));
  question.setInformativeText(
      vtrpon::uiText(demoted ? "sync.takeback.detail_demoted" : "sync.takeback.detail"));
  question.setPalette(vtrpon::controllerSkinPalette(*qApp, vtrpon::ControllerSkinPalette::VtrPonClasic));
  question.setStyleSheet(vtrpon::settingsStyleSheet(question.objectName()));
  QPushButton *yes = question.addButton(vtrpon::uiText("sync.banner.take_back"), QMessageBox::AcceptRole);
  QPushButton *no = question.addButton(vtrpon::uiText("sync.takeback.no"), QMessageBox::RejectRole);
  question.setDefaultButton(no);
  takeBackDialogOpen_ = true;
  question.exec();
  takeBackDialogOpen_ = false;
  const bool accepted = question.clickedButton() == yes;
  qInfo().noquote() << "SYNC take-back offer:" << (accepted ? "return to primary" : "keep secondary");
  if (accepted && coordinator_.canTakeBack()) coordinator_.requestTakeBack();
  updateIndicators();
}

QWidget *SyncRuntime::createBanner(QWidget *parent) {
  banner_ = new QWidget(parent);
  banner_->setObjectName(QStringLiteral("syncBanner"));
  banner_->setAttribute(Qt::WA_StyledBackground, true);
  // VidDeck 1.39.5: a compact pill in the footer message area (one line,
  // the footer keeps its height); the whole text is in the pop-up.
  auto *row = new QHBoxLayout(banner_);
  row->setContentsMargins(vtrpon::scalePx(8), vtrpon::scalePx(1), vtrpon::scalePx(2),
                          vtrpon::scalePx(1));
  row->setSpacing(vtrpon::scalePx(8));
  banner_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  banner_->setFixedHeight(vtrpon::scalePx(20));
  bannerLabel_ = new QLabel(banner_);
  bannerLabel_->setObjectName(QStringLiteral("syncBannerLabel"));
  bannerLabel_->setWordWrap(false);
  bannerLabel_->setMinimumWidth(vtrpon::scalePx(40));
  bannerLabel_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  vtrpon::installFooterTooltip(banner_);
  row->addWidget(bannerLabel_, 1);
  takeBackButton_ = new QPushButton(vtrpon::uiText("sync.banner.take_back"), banner_);
  takeBackButton_->setObjectName(QStringLiteral("syncTakeBackButton"));
  takeBackButton_->setFocusPolicy(Qt::NoFocus);
  takeBackButton_->setFixedHeight(vtrpon::scalePx(18));
  takeBackButton_->hide();
  connect(takeBackButton_, &QPushButton::clicked, this, [this] {
    if (coordinator_.demoted()) {
      maybeOfferTakeBack(true);  // 1.23.2: asks first
      return;
    }
    if (coordinator_.canTakeBack()) coordinator_.requestTakeBack();
    updateIndicators();
  });
  row->addWidget(takeBackButton_);
  banner_->hide();
  updateIndicators();
  return banner_;
}

QLabel *SyncRuntime::createFooterLabel(QWidget *parent) {
  footerLabel_ = new QLabel(parent);
  footerLabel_->setObjectName(QStringLiteral("syncFooterLabel"));
  footerLabel_->setContentsMargins(vtrpon::scalePx(10), 0, vtrpon::scalePx(10), 0);
  vtrpon::installFooterTooltip(footerLabel_);
  updateIndicators();
  return footerLabel_;
}

QLabel *SyncRuntime::createFooterMessageLabel(QWidget *parent) {
  footerMessageLabel_ = new QLabel(parent);
  footerMessageLabel_->setObjectName(QStringLiteral("syncFooterMessageLabel"));
  footerMessageLabel_->setContentsMargins(vtrpon::scalePx(6), 0, vtrpon::scalePx(6), 0);
  footerMessageLabel_->setMinimumWidth(vtrpon::scalePx(40));
  footerMessageLabel_->setStyleSheet(QStringLiteral("#syncFooterMessageLabel { color: #FDD663; }"));
  vtrpon::installFooterTooltip(footerMessageLabel_);
  updateIndicators();
  return footerMessageLabel_;
}

void SyncRuntime::updateFooter() {
  if (footerLabel_) {
    footerLabel_->setVisible(settings_.enabled);
    const QString text = footerText();
    if (footerLabel_->text() != text) footerLabel_->setText(text);
    // VidDeck 1.39.5: one width whatever the offset (sign and 4 digits), so
    // the lamps and what follows never move.
    const int width = footerLabel_->fontMetrics().horizontalAdvance(
                          vtrpon::uiText("sync.footer.role_primary") + QStringLiteral(" ● ") +
                          vtrpon::uiText("sync.footer.role_secondary") +
                          QStringLiteral(" ● −9999ms")) +
                      footerLabel_->contentsMargins().left() +
                      footerLabel_->contentsMargins().right() + vtrpon::scalePx(4);
    if (footerLabel_->width() != width || footerLabel_->minimumWidth() != width)
      footerLabel_->setFixedWidth(width);
    const QString tip = footerTooltipText();
    if (footerLabel_->toolTip() != tip) footerLabel_->setToolTip(tip);
    // VidDeck 1.36.5: the lamps carry the state; the text stays neutral.
    const QString style = QStringLiteral("#syncFooterLabel { color: #c8ccd2; }");
    if (footerLabel_->styleSheet() != style) footerLabel_->setStyleSheet(style);
  }
  if (footerMessageLabel_) {
    const QString text = footerMessages().join(QStringLiteral(" · "));
    if (footerMessageLabel_->text() != text) footerMessageLabel_->setText(text);
    footerMessageLabel_->setVisible(settings_.enabled && !text.isEmpty());
    const QString tip = footerTooltipText();
    if (footerMessageLabel_->toolTip() != tip) footerMessageLabel_->setToolTip(tip);
  }
}

QString SyncRuntime::footerTooltipText() const {
  return vtrpon::footerTooltip(vtrpon::uiText("footer.tip.sync"),
                               {statusLine(), coordinator_.statusText()},
                               vtrpon::uiText("footer.tip.sync_description"));
}

void SyncRuntime::updateIndicators() {
  updateFooter();
  if (!banner_ || !bannerLabel_) return;
  const char *key = nullptr;
  QString colors;  // background, border, text
  QString text;
  const QString peerRole = vtrpon::uiText(settings_.role == Role::Primary
                                              ? "settings.sync.role.secondary"
                                              : "settings.sync.role.primary");
  if (settings_.enabled) {
    const auto mode = coordinator_.mode();
    if (settings_.role == Role::Secondary && coordinator_.tookOver() &&
        mode == SyncCoordinator::Mode::Standalone) {
      key = "sync.banner.primary_lost";
      colors = QStringLiteral("#4a0e0e,#ff4040,#ffd0d0");
    } else if (settings_.role == Role::Secondary && coordinator_.takeBackWaitingForRow()) {
      key = "sync.banner.handover_row";
      colors = QStringLiteral("#0e3a2a,#2BD1BE,#c8fff4");
    } else if (settings_.role == Role::Secondary && coordinator_.peerReady()) {
      key = "sync.banner.ready";
      colors = QStringLiteral("#0e3a2a,#2BD1BE,#c8fff4");
    } else if (coordinator_.demoted() && !coordinator_.takeBackRequested()) {
      // 1.23.2: the other PC took over because this PC's output failed.
      key = "sync.banner.demoted";
      text = demotedText();
      colors = QStringLiteral("#4a0e0e,#ff4040,#ffd0d0");
    } else if (mode == SyncCoordinator::Mode::Leading &&
               !coordinator_.healthTakeoverReason().isEmpty()) {
      key = "sync.banner.leader_failed";
      text = vtrpon::uiText(key).arg(peerRole,
                                     problemText(coordinator_.healthTakeoverReason()));
      colors = QStringLiteral("#4a0e0e,#ff4040,#ffd0d0");
    } else if (coordinator_.leaderUnhealthy()) {
      key = "sync.banner.leader_unhealthy";
      text = vtrpon::uiText(key).arg(peerRole);
      colors = QStringLiteral("#4a0e0e,#ff4040,#ffd0d0");
    } else if (coordinator_.asyncOnAir()) {
      key = "sync.banner.async";
      colors = QStringLiteral("#4a0e0e,#ff4040,#ffd0d0");
    } else if (mode == SyncCoordinator::Mode::Recovering) {
      key = !coordinator_.takeBackRequested()        ? "sync.banner.recovering"
            : coordinator_.takeBackWaitingForRow()     ? "sync.banner.take_back_row"
                                                       : "sync.banner.take_back_pending";
      colors = QStringLiteral("#0e2a4a,#40a0ff,#d0e8ff");
    } else if (settings_.role == Role::Primary && peerWasConnected_ && !link_.connected()) {
      key = "sync.banner.secondary_lost";
      colors = QStringLiteral("#3a2a08,#f0a020,#ffd98a");
    }
  }
  if (takeBackButton_)
    takeBackButton_->setVisible(key &&
                                (qstrcmp(key, "sync.banner.recovering") == 0 ||
                                 qstrcmp(key, "sync.banner.demoted") == 0) &&
                                coordinator_.canTakeBack() && !coordinator_.takeBackRequested());
  if (!key) {
    banner_->hide();
    return;
  }
  const QStringList c = colors.split(QLatin1Char(','));
  // VidDeck 1.39.5: the same colours as before, as a pill in the footer.
  const QString style =
      QStringLiteral("#syncBanner { background: %1; border: 1px solid %2; border-radius: %4px; }"
                     "#syncBannerLabel { color: %3; font-weight: 700; background: transparent;"
                     " border: none; padding: 0; }"
                     "#syncTakeBackButton { color: %3; background: transparent; border: 1px solid %2;"
                     " border-radius: %4px; padding: 0 %5px; font-weight: 700; }"
                     "#syncTakeBackButton:hover { background: %2; color: %1; }")
          .arg(c.at(0), c.at(1), c.at(2))
          .arg(vtrpon::scalePx(3))
          .arg(vtrpon::scalePx(8));
  if (banner_->styleSheet() != style) banner_->setStyleSheet(style);
  if (text.isEmpty()) text = vtrpon::uiText(key);
  if (qstrcmp(key, "sync.banner.async") == 0) text = text.arg(asyncReasons());
  if (bannerLabel_->text() != text) bannerLabel_->setText(text);
  const QString tip = vtrpon::footerTooltip(vtrpon::uiText("footer.tip.sync"), {text, statusLine()});
  if (banner_->toolTip() != tip) banner_->setToolTip(tip);
  banner_->show();
}
