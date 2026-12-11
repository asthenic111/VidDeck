#include "audio_routing_settings.h"
#include "audio_loudness.h"
#include "audio_level_units.h"
#include "edit_session_controller.h"
#include "media_thumbnailer.h"
#include "edit_pfl_output.h"
#include "edit_pfl_protocol.h"
#include "async_pipeline_stop.h"
#include "audio_output_settings.h"

#include "edit_panel.h"
#include "playlist_model.h"
#include "playlist_panel.h"

#include <gst/gst.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <algorithm>
#include <atomic>
#include <cmath>


namespace {

constexpr double kScanRate = 2.0;
constexpr qint64 kEndOfStreamToleranceMs = 1000;
constexpr int kOrdinarySeekLockTicks = 10;
constexpr int kFrameSeekLockTicks = 60;
constexpr qint64 kOrdinarySeekToleranceMs = 1000;
constexpr int kInputSignalHoldMs = 250;
constexpr int kInputClipHoldMs = 500;
constexpr double kMeterFloorDb = -60.0;

EditPlayer::AspectMode editAspectMode(PlaylistAspectMode mode) {
  switch (mode) {
  case PlaylistAspectMode::Stretch:
    return EditPlayer::AspectMode::Stretch;
  case PlaylistAspectMode::Fill:
    return EditPlayer::AspectMode::Fill;
  case PlaylistAspectMode::Fit:
    break;
  }
  return EditPlayer::AspectMode::Fit;
}

double nominalVolumeGain(int volumeTenthsDb) {
  if (volumeTenthsDb <= kMinimumItemVolumeTenthsDb) {
    return 0.0;
  }
  return std::pow(10.0, static_cast<double>(volumeTenthsDb) / 200.0);
}

void appendEditScanLog(const QString &message) {
  QFile file(QCoreApplication::applicationDirPath() +
             QStringLiteral("/viddeck-edit-scan.log"));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
    return;
  }
  QTextStream stream(&file);
  stream << QDateTime::currentDateTime().toString(Qt::ISODateWithMs) << " "
         << message << '\n';
}

QString formatTime(qint64 timeMs) {
  const qint64 totalCentiseconds = (std::max)(timeMs, qint64{0}) / 10;
  const qint64 centiseconds = totalCentiseconds % 100;
  const qint64 totalSeconds = totalCentiseconds / 100;
  const qint64 seconds = totalSeconds % 60;
  const qint64 totalMinutes = totalSeconds / 60;
  const qint64 minutes = totalMinutes % 60;
  const qint64 hours = totalMinutes / 60;
  return QStringLiteral("%1:%2:%3.%4")
      .arg(hours, 2, 10, QLatin1Char('0'))
      .arg(minutes, 2, 10, QLatin1Char('0'))
      .arg(seconds, 2, 10, QLatin1Char('0'))
      .arg(centiseconds, 2, 10, QLatin1Char('0'));
}

QString startModeName(PlaylistStartMode mode) {
  return mode == PlaylistStartMode::Play ? QStringLiteral("Play")
                                         : QStringLiteral("Pause");
}

QString endModeName(PlaylistEndMode mode) {
  switch (mode) {
  case PlaylistEndMode::Stop:
    return QStringLiteral("Stop");
  case PlaylistEndMode::Pause:
    return QStringLiteral("Pause");
  case PlaylistEndMode::Repeat:
    return QStringLiteral("Repeat");
  case PlaylistEndMode::Next:
    return QStringLiteral("Next");
  case PlaylistEndMode::Goto:
    return QStringLiteral("GOTO");
  }
  return QString();
}

QString repeatEndModeName(PlaylistRepeatEndMode mode) {
  switch (mode) {
  case PlaylistRepeatEndMode::Stop:
    return QStringLiteral("Stop");
  case PlaylistRepeatEndMode::Pause:
    return QStringLiteral("Pause");
  case PlaylistRepeatEndMode::Next:
    return QStringLiteral("Next");
  case PlaylistRepeatEndMode::Goto:
    return QStringLiteral("GOTO");
  }
  return QString();
}

bool usesGotoDestination(const PlaylistItemSettings &settings) {
  return settings.endMode == PlaylistEndMode::Goto ||
         (settings.endMode == PlaylistEndMode::Repeat &&
          settings.repeatEndMode == PlaylistRepeatEndMode::Goto);
}

bool usesAutomaticEndTransition(const PlaylistItemSettings &settings) {
  return settings.endMode == PlaylistEndMode::Next ||
          settings.endMode == PlaylistEndMode::Goto ||
          settings.endMode == PlaylistEndMode::Repeat;
}

// VidDeck 1.16: the EDIT draft overrides only the fields the operator
// changed in EDIT; other fields follow the saved item (e.g. 16CH mixer trims).
template <typename T>
void takeChanged(T &merged, const T &base, const T &draft) {
  if (draft != base) merged = draft;
}

PlaylistItemSettings mergeDraft(const PlaylistItemSettings &current,
                                const PlaylistItemSettings &base,
                                const PlaylistItemSettings &draft) {
  PlaylistItemSettings merged = current;
  takeChanged(merged.inPointMs, base.inPointMs, draft.inPointMs);
  takeChanged(merged.outPointMs, base.outPointMs, draft.outPointMs);
  takeChanged(merged.startMode, base.startMode, draft.startMode);
  takeChanged(merged.endMode, base.endMode, draft.endMode);
  takeChanged(merged.fadeInEnabled, base.fadeInEnabled, draft.fadeInEnabled);
  takeChanged(merged.fadeInDurationMs, base.fadeInDurationMs, draft.fadeInDurationMs);
  takeChanged(merged.fadeOutEnabled, base.fadeOutEnabled, draft.fadeOutEnabled);
  takeChanged(merged.fadeOutDurationMs, base.fadeOutDurationMs, draft.fadeOutDurationMs);
  takeChanged(merged.endCrossfadeEnabled, base.endCrossfadeEnabled, draft.endCrossfadeEnabled);
  takeChanged(merged.endCrossfadeDurationMs, base.endCrossfadeDurationMs,
              draft.endCrossfadeDurationMs);
  takeChanged(merged.gotoTargetItemId, base.gotoTargetItemId, draft.gotoTargetItemId);
  takeChanged(merged.repeatCount, base.repeatCount, draft.repeatCount);
  takeChanged(merged.repeatEndMode, base.repeatEndMode, draft.repeatEndMode);
  takeChanged(merged.nominalVolumeTenthsDb, base.nominalVolumeTenthsDb,
              draft.nominalVolumeTenthsDb);
  takeChanged(merged.nominalAudioDelayFrames, base.nominalAudioDelayFrames,
              draft.nominalAudioDelayFrames);
  takeChanged(merged.channelTrimTenthsDb, base.channelTrimTenthsDb, draft.channelTrimTenthsDb);
  takeChanged(merged.audioChannelMask, base.audioChannelMask, draft.audioChannelMask);
  takeChanged(merged.aspectMode, base.aspectMode, draft.aspectMode);
  takeChanged(merged.thumbnailPositionMs, base.thumbnailPositionMs, draft.thumbnailPositionMs);
  takeChanged(merged.showStartMs, base.showStartMs, draft.showStartMs);
  takeChanged(merged.showEndMs, base.showEndMs, draft.showEndMs);
  takeChanged(merged.rowTiming, base.rowTiming, draft.rowTiming);
  takeChanged(merged.rowStartMs, base.rowStartMs, draft.rowStartMs);
  takeChanged(merged.rowLength, base.rowLength, draft.rowLength);
  return merged;
}

} // namespace

EditSessionController::EditSessionController(EditPanel *panel,
                                             PlaylistPanel *playlistPanel,
                                             PlaylistModel *playlistModel,
                                             QObject *parent)
    : QObject(parent), panel_(panel), playlistPanel_(playlistPanel),
      playlistModel_(playlistModel), player_(panel->videoSurface()) {
  pflOutput_ = new EditPflOutput(player_.pflFeed(), this);
  connect(pflOutput_, &EditPflOutput::stateChanged, this, [this] {
    if (panel_) panel_->setPflState(pflOutput_->enabled(),
        pflOutput_->canEnable() || pflOutput_->deviceId().isEmpty(), pflOutput_->statusText());
  });
  connect(panel, &EditPanel::pflRequested, this, &EditSessionController::pflRequested);
  connect(pflOutput_, &EditPflOutput::outputError, this, [this](const QString &message) {
    if (panel_) panel_->setStatus(message, true);
    emit pflOutputError(message);
  });
  pflOutput_->setDeviceId(vtrpon::savedEditPflOutputDeviceId());
  panel->setPflState(false, pflOutput_->canEnable() || pflOutput_->deviceId().isEmpty(),
                     pflOutput_->statusText());
  connect(playlistModel, &PlaylistModel::itemSettingsChanged, this,
          [this](quint64 itemId) {
            if (itemId == editItemId_) {
              updateEditorState();
            }
          });
  connect(playlistModel, &PlaylistModel::itemSettingsLockChanged, this,
          [this](quint64 itemId) {
            if (itemId == editItemId_) {
              updateEditorState();
            }
          });
  connect(playlistModel, &PlaylistModel::onAirStateChanged, this, [this] {
    // Safety net for any ON AIR path that did not call applyBeforeOnAir.
    if (editIsOnAir() && removalPendingId_ == 0) {
      commitDraftAndRelease();
      return;
    }
    updateEditorState();
  });
  connect(playlistModel, &PlaylistModel::itemRemoved, this,
          [this] { updateEditorState(); });
  connect(playlistModel, &PlaylistModel::itemAdded, this,
          [this] { updateEditorState(); });
  connect(playlistModel, &PlaylistModel::itemMoved, this,
          [this] { updateEditorState(); });
  connect(playlistModel, &PlaylistModel::itemMovedToPlaylist, this,
          [this] { updateEditorState(); });
  connect(playlistModel, &PlaylistModel::modelReset, this,
          [this] { updateEditorState(); });
  connect(playlistModel, &PlaylistModel::itemMediaAvailabilityChanged, this,
          [this](quint64 itemId, bool offline) {
            if (panel_) panel_->setGotoTargetOffline(itemId, offline);
          });
  connect(&timer_, &QTimer::timeout, this, &EditSessionController::updateUi);
  timer_.setTimerType(Qt::PreciseTimer);
  timer_.setInterval(33);

  if (player_.isAvailable()) {
    panel_->setStatus(
        QStringLiteral("EDIT | Select a clip, then click EDIT to load"));
  } else {
    panel_->setStatus(
        QStringLiteral("Could not create the EDIT player (ON AIR will continue)"),
        true);
  }
}

EditSessionController::~EditSessionController() { shutdown(); }

bool EditSessionController::isAvailable() const {
  return player_.isAvailable();
}

bool EditSessionController::deferItemRemoval(quint64 itemId, std::function<void()> continuation) {
  if (shutdown_ || itemId == 0 || editItemId_ != itemId) return false;
  // Repeated input must not finalize the unload ahead of the timer and strand
  // the first continuation. Keep the original operation; do not queue duplicates.
  if (removalPendingId_ != 0) return true;
  if (prepareForItemRemoval(itemId) || !player_.isBusy()) return false;
  panel_->setTransportEnabled(false);
  updateEditorState();
  removalPendingId_ = itemId;
  removalContinuations_.push_back(std::move(continuation));
  timer_.start();
  return true;
}

bool EditSessionController::prepareForItemRemoval(quint64 itemId) {
  if (itemId == 0 || editItemId_ != itemId) {
    return true;
  }
  if (!player_.unload()) {
    if (panel_ && !player_.isBusy()) {
      panel_->setStatus(QStringLiteral("Could not unload the item from EDIT."), true);
    }
    return false;
  }
  loadPending_ = false;
  timer_.stop();
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  reverseScanPositionMs_.reset();
  reverseScanBasePositionMs_ = 0;
  seekLockTicks_ = 0;
  suppressScanEosTicks_ = 0;
  scanDirection_ = 0;
  resumeAfterScan_ = false;
  discardDraft();
  editItemId_ = 0;
  editFileName_.clear();
  if (playlistModel_) {
    playlistModel_->clearEditItem();
  }
  if (panel_) {
    panel_->clearFile();
    panel_->setTransportEnabled(false);
    panel_->setTimelineDuration(-1);
    panel_->setTimelinePosition(0);
    panel_->setEditorState(std::nullopt, false, false);
    resetAudioPresentation();
    panel_->setStatus(QStringLiteral("EDIT unloaded."));
  }
  return true;
}

void EditSessionController::refreshWindowHandle() {
  player_.refreshWindowHandle();
}

void EditSessionController::requestShutdown() {
  if (shutdown_) {
    return;
  }
  shutdown_ = true;
  pflOutput_->shutdown();
  timer_.stop();
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  reverseScanPositionMs_.reset();
  reverseScanBasePositionMs_ = 0;
  seekLockTicks_ = 0;
  suppressScanEosTicks_ = 0;
  scanDirection_ = 0;
  resumeAfterScan_ = false;
  if (playlistModel_) {
    playlistModel_->clearEditItem();
  }
  player_.requestShutdown();
}

bool EditSessionController::shutdownComplete() const {
  return player_.shutdownComplete() &&
         (!pflOutput_ || pflOutput_->shutdownComplete());
}

void EditSessionController::shutdown() {
  requestShutdown();
  player_.shutdown();
}

std::optional<PlaylistItemState> EditSessionController::editState() const {
  if (!playlistModel_ || editItemId_ == 0) return std::nullopt;
  auto state = playlistModel_->itemState(editItemId_);
  if (state && draft_ && draftBase_)
    state->settings = mergeDraft(state->settings, *draftBase_, *draft_);
  return state;
}

std::optional<PlaylistItemSettings> EditSessionController::editorSettings() const {
  const auto state = editState();
  return state ? std::optional<PlaylistItemSettings>{state->settings} : std::nullopt;
}

bool EditSessionController::storeDraft(const PlaylistItemSettings &settings) {
  if (!playlistModel_) return false;
  const auto saved = playlistModel_->itemState(editItemId_);
  if (!saved) return false;
  // Rebased on the saved settings each time: a field counts as edited while
  // the draft differs from what is saved.
  if (settings == saved->settings) {
    discardDraft();
  } else {
    draftBase_ = saved->settings;
    draft_ = settings;
  }
  updateEditorState();
  return true;
}

void EditSessionController::discardDraft() {
  draft_.reset();
  draftBase_.reset();
}

// VidDeck 1.16.1: the clip ON AIR is not edited in EDIT (trouble prevention).
bool EditSessionController::editIsOnAir() const {
  return playlistModel_ && editItemId_ != 0 && editItemId_ == playlistModel_->onAirItemId();
}

bool EditSessionController::editSettingsLocked() const {
  return !playlistModel_ || playlistModel_->itemSettingsLocked(editItemId_) || editIsOnAir();
}

bool EditSessionController::hasUnappliedChanges() const {
  if (!playlistModel_ || !draft_) return false;
  const auto saved = playlistModel_->itemState(editItemId_);
  const auto shown = editState();
  return saved && shown && saved->settings != shown->settings;
}

void EditSessionController::applySettings() {
  if (shutdown_ || !panel_ || !playlistModel_ || removalPendingId_ != 0 || loadPending_) return;
  if (editIsOnAir()) {
    panel_->setStatus(vtrpon::LocalizedText("edit.error.on_air_clip"), true);
    updateEditorState();
    return;
  }
  const auto saved = playlistModel_->itemState(editItemId_);
  const auto shown = editState();
  if (!saved || !shown || !player_.hasMedia()) {
    panel_->setStatus(vtrpon::LocalizedText("edit.error.media_not_loaded"), true);
    return;
  }
  if (saved->settings != shown->settings) {
    const bool pointsChanged = saved->settings.inPointMs != shown->settings.inPointMs ||
                               saved->settings.outPointMs != shown->settings.outPointMs;
    if (!playlistModel_->updateItemSettings(editItemId_, shown->settings)) {
      panel_->setStatus(vtrpon::LocalizedText(
                            pointsChanged && playlistModel_->itemEditPointsLocked(editItemId_)
                                ? "edit.error.apply_points_locked"
                                : "edit.error.apply_failed"),
                        true);
      updateEditorState();
      return;
    }
  }
  // Saved: EDIT is cleared for the next clip.
  discardDraft();
  (void)resetEditor();
}

bool EditSessionController::applyBeforeOnAir(quint64 itemId) {
  if (shutdown_ || itemId == 0 || itemId != editItemId_ || removalPendingId_ != 0) return false;
  commitDraftAndRelease();
  return true;
}

// Same as Apply, without asking: save what EDIT shows and leave the clip.
void EditSessionController::commitDraftAndRelease() {
  if (playlistModel_) {
    const auto saved = playlistModel_->itemState(editItemId_);
    const auto shown = editState();
    if (saved && shown && saved->settings != shown->settings) {
      auto settings = shown->settings;
      bool saved_ok = playlistModel_->updateItemSettings(editItemId_, settings);
      if (!saved_ok && playlistModel_->itemEditPointsLocked(editItemId_)) {
        // Already ON AIR: its In/Out cannot change any more; keep the rest.
        settings.inPointMs = saved->settings.inPointMs;
        settings.outPointMs = saved->settings.outPointMs;
        saved_ok = playlistModel_->updateItemSettings(editItemId_, settings);
        if (saved_ok && panel_)
          panel_->setStatus(vtrpon::LocalizedText("edit.error.auto_apply_points"), true);
      }
      if (!saved_ok && panel_)
        panel_->setStatus(vtrpon::LocalizedText("edit.error.apply_failed"), true);
    }
  }
  discardDraft();
  (void)resetEditor();
}

void EditSessionController::loadSelectedItem() {
  if (!playlistPanel_) {
    return;
  }
  const auto selected = playlistPanel_->selectedItemState();
  if (selected &&
      !playlistPanel_->allowItemAction(selected->id,
                                       PlaylistItemAction::Edit)) {
    return;
  }
  if (selected && selected->sourceType == PlaylistSourceType::File)
    loadItem(selected->id, selected->filePath);
}

void EditSessionController::loadItemById(quint64 itemId) {
  if (!playlistModel_) return;
  const auto item = playlistModel_->itemState(itemId);
  if (!item || item->sourceType != PlaylistSourceType::File) return;
  if (playlistPanel_ && !playlistPanel_->allowItemAction(itemId, PlaylistItemAction::Edit)) return;
  loadItem(itemId, item->filePath);
}

void EditSessionController::setPflEnabled(bool enabled) {
  if (!shutdown_) pflOutput_->setEnabled(enabled);
}

void EditSessionController::setPflOutputDeviceId(const QString &id) {
  if (!shutdown_) pflOutput_->setDeviceId(id);
}

void EditSessionController::play() {
  if (!stopScanInternal()) {
    return;
  }
  runTransport(QStringLiteral("Play"), player_.play());
  if (panel_) {
    panel_->setPlaybackState(player_.isPlaying());
  }
}

void EditSessionController::pause() {
  if (!stopScanInternal()) {
    return;
  }
  runTransport(QStringLiteral("Pause"), player_.pause());
  if (panel_) {
    panel_->setPlaybackState(player_.isPlaying());
  }
}

void EditSessionController::jumpToStart() {
  requestSeek(0, QStringLiteral("Go to start"));
}

void EditSessionController::jumpToIn() {
  if (!panel_ || !playlistModel_ || !player_.hasMedia()) {
    return;
  }
  const auto state = editState();
  if (!state) {
    panel_->setStatus(QStringLiteral("Could not go to the EDIT In point."), true);
    return;
  }
  requestSeek(state->settings.inPointMs, QStringLiteral("Go to In point"));
}

void EditSessionController::jumpToOut() {
  if (!panel_ || !playlistModel_ || !player_.hasMedia()) {
    return;
  }
  const auto state = editState();
  const qint64 duration = player_.durationMs();
  if (!state) {
    panel_->setStatus(QStringLiteral("Could not go to the EDIT Out point."), true);
    return;
  }
  const qint64 target =
      state->settings.outPointMs.value_or((std::max)(duration, qint64{0}));
  requestSeek(target, QStringLiteral("Go to Out point"));
}

void EditSessionController::jumpToEnd() {
  const qint64 duration = player_.durationMs();
  if (duration < 0) {
    if (panel_) {
      panel_->setStatus(QStringLiteral("Could not determine the EDIT end position."), true);
    }
    return;
  }
  requestSeek(duration, QStringLiteral("Go to end"));
}

void EditSessionController::startScanBackward() { startScan(-1); }

void EditSessionController::startScanForward() { startScan(1); }

void EditSessionController::stopScan() {
  (void)stopScanInternal();
}

void EditSessionController::setInPoint() { setSelectedEditPoint(true); }

void EditSessionController::setOutPoint() { setSelectedEditPoint(false); }

void EditSessionController::setInPointTime(qint64 positionMs) {
  setSelectedEditPoint(true, positionMs);
}

void EditSessionController::setOutPointTime(qint64 positionMs) {
  setSelectedEditPoint(false, positionMs);
}

void EditSessionController::seek(qint64 positionMs) {
  if (!stopScanInternal()) {
    return;
  }
  pendingSeekMs_ = positionMs;
  pendingSeekAccurate_ = false;
}

void EditSessionController::stepFrames(int frameCount) {
  if (frameCount == 0 || !panel_ || !player_.hasMedia()
      || !stopScanInternal()) {
    return;
  }
  if (player_.isPlaying() && !player_.pause()) {
    panel_->setStatus(QStringLiteral("Failed to pause EDIT for frame stepping."),
                      true);
    return;
  }

  const qint64 duration = player_.durationMs();
  const qint64 position = pendingSeekMs_.value_or(
      seekLockMs_.value_or(player_.positionMs()));
  if (position < 0) {
    panel_->setStatus(
        QStringLiteral("Could not determine the EDIT frame position."), true);
    return;
  }
  const qint64 requestedTarget =
      player_.frameStepTargetMs(position, frameCount);
  const qint64 target = duration >= 0
      ? std::clamp(requestedTarget, qint64{0}, duration)
      : (std::max)(requestedTarget, qint64{0});
  pendingSeekMs_ = target;
  pendingSeekAccurate_ = true;
  panel_->setTimelinePosition(target);
  panel_->setPlaybackState(false);
  resetAudioPresentation();
}

void EditSessionController::loadItem(quint64 itemId, const QString &path) {
  if (shutdown_ || removalPendingId_ != 0) return;
  const QFileInfo fileInfo(path);
  if (!panel_) {
    return;
  }
  if (!player_.isAvailable()) {
    panel_->setStatus(
        QStringLiteral("The EDIT player is unavailable (ON AIR will continue)"),
        true);
    return;
  }
  if (playlistModel_ && itemId != 0 && itemId == playlistModel_->onAirItemId()) {
    panel_->setStatus(vtrpon::LocalizedText("edit.error.on_air_clip"), true);
    return;
  }
  if (path.isEmpty() || (playlistModel_ && playlistModel_->itemMediaOffline(itemId))) {
    panel_->setStatus(QStringLiteral("The file to load into EDIT could not be found."),
                      true);
    return;
  }
  if (playlistModel_) {
    // Configure the preview before the first frame so it opens in the
    // item's mode instead of flashing Fit.
    const auto loadState = playlistModel_->itemState(itemId);
    (void)player_.setAspectMode(editAspectMode(
        loadState ? loadState->settings.aspectMode : PlaylistAspectMode::Fit));
  }
  if (!player_.load(path)) {
    panel_->setTransportEnabled(player_.hasMedia());
    panel_->setStatus(QStringLiteral("Failed to load the file into EDIT."), true);
    return;
  }

  discardDraft();
  mediaOfflineShown_ = false; // A new load may fail offline again.
  editItemId_ = itemId;
  editFileName_ = fileInfo.fileName();
  if (playlistModel_) {
    playlistModel_->setEditItemId(itemId);
  }
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  reverseScanPositionMs_.reset();
  reverseScanBasePositionMs_ = 0;
  seekLockTicks_ = 0;
  scanDirection_ = 0;
  resumeAfterScan_ = false;
  panel_->resetForLoadedMedia();
  panel_->setFile(editFileName_, fileInfo.absoluteFilePath());
  panel_->setStatusToolTip(fileInfo.absoluteFilePath());
  loadPending_ = true;
  // VidDeck 1.16.1: while the file prepares, EDIT already shows the new
  // clip's settings and keeps its controls, AUDIO CH boxes and thumbnail
  // row as they are; the panel is refreshed once when the load completes.
  // (Showing the not-ready state in between made the deck jump.)
  panel_->setStatus(QStringLiteral("EDIT loading | %1").arg(editFileName_));
  presentEditorState(true);
  timer_.start();
}

void EditSessionController::updateEditorState() {
  if (loadPending_) return; // refreshed when the load completes
  presentEditorState(false);
}

void EditSessionController::presentEditorState(bool loading) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto shown = editState();
  // Playlist selection is only the browser cursor. Once loaded, editItemId_
  // remains the EDIT target while the operator views another item or tab.
  const bool editorAvailable =
      shown && (loading || player_.hasMedia()) && editItemId_ != 0;
  const bool editPointsEnabled = editorAvailable && !editIsOnAir() &&
                                 !playlistModel_->itemEditPointsLocked(editItemId_);
  const bool otherSettingsEnabled =
      editorAvailable && !editSettingsLocked();
  auto gotoTargets = playlistModel_->snapshot().items;
  // VidDeck: MAL clips are not GOTO destinations.
  gotoTargets.removeIf([this](const PlaylistItemState &target) {
    return playlistModel_->isHiddenPlaylist(target.playlistNumber);
  });
  // Label GOTO targets with the playlist position shown on the tabs.
  for (auto &target : gotoTargets)
    target.playlistNumber = playlistModel_->playlistDisplayNumber(target.playlistNumber);
  QSet<quint64> offlineGotoTargets;
  for (const auto &target : gotoTargets) {
    if (playlistModel_->itemMediaOffline(target.id)) {
      offlineGotoTargets.insert(target.id);
    }
  }
  panel_->setEditorState(
      shown ? std::optional<PlaylistItemSettings>{shown->settings}
                : std::nullopt,
      editPointsEnabled, otherSettingsEnabled,
       gotoTargets, offlineGotoTargets);
  if (shown && player_.hasMedia()) {
    (void)player_.setNominalVolume(
        nominalVolumeGain(shown->settings.nominalVolumeTenthsDb));
    (void)player_.setNominalDelayFrames(shown->settings.nominalAudioDelayFrames);
    (void)player_.setChannelTrimGains(vtrpon::audioGainsText(
        vtrpon::itemChannelGains(shown->settings.channelTrimTenthsDb, shown->settings.audioChannelMask)));
    (void)player_.setAspectMode(editAspectMode(shown->settings.aspectMode));
  }
  panel_->setApplyState(editorAvailable && !editIsOnAir(), hasUnappliedChanges());
  if (loading) return;
  updateAudioChannelPanel();
  updateThumbnailPanel();
}

// Video files only: stills, audio, documents and live inputs keep their own
// thumbnails.
void EditSessionController::updateThumbnailPanel() {
  if (!panel_) return;
  const auto state = playlistModel_ && editItemId_ ? editState() : std::nullopt;
  const bool video = state && player_.hasMedia() &&
                     state->sourceType == PlaylistSourceType::File &&
                     state->mediaType == PlaylistMediaType::Video;
  panel_->setThumbnailState(video ? state->settings.thumbnailPositionMs : std::nullopt,
                            video && !editSettingsLocked());
}

void EditSessionController::applyThumbnailPosition(std::optional<qint64> positionMs) {
  if (!playlistModel_) return;
  const auto state = editState();
  if (state && state->sourceType == PlaylistSourceType::File &&
      state->mediaType == PlaylistMediaType::Video && player_.hasMedia() &&
      !editSettingsLocked()) {
    if (positionMs) {
      const qint64 duration = player_.durationMs();
      positionMs = duration > 0 ? std::clamp<qint64>(*positionMs, 0, duration)
                                : (std::max<qint64>)(0, *positionMs);
    }
    auto settings = state->settings;
    settings.thumbnailPositionMs = positionMs;
    if (settings != state->settings &&
        !storeDraft(settings) && panel_)
      panel_->setStatus(QStringLiteral("Could not save the thumbnail frame."), true);
  }
  updateThumbnailPanel();
}

void EditSessionController::setThumbnailCurrent() {
  applyThumbnailPosition(seekLockMs_.value_or(player_.positionMs()));
}

void EditSessionController::setThumbnailPosition(qint64 positionMs) {
  applyThumbnailPosition(positionMs);
}

void EditSessionController::setThumbnailAuto() {
  applyThumbnailPosition(std::nullopt);
}

void EditSessionController::setShowTimePoint(bool start, std::optional<qint64> positionMs,
                                             bool reset) {
  if (!panel_ || !playlistModel_) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked() ||
      state->sourceType != PlaylistSourceType::File ||
      state->mediaType == PlaylistMediaType::StillImage) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  const qint64 duration = player_.durationMs();
  const qint64 outEnd = settings.outPointMs.value_or((std::max)(duration, qint64{0}));
  const PlaylistShowTimeRange range = playlistShowTimeRange(settings, outEnd);
  std::optional<qint64> value;
  if (!reset) {
    const qint64 position = positionMs ? *positionMs
                                       : seekLockMs_.value_or(player_.positionMs());
    const bool valid = start ? position >= settings.inPointMs && position < range.endMs
                             : position > range.startMs && position <= outEnd;
    if (position < 0 || !valid) {
      panel_->setStatus(vtrpon::LocalizedText(start ? "edit.show_time.error.start"
                                                    : "edit.show_time.error.end"),
                        true);
      updateEditorState();
      return;
    }
    // On IN / OUT itself it simply follows the point.
    if (position != (start ? settings.inPointMs : outEnd)) value = position;
  }
  (start ? settings.showStartMs : settings.showEndMs) = value;
  if (settings == state->settings) {
    updateEditorState();
    return;
  }
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the ShowTime point."), true);
    updateEditorState();
    return;
  }
  panel_->setStatus(QStringLiteral("EDIT ShowTime %1 %2 | %3")
                        .arg(start ? QStringLiteral("Start") : QStringLiteral("End"),
                             value ? formatTime(*value) : QStringLiteral("= IN/OUT"),
                             editFileName_));
}

void EditSessionController::updateAudioChannelPanel() {
  if (!panel_) return;
  const auto state = playlistModel_ && editItemId_ ? editState() : std::nullopt;
  const bool file = state && player_.hasMedia();
  const int channels = file ? player_.sourceChannels() : 0;
  shownSourceChannels_ = channels;
  const int mask = state ? vtrpon::effectiveItemChannelMask(
                               state->settings.audioChannelMask,
                               vtrpon::savedAudioRoutingConfig().multichannel)
                         : 0;
  panel_->setAudioChannelState(channels, mask,
                               file && channels > 0 && !editSettingsLocked());
}

void EditSessionController::setAudioChannelEnabled(int channel, bool enabled) {
  if (!playlistModel_ || channel < 0 || channel >= 16) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked()) {
    updateAudioChannelPanel();
    return;
  }
  auto settings = state->settings;
  int mask = vtrpon::effectiveItemChannelMask(settings.audioChannelMask,
                                              vtrpon::savedAudioRoutingConfig().multichannel);
  if (enabled) mask |= 1 << channel;
  else mask &= ~(1 << channel);
  // A mono source feeds channels 1 and 2 (pad mode), so they go together.
  if (player_.sourceChannels() == 1 && channel == 0)
    mask = enabled ? (mask | 0x2) : (mask & ~0x2);
  settings.audioChannelMask = mask;
  if (storeDraft(settings))
    (void)player_.setChannelTrimGains(vtrpon::audioGainsText(
        vtrpon::itemChannelGains(settings.channelTrimTenthsDb, settings.audioChannelMask)));
  updateAudioChannelPanel();
}

void EditSessionController::setSelectedEditPoint(
    bool setInPoint, std::optional<qint64> requestedPositionMs) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  const char *blockedReason = nullptr;
  if (!state) {
    blockedReason = "edit.error.media_not_loaded";
  } else if (playlistModel_->itemEditPointsLocked(editItemId_)) {
    blockedReason = editItemId_ == playlistModel_->onAirItemId() ? "edit.error.points_locked"
        : "edit.error.points_settings_locked";
  } else if (!player_.hasMedia()) {
    blockedReason = "edit.error.media_not_loaded";
  }
  if (blockedReason) {
    panel_->setStatus(vtrpon::LocalizedText(blockedReason), true);
    updateEditorState();
    return;
  }
  const qint64 position = requestedPositionMs ? *requestedPositionMs
                                              : player_.positionMs();
  const qint64 duration = player_.durationMs();
  if (position < 0) {
    panel_->setStatus(QStringLiteral("Could not determine the current EDIT position."),
                      true);
    return;
  }
  if (requestedPositionMs && duration >= 0 && position > duration) {
    panel_->setStatus(
        QStringLiteral("Set the In/Out point within the media duration."), true);
    updateEditorState();
    return;
  }

  PlaylistItemSettings settings = state->settings;
  if (setInPoint) {
    if ((duration >= 0 && position >= duration) ||
        (settings.outPointMs && position >= *settings.outPointMs)) {
      panel_->setStatus(
          QStringLiteral("Set the In point before the Out point and the end of the media."),
          true);
      updateEditorState();
      return;
    }
    settings.inPointMs = position;
  } else {
    if (position <= settings.inPointMs) {
      panel_->setStatus(QStringLiteral("Set the Out point after the In point."),
                        true);
      updateEditorState();
      return;
    }
    settings.outPointMs =
        duration >= 0 ? (std::min)(position, duration) : position;
  }
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the In/Out point."),
                      true);
    updateEditorState();
    return;
  }
  const qint64 savedPoint =
      setInPoint ? settings.inPointMs : *settings.outPointMs;
  panel_->setStatus(
      QStringLiteral("EDIT %1 %2 | %3")
          .arg(setInPoint ? QStringLiteral("In") : QStringLiteral("Out"),
               formatTime(savedPoint), editFileName_));
}

void EditSessionController::setStartMode(PlaylistStartMode mode) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked()) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.startMode = mode;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the Start Mode."),
                      true);
    return;
  }
  panel_->setStatus(QStringLiteral("EDIT Start Mode: %1 | %2")
                        .arg(startModeName(mode), editFileName_));
}

void EditSessionController::toggleStartMode() {
  const auto state = playlistModel_ ? editState() : std::nullopt;
  if (state) setStartMode(state->settings.startMode == PlaylistStartMode::Pause
                             ? PlaylistStartMode::Play : PlaylistStartMode::Pause);
}

void EditSessionController::toggleFadeOut() {
  const auto state = playlistModel_ ? editState() : std::nullopt;
  if (state) setFadeOut(!state->settings.fadeOutEnabled, state->settings.fadeOutDurationMs);
}

bool EditSessionController::resetEditor() {
  if (shutdown_) return false;
  if (deferItemRemoval(editItemId_, [this] { (void)resetEditor(); })) return true;
  if (!prepareForItemRemoval(editItemId_)) return false;
  setPflEnabled(false);
  emit pflRequested(false);
  return true;
}

void EditSessionController::setEndMode(PlaylistEndMode mode) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked()) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.endMode = mode;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the End Mode."),
                      true);
    return;
  }
  panel_->setStatus(QStringLiteral("EDIT End Mode: %1 | %2")
                        .arg(endModeName(mode), editFileName_));
}

void EditSessionController::setGotoTarget(quint64 itemId) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  const auto target = playlistModel_->itemState(itemId);
  if (!state || !player_.hasMedia() ||
      editSettingsLocked() ||
      !usesGotoDestination(state->settings) ||
      (itemId != 0 && (!target || playlistModel_->itemMediaOffline(itemId)))) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.gotoTargetItemId = itemId;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the GOTO destination."),
                      true);
    updateEditorState();
    return;
  }
  const QString destination =
      target ? QStringLiteral("P%1-%2 | %3")
                   .arg(target->playlistNumber)
                   .arg(target->itemNumber, 3, 10, QLatin1Char('0'))
                   .arg(target->displayName)
             : QStringLiteral("None");
  panel_->setStatus(QStringLiteral("EDIT GOTO: %1 | %2")
                        .arg(destination, editFileName_));
}

void EditSessionController::setRepeatOptions(
    int count, PlaylistRepeatEndMode endMode) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked() ||
      state->settings.endMode != PlaylistEndMode::Repeat) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.repeatCount = count;
  settings.repeatEndMode = endMode;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the repeat options."),
                      true);
    updateEditorState();
    return;
  }
  const QString countText = count == kInfiniteItemRepeatCount
                                ? QString(QChar(0x221e))
                                : QString::number(count);
  panel_->setStatus(QStringLiteral("EDIT Repeat: %1 | After: %2 | %3")
                        .arg(countText, repeatEndModeName(endMode),
                             editFileName_));
}

void EditSessionController::setFadeIn(bool enabled, qint64 durationMs) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked()) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.fadeInEnabled = enabled;
  settings.fadeInDurationMs = durationMs;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the fade-in settings."),
                      true);
    updateEditorState();
    return;
  }
  panel_->setStatus(
      QStringLiteral("EDIT Fade In: %1 (%2 s) | %3")
          .arg(enabled ? QStringLiteral("ON") : QStringLiteral("OFF"))
          .arg(durationMs / 1000.0, 0, 'f', 1)
          .arg(editFileName_));
}

void EditSessionController::setFadeOut(bool enabled, qint64 durationMs) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked()) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.fadeOutEnabled = enabled;
  settings.fadeOutDurationMs = durationMs;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the fade-out settings."),
                      true);
    updateEditorState();
    return;
  }
  panel_->setStatus(
      QStringLiteral("EDIT Fade Out: %1 (%2 s) | %3")
          .arg(enabled ? QStringLiteral("ON") : QStringLiteral("OFF"))
          .arg(durationMs / 1000.0, 0, 'f', 1)
          .arg(editFileName_));
}

void EditSessionController::setEndCrossfade(bool enabled,
                                            qint64 durationMs) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked() ||
      !usesAutomaticEndTransition(state->settings)) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.endCrossfadeEnabled = enabled;
  settings.endCrossfadeDurationMs = durationMs;
  if (!storeDraft(settings)) {
    panel_->setStatus(
        QStringLiteral("Could not save the end crossfade settings."), true);
    updateEditorState();
    return;
  }
  panel_->setStatus(
      QStringLiteral("EDIT End Crossfade: %1 (%2 s) | %3")
          .arg(enabled ? QStringLiteral("ON") : QStringLiteral("OFF"))
          .arg(durationMs / 1000.0, 0, 'f', 1)
          .arg(editFileName_));
}

void EditSessionController::setNominalDelayFrames(int frames) {
  if (!panel_ || !playlistModel_) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked()) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  settings.nominalAudioDelayFrames = frames;
  if (storeDraft(settings))
    (void)player_.setNominalDelayFrames(frames);
  updateEditorState();
}

bool EditSessionController::setChannelTrim(int channel, int tenthsDb) {
  if (!panel_ || !playlistModel_ || channel < 0 || channel >= 16) return false;
  const auto state = playlistModel_->itemState(editItemId_);
  if (!state || !player_.hasMedia() || playlistModel_->itemSettingsLocked(editItemId_)) {
    updateEditorState();
    return false;
  }
  auto settings = state->settings;
  settings.channelTrimTenthsDb[size_t(channel)] = std::clamp(tenthsDb, -600, 120);
  const bool updated = playlistModel_->updateItemSettings(state->id, settings);
  if (updated)
    (void)player_.setChannelTrimGains(vtrpon::audioGainsText(
        vtrpon::itemChannelGains(settings.channelTrimTenthsDb, settings.audioChannelMask)));
  updateEditorState();
  return updated;
}

std::optional<std::array<int, 16>> EditSessionController::channelTrims() const {
  if (!playlistModel_) return std::nullopt;
  const auto state = editState();
  if (!state || !player_.hasMedia()) return std::nullopt;
  return state->settings.channelTrimTenthsDb;
}

bool EditSessionController::channelTrimsEditable() const {
  return playlistModel_ && player_.hasMedia() && editItemId_ != 0 &&
         !playlistModel_->itemSettingsLocked(editItemId_);
}

std::array<double, 16> EditSessionController::channelPeaksDb() const {
  return player_.channelPeaksDb();
}

int EditSessionController::sourceChannels() const { return player_.sourceChannels(); }

void EditSessionController::applyAudioRouting(const vtrpon::AudioRoutingConfig &config) {
  (void)player_.setDownmixMatrix(vtrpon::audioMatrixText(vtrpon::effectiveMainMatrix(config)));
  // Automatic channel masks follow the 2CH / 16CH mode.
  if (playlistModel_ && player_.hasMedia())
    if (const auto state = editState())
      (void)player_.setChannelTrimGains(vtrpon::audioGainsText(vtrpon::itemChannelGains(
          state->settings.channelTrimTenthsDb, state->settings.audioChannelMask, config.multichannel)));
  updateAudioChannelPanel();
  if (pflOutput_ && config.pflChannelOffset != appliedPflChannelOffset_) {
    appliedPflChannelOffset_ = config.pflChannelOffset;
    pflOutput_->reopen();
  }
}

void EditSessionController::setRowTiming(PlaylistRowTiming timing) {
  if (!panel_ || !playlistModel_) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked()) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  settings.rowTiming = timing;
  (void)storeDraft(settings);
  updateEditorState();
}

void EditSessionController::setRowLength(PlaylistRowLength length) {
  if (!panel_ || !playlistModel_) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked()) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  settings.rowLength = length;
  (void)storeDraft(settings);
  updateEditorState();
}

void EditSessionController::setRowStart(qint64 startMs) {
  if (!panel_ || !playlistModel_) return;
  const auto state = editState();
  if (!state || !player_.hasMedia() || editSettingsLocked()) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  settings.rowStartMs = (std::max)(qint64{0}, startMs);
  (void)storeDraft(settings);
  updateEditorState();
}

void EditSessionController::setAspectMode(PlaylistAspectMode mode) {
  if (!panel_ || !playlistModel_) return;
  if (mode != PlaylistAspectMode::Fit && mode != PlaylistAspectMode::Stretch &&
      mode != PlaylistAspectMode::Fill) {
    updateEditorState();
    return;
  }
  const auto state = editState();
  // Only File items are scaled by the deck converter; live inputs keep Fit.
  if (!state || state->sourceType != PlaylistSourceType::File ||
      !player_.hasMedia() || editSettingsLocked()) {
    updateEditorState();
    return;
  }
  auto settings = state->settings;
  settings.aspectMode = mode;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the aspect ratio."), true);
  }
  updateEditorState();
}

void EditSessionController::setNominalVolume(int volumeTenthsDb) {
  if (!panel_ || !playlistModel_) {
    return;
  }
  const auto state = editState();
  if (!state || !player_.hasMedia() ||
      editSettingsLocked()) {
    updateEditorState();
    return;
  }
  PlaylistItemSettings settings = state->settings;
  settings.nominalVolumeTenthsDb = volumeTenthsDb;
  if (!storeDraft(settings)) {
    panel_->setStatus(QStringLiteral("Could not save the nominal volume."), true);
    updateEditorState();
    return;
  }
  (void)player_.setNominalVolume(nominalVolumeGain(volumeTenthsDb));
  const QString value = volumeTenthsDb == kMinimumItemVolumeTenthsDb
                            ? QString(QChar(0x2212)) + QChar(0x221e)
                            : QStringLiteral("%1 dB")
                                  .arg(volumeTenthsDb / 10.0, 0, 'f', 1);
  panel_->setStatus(
      QStringLiteral("EDIT Nominal Volume: %1 | %2").arg(value, editFileName_));
}

void EditSessionController::runTransport(const QString &name, bool succeeded) {
  if (!panel_) {
    return;
  }
  if (!succeeded) {
    panel_->setStatus(QStringLiteral("EDIT %1 failed.").arg(name),
                      true);
    return;
  }
  panel_->setStatus(QStringLiteral("EDIT %1 | %2").arg(name, editFileName_));
}

void EditSessionController::resetAudioPresentation() {
  inputSignalUntilMs_ = 0;
  inputClipUntilMs_ = 0;
  if (panel_) {
    panel_->resetAudioPresentation();
  }
}

void EditSessionController::updateInputSignalIndicator(
    const EditPlayer::AudioLevel &inputLevel) {
  if (!panel_) {
    return;
  }
  if (!inputSignalClock_.isValid()) {
    inputSignalClock_.start();
  }
  const qint64 now = inputSignalClock_.elapsed();
  if ((std::max)(inputLevel.leftPeakDb, inputLevel.rightPeakDb) >
      kMeterFloorDb) {
    inputSignalUntilMs_ = now + kInputSignalHoldMs;
  }
  if (inputLevel.clipped) {
    inputClipUntilMs_ = now + kInputClipHoldMs;
  }
  panel_->setInputSignalAppearance(now < inputSignalUntilMs_,
                                   now < inputClipUntilMs_);
}

void EditSessionController::stopPlayback() {
  if (!stopScanInternal()) {
    return;
  }
  if (!panel_) {
    return;
  }
  if (!player_.stop()) {
    panel_->setStatus(QStringLiteral("Failed to stop EDIT."), true);
    return;
  }
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  seekLockTicks_ = 0;
  panel_->setTimelinePosition(0);
  panel_->setPlaybackState(false);
  panel_->setStatus(QStringLiteral("EDIT Stop | %1").arg(editFileName_));
}

void EditSessionController::requestSeek(qint64 positionMs,
                                        const QString &name) {
  if (!stopScanInternal()) {
    return;
  }
  if (!panel_ || !player_.hasMedia()) {
    return;
  }
  const qint64 duration = player_.durationMs();
  const qint64 target =
      duration >= 0 ? std::clamp(positionMs, qint64{0}, duration)
                    : (std::max)(positionMs, qint64{0});
  pendingSeekMs_ = target;
  pendingSeekAccurate_ = false;
  panel_->setTimelinePosition(target);
  panel_->setStatus(QStringLiteral("EDIT %1 | %2").arg(name, editFileName_));
}

void EditSessionController::startScan(int direction) {
  if (!panel_ || !player_.hasMedia() || direction == 0) {
    return;
  }
  const int normalizedDirection = direction < 0 ? -1 : 1;
  if (scanDirection_ == normalizedDirection) {
    return;
  }
  if (!stopScanInternal()) {
    return;
  }

  const qint64 position = player_.positionMs();
  const qint64 duration = player_.durationMs();
  if (position < 0 || duration <= 0) {
    panel_->setStatus(QStringLiteral("Could not determine the EDIT scan position."), true);
    return;
  }
  if ((normalizedDirection < 0 && position <= 0)
      || (normalizedDirection > 0 && position >= duration)) {
    panel_->setTimelinePosition(normalizedDirection < 0 ? 0 : duration);
    panel_->setStatus(
        QStringLiteral("EDIT %1 | %2")
            .arg(normalizedDirection < 0 ? QStringLiteral("Start")
                                         : QStringLiteral("End"),
                 editFileName_));
    return;
  }

  resumeAfterScan_ = player_.isPlaying();
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  seekLockTicks_ = 0;
  suppressScanEosTicks_ = 0;

  if (normalizedDirection < 0) {
    if (resumeAfterScan_ && !player_.pause()) {
      resumeAfterScan_ = false;
      panel_->setStatus(QStringLiteral("Failed to prepare EDIT for rewind."),
                        true);
      appendEditScanLog(QStringLiteral("start failed direction=-1"));
      return;
    }
    scanDirection_ = -1;
    reverseScanBasePositionMs_ = position;
    reverseScanPositionMs_ = position;
    reverseScanElapsed_.restart();
    appendEditScanLog(
        QStringLiteral("start direction=-1 pos=%1 rate=%2 playing=%3 "
                       "mode=timeline")
            .arg(position)
            .arg(kScanRate, 0, 'f', 1)
            .arg(resumeAfterScan_));
    resetAudioPresentation();
    panel_->setStatus(
        QStringLiteral("EDIT Rewind (position only) | %1").arg(editFileName_));
    return;
  }

  if (!player_.startForwardScan(kScanRate)) {
    resumeAfterScan_ = false;
    panel_->setStatus(QStringLiteral("EDIT scan failed."), true);
    appendEditScanLog(QStringLiteral("start failed direction=1"));
    return;
  }
  scanDirection_ = 1;
  appendEditScanLog(
      QStringLiteral("start direction=1 pos=%1 rate=%2 playing=%3 mode=video")
          .arg(position)
          .arg(kScanRate, 0, 'f', 1)
          .arg(resumeAfterScan_));
  panel_->setStatus(QStringLiteral("EDIT Fast-forward | %1").arg(editFileName_));
}

bool EditSessionController::stopScanInternal(bool boundaryReached) {
  if (scanDirection_ == 0) {
    return true;
  }

  const int direction = scanDirection_;
  const bool shouldResume = resumeAfterScan_ && !boundaryReached;
  qint64 position = -1;
  bool restored = false;
  if (direction < 0) {
    position = boundaryReached
        ? 0
        : reverseScanPositionMs_.value_or(reverseScanBasePositionMs_);
    restored = player_.seek(position);
    if (restored) {
      restored = shouldResume ? player_.play() : player_.pause();
    }
  } else {
    restored = player_.stopForwardScan(shouldResume, boundaryReached,
                                       position);
  }
  appendEditScanLog(
      QStringLiteral("stop direction=%1 pos=%2 resume=%3 boundary=%4 ok=%5")
          .arg(direction)
          .arg(position)
          .arg(shouldResume)
          .arg(boundaryReached)
          .arg(restored));

  suppressScanEosTicks_ = direction > 0 ? 8 : 0;
  scanDirection_ = 0;
  resumeAfterScan_ = false;
  reverseScanPositionMs_.reset();
  reverseScanBasePositionMs_ = 0;
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  seekLockTicks_ = 0;
  if (position >= 0 && panel_) {
    panel_->setTimelinePosition(position);
  }
  if (direction < 0 && position >= 0) {
    seekLockMs_ = position;
    seekLockTicks_ = 10;
  }
  if (!restored) {
    if (panel_) {
      panel_->setStatus(QStringLiteral("Failed to restore normal EDIT playback."),
                        true);
    }
    return false;
  }
  if (panel_) {
    resetAudioPresentation();
    panel_->setStatus(
        QStringLiteral("EDIT %1 | %2")
            .arg(boundaryReached
                     ? QStringLiteral("Scan boundary")
                     : direction < 0 ? QStringLiteral("Rewind stopped")
                                     : QStringLiteral("Fast-forward stopped"),
                 editFileName_));
  }
  return true;
}

void EditSessionController::updateUi() {
  if (!panel_ || !player_.isAvailable()) {
    return;
  }
  if (player_.isAvailable()) player_.processBusMessages();
  if (!loadPending_ && player_.sourceChannels() != shownSourceChannels_)
    updateAudioChannelPanel();
  if (removalPendingId_ == 0 && player_.mediaOffline()) {
    // VidDeck 1.23.1: apply MEDIA OFFLINE once per load instead of on every
    // 33 ms tick. Re-marking the clip each tick also overrode the media
    // check, which keeps clips available when the file is in fact present.
    if (mediaOfflineShown_) return;
    mediaOfflineShown_ = true;
    loadPending_ = false;
    pendingSeekMs_.reset();
    seekLockMs_.reset();
    if (playlistModel_) playlistModel_->setFileMediaOffline(editItemId_);
    panel_->setTransportEnabled(false);
    panel_->setStatus(QStringLiteral("MEDIA OFFLINE"), true);
    return;
  }
  mediaOfflineShown_ = false;
  if (removalPendingId_ != 0) {
    if (player_.isBusy()) return;
    const auto id = removalPendingId_;
    removalPendingId_ = 0;
    auto continuations = std::move(removalContinuations_);
    removalContinuations_.clear();
    if (prepareForItemRemoval(id)) {
      for (const auto &continuation : continuations) continuation();
    }
    return;
  }
  if (loadPending_) {
    if (player_.isBusy()) {
      QString detail;
      if (player_.takeEvent(detail) == EditPlayer::Event::Error) {
        loadPending_ = false;
        panel_->setTransportEnabled(false);
        panel_->setStatus(detail, true);
      }
      return;
    }
    loadPending_ = false;
    panel_->setTransportEnabled(player_.hasMedia());
    updateEditorState();
    if (player_.hasMedia()) panel_->setStatus(QStringLiteral("EDIT loaded | %1").arg(editFileName_));
  }
  panel_->setPlaybackState(scanDirection_ != 0 || player_.isPlaying());
  if (pendingSeekMs_) {
    const qint64 target = *pendingSeekMs_;
    const bool accurate = pendingSeekAccurate_;
    pendingSeekMs_.reset();
    pendingSeekAccurate_ = false;
    if (accurate ? player_.seekAccurate(target) : player_.seek(target)) {
      seekLockMs_ = target;
      seekLockTicks_ = accurate ? kFrameSeekLockTicks
                                : kOrdinarySeekLockTicks;
      seekLockToleranceMs_ = accurate
          ? (std::max)(qint64{2}, player_.frameDurationMs() / 3)
          : kOrdinarySeekToleranceMs;
    } else {
      panel_->setStatus(QStringLiteral("EDIT seek failed."), true);
    }
  }
  const qint64 duration = player_.durationMs();
  if (duration >= 0) {
    playlistModel_->setKnownMediaDuration(editItemId_, duration);
    panel_->setTimelineDuration(duration);
  }
  if (scanDirection_ < 0) {
    QString scanEventDetail;
    const EditPlayer::Event scanEvent = player_.takeEvent(scanEventDetail);
    if (scanEvent == EditPlayer::Event::Error) {
      pendingSeekMs_.reset();
      seekLockMs_.reset();
      seekLockTicks_ = 0;
      reverseScanPositionMs_.reset();
      reverseScanBasePositionMs_ = 0;
      scanDirection_ = 0;
      resumeAfterScan_ = false;
      panel_->setTransportEnabled(player_.hasMedia());
      updateEditorState();
      panel_->setStatusToolTip(scanEventDetail);
      panel_->setStatus(QStringLiteral("EDIT ERROR | Only EDIT playback was stopped"),
                        true);
      return;
    }
    const qint64 elapsedMs =
        reverseScanElapsed_.isValid() ? reverseScanElapsed_.elapsed() : 0;
    const qint64 deltaMs = static_cast<qint64>(elapsedMs * kScanRate);
    const qint64 reversePosition = (std::max)(
        reverseScanBasePositionMs_ - deltaMs, qint64{0});
    reverseScanPositionMs_ = reversePosition;
    panel_->setTimelinePosition(reversePosition);
    if (reversePosition <= 0) {
      (void)stopScanInternal(true);
      return;
    }
    resetAudioPresentation();
    return;
  }
  if (scanDirection_ != 0) {
    QString scanEventDetail;
    const EditPlayer::Event scanEvent = player_.takeEvent(scanEventDetail);
    if (scanEvent == EditPlayer::Event::Error) {
      const int failedDirection = scanDirection_;
      qint64 recoveryPosition = -1;
      const bool recovered = player_.stopForwardScan(
          false, false, recoveryPosition);
      appendEditScanLog(
          QStringLiteral("error direction=%1 pos=%2 recovery=%3")
              .arg(failedDirection)
              .arg(recoveryPosition)
              .arg(recovered));
      pendingSeekMs_.reset();
      seekLockMs_.reset();
      seekLockTicks_ = 0;
      scanDirection_ = 0;
      resumeAfterScan_ = false;
      if (recoveryPosition >= 0) {
        panel_->setTimelinePosition(recoveryPosition);
      }
      panel_->setTransportEnabled(player_.hasMedia());
      updateEditorState();
      panel_->setStatusToolTip(scanEventDetail);
      panel_->setStatus(QStringLiteral("EDIT ERROR | Only EDIT playback was stopped"),
                        true);
      return;
    }
    if (scanEvent == EditPlayer::Event::ScanBoundary
        || scanEvent == EditPlayer::Event::EndOfStream) {
      const qint64 eventPosition = player_.positionMs();
      appendEditScanLog(
          QStringLiteral("boundary direction=%1 pos=%2 duration=%3")
              .arg(scanDirection_)
              .arg(eventPosition)
              .arg(duration));
      (void)stopScanInternal(true);
      return;
    }
    const qint64 scanPosition = player_.positionMs();
    if (!panel_->isTimelineSliderDown() && scanPosition >= 0) {
      panel_->setTimelinePosition(scanPosition);
    }
    resetAudioPresentation();
    return;
  }
  const qint64 position = player_.positionMs();
  if (!panel_->isTimelineSliderDown() && position >= 0) {
    if (seekLockMs_
        && qAbs(position - *seekLockMs_) > seekLockToleranceMs_ &&
        --seekLockTicks_ > 0) {
      panel_->setTimelinePosition(*seekLockMs_);
    } else {
      seekLockMs_.reset();
      panel_->setTimelinePosition(position);
    }
  }
  const EditPlayer::AudioLevel level = player_.audioLevel();
  panel_->setAudioLevel(level.leftPeakDb, level.rightPeakDb, level.clipped,
                        level.leftRmsDb, level.rightRmsDb);
  if (vtrpon::LevelDisplayNotifier::instance()->settings().unit == vtrpon::LevelUnit::Lufs)
    panel_->setMomentaryLoudness(player_.momentaryLoudness());
  updateInputSignalIndicator(player_.inputAudioLevel());

  QString detail;
  const EditPlayer::Event event = player_.takeEvent(detail);
  if (event == EditPlayer::Event::Error || event == EditPlayer::Event::MediaOffline) {
    pendingSeekMs_.reset();
    seekLockMs_.reset();
    seekLockTicks_ = 0;
    panel_->setTransportEnabled(player_.hasMedia());
    updateEditorState();
    panel_->setStatusToolTip(detail);
    panel_->setStatus(QStringLiteral("EDIT ERROR | Only EDIT playback was stopped"),
                      true);
  } else if (event == EditPlayer::Event::EndOfStream) {
    const qint64 eventPosition = player_.positionMs();
    const qint64 eventDuration = player_.durationMs();
    if (eventPosition >= 0 && eventDuration > 0
        && eventPosition < eventDuration - kEndOfStreamToleranceMs) {
      appendEditScanLog(
          QStringLiteral("ignore stale eos pos=%1 duration=%2")
              .arg(eventPosition)
              .arg(eventDuration));
      suppressScanEosTicks_ = 0;
      return;
    }
    if (suppressScanEosTicks_ > 0) {
      --suppressScanEosTicks_;
      return;
    }
    stopPlayback();
  }
  if (suppressScanEosTicks_ > 0) {
    --suppressScanEosTicks_;
  }
}
