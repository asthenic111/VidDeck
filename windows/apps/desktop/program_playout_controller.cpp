#include "audio_routing_settings.h"
#include "program_playout_controller.h"
#include <QDebug>

#include "language_text.h"
#include "playlist_model.h"
#include "playlist_panel.h"
#include "product_identity.h"
#include "program_output_health.h"
#include "program_panel.h"
#include "user_info.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QWidget>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {
bool macroOperationError(QString *error, const QString &detail) {
  if (error) *error = detail;
  return false;
}


constexpr int kFtbFadeDurationMs = 1000;
constexpr qint64 kNextPreloadLeadMs = 1000;
constexpr auto kFtbBlinkInterval = std::chrono::milliseconds{200};

std::optional<qint64>
timedStillEndPosition(const PlaylistItemState &item) {
  if (item.mediaType != PlaylistMediaType::StillImage ||
      item.settings.inPointMs < 0 || !item.settings.outPointMs ||
      *item.settings.outPointMs <= item.settings.inPointMs) {
    return std::nullopt;
  }
  return item.settings.outPointMs;
}

} // namespace

ProgramPlayoutController::ProgramPlayoutController(
    QWidget *videoWindow, ProgramPanel *programPanel,
    PlaylistPanel *playlistPanel, PlaylistModel *playlistModel,
    UserInfoCenter *userInfoCenter, bool use4kProgramOutput, QObject *parent)
    : QObject(parent), videoWindow_(videoWindow),
      programPanel_(programPanel), playlistPanel_(playlistPanel),
      playlistModel_(playlistModel), userInfoCenter_(userInfoCenter),
      onAirStateMachine_(playlistModel), dskStateMachine_(playlistModel),
      player_(videoWindow, programPanel->monitorWindow(), use4kProgramOutput),
      audioController_(&player_, programPanel) {
  auto *operations = programPanel->operations();
  using A = ControllerOperations::Action;
  operations->bind<qint64>(A::ProgramSeek, this, [this](qint64 positionMs) {
    if (positionMs < 0 || !onAirStateMachine_.preparedMedia()) return false;
    if (nextTransition_.mode == PlaylistEndMode::Repeat) {
      nextTransition_.due = false;
      nextTransition_.paused = false;
    }
    pendingSeekMs_ = positionMs;
    return true;
  });
  operations->connectInput(programPanel, &ProgramPanel::seekRequested, A::ProgramSeek);
  operations->bind<int>(A::OnAirStepFrames, this,
                        [this](int frames) { return stepOnAirFrames(frames); });
  operations->connectInput(programPanel, &ProgramPanel::frameStepRequested, A::OnAirStepFrames);
  operations->bind<>(A::OnAirFrameBack, this, [this] { return stepOnAirFrames(-1); });
  operations->bind<>(A::OnAirFrameForward, this, [this] { return stepOnAirFrames(1); });
  operations->bindMember(A::ProgramPlaybackRate, this, &ProgramPlayoutController::setPlaybackRate);
  operations->connectInput(programPanel, &ProgramPanel::playbackRateRequested, A::ProgramPlaybackRate);
  connect(playlistPanel, &PlaylistPanel::selectionChanged, this,
          [this] {
            if (!internalAutoSelection_) {
              const QString reason = QStringLiteral("Playlist selection changed the standby clip.");
              if (macroCueOwner_ || macroRequest_ || macroTransportRequest_)
                interruptMacroReservation(reason);
              else emit macroIntervention(reason);
            }
            scheduleSelectedItemCue();
          });
  connect(playlistPanel, &PlaylistPanel::selectionChanged, this,
          &ProgramPlayoutController::updateDskSelectionAvailability);
  connect(playlistModel, &PlaylistModel::itemMediaAvailabilityChanged, this,
          [this](quint64 itemId, bool offline) {
    if (shutdown_) return;
    if (offline && macroCueOwner_ && macroCueOwner_->itemId == itemId) {
      failMacroReservation(QStringLiteral("The macro standby clip became unavailable."));
    }
    updateDskSelectionAvailability();
  });
  connect(playlistModel, &PlaylistModel::itemSettingsChanged, this,
          [this](quint64 itemId) {
            if (macroCueOwner_ && macroCueOwner_->itemId == itemId) {
              const auto item = playlistModel_->itemState(itemId);
              if (!item || cueRequestFor(*item) != *macroCueOwner_) {
                if (macroRequest_) {
                  interruptMacroReservation(QStringLiteral("The macro standby clip settings changed."));
                } else {
                  // A settings step may intentionally change In/Out after CUE.
                  // Drop stale readiness; the next TAKE must prepare again.
                  // The runner independently observes external item edits.
                  cancelMacroRequests();
                }
              }
            }
            if (playlistPanel_ && itemId == playlistPanel_->selectedItemId()) {
              scheduleSelectedItemCue();
            }
            const PlaylistPreparedMedia *onAir = onAirStateMachine_.preparedMedia();
            if (onAir && onAir->itemId == itemId) {
              if (const auto item = playlistModel_->itemState(itemId))
                applyOnAirItemAudio(item->settings);
              refreshOnAirChannelTrims();
            }
          });
  connect(&busTimer_, &QTimer::timeout, this,
          &ProgramPlayoutController::updatePlaybackUi);
  connect(&ftbAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) { applyFtbCoverage(value.toReal()); });
  connect(&ftbAnimation_, &QVariantAnimation::finished, this, [this] {
    applyFtbCoverage(ftbTargetCovered_ ? 1.0 : 0.0);
    ftbBlinkTimer_.stop();
    if (programPanel_) {
      programPanel_->setFtbButtonActive(ftbTargetCovered_);
    }
  });
  connect(&ftbBlinkTimer_, &QTimer::timeout, this, [this] {
    ftbBlinkRed_ = !ftbBlinkRed_;
    if (programPanel_) {
      programPanel_->setFtbButtonActive(ftbBlinkRed_);
    }
  });
  connect(&crossfadeAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            crossfadeProgress_ = std::clamp(value.toReal(), 0.0, 1.0);
            applyOnAirHighlightProgress(std::clamp(
                itemFadeInProgress_ * itemFadeOutProgress_, 0.0, 1.0));
            if (!player_.setCrossfadeProgress(
                    static_cast<float>(crossfadeProgress_))) {
              crossfadeAnimation_.stop();
              finishOnAirHighlightCrossfade();
            }
          });
  connect(&crossfadeAnimation_, &QVariantAnimation::finished, this, [this] {
    if (player_.crossfadeActive()) {
      (void)player_.setCrossfadeProgress(1.0F);
    }
    finishOnAirHighlightCrossfade();
  });
  connect(&itemFadeInAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            itemFadeInProgress_ = value.toReal();
            applyItemFadeProgress();
          });
  connect(&itemFadeOutAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            itemFadeOutProgress_ = value.toReal();
            applyItemFadeProgress();
          });
  connect(&dskCrossfadeAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            if (!player_.setDskCrossfadeProgress(
                    static_cast<float>(value.toReal()))) {
              dskCrossfadeAnimation_.stop();
            }
          });
  connect(&dskCrossfadeAnimation_, &QVariantAnimation::finished, this,
          [this] {
            if (player_.dskCrossfadeActive()) {
              (void)player_.setDskCrossfadeProgress(1.0F);
            }
          });
  connect(&dskFadeInAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            dskFadeInProgress_ = value.toReal();
            applyDskFadeProgress();
          });
  connect(&dskFadeOutAnimation_, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &value) {
            dskFadeOutProgress_ = value.toReal();
            applyDskFadeProgress();
          });
  connect(&dskFadeOutAnimation_, &QVariantAnimation::finished, this,
          [this] {
            if (pendingDskOff_) {
              finishDskOff();
            }
          });
  ftbAnimation_.setDuration(kFtbFadeDurationMs);
  crossfadeAnimation_.setDuration(
      static_cast<int>(kDefaultItemFadeDurationMs));
  crossfadeAnimation_.setEasingCurve(QEasingCurve::Linear);
  itemFadeInAnimation_.setEasingCurve(QEasingCurve::Linear);
  itemFadeOutAnimation_.setEasingCurve(QEasingCurve::Linear);
  dskCrossfadeAnimation_.setEasingCurve(QEasingCurve::Linear);
  dskFadeInAnimation_.setEasingCurve(QEasingCurve::Linear);
  dskFadeOutAnimation_.setEasingCurve(QEasingCurve::Linear);
  ftbBlinkTimer_.setInterval(kFtbBlinkInterval);
  ftbAudioReleaseTimer_.setSingleShot(true);
  ftbAudioReleaseTimer_.setInterval(300);
  connect(&ftbAudioReleaseTimer_, &QTimer::timeout, this, [this] {
    player_.setFtbAudioCoverage(ftbCoverage_);
  });
  applyFtbCoverage(0.0);
  programPanel->setDskCueState(ProgramPanel::DskCueState::Empty);
  programPanel->setDskOn(false);
  programPanel->setPlaybackState(false, false);
  updateDskSelectionAvailability();
  if (player_.isAvailable()) {
    onAirTimedStillElapsedTimer_.start();
    dskTimedStillElapsedTimer_.start();
    busTimer_.start(100);
  }
}

ProgramPlayoutController::~ProgramPlayoutController() { shutdown(); }

ProgramPlayoutController::CueRequest
ProgramPlayoutController::cueRequestFor(
    const PlaylistItemState &item) const {
  const bool timedStill = timedStillEndPosition(item).has_value();
  CueRequest request{
      item.id,
      item.filePath,
      item.displayName,
      item.sourceType,
      timedStill ? qint64{0} : item.settings.inPointMs,
      timedStill ? std::nullopt : item.settings.outPointMs,
  };
  if (item.sourceType == PlaylistSourceType::File) {
    request.aspectMode = item.settings.aspectMode;
  }
  return request;
}

bool ProgramPlayoutController::isAvailable() const {
  return player_.isAvailable();
}

void ProgramPlayoutController::applyOnAirItemAudio(const PlaylistItemSettings &settings) {
  // Only values that changed are pushed, so an operator's manual ON AIR
  // fader move survives unrelated edits (end mode, In/Out, ...).
  if (!programPanel_ || !onAirItemAudio_) return;
  OnAirItemAudio &applied = *onAirItemAudio_;
  if (settings.nominalVolumeTenthsDb != applied.volume) {
    applied.volume = settings.nominalVolumeTenthsDb;
    programPanel_->setItemFaderValue(applied.volume);
  }
  if (settings.nominalAudioDelayFrames != applied.delay) {
    applied.delay = settings.nominalAudioDelayFrames;
    programPanel_->setItemDelayFrames(applied.delay);
    player_.setItemDelayFrames(applied.delay);
  }
}

void ProgramPlayoutController::refreshOnAirChannelTrims() {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media || !playlistModel_) return;
  const auto item = playlistModel_->itemState(media->itemId);
  if (!item) return;
  player_.setOnAirChannelTrims(vtrpon::audioGainsText(
      vtrpon::itemChannelGains(item->settings.channelTrimTenthsDb, item->settings.audioChannelMask)));
}

int ProgramPlayoutController::onAirSourceChannels() const {
  return onAirStateMachine_.preparedMedia() ? player_.onAirSourceChannels() : 0;
}

DualDeckPlayer::FullscreenOutputStats
ProgramPlayoutController::fullscreenOutputStats() const {
  return player_.fullscreenOutputStats();
}

bool ProgramPlayoutController::canRemoveItem(quint64 itemId) {
  if (!playlistModel_ || itemId == 0) {
    return false;
  }
  if (playlistModel_->onAirItemId() == itemId) {
    showWarning(QStringLiteral("A clip currently ON AIR cannot be deleted."));
    return false;
  }

  const PlaylistPreparedMedia *dskMedia = dskStateMachine_.preparedMedia();
  const DualDeckPlayer::DskStatus dskCueStatus = player_.dskCueStatus();
  if ((dskMedia && dskMedia->itemId == itemId &&
       player_.dskStatus() == DualDeckPlayer::DskStatus::On) ||
      (dskCue_ && dskCue_->itemId == itemId &&
       (pendingDskOn_ || dskCueStatus == DualDeckPlayer::DskStatus::Loading))) {
    showWarning(QStringLiteral("A clip currently in DSK cannot be deleted."));
    return false;
  }
  return true;
}

bool ProgramPlayoutController::prepareForItemRemoval(quint64 itemId) {
  if (!canRemoveItem(itemId)) {
    return false;
  }

  const DualDeckPlayer::DskStatus dskCueStatus = player_.dskCueStatus();
  if (dskCue_ && dskCue_->itemId == itemId) {
    if (dskCueStatus == DualDeckPlayer::DskStatus::Ready
        || dskCueStatus == DualDeckPlayer::DskStatus::Error) {
      if (!player_.clearDskCue()) {
        showWarning(QStringLiteral("The clip cannot be deleted because DSK could not be turned off."));
        return false;
      }
      dskCue_.reset();
      pendingDskOn_ = false;
      lastDskStatus_ = player_.dskStatus();
    }
  }
  if (nextDskTransition_.itemId && *nextDskTransition_.itemId == itemId) {
    resetNextDskTransitionState(true);
  }

  const bool cueMatches =
      (pendingCue_ && pendingCue_->itemId == itemId)
      || (cue_ && cue_->itemId == itemId)
      || playlistModel_->cueItemId() == itemId;
  if (cueMatches) {
    if (cueReplacementMustWait()) {
      scheduleCueRequest(std::nullopt);
      if (nextTransition_.itemId && *nextTransition_.itemId == itemId) {
        resetNextTransitionState();
      }
      return true;
    }
    if (!player_.clearCue()) {
      showWarning(QStringLiteral("The clip cannot be deleted because its preparation could not be released."));
      return false;
    }
    pendingCue_.reset();
    cueReplacementPending_ = false;
    cue_.reset();
    if (pendingTakeItemId_ && *pendingTakeItemId_ == itemId) {
      pendingTakeItemId_.reset();
    }
    lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
    playlistModel_->clearCueItem();
  }
  if (nextTransition_.itemId && *nextTransition_.itemId == itemId) {
    resetNextTransitionState();
  }
  return true;
}

void ProgramPlayoutController::refreshWindowHandles() {
  player_.refreshWindowHandles();
}

void ProgramPlayoutController::requestShutdown() {
  if (shutdown_) {
    player_.requestShutdown();
    return;
  }
  shutdown_ = true;
  cancelMacroRequests();
  busTimer_.stop();
  ftbBlinkTimer_.stop();
  ftbAnimation_.stop();
  crossfadeAnimation_.stop();
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  dskCrossfadeAnimation_.stop();
  dskFadeInAnimation_.stop();
  dskFadeOutAnimation_.stop();
  audioController_.setActive(false);
  if (playlistModel_) {
    playlistModel_->clearDskItem();
  }
  player_.requestShutdown();
}

bool ProgramPlayoutController::shutdownComplete() { return player_.shutdownComplete(); }

void ProgramPlayoutController::shutdown() { requestShutdown(); }

void ProgramPlayoutController::setAutoSelectNextItemAfterOnAir(bool enabled) {
  autoSelectNextItemAfterOnAir_ = enabled;
}

void ProgramPlayoutController::setAllowSameItemOnAirRetake(bool enabled) {
  if (allowSameItemOnAirRetake_ == enabled) {
    return;
  }
  allowSameItemOnAirRetake_ = enabled;
  scheduleSelectedItemCue();
}

bool ProgramPlayoutController::validateMacroTarget(quint64 itemId,
                                                   QString *error) const {
  if (shutdown_ || !playlistModel_ || !programPanel_ || !isAvailable()) {
    return macroOperationError(error, QStringLiteral("ON AIR is unavailable."));
  }
  const auto item = playlistModel_->itemState(itemId);
  if (!item || itemId == 0) {
    return macroOperationError(error, QStringLiteral("The macro target no longer exists."));
  }
  if (item->sourceType != PlaylistSourceType::File ||
      (item->mediaType != PlaylistMediaType::Video &&
       item->mediaType != PlaylistMediaType::Audio &&
       item->mediaType != PlaylistMediaType::StillImage)) {
    return macroOperationError(error, QStringLiteral("Macro preparation and ON AIR support video, audio and still-image files only."));
  }
  if (playlistModel_->itemConversionInProgress(itemId)) {
    return macroOperationError(error, QStringLiteral("The macro target is still being imported or converted."));
  }
  if (item->filePath.isEmpty() || playlistModel_->itemMediaOffline(itemId)) {
    return macroOperationError(error, QStringLiteral("The macro target file is unavailable."));
  }
  if (playlistModel_->dskItemId() == itemId) {
    return macroOperationError(error, QStringLiteral("The macro target is currently used by DSK."));
  }
  if (!allowSameItemOnAirRetake_ && playlistModel_->onAirItemId() == itemId) {
    return macroOperationError(error, QStringLiteral("Same-clip ON AIR retake is disabled."));
  }
  if (error) error->clear();
  return true;
}

bool ProgramPlayoutController::requestMacroCue(quint64 requestId, quint64 itemId,
                                               QString *error) {
  if (requestId == 0 || macroRequest_ || macroTransportRequest_) {
    return macroOperationError(error, QStringLiteral("A macro preparation or ON AIR request is already pending, or its ID is invalid."));
  }
  if (!validateMacroTarget(itemId, error)) return false;
  maybePrepareNextItem(programPositionMs(), playbackEnd(programDurationMs()));
  if (pendingTakeItemId_ || nextTransition_.itemId ||
      nextTransition_.preparationAttempted || nextTransition_.due) {
    return macroOperationError(error, QStringLiteral("Manual ON AIR or automatic NEXT/GOTO/REPEAT is already using the standby player."));
  }
  macroCueOwner_ = cueRequestFor(*playlistModel_->itemState(itemId));
  macroRequest_ = MacroRequest{requestId};
  scheduleCueRequest(macroCueOwner_, true);
  updateMacroRequest();
  return true;
}

bool ProgramPlayoutController::requestMacroTake(
    quint64 requestId, quint64 itemId, bool requireReady, bool crossfade,
    qint64 crossfadeDurationMs, QString *error) {
  if (requestId == 0 || macroRequest_ || macroTransportRequest_) {
    return macroOperationError(error, QStringLiteral("A macro preparation or ON AIR request is already pending, or its ID is invalid."));
  }
  if (!validateMacroTarget(itemId, error)) return false;
  (void)runBeforeOnAirHook(itemId);
  if (crossfade && (crossfadeDurationMs < kMinimumItemFadeDurationMs ||
                    crossfadeDurationMs > kMaximumItemFadeDurationMs)) {
    return macroOperationError(error, QStringLiteral("The macro crossfade duration is outside the supported range."));
  }
  maybePrepareNextItem(programPositionMs(), playbackEnd(programDurationMs()));
  if (pendingTakeItemId_ || nextTransition_.itemId ||
      nextTransition_.preparationAttempted || nextTransition_.due) {
    return macroOperationError(error, QStringLiteral("Manual ON AIR or automatic NEXT/GOTO/REPEAT is already using the standby player."));
  }
  const CueRequest request = cueRequestFor(*playlistModel_->itemState(itemId));
  if (requireReady && (cueReplacementPending_ || !cue_ || *cue_ != request ||
                       player_.cueStatus() != DualDeckPlayer::CueStatus::Ready)) {
    return macroOperationError(error, QStringLiteral("Timed ON AIR requires this exact clip to be ready."));
  }
  macroCueOwner_ = request;
  macroRequest_ = MacroRequest{requestId, true, crossfade, crossfadeDurationMs};
  if (!requireReady) scheduleCueRequest(request, true);
  updateMacroRequest();
  return true;
}

void ProgramPlayoutController::cancelMacroRequests() {
  // A cancelled preroll may still finish, but only this request grants TAKE.
  // Manual pendingTakeItemId_ and existing automatic transitions are untouched.
  macroRequest_.reset();
  macroCueOwner_.reset();
  if (macroTransportRequest_) {
    macroTransportRequest_.reset();
    onAirTimedStillRestorePending_ = false;
  }
}

void ProgramPlayoutController::finishMacroRequest(bool success,
                                                  const QString &detail) {
  if (!macroRequest_) return;
  const auto request = *macroRequest_;
  macroRequest_.reset();
  if (!success || request.take) macroCueOwner_.reset();
  emit macroRequestFinished(request.requestId, success, detail);
}

void ProgramPlayoutController::interruptMacroReservation(const QString &reason) {
  if (!macroCueOwner_ && !macroRequest_ && !macroTransportRequest_) return;
  cancelMacroRequests();
  // Synchronous notification lets the runner pause before selection replaces CUE.
  emit macroIntervention(reason);
}

void ProgramPlayoutController::failMacroReservation(const QString &detail) {
  if (!macroCueOwner_ && !macroRequest_ && !macroTransportRequest_) return;
  const auto request = macroRequest_;
  const auto transport = macroTransportRequest_;
  cancelMacroRequests();
  emit macroReservationFailed(detail);
  if (request) emit macroRequestFinished(request->requestId, false, detail);
  if (transport) emit macroRequestFinished(transport->requestId, false, detail);
}

void ProgramPlayoutController::updateMacroRequest() {
  if (!macroCueOwner_) return;
  if (shutdown_ || !playlistModel_) {
    failMacroReservation(QStringLiteral("ON AIR is unavailable."));
    return;
  }
  const auto item = playlistModel_->itemState(macroCueOwner_->itemId);
  if (!item || cueRequestFor(*item) != *macroCueOwner_) {
    interruptMacroReservation(QStringLiteral("The macro standby clip changed."));
    return;
  }
  if (cueReplacementPending_) return;
  if (playlistModel_->cueItemId() == item->id &&
      playlistModel_->cueState() == PlaylistCueState::Error) {
    failMacroReservation(playlistModel_->cueDetail());
    return;
  }
  if (!cue_ || *cue_ != *macroCueOwner_) {
    failMacroReservation(QStringLiteral("The requested macro clip could not be prepared."));
    return;
  }
  if (player_.cueStatus() == DualDeckPlayer::CueStatus::Error) {
    failMacroReservation(player_.cueErrorDetail());
    return;
  }
  if (player_.cueStatus() != DualDeckPlayer::CueStatus::Ready || !macroRequest_) return;
  // Bus polling resolves CUE before normal end-preload polling. Give an END
  // transition that became due during this preroll its ordinary priority before
  // a ready macro TAKE can change the active item and hide that boundary.
  maybePrepareNextItem(programPositionMs(), playbackEnd(programDurationMs()));
  if (!macroRequest_ || !macroCueOwner_) return;
  // Recheck availability once at the completion/TAKE boundary. A long timed
  // wait must not repeatedly stat a potentially remote file on the UI thread.
  QString error;
  if (!validateMacroTarget(item->id, &error)) {
    failMacroReservation(error);
    return;
  }
  if (!macroRequest_->take) {
    finishMacroRequest(true);
    return;
  }
  // Clear ownership before the existing TAKE emits synchronous model signals.
  const auto request = *macroRequest_;
  cancelMacroRequests();
  const bool success = takeCueOnAir(*item, request.crossfade,
                                  request.crossfadeDurationMs);
  emit macroRequestFinished(request.requestId, success,
      success ? QString{} : QStringLiteral("The prepared macro clip could not be taken ON AIR."));
}

bool ProgramPlayoutController::executeMacroTransport(const QString &operation,
                                                     QString *error) {
  if (shutdown_ || !playlistModel_ || !isAvailable()) {
    return macroOperationError(error, QStringLiteral("ON AIR is unavailable."));
  }
  if (operation == QStringLiteral("offAir")) {
    cancelMacroRequests();
    clearOnAir();
    if (playlistModel_->onAirItemId() != 0) {
      return macroOperationError(error, QStringLiteral("ON AIR could not switch OFF AIR."));
    }
  } else {
    const auto *media = onAirStateMachine_.preparedMedia();
    const auto item = media ? playlistModel_->itemState(media->itemId) : std::nullopt;
    if (!item || item->sourceType != PlaylistSourceType::File ||
        (item->mediaType != PlaylistMediaType::Video &&
         item->mediaType != PlaylistMediaType::Audio &&
         item->mediaType != PlaylistMediaType::StillImage)) {
      return macroOperationError(error, QStringLiteral("Macro transport requires a supported file ON AIR."));
    }
    if (operation == QStringLiteral("play")) {
      playOnAir();
      if (!programIsPlaying()) {
        // This synchronous operation cannot promise completion of a deferred
        // still-frame restore. Do not leave a later Play queued after failure.
        onAirTimedStillRestorePending_ = false;
        return macroOperationError(error, QStringLiteral("ON AIR playback did not start."));
      }
    } else if (operation == QStringLiteral("pause")) {
      pauseOnAir();
      if (programIsPlaying()) {
        return macroOperationError(error, QStringLiteral("ON AIR did not pause."));
      }
    } else {
      return macroOperationError(error, QStringLiteral("Unknown macro transport operation."));
    }
  }
  if (error) error->clear();
  return true;
}

bool ProgramPlayoutController::requestMacroTransport(
    quint64 requestId, const QString &operation, QString *error) {
  if (requestId == 0 || macroRequest_ || macroTransportRequest_) {
    return macroOperationError(error, QStringLiteral("A macro operation is already pending, or its ID is invalid."));
  }
  if (operation != QStringLiteral("play")) {
    if (!executeMacroTransport(operation, error)) return false;
    emit macroRequestFinished(requestId, true, {});
    return true;
  }
  if (shutdown_ || !playlistModel_ || !isAvailable()) {
    return macroOperationError(error, QStringLiteral("ON AIR is unavailable."));
  }
  const auto *media = onAirStateMachine_.preparedMedia();
  const auto item = media ? playlistModel_->itemState(media->itemId) : std::nullopt;
  if (!item || item->sourceType != PlaylistSourceType::File ||
      (item->mediaType != PlaylistMediaType::Video &&
       item->mediaType != PlaylistMediaType::Audio &&
       item->mediaType != PlaylistMediaType::StillImage)) {
    return macroOperationError(error, QStringLiteral("Macro transport requires a supported file ON AIR."));
  }
  macroTransportRequest_ = MacroTransportRequest{requestId, item->id};
  playOnAir();
  updateMacroTransportRequest();
  if (error) error->clear();
  return true;
}

void ProgramPlayoutController::finishMacroTransportRequest(
    bool success, const QString &detail) {
  if (!macroTransportRequest_) return;
  const quint64 requestId = macroTransportRequest_->requestId;
  macroTransportRequest_.reset();
  if (!success) onAirTimedStillRestorePending_ = false;
  emit macroRequestFinished(requestId, success, detail);
}

void ProgramPlayoutController::updateMacroTransportRequest() {
  if (!macroTransportRequest_) return;
  if (!playlistModel_ || playlistModel_->onAirItemId() != macroTransportRequest_->itemId) {
    finishMacroTransportRequest(false, QStringLiteral("The ON AIR clip changed while macro playback was starting."));
  } else if (programIsPlaying()) {
    finishMacroTransportRequest(true);
  } else if (!onAirTimedStillRestorePending_) {
    finishMacroTransportRequest(false, QStringLiteral("ON AIR playback did not start."));
  }
}

bool ProgramPlayoutController::setMacroPlaybackRate(double rate, QString *error) {
  const auto *media = onAirStateMachine_.preparedMedia();
  const auto item = media && playlistModel_ ? playlistModel_->itemState(media->itemId)
                                           : std::nullopt;
  if (shutdown_ || !item || item->sourceType != PlaylistSourceType::File ||
      (item->mediaType != PlaylistMediaType::Video && item->mediaType != PlaylistMediaType::Audio) ||
      (rate != 0.5 && rate != 0.75 && rate != 1.0 && rate != 1.25 &&
       rate != 1.5 && rate != 2.0 && rate != 3.0)) {
    return macroOperationError(error, QStringLiteral("The macro playback rate or current media is unsupported."));
  }
  setPlaybackRate(rate);
  if (!qFuzzyCompare(playbackRate_, rate)) {
    return macroOperationError(error, QStringLiteral("The macro playback rate was not applied."));
  }
  if (error) error->clear();
  return true;
}

void ProgramPlayoutController::clearOnAir() {
  failMacroReservation(QStringLiteral("OFF AIR released the macro standby reservation."));
  const quint64 previousOnAirItemId =
      playlistModel_ ? playlistModel_->onAirItemId() : 0;
  const DualDeckPlayer::ClearMediaResult result = player_.clearMedia();
  if (result != DualDeckPlayer::ClearMediaResult::Cleared) {
    showWarning(QStringLiteral(
        "Failed to switch OFF AIR. The playback state was not changed."));
    return;
  }
  resetFtb();
  resetItemFadeState();
  onAirTimedStillRestorePending_ = false;
  onAirTimedStillClock_.reset();
  onAirTimedStillCompletionDue_ = false;
  pendingSeekMs_.reset();
  seekLockMs_.reset();
  seekLockTicks_ = 0;
  pendingCue_.reset();
  cueReplacementPending_ = false;
  cue_.reset();
  pendingTakeItemId_.reset();
  setPendingDirectTake(std::nullopt);
  cueStartOverride_.reset();
  resetNextTransitionState();
  onAirStateMachine_.reset();
  lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
  if (programPanel_) {
    programPanel_->setTimelineDuration(-1);
    programPanel_->setTimelinePosition(0);
    programPanel_->clearRangeMarkers();
    programPanel_->setRemainingTime(0);
    programPanel_->setItemFaderValue(0);
    programPanel_->setItemDelayFrames(0);
    programPanel_->clearFile();
    programPanel_->clearEndMode();
    programPanel_->setPlaybackRate(1.0);
    programPanel_->setPlaybackRateControlsEnabled(false);
    programPanel_->setPlaybackState(false, false);
    programPanel_->monitorWindow()->repaint();
  }
  if (playlistModel_) {
    playlistModel_->clearCueItem();
    playlistModel_->clearOnAirItem();
  }
  if (previousOnAirItemId != 0) {
    emit onAirChanged(false);
  }
  audioController_.setActive(false);
  playbackRate_ = 1.0;
  if (videoWindow_) {
    videoWindow_->repaint();
  }
  selectNextItemAfterOnAir(previousOnAirItemId);
  scheduleSelectedItemCue();
}

void ProgramPlayoutController::setPendingDirectTake(std::optional<quint64> itemId) {
  if (pendingDirectTakeItemId_ == itemId) return;
  pendingDirectTakeItemId_ = itemId;
  emit libraryStateChanged();
}

bool ProgramPlayoutController::libraryItemOnAir() const {
  if (!playlistModel_) return false;
  const auto item = playlistModel_->itemState(playlistModel_->onAirItemId());
  return item && playlistModel_->isLibraryPlaylist(item->playlistNumber);
}

bool ProgramPlayoutController::startDirectTake(quint64 itemId) {
  (void)runBeforeOnAirHook(itemId);
  const auto item = playlistModel_->itemState(itemId);
  if (!item) return false;
  if (nextTransition_.itemId) cancelNextTransition(false);
  pendingTakeItemId_.reset();
  const CueRequest request = cueRequestFor(*item);
  const bool forceRecue = cueStartOverride_.has_value();
  if (!forceRecue && cue_ && *cue_ == request && !cueReplacementPending_
      && player_.cueStatus() == DualDeckPlayer::CueStatus::Ready) {
    const bool taken = takeCueOnAir(*item);
    if (taken) scheduleSelectedItemCue();
    return taken;
  }
  if (forceRecue && cue_ && *cue_ == request) {
    // The row is already prepared from its IN point: prepare it again from
    // the interrupted position.
    const auto override = cueStartOverride_;
    scheduleCueRequest(std::nullopt);
    cueStartOverride_ = override;
  }
  scheduleCueRequest(request, true);
  setPendingDirectTake(itemId);
  updateCueUi();
  return true;
}

bool ProgramPlayoutController::takeLibraryItem(quint64 itemId) {
  interruptMacroReservation(QStringLiteral("MAL TAKE replaced the macro standby reservation."));
  if (shutdown_ || !playlistModel_ || !programPanel_ || !isAvailable()) return false;
  const auto item = playlistModel_->itemState(itemId);
  if (!item || !playlistModel_->isLibraryPlaylist(item->playlistNumber)) return false;
  if (item->filePath.isEmpty() || playlistModel_->itemConversionInProgress(itemId)
      || playlistModel_->itemMediaOffline(itemId)) {
    showWarning(QStringLiteral("The MAL item is not available.\n") + item->filePath);
    return false;
  }
  if (itemId == playlistModel_->onAirItemId()) return false;
  // Remember the interrupted playlist row (kept while MAL items replace
  // each other).
  if (!libraryItemOnAir()) {
    libraryReturn_.reset();
    if (const auto onAir = playlistModel_->itemState(playlistModel_->onAirItemId());
        onAir && onAir->sourceType == PlaylistSourceType::File) {
      libraryReturn_ = LibraryReturn{onAir->id, std::max<qint64>(0, player_.positionMs())};
    }
  }
  qInfo().noquote() << QStringLiteral("MAL TAKE item=%1 return=%2@%3")
      .arg(itemId).arg(libraryReturn_ ? libraryReturn_->itemId : 0)
      .arg(libraryReturn_ ? libraryReturn_->positionMs : -1);
  cueStartOverride_.reset();
  const bool started = startDirectTake(itemId);
  emit libraryStateChanged();
  return started;
}

bool ProgramPlayoutController::returnFromLibrary() {
  if (shutdown_ || !playlistModel_ || !libraryItemOnAir()) return false;
  const auto target = libraryReturn_;
  libraryReturn_.reset();
  qInfo().noquote() << QStringLiteral("MAL RETURN item=%1@%2")
      .arg(target ? target->itemId : 0).arg(target ? target->positionMs : -1);
  if (!target || !playlistModel_->itemState(target->itemId)
      || playlistModel_->itemMediaOffline(target->itemId)) {
    clearOnAir();
    emit libraryStateChanged();
    return true;
  }
  cueStartOverride_ = *target;
  const bool started = startDirectTake(target->itemId);
  emit libraryStateChanged();
  return started;
}

void ProgramPlayoutController::takeSelectedPlaylistItemOnAir() {
  interruptMacroReservation(QStringLiteral("Manual ON AIR replaced the macro standby reservation."));
  if (!playlistPanel_ || !playlistModel_) {
    return;
  }
  auto selected = playlistPanel_->selectedItemState();
  if (!selected || selected->id == 0 || selected->filePath.isEmpty()) {
    showWarning(QStringLiteral("Select a clip to take ON AIR."));
    return;
  }
  // VidDeck 1.23.1: the operator's ON AIR wins over a pending NEXT STANDBY.
  // Its delayed automatic selection (up to 5 s after the previous TAKE)
  // otherwise moved the selection while this TAKE waited for its CUE, which
  // silently cancelled the TAKE. A successful TAKE starts NEXT STANDBY again.
  nextStandbyTimer_.stop();
  // EDIT applies its unsaved settings first; take the clip as saved now.
  if (runBeforeOnAirHook(selected->id)) {
    selected = playlistPanel_->selectedItemState();
    if (!selected || selected->id == 0 || selected->filePath.isEmpty()) return;
  }
  if (!playlistPanel_->allowItemAction(selected->id,
                                       PlaylistItemAction::OnAir)) {
    pendingTakeItemId_.reset();
    return;
  }
  if (!allowSameItemOnAirRetake_ &&
      selected->id == playlistModel_->onAirItemId()) {
    pendingTakeItemId_.reset();
    return;
  }
  if (nextTransition_.itemId) {
    cancelNextTransition(false);
  }
  const CueRequest request = cueRequestFor(*selected);
  if (!cue_ || *cue_ != request ||
      player_.cueStatus() == DualDeckPlayer::CueStatus::Error) {
    if (cue_ && *cue_ == request && request.sourceType == PlaylistSourceType::File
        && player_.cueStatus() == DualDeckPlayer::CueStatus::Error) {
      scheduleCueRequest(request, true);
    } else {
      scheduleSelectedItemCue();
    }
  }
  if (!cue_ || *cue_ != request) {
    if (cueReplacementPending_ && pendingCue_ && *pendingCue_ == request) {
      pendingTakeItemId_ = selected->id;
      return;
    }
    pendingTakeItemId_.reset();
    return;
  }
  const DualDeckPlayer::CueStatus status = player_.cueStatus();
  if (status == DualDeckPlayer::CueStatus::Ready) {
    takeCueOnAir(*selected);
    return;
  }
  if (status == DualDeckPlayer::CueStatus::Error) {
    pendingTakeItemId_.reset();
    showWarning(player_.cueErrorDetail());
    return;
  }
  pendingTakeItemId_ = selected->id;
}

bool ProgramPlayoutController::selectedItemCueReady() {
  if (!playlistPanel_ || !cue_) return false;
  const auto selected = playlistPanel_->selectedItemState();
  if (!selected || selected->id == 0) return false;
  return *cue_ == cueRequestFor(*selected) &&
         player_.cueStatus() == DualDeckPlayer::CueStatus::Ready;
}

bool ProgramPlayoutController::takeCueOnAir(const PlaylistItemState &item) {
  return takeCueOnAir(
      item, playlistPanel_ && playlistPanel_->crossfadeEnabled(),
      playlistPanel_ ? playlistPanel_->crossfadeDurationMs()
                     : kDefaultItemFadeDurationMs);
}

bool ProgramPlayoutController::takeCueOnAir(const PlaylistItemState &item,
                                            bool crossfade,
                                            qint64 crossfadeDurationMs) {
  if (!programPanel_ || !playlistModel_) {
    return false;
  }
  const CueRequest request = cueRequestFor(item);
  if (!cue_ || *cue_ != request) {
    showWarning(
        QStringLiteral("Could not take the selected clip ON AIR."));
    pendingTakeItemId_.reset();
    return false;
  }
  const quint64 outgoingItemId = playlistModel_->onAirItemId();
  const qreal outgoingHighlightOpacity = std::clamp(
      itemFadeInProgress_ * itemFadeOutProgress_, 0.0, 1.0);
  const qreal initialFadeProgress = item.settings.fadeInEnabled ? 0.0 : 1.0;
  if (ftbAudioReleaseTimer_.isActive()) {
    ftbAudioReleaseTimer_.stop();
    player_.setFtbAudioCoverage(ftbCoverage_);
  }
  player_.setCueDelayFrames(item.settings.nominalAudioDelayFrames);
  player_.setCueChannelTrims(vtrpon::audioGainsText(
      vtrpon::itemChannelGains(item.settings.channelTrimTenthsDb, item.settings.audioChannelMask)));
  DualDeckPlayer::TakeCueFailure takeFailure;
  if (!player_.takeCue(crossfade,
                       static_cast<float>(initialFadeProgress), &takeFailure)) {
    if (takeFailure == DualDeckPlayer::TakeCueFailure::AudioOutputUnavailable) {
      if (userInfoCenter_) {
        userInfoCenter_->showAudioOutputWarning(
            vtrpon::LocalizedText("program.warning.audio_output_unavailable"));
      }
    } else if (takeFailure == DualDeckPlayer::TakeCueFailure::AudioOutputChanging) {
      showWarning(vtrpon::uiText("program.warning.audio_output_changing"));
    } else {
      showWarning(QStringLiteral("Could not take the selected clip ON AIR."));
    }
    pendingTakeItemId_.reset();
    return false;
  }
  if (!onAirStateMachine_.prepare(item.id)) {
    if (player_.crossfadeActive()) {
      (void)player_.setCrossfadeProgress(1.0F);
    }
    const QString detail =
        QStringLiteral("Could not retrieve the playlist clip to take ON AIR.");
    setFault(detail);
    showWarning(detail);
    pendingTakeItemId_.reset();
    return false;
  }

  const auto startMode = onAirStateMachine_.start();
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (!startMode || !onAirMedia) {
    if (player_.crossfadeActive()) {
      (void)player_.setCrossfadeProgress(1.0F);
    }
    onAirStateMachine_.fail();
    const QString detail =
        QStringLiteral("Could not retrieve the latest clip information when ON AIR started.");
    setFault(detail);
    showWarning(detail);
    return false;
  }
  onAirTimedStillRestorePending_ = false;
  onAirTimedStillClock_.configure(
      item.settings.inPointMs, timedStillEndPosition(item),
      *startMode == PlaylistStartMode::Play);
  onAirTimedStillElapsedTimer_.restart();
  onAirTimedStillCompletionDue_ = false;

  programPanel_->setItemFaderValue(item.settings.nominalVolumeTenthsDb);
  programPanel_->setItemDelayFrames(item.settings.nominalAudioDelayFrames);
  onAirItemAudio_ = OnAirItemAudio{item.settings.nominalVolumeTenthsDb,
                                    item.settings.nominalAudioDelayFrames};
  const QFileInfo fileInfo(onAirMedia->filePath);
  programPanel_->setFile(fileInfo.fileName(), fileInfo.absoluteFilePath());
  playbackRate_ = 1.0;
  programPanel_->setPlaybackRate(playbackRate_);
  programPanel_->setPlaybackRateControlsEnabled(
      item.sourceType == PlaylistSourceType::File &&
      (item.mediaType == PlaylistMediaType::Video ||
       item.mediaType == PlaylistMediaType::Audio ||
       item.mediaType == PlaylistMediaType::Unknown));
  const qint64 duration = programDurationMs();
  programPanel_->setTimelineDuration(duration);
  programPanel_->setTimelinePosition(onAirMedia->inPointMs);
  programPanel_->setRangeMarkers(onAirMedia->inPointMs,
                                  onAirMedia->outPointMs);
  programPanel_->setRemainingTime(onAirMedia->outPointMs
                                      ? *onAirMedia->outPointMs -
                                            onAirMedia->inPointMs
                                      : 0);
  pendingCue_.reset();
  cueReplacementPending_ = false;
  cue_.reset();
  pendingTakeItemId_.reset();
  lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
  playlistModel_->clearCueItem();
  playlistModel_->setOnAirItemId(item.id);
  emit onAirChanged(true);
  refreshOnAirEndModePresentation();
  crossfadeOutgoingItemId_ =
      player_.crossfadeActive() && outgoingItemId != item.id
          ? outgoingItemId
          : 0;
  crossfadeProgress_ = crossfadeOutgoingItemId_ != 0 ? 0.0 : 1.0;
  crossfadeOutgoingStartOpacity_ = crossfadeOutgoingItemId_ != 0
                                       ? outgoingHighlightOpacity
                                       : 0.0;
  itemFadeInProgress_ = initialFadeProgress;
  itemFadeOutProgress_ = 1.0;
  itemFadeOutStarted_ = false;
  applyItemFadeProgress();
  bool playbackStarted = true;
  if (onAirTimedStillClock_.active()) {
    audioController_.setActive(false);
    clearFault();
  } else if (*startMode == PlaylistStartMode::Play) {
    if (!player_.play()) {
      playbackStarted = false;
      if (player_.crossfadeActive()) {
        (void)player_.setCrossfadeProgress(1.0F);
      }
      finishOnAirHighlightCrossfade();
      onAirStateMachine_.fail();
      const QString detail =
          QStringLiteral("The clip was taken ON AIR, but Start Mode \"Play\" could not be started.");
      audioController_.setActive(false);
      setFault(detail);
      showWarning(detail);
    } else {
      audioController_.setActive(player_.currentSourceHasAudio());
      clearFault();
    }
  } else {
    audioController_.setActive(false);
    clearFault();
  }
  if (playbackStarted) {
    startCrossfade(crossfadeDurationMs);
    startItemFadeIn(item.settings);
  }
  programPanel_->setPlaybackState(true, programIsPlaying());
  // VidDeck 1.25: an OUT 1 clip that starts later in its MULTI row goes to
  // black right away (not at the next UI tick).
  (void)updateRowExtension(onAirMedia, onAirMedia->inPointMs, playbackEnd(duration));
  resetNextTransitionState();
  // VidDeck NEXT STANDBY: once the new ON AIR item plays steadily, select
  // the next row so it is prepared as the standby (the wait adapts to the
  // media; see checkNextStandbyReady).
  selectNextItemAfterOnAir(item.id, true);
  return true;
}

void ProgramPlayoutController::startCrossfade(qint64 durationMs) {
  if (!player_.crossfadeActive()) {
    return;
  }
  crossfadeAnimation_.stop();
  crossfadeAnimation_.setDuration(static_cast<int>(std::clamp<qint64>(
      durationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs)));
  crossfadeAnimation_.setStartValue(0.0F);
  crossfadeAnimation_.setEndValue(1.0F);
  crossfadeAnimation_.start();
}

void ProgramPlayoutController::startItemFadeIn(
    const PlaylistItemSettings &settings) {
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  itemFadeOutProgress_ = 1.0;
  itemFadeOutStarted_ = false;
  if (!settings.fadeInEnabled) {
    itemFadeInProgress_ = 1.0;
    applyItemFadeProgress();
    return;
  }
  itemFadeInProgress_ = 0.0;
  applyItemFadeProgress();
  itemFadeInAnimation_.setDuration(static_cast<int>(std::clamp<qint64>(
      settings.fadeInDurationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs)));
  itemFadeInAnimation_.setStartValue(0.0);
  itemFadeInAnimation_.setEndValue(1.0);
  itemFadeInAnimation_.start();
}

void ProgramPlayoutController::maybeStartItemFadeOut(qint64 positionMs,
                                                      qint64 endPositionMs) {
  if (itemFadeOutStarted_ || positionMs < 0 || endPositionMs < positionMs ||
      !programIsPlaying() || !playlistModel_) {
    return;
  }
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (!onAirMedia) {
    return;
  }
  const auto state = playlistModel_->itemState(onAirMedia->itemId);
  if (!state || !state->settings.fadeOutEnabled) {
    return;
  }
  // A loop boundary is a deck handoff, not a fade through the background.
  if (usesAlternatingRepeat()) {
    return;
  }
  const qint64 configuredDuration = std::clamp<qint64>(
      state->settings.fadeOutDurationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs);
  const qint64 remainingMs = endPositionMs - positionMs;
  if (remainingMs > configuredDuration) {
    return;
  }
  itemFadeOutStarted_ = true;
  itemFadeOutAnimation_.stop();
  itemFadeOutProgress_ = 1.0;
  applyItemFadeProgress();
  itemFadeOutAnimation_.setDuration(
      static_cast<int>((std::max)(qint64{1}, remainingMs)));
  itemFadeOutAnimation_.setStartValue(1.0);
  itemFadeOutAnimation_.setEndValue(0.0);
  itemFadeOutAnimation_.start();
}

void ProgramPlayoutController::finishItemFadeForEnd(bool fadeOutEnabled) {
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  itemFadeInProgress_ = 1.0;
  itemFadeOutProgress_ = fadeOutEnabled ? 0.0 : 1.0;
  itemFadeOutStarted_ = fadeOutEnabled;
  applyItemFadeProgress();
}

void ProgramPlayoutController::revealItemAfterRepeat() {
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  itemFadeInProgress_ = 1.0;
  itemFadeOutProgress_ = 1.0;
  itemFadeOutStarted_ = false;
  applyItemFadeProgress();
}

void ProgramPlayoutController::applyItemFadeProgress() {
  const qreal progress =
      std::clamp(itemFadeInProgress_ * itemFadeOutProgress_, 0.0, 1.0);
  (void)player_.setItemVideoFadeProgress(static_cast<float>(progress));
  if (programPanel_) {
    programPanel_->setItemFadeProgress(progress);
  }
  applyOnAirHighlightProgress(progress);
}

void ProgramPlayoutController::applyOnAirHighlightProgress(qreal itemProgress) {
  if (!playlistPanel_ || !playlistModel_) {
    return;
  }
  const quint64 incomingItemId = playlistModel_->onAirItemId();
  if (crossfadeOutgoingItemId_ != 0) {
    playlistPanel_->setOnAirHighlightOpacity(
        crossfadeOutgoingItemId_, crossfadeOutgoingStartOpacity_
                                      * (1.0 - crossfadeProgress_));
    itemProgress *= crossfadeProgress_;
  }
  playlistPanel_->setOnAirHighlightOpacity(incomingItemId, itemProgress);
}

void ProgramPlayoutController::finishOnAirHighlightCrossfade() {
  if (playlistPanel_ && crossfadeOutgoingItemId_ != 0) {
    playlistPanel_->setOnAirHighlightOpacity(crossfadeOutgoingItemId_, 0.0);
  }
  crossfadeOutgoingItemId_ = 0;
  crossfadeProgress_ = 1.0;
  crossfadeOutgoingStartOpacity_ = 0.0;
  applyOnAirHighlightProgress(std::clamp(
      itemFadeInProgress_ * itemFadeOutProgress_, 0.0, 1.0));
}

void ProgramPlayoutController::resetItemFadeState() {
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  itemFadeInProgress_ = 1.0;
  itemFadeOutProgress_ = 1.0;
  itemFadeOutStarted_ = false;
}

void ProgramPlayoutController::scheduleSelectedItemCue() {
  if (!playlistPanel_ || !playlistModel_) {
    return;
  }
  if (nextTransition_.itemId || macroCueOwner_) {
    return;
  }
  const auto selected = playlistPanel_->selectedItemState();
  const std::optional<CueRequest> requestedCue =
      selected && !playlistModel_->itemConversionInProgress(selected->id) &&
              !playlistModel_->itemMediaOffline(selected->id) &&
              (allowSameItemOnAirRetake_ ||
               selected->id != playlistModel_->onAirItemId())
          ? std::optional<CueRequest>{cueRequestFor(*selected)}
          : std::nullopt;
  scheduleCueRequest(requestedCue);
}

void ProgramPlayoutController::scheduleCueRequest(
    std::optional<CueRequest> requestedCue, bool retryFailed) {
  if (!playlistModel_) {
    return;
  }
  if (macroCueOwner_ && requestedCue != macroCueOwner_) {
    interruptMacroReservation(QStringLiteral("The macro standby reservation was replaced."));
  }
  if (requestedCue && cue_ && *requestedCue == *cue_ &&
      !(retryFailed &&
        player_.cueStatus() == DualDeckPlayer::CueStatus::Error)) {
    pendingCue_.reset();
    if (cueReplacementPending_) {
      lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
    }
    cueReplacementPending_ = false;
    if (pendingTakeItemId_ && *pendingTakeItemId_ != requestedCue->itemId) {
      pendingTakeItemId_.reset();
    }
    return;
  }
  pendingCue_ = requestedCue;
  if (pendingTakeItemId_ &&
      (!pendingCue_ || *pendingTakeItemId_ != pendingCue_->itemId)) {
    pendingTakeItemId_.reset();
  }
  if (pendingDirectTakeItemId_ &&
      (!pendingCue_ || *pendingDirectTakeItemId_ != pendingCue_->itemId)) {
    setPendingDirectTake(std::nullopt);
  }
  if (cueStartOverride_ && (!pendingCue_ || cueStartOverride_->itemId != pendingCue_->itemId)) {
    cueStartOverride_.reset();
  }
  cueReplacementPending_ = true;
  if (cueReplacementMustWait()) {
    if (pendingCue_) {
      playlistModel_->setCueItemState(pendingCue_->itemId,
                                      PlaylistCueState::Pending);
    } else {
      playlistModel_->clearCueItem();
    }
    return;
  }
  applyPendingCue();
}

bool ProgramPlayoutController::cueReplacementMustWait() {
  // Loading/failed File graphs are isolated and replaced by clearCue(), never
  // rapidly NULL/reused. A crossfade still owns both physical deck layers.
  return player_.crossfadeActive();
}

void ProgramPlayoutController::applyPendingCue() {
  cueReplacementPending_ = false;
  if (!player_.clearCue()) {
    // VidDeck 1.23.1: every CUE replacement retires the standby deck's graph
    // and stops it on a worker; a deck refuses a new graph while several are
    // still stopping. A quick scroll through many clips hit that, and the
    // request was dropped: the selected clip stayed unprepared, and an
    // automatic NEXT/GOTO waited at the clip end without a warning. Retry on
    // the next UI ticks (about 5 s) before reporting the failure.
    constexpr int kCueClearRetryTicks = 50;
    if (pendingCue_ && cueClearRetryTicks_ < kCueClearRetryTicks) {
      ++cueClearRetryTicks_;
      cueReplacementPending_ = true;
      playlistModel_->setCueItemState(pendingCue_->itemId,
                                      PlaylistCueState::Pending);
      return;
    }
    cueClearRetryTicks_ = 0;
    pendingTakeItemId_.reset();
    lastCueStatus_ = DualDeckPlayer::CueStatus::Error;
    // Report it on the clip that was requested (an automatic transition
    // checks that clip's CUE state), else on the clip that is still held.
    const quint64 failedItemId = pendingCue_ ? pendingCue_->itemId
                                 : cue_      ? cue_->itemId
                                             : 0;
    if (failedItemId != 0) {
      playlistModel_->setCueItemState(failedItemId, PlaylistCueState::Error,
                                      player_.cueErrorDetail());
    }
    return;
  }
  cueClearRetryTicks_ = 0;
  cue_.reset();
  lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
  if (!pendingCue_ ||
      (!allowSameItemOnAirRetake_ &&
       pendingCue_->itemId == playlistModel_->onAirItemId() &&
       !ownsAutomaticTransitionCue(*pendingCue_))) {
    pendingCue_.reset();
    playlistModel_->clearCueItem();
    return;
  }
  playlistModel_->setCueItemState(pendingCue_->itemId,
                                  PlaylistCueState::Pending);
  beginPendingCue();
}

void ProgramPlayoutController::beginPendingCue() {
  if (!pendingCue_ || !playlistModel_) {
    return;
  }
  if (pendingCue_->sourceType == PlaylistSourceType::File &&
      playlistModel_->itemMediaOffline(pendingCue_->itemId)) {
    pendingTakeItemId_.reset();
    playlistModel_->setCueItemState(
        pendingCue_->itemId, PlaylistCueState::Error,
        QStringLiteral("The registered file could not be found.\n") +
            pendingCue_->path);
    return;
  }
  DualDeckPlayer::DeckSource source{
      DualDeckPlayer::DeckSource::Type::File,
      pendingCue_->path,
      pendingCue_->inPointMs,
      pendingCue_->outPointMs.value_or(-1),
      pendingCue_->playbackRate,
  };
  if (cueStartOverride_ && cueStartOverride_->itemId == pendingCue_->itemId) {
    const qint64 end = pendingCue_->outPointMs.value_or(-1);
    const qint64 resume = cueStartOverride_->positionMs;
    if (resume > source.inPointMs && (end < 0 || resume < end - 200)) source.inPointMs = resume;
  }
  cueStartOverride_.reset();
  switch (pendingCue_->aspectMode) {
  case PlaylistAspectMode::Fit:
    source.aspectMode = DualDeckPlayer::DeckSource::AspectMode::Fit;
    break;
  case PlaylistAspectMode::Stretch:
    source.aspectMode = DualDeckPlayer::DeckSource::AspectMode::Stretch;
    break;
  case PlaylistAspectMode::Fill:
    source.aspectMode = DualDeckPlayer::DeckSource::AspectMode::Fill;
    break;
  }
  const bool cueSucceeded = player_.cue(source);
  if (!cueSucceeded) {
    pendingTakeItemId_.reset();
    playlistModel_->setCueItemState(
        pendingCue_->itemId, PlaylistCueState::Error, player_.cueErrorDetail());
    return;
  }
  cue_ = pendingCue_;
  lastCueStatus_ = DualDeckPlayer::CueStatus::Loading;
  playlistModel_->setCueItemState(cue_->itemId, PlaylistCueState::Loading);
}

void ProgramPlayoutController::updateCueUi() {
  if (cueReplacementPending_) {
    if (cueReplacementMustWait()) {
      return;
    }
    applyPendingCue();
  }
  if (!cue_ || !playlistModel_) {
    updateMacroRequest();
    return;
  }
  const DualDeckPlayer::CueStatus status = player_.cueStatus();
  if (status == lastCueStatus_) {
    updateMacroRequest();
    return;
  }
  lastCueStatus_ = status;
  if (status == DualDeckPlayer::CueStatus::Ready) {
    playlistModel_->setCueItemState(cue_->itemId, PlaylistCueState::Ready);
    if (nextTransition_.due && nextTransition_.itemId &&
        *nextTransition_.itemId == cue_->itemId) {
      (void)takePreparedNextItem();
      return;
    }
    if (macroRequest_) {
      updateMacroRequest();
      return;
    }
    if (pendingDirectTakeItemId_ && *pendingDirectTakeItemId_ == cue_->itemId) {
      const auto item = playlistModel_->itemState(cue_->itemId);
      setPendingDirectTake(std::nullopt);
      if (item && cueRequestFor(*item) == *cue_ && takeCueOnAir(*item)) {
        // Prepare the selected playlist row again for the next TAKE.
        scheduleSelectedItemCue();
        emit libraryStateChanged();
      }
      return;
    }
    const auto selected =
        playlistPanel_ ? playlistPanel_->selectedItemState() : std::nullopt;
    const CueRequest selectedRequest =
        selected ? cueRequestFor(*selected) : CueRequest{};
    if (pendingTakeItemId_ && *pendingTakeItemId_ == cue_->itemId && selected &&
        selectedRequest == *cue_) {
      takeCueOnAir(*selected);
    }
  } else if (status == DualDeckPlayer::CueStatus::Error) {
    const auto failedId = cue_->itemId;
    if (player_.cueMediaOffline()) playlistModel_->setFileMediaOffline(failedId);
    if (!cue_ || cue_->itemId != failedId) return; // Availability observers can replace a reservation.
    playlistModel_->setCueItemState(cue_->itemId, PlaylistCueState::Error,
                                    player_.cueErrorDetail());
    pendingTakeItemId_.reset();
    if (pendingDirectTakeItemId_ && *pendingDirectTakeItemId_ == cue_->itemId) {
      setPendingDirectTake(std::nullopt);
      showWarning(player_.cueErrorDetail());
    }
    if (nextTransition_.due && nextTransition_.itemId &&
        *nextTransition_.itemId == cue_->itemId) {
      (void)takePreparedNextItem();
      return;
    }
  } else if (status == DualDeckPlayer::CueStatus::Loading) {
    playlistModel_->setCueItemState(cue_->itemId, PlaylistCueState::Loading);
  }
  updateMacroRequest();
}

void ProgramPlayoutController::maybePrepareNextItem(qint64 positionMs,
                                                     qint64 endPositionMs) {
  maybePrepareNextItem(PlayoutTarget::Program, positionMs, endPositionMs);
}

void ProgramPlayoutController::maybePrepareNextDskItem(
    qint64 positionMs, qint64 endPositionMs) {
  maybePrepareNextItem(PlayoutTarget::Dsk, positionMs, endPositionMs);
}

bool ProgramPlayoutController::maybePrepareNextItem(
    PlayoutTarget target, qint64 positionMs, qint64 endPositionMs) {
  const bool dsk = target == PlayoutTarget::Dsk;
  auto &transition = dsk ? nextDskTransition_ : nextTransition_;
  const auto &stateMachine = dsk ? dskStateMachine_ : onAirStateMachine_;
  const bool repeat = !dsk && usesAlternatingRepeat();
  if (!playlistModel_ ||
      (!repeat && !transition.due && (positionMs < 0 || endPositionMs < positionMs)) ||
      (dsk && (player_.dskCrossfadeActive() ||
               player_.dskCueStatus() == DualDeckPlayer::DskStatus::Loading))) {
    // Keep both DSK decks intact through crossfade/preroll. The caller must
    // not TAKE until this refresh can validate the latest target and request.
    return false;
  }
  const auto *current = stateMachine.preparedMedia();
  const auto currentItem = current ? playlistModel_->itemState(current->itemId)
                                   : std::nullopt;
  auto mode = stateMachine.endModeForCurrentIteration();
  if (!mode && transition.due) {
    mode = transition.mode;
  }
  if (!currentItem || !mode ||
      (*mode != PlaylistEndMode::Next && *mode != PlaylistEndMode::Goto && !repeat)) {
    if (transition.itemId || transition.preparationAttempted || transition.due) {
      cancelNextTransition(!dsk, target);
    }
    return false;
  }
  // An explicit ON AIR request owns the spare deck until that request settles.
  if (!dsk && pendingTakeItemId_) {
    return false;
  }

  const quint64 excludedItemId = dsk ? playlistModel_->onAirItemId()
                                     : playlistModel_->dskItemId();
  auto candidate = repeat ? currentItem : playlistModel_->itemState(
      playlistModel_->endTargetItemIdForPlayout(
          current->itemId, *mode, excludedItemId));
  // DSK accepts File sources only. NEXT can skip unsupported sources;
  // an explicit GOTO never silently selects a different destination.
  if (dsk && *mode == PlaylistEndMode::Next) {
    const int limit = playlistModel_->itemCount(currentItem->playlistNumber);
    for (int attempt = 0; attempt < limit && candidate &&
         candidate->sourceType != PlaylistSourceType::File; ++attempt) {
      candidate = playlistModel_->itemState(
          playlistModel_->nextItemIdForPlayout(candidate->id, excludedItemId));
    }
  }
  if (candidate &&
      (candidate->filePath.isEmpty() ||
       (dsk && candidate->sourceType != PlaylistSourceType::File))) {
    candidate.reset();
  }
  std::optional<CueRequest> request = candidate
      ? std::optional<CueRequest>{dsk ? dskRequestFor(*candidate)
                                      : cueRequestFor(*candidate)}
      : std::nullopt;
  if (repeat && request) {
    request->playbackRate = onAirTimedStillClock_.active() ? 1.0 : playbackRate_;
  }
  if (transition.preparationAttempted && transition.mode == mode &&
      transition.request == request) {
    return true;
  }
  if (transition.preparationAttempted) {
    // Replacing stale preparation must not lose a transition already waiting
    // at the outgoing item's end (including after Repeat -> NEXT/GOTO).
    const bool wasDue = transition.due;
    const bool wasPaused = transition.paused;
    cancelNextTransition(false, target);
    transition.due = wasDue;
    transition.paused = wasPaused;
  }
  transition.mode = mode;
  if (!repeat && !transition.due && endPositionMs - positionMs > kNextPreloadLeadMs) {
    return false;
  }
  // VidDeck 1.16.1: the clip open in EDIT is about to go ON AIR by NEXT /
  // GOTO. EDIT applies its unsaved settings and releases it; the next
  // refresh (one tick later) prepares it with the saved settings.
  if (!dsk && !repeat && candidate && runBeforeOnAirHook(candidate->id)) {
    return false;
  }
  transition.request = request;
  transition.itemId = candidate ? std::optional<quint64>{candidate->id}
                                : std::nullopt;
  transition.preparationAttempted = true;
  if (!candidate) {
    return false;
  }
  if (dsk) {
    (void)cuePlaylistItemToDsk(*candidate, false);
  } else {
    failMacroReservation(QStringLiteral("Automatic NEXT/GOTO/REPEAT preparation has priority over the macro standby reservation."));
    scheduleCueRequest(request);
  }
  return true;
}

std::optional<PlaylistItemState>
ProgramPlayoutController::preparedNextItem(PlayoutTarget target) const {
  const bool dsk = target == PlayoutTarget::Dsk;
  const auto &transition = dsk ? nextDskTransition_ : nextTransition_;
  const auto &cue = dsk ? dskCue_ : cue_;
  if (!playlistModel_ || !transition.due || !transition.itemId ||
      !transition.request || !cue || *cue != *transition.request ||
      (!dsk && cueReplacementPending_)) {
    return std::nullopt;
  }
  const auto item = playlistModel_->itemState(*transition.itemId);
  if (!item) {
    return std::nullopt;
  }
  auto request = dsk ? dskRequestFor(*item) : cueRequestFor(*item);
  if (!dsk && transition.mode == PlaylistEndMode::Repeat) {
    request.playbackRate = onAirTimedStillClock_.active() ? 1.0 : playbackRate_;
  }
  if (request != *cue) {
    return std::nullopt;
  }
  return item;
}

bool ProgramPlayoutController::takePreparedNextItem() {
  if (nextTransition_.paused || pendingTakeItemId_) {
    return false;
  }
  if (nextTransition_.due &&
      !maybePrepareNextItem(PlayoutTarget::Program, 0, 0)) {
    return false;
  }
  if (!nextTransition_.due || !nextTransition_.itemId || !nextTransition_.mode ||
      !playlistModel_) {
    return false;
  }
  if (!cue_ || cue_->itemId != *nextTransition_.itemId) {
    if (playlistModel_->cueItemId() == *nextTransition_.itemId &&
        playlistModel_->cueState() == PlaylistCueState::Error) {
      failNextTransition(
          playlistModel_->cueDetail().isEmpty()
              ? QStringLiteral("The next playlist clip could not be prepared.")
              : playlistModel_->cueDetail());
    }
    return false;
  }
  const DualDeckPlayer::CueStatus status = player_.cueStatus();
  if (status == DualDeckPlayer::CueStatus::Error) {
    const QString detail = player_.cueErrorDetail().isEmpty()
                               ? QStringLiteral(
                                     "The next playlist clip could not be prepared.")
                               : player_.cueErrorDetail();
    failNextTransition(detail);
    return false;
  }
  if (status != DualDeckPlayer::CueStatus::Ready) {
    return false;
  }

  const auto nextItem = preparedNextItem(PlayoutTarget::Program);
  if (!nextItem) {
    return false;
  }
  if (nextTransition_.mode == PlaylistEndMode::Repeat) {
    return takePreparedRepeatItem(*nextItem);
  }
  bool crossfade = false;
  qint64 crossfadeDurationMs = kDefaultItemFadeDurationMs;
  if (const PlaylistPreparedMedia *onAirMedia =
          onAirStateMachine_.preparedMedia()) {
    const auto outgoingItem = playlistModel_->itemState(onAirMedia->itemId);
    if (outgoingItem &&
        (*nextTransition_.mode == PlaylistEndMode::Next ||
         *nextTransition_.mode == PlaylistEndMode::Goto)) {
      crossfade = outgoingItem->settings.endCrossfadeEnabled;
      crossfadeDurationMs =
          outgoingItem->settings.endCrossfadeDurationMs;
    }
  }
  qInfo() << "AUTO PROGRAM transition target=" << nextItem->id
          << "mode=" << static_cast<int>(*nextTransition_.mode)
          << "crossfade=" << crossfade << "durationMs=" << crossfadeDurationMs;
  if (takeCueOnAir(*nextItem, crossfade, crossfadeDurationMs)) {
    return true;
  }
  failNextTransition(
      QStringLiteral("The prepared next playlist clip could not be taken ON AIR."));
  return false;
}

bool ProgramPlayoutController::usesAlternatingRepeat() const {
  const auto *media = onAirStateMachine_.preparedMedia();
  const auto item = media && playlistModel_
                        ? playlistModel_->itemState(media->itemId) : std::nullopt;
  return item && item->sourceType == PlaylistSourceType::File &&
         onAirStateMachine_.endModeForCurrentIteration() == PlaylistEndMode::Repeat;
}

bool ProgramPlayoutController::ownsAutomaticTransitionCue(
    const CueRequest &request) const {
  if (!nextTransition_.preparationAttempted ||
      nextTransition_.itemId != request.itemId ||
      nextTransition_.request != request || !nextTransition_.mode) {
    return false;
  }
  // Manual retake remains opt-in; an exact automatic reservation may preload
  // the ON AIR item on the other deck regardless of that setting.
  return *nextTransition_.mode == PlaylistEndMode::Next ||
         *nextTransition_.mode == PlaylistEndMode::Goto ||
         (*nextTransition_.mode == PlaylistEndMode::Repeat &&
          usesAlternatingRepeat());
}

qint64 ProgramPlayoutController::repeatCrossfadeDurationMs(qint64 endPositionMs) const {
  const auto *media = onAirStateMachine_.preparedMedia();
  const auto item = media && playlistModel_
                        ? playlistModel_->itemState(media->itemId) : std::nullopt;
  return item ? playlistRepeatCrossfadeDurationMs(*item, endPositionMs, playbackRate_) : 0;
}

bool ProgramPlayoutController::takePreparedRepeatItem(const PlaylistItemState &item) {
  if (!programPanel_ || !usesAlternatingRepeat() || player_.crossfadeActive()) {
    return false;
  }
  const qint64 endPosition = playbackEnd(programDurationMs());
  const qint64 crossfadeDuration = repeatCrossfadeDurationMs(endPosition);
  player_.setCueDelayFrames(programPanel_->itemDelayFrames());
  if (!player_.takeCue(crossfadeDuration > 0, 1.0F)) {
    failNextTransition(QStringLiteral("The prepared repeat could not be taken ON AIR."));
    return false;
  }
  // Preserve the logical item, live fader/delay, rate and completed count.
  // prepare()/start() would reset the count and reapply Start Pause.
  if (onAirStateMachine_.finish() != PlaylistEndMode::Repeat) {
    failNextTransition(QStringLiteral("The repeat state could not be advanced."));
    return false;
  }
  revealItemAfterRepeat();
  player_.setItemVolume(programPanel_->itemGain());
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillClock_.restart(true);
    onAirTimedStillElapsedTimer_.restart();
  } else if (!player_.play()) {
    failNextTransition(QStringLiteral("The prepared repeat could not start playback."));
    return false;
  }
  onAirTimedStillCompletionDue_ = false;
  pendingCue_.reset();
  cueReplacementPending_ = false;
  cue_.reset();
  lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
  playlistModel_->clearCueItem();
  resetNextTransitionState();
  pendingSeekMs_.reset();
  seekLockMs_ = item.settings.inPointMs;
  seekLockTicks_ = 20;
  programPanel_->setTimelinePosition(item.settings.inPointMs);
  programPanel_->setRemainingTime((std::max)(qint64{0}, endPosition - item.settings.inPointMs));
  programPanel_->setPlaybackState(true, true);
  refreshOnAirEndModePresentation();
  audioController_.setActive(!onAirTimedStillClock_.active() && player_.currentSourceHasAudio());
  startCrossfade(crossfadeDuration);
  clearFault();
  qInfo() << "AUTO PROGRAM repeat item=" << item.id
          << "deck=" << player_.currentDeckIndex()
          << "count=" << onAirStateMachine_.currentPlayCount()
          << "rate=" << playbackRate_ << "crossfadeMs=" << crossfadeDuration;
  return true;
}

void ProgramPlayoutController::cancelNextTransition(
    bool restoreSelectedCue, PlayoutTarget target) {
  if (target == PlayoutTarget::Dsk) {
    resetNextDskTransitionState(true);
    return;
  }
  const quint64 previousNextItemId = nextTransition_.itemId.value_or(0);
  const bool ownsCue =
      previousNextItemId != 0 &&
      ((pendingCue_ && pendingCue_->itemId == previousNextItemId) ||
       (cue_ && cue_->itemId == previousNextItemId));
  resetNextTransitionState();
  if (ownsCue) {
    scheduleCueRequest(std::nullopt);
  }
  if (restoreSelectedCue) {
    scheduleSelectedItemCue();
  }
}

void ProgramPlayoutController::resetNextTransitionState() {
  nextTransition_ = {};
}

void ProgramPlayoutController::failNextTransition(const QString &detail) {
  const PlaylistEndMode mode =
      nextTransition_.mode.value_or(PlaylistEndMode::Next);
  if (mode == PlaylistEndMode::Repeat) {
    (void)player_.pause();
    revealItemAfterRepeat();
  }
  onAirStateMachine_.fail();
  audioController_.setActive(false);
  setFault(detail);
  const QString modeName = mode == PlaylistEndMode::Repeat ? QStringLiteral("Repeat")
                           : mode == PlaylistEndMode::Goto
                               ? QStringLiteral("GOTO")
                               : QStringLiteral("Next");
  showWarning(QStringLiteral("Could not execute End Mode \"%1\".")
                  .arg(modeName));
  cancelNextTransition(false);
}

ProgramPlayoutController::CueRequest
ProgramPlayoutController::dskRequestFor(const PlaylistItemState &item) const {
  const bool timedStill = timedStillEndPosition(item).has_value();
  return CueRequest{item.id, item.filePath, {}, PlaylistSourceType::File,
                    timedStill ? qint64{0} : item.settings.inPointMs,
                    timedStill ? std::nullopt : item.settings.outPointMs};
}

bool ProgramPlayoutController::cueSelectedPlaylistItemToDsk() {
  const auto selected = playlistPanel_ ? playlistPanel_->selectedItemState()
                                       : std::nullopt;
  if (!selected) {
    showWarning(QStringLiteral("Select a valid playlist clip to send to DSK."));
    return false;
  }
  if (!playlistPanel_->allowItemAction(selected->id,
                                       PlaylistItemAction::Dsk)) {
    return false;
  }
  return cuePlaylistItemToDsk(*selected, true);
}

bool ProgramPlayoutController::cuePlaylistItemToDsk(
    const PlaylistItemState &item, bool pendingOn) {
  if (!programPanel_ || !playlistModel_) {
    return false;
  }
  if (item.sourceType != PlaylistSourceType::File ||
      item.filePath.isEmpty() || playlistModel_->itemMediaOffline(item.id)) {
    setPendingDskOn(false);
    showWarning(QStringLiteral("Select a valid playlist clip to send to DSK."));
    updateDskSelectionAvailability();
    return false;
  }

  const CueRequest request = dskRequestFor(item);
  setPendingDskOn(pendingOn);
  if (player_.dskStatus() != DualDeckPlayer::DskStatus::On) {
    dskFileName_ = QFileInfo(item.filePath).fileName();
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Loading,
                                  dskFileName_);
  }
  if (!player_.cueDsk(item.filePath, item.settings.inPointMs,
                      item.settings.outPointMs.value_or(-1))) {
    dskCue_.reset();
    setPendingDskOn(false);
    const QString detail = takeDskFailureDetail(
        QStringLiteral("Could not prepare the DSK clip."));
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                  dskFileName_, detail);
    showWarning(detail);
    return false;
  }
  dskCue_ = request;
  lastDskStatus_ = player_.dskStatus();
  return true;
}

bool ProgramPlayoutController::activatePendingDsk() {
  if (!pendingDskOn_ || !dskCue_ || !programPanel_ || !playlistModel_) {
    return false;
  }
  const auto item = playlistModel_->itemState(dskCue_->itemId);
  if (item && dskRequestFor(*item) != *dskCue_) {
    return cuePlaylistItemToDsk(*item, true);
  }
  if (!item || !dskStateMachine_.prepare(item->id)) {
    finishDskOff();
    return false;
  }
  const auto startMode = dskStateMachine_.start();
  if (!startMode) {
    finishDskOff();
    return false;
  }
  dskTimedStillClock_.configure(
      item->settings.inPointMs, timedStillEndPosition(*item),
      *startMode == PlaylistStartMode::Play);
  dskTimedStillElapsedTimer_.restart();
  dskTimedStillCompletionDue_ = false;
  const qreal initialFade = item->settings.fadeInEnabled ? 0.0 : 1.0;
  if (!player_.takeDskCue(*startMode == PlaylistStartMode::Play, false,
                          static_cast<float>(initialFade))) {
    dskTimedStillClock_.reset();
    dskTimedStillCompletionDue_ = false;
    dskStateMachine_.fail();
    const QString detail = takeDskFailureDetail(
        QStringLiteral("Could not display DSK."));
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                  dskFileName_, detail);
    showWarning(detail);
    return false;
  }
  dskCue_.reset();
  setPendingDskOn(false);
  dskManuallyPaused_ = false;
  dskEndOfStreamPending_ = false;
  playlistModel_->setDskItemId(item->id);
  dskFileName_ = QFileInfo(item->filePath).fileName();
  resetDskFadeState();
  dskFadeInProgress_ = initialFade;
  applyDskFadeProgress();
  startDskFadeIn(item->settings);
  programPanel_->setDskCueState(ProgramPanel::DskCueState::Ready,
                                dskFileName_);
  programPanel_->setDskOn(true);
  lastDskStatus_ = DualDeckPlayer::DskStatus::On;
  updateDskTransportControls();
  return true;
}

bool ProgramPlayoutController::takePreparedNextDskItem() {
  if (dskManuallyPaused_ || pendingDskOff_) {
    return false;
  }
  if (nextDskTransition_.due &&
      !maybePrepareNextItem(PlayoutTarget::Dsk, 0, 0)) {
    return false;
  }
  if (!nextDskTransition_.due || !nextDskTransition_.itemId ||
      !nextDskTransition_.mode || !dskCue_ || !playlistModel_) {
    return false;
  }
  if (player_.dskCueStatus() != DualDeckPlayer::DskStatus::Ready) {
    return false;
  }
  const auto nextItem = preparedNextItem(PlayoutTarget::Dsk);
  const PlaylistPreparedMedia *outgoing = dskStateMachine_.preparedMedia();
  const auto outgoingItem = outgoing
      ? playlistModel_->itemState(outgoing->itemId) : std::nullopt;
  if (!nextItem || !outgoingItem) {
    return false;
  }
  const bool crossfade = outgoingItem->settings.endCrossfadeEnabled;
  const qint64 crossfadeDuration =
      outgoingItem->settings.endCrossfadeDurationMs;
  const qreal initialFade = nextItem->settings.fadeInEnabled ? 0.0 : 1.0;
  qInfo() << "AUTO DSK transition target=" << nextItem->id
          << "crossfade=" << crossfade;
  if (!player_.takeDskCue(
          nextItem->settings.startMode == PlaylistStartMode::Play,
          crossfade, static_cast<float>(initialFade))) {
    return false;
  }
  if (!dskStateMachine_.prepare(nextItem->id)) {
    dskStateMachine_.fail();
    return false;
  }
  const auto startMode = dskStateMachine_.start();
  if (!startMode) {
    dskStateMachine_.fail();
    return false;
  }
  dskTimedStillClock_.configure(
      nextItem->settings.inPointMs, timedStillEndPosition(*nextItem),
      *startMode == PlaylistStartMode::Play);
  dskTimedStillElapsedTimer_.restart();
  dskTimedStillCompletionDue_ = false;
  playlistModel_->setDskItemId(nextItem->id);
  dskEndOfStreamPending_ = false;
  dskFileName_ = QFileInfo(nextItem->filePath).fileName();
  dskCue_.reset();
  resetNextDskTransitionState(false);
  resetDskFadeState();
  dskFadeInProgress_ = initialFade;
  applyDskFadeProgress();
  startDskFadeIn(nextItem->settings);
  startDskCrossfade(crossfadeDuration);
  if (programPanel_) {
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Ready,
                                  dskFileName_);
    programPanel_->setDskOn(true);
  }
  updateDskTransportControls();
  return true;
}

void ProgramPlayoutController::resetNextDskTransitionState(bool clearCue) {
  if (clearCue && dskCue_) {
    (void)player_.clearDskCue();
  }
  dskCue_.reset();
  nextDskTransition_ = {};
}

void ProgramPlayoutController::handleDskCompletion() {
  if (!programPanel_ || !playlistModel_ || dskManuallyPaused_ || pendingDskOff_) {
    return;
  }
  const auto endMode = dskStateMachine_.finish();
  qInfo() << "AUTO DSK completion item=" << playlistModel_->dskItemId()
          << "endMode=" << (endMode ? static_cast<int>(*endMode) : -1);
  const PlaylistPreparedMedia *current = dskStateMachine_.preparedMedia();
  const auto item = current ? playlistModel_->itemState(current->itemId)
                            : std::nullopt;
  if (!endMode || !item) {
    return;
  }
  dskFadeInAnimation_.stop();
  dskFadeOutAnimation_.stop();
  dskFadeInProgress_ = 1.0;
  dskFadeOutProgress_ = item->settings.fadeOutEnabled ? 0.0 : 1.0;
  dskFadeOutStarted_ = item->settings.fadeOutEnabled;
  applyDskFadeProgress();

  bool succeeded = false;
  QString failure;
  switch (*endMode) {
  case PlaylistEndMode::Stop:
    succeeded = player_.restartDskFromIn(false);
    if (succeeded && dskTimedStillClock_.active()) {
      dskTimedStillClock_.stopAtStart();
    }
    failure = QStringLiteral("Could not execute DSK End Mode \"Stop\".");
    break;
  case PlaylistEndMode::Pause:
    succeeded = player_.pauseDskAtEnd();
    if (succeeded && dskTimedStillClock_.active()) {
      dskTimedStillClock_.holdAtEnd();
    }
    failure = QStringLiteral("Could not execute DSK End Mode \"Pause\".");
    break;
  case PlaylistEndMode::Repeat:
    succeeded = player_.restartDskFromIn(true);
    failure = QStringLiteral("Could not execute DSK End Mode \"Repeat\".");
    if (succeeded) {
      if (dskTimedStillClock_.active()) {
        dskTimedStillClock_.restart(true);
        dskTimedStillElapsedTimer_.restart();
      }
      resetDskFadeState();
      startDskFadeIn(item->settings);
    }
    break;
  case PlaylistEndMode::Next:
  case PlaylistEndMode::Goto:
    nextDskTransition_.mode = *endMode;
    nextDskTransition_.due = true;
    {
      const qint64 endPosition = dskTimedStillClock_.active()
                                     ? dskTimedStillClock_.durationMs()
                                     : player_.dskPositionMs();
      maybePrepareNextDskItem(endPosition, endPosition);
    }
    if (takePreparedNextDskItem()) {
      return;
    }
    succeeded = player_.pauseDskAtEnd();
    failure = *endMode == PlaylistEndMode::Goto
        ? QStringLiteral("Could not execute DSK End Mode \"GOTO\".")
        : QStringLiteral("Could not execute DSK End Mode \"Next\".");
    if (succeeded && !nextDskTransition_.itemId) {
      showWarning(*endMode == PlaylistEndMode::Goto
                      ? QStringLiteral(
                            "No eligible DSK GOTO destination is selected or available.")
                      : QStringLiteral(
                            "No eligible next DSK playlist item is available."));
    }
    break;
  }
  if (succeeded) {
    programPanel_->setDskOn(true);
    updateDskTransportControls();
    return;
  }
  failDsk(takeDskFailureDetail(failure));
}

void ProgramPlayoutController::startDskCrossfade(qint64 durationMs) {
  if (!player_.dskCrossfadeActive()) {
    return;
  }
  dskCrossfadeAnimation_.stop();
  dskCrossfadeAnimation_.setDuration(static_cast<int>(std::clamp<qint64>(
      durationMs, kMinimumItemFadeDurationMs, kMaximumItemFadeDurationMs)));
  dskCrossfadeAnimation_.setStartValue(0.0);
  dskCrossfadeAnimation_.setEndValue(1.0);
  dskCrossfadeAnimation_.start();
}

void ProgramPlayoutController::startDskFadeIn(
    const PlaylistItemSettings &settings) {
  dskFadeInAnimation_.stop();
  dskFadeOutAnimation_.stop();
  dskFadeOutProgress_ = 1.0;
  dskFadeOutStarted_ = false;
  if (!settings.fadeInEnabled) {
    dskFadeInProgress_ = 1.0;
    applyDskFadeProgress();
    return;
  }
  dskFadeInProgress_ = 0.0;
  applyDskFadeProgress();
  dskFadeInAnimation_.setDuration(static_cast<int>(std::clamp<qint64>(
      settings.fadeInDurationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs)));
  dskFadeInAnimation_.setStartValue(0.0);
  dskFadeInAnimation_.setEndValue(1.0);
  dskFadeInAnimation_.start();
}

void ProgramPlayoutController::maybeStartDskFadeOut(
    qint64 positionMs, qint64 endPositionMs) {
  if (pendingDskOff_ || dskManuallyPaused_ ||
      (!dskTimedStillClock_.active() && !player_.dskIsPlaying()) ||
      dskFadeOutStarted_ || positionMs < 0 || endPositionMs < positionMs ||
      (dskTimedStillClock_.active() &&
       !dskTimedStillClock_.playing() &&
       !dskTimedStillCompletionDue_) ||
      !playlistModel_) {
    return;
  }
  const PlaylistPreparedMedia *current = dskStateMachine_.preparedMedia();
  const auto item = current ? playlistModel_->itemState(current->itemId)
                            : std::nullopt;
  if (!item || !item->settings.fadeOutEnabled) {
    return;
  }
  const qint64 duration = std::clamp<qint64>(
      item->settings.fadeOutDurationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs);
  const qint64 remaining = endPositionMs - positionMs;
  if (remaining > duration) {
    return;
  }
  dskFadeOutStarted_ = true;
  dskFadeOutAnimation_.setDuration(
      static_cast<int>((std::max)(qint64{1}, remaining)));
  dskFadeOutAnimation_.setStartValue(dskFadeOutProgress_);
  dskFadeOutAnimation_.setEndValue(0.0);
  dskFadeOutAnimation_.start();
}

void ProgramPlayoutController::applyDskFadeProgress() {
  if (player_.dskStatus() == DualDeckPlayer::DskStatus::On) {
    (void)player_.setDskVideoOpacity(static_cast<float>(std::clamp(
        dskFadeInProgress_ * dskFadeOutProgress_, 0.0, 1.0)));
  }
}

void ProgramPlayoutController::resetDskFadeState() {
  dskFadeInAnimation_.stop();
  dskFadeOutAnimation_.stop();
  dskFadeInProgress_ = 1.0;
  dskFadeOutProgress_ = 1.0;
  dskFadeOutStarted_ = false;
}

void ProgramPlayoutController::beginDskOff() {
  resetNextDskTransitionState(true);
  setPendingDskOn(false);
  pendingDskOff_ = true;
  updateDskTransportControls();
  dskCrossfadeAnimation_.stop();
  if (player_.dskCrossfadeActive()) {
    (void)player_.setDskCrossfadeProgress(1.0F);
  }
  if (programPanel_) {
    programPanel_->setDskOn(true);
  }
  const PlaylistPreparedMedia *current = dskStateMachine_.preparedMedia();
  const auto item = current && playlistModel_
      ? playlistModel_->itemState(current->itemId) : std::nullopt;
  const qreal currentOpacity = std::clamp(
      dskFadeInProgress_ * dskFadeOutProgress_, 0.0, 1.0);
  if (!item || !item->settings.fadeOutEnabled ||
      currentOpacity <= 0.0) {
    finishDskOff();
    return;
  }
  dskFadeInAnimation_.stop();
  dskFadeOutAnimation_.stop();
  dskFadeInProgress_ = 1.0;
  dskFadeOutProgress_ = currentOpacity;
  dskFadeOutStarted_ = true;
  dskFadeOutAnimation_.setDuration(static_cast<int>(std::clamp<qint64>(
      item->settings.fadeOutDurationMs, kMinimumItemFadeDurationMs,
      kMaximumItemFadeDurationMs)));
  dskFadeOutAnimation_.setStartValue(currentOpacity);
  dskFadeOutAnimation_.setEndValue(0.0);
  dskFadeOutAnimation_.start();
}

void ProgramPlayoutController::finishDskOff() {
  pendingDskOff_ = false;
  dskManuallyPaused_ = false;
  dskEndOfStreamPending_ = false;
  setPendingDskOn(false);
  dskCrossfadeAnimation_.stop();
  resetDskFadeState();
  if (!player_.clearDsk()) {
    const QString detail = takeDskFailureDetail(
        QStringLiteral("Could not turn DSK off."));
    if (programPanel_) {
      programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                    dskFileName_, detail);
    }
    showWarning(detail);
    return;
  }
  dskTimedStillClock_.reset();
  dskTimedStillCompletionDue_ = false;
  dskStateMachine_.reset();
  dskCue_.reset();
  nextDskTransition_ = {};
  if (playlistModel_) {
    playlistModel_->clearDskItem();
  }
  dskFileName_.clear();
  lastDskStatus_ = DualDeckPlayer::DskStatus::Empty;
  if (programPanel_) {
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Empty);
  }
}

void ProgramPlayoutController::toggleDsk() {
  if (!programPanel_) {
    return;
  }
  if (pendingDskOff_) {
    programPanel_->setDskOn(true);
    return;
  }
  if (player_.dskStatus() == DualDeckPlayer::DskStatus::On) {
    beginDskOff();
    return;
  }
  const DualDeckPlayer::DskStatus cueStatus = player_.dskCueStatus();
  if (pendingDskOn_ &&
      (cueStatus == DualDeckPlayer::DskStatus::Loading ||
       cueStatus == DualDeckPlayer::DskStatus::Ready)) {
    finishDskOff();
    return;
  }
  const auto selected = playlistPanel_ ? playlistPanel_->selectedItemState()
                                       : std::nullopt;
  if (selected && dskCue_ && dskRequestFor(*selected) == *dskCue_ &&
      cueStatus == DualDeckPlayer::DskStatus::Ready) {
    setPendingDskOn(true);
    (void)activatePendingDsk();
    return;
  }
  (void)cueSelectedPlaylistItemToDsk();
}

void ProgramPlayoutController::setDskAnimationsPaused(bool paused) {
  for (auto *animation : {&dskFadeInAnimation_, &dskFadeOutAnimation_,
                          &dskCrossfadeAnimation_}) {
    if (paused && animation->state() == QAbstractAnimation::Running) {
      animation->pause();
    } else if (!paused && animation->state() == QAbstractAnimation::Paused) {
      animation->resume();
    }
  }
}

void ProgramPlayoutController::updateDskTransportControls() {
  if (programPanel_) {
    const bool playing = dskTimedStillClock_.active()
        ? dskTimedStillClock_.playing() : player_.dskIsPlaying();
    programPanel_->setDskPlaybackState(
        playing && !dskManuallyPaused_, !pendingDskOff_);
  }
}

void ProgramPlayoutController::failDsk(const QString &detail) {
  // Both synchronous transport failures and bus errors use the same cleanup.
  // Consuming an error for its text must not bypass playlist/state cleanup.
  pendingDskOff_ = false;
  dskManuallyPaused_ = false;
  dskEndOfStreamPending_ = false;
  setPendingDskOn(false);
  dskCrossfadeAnimation_.stop();
  resetDskFadeState();
  resetNextDskTransitionState(true);
  (void)player_.clearDsk();
  dskTimedStillClock_.reset();
  dskTimedStillCompletionDue_ = false;
  dskStateMachine_.fail();
  if (playlistModel_) {
    playlistModel_->clearDskItem();
  }
  lastDskStatus_ = DualDeckPlayer::DskStatus::Error;
  if (programPanel_) {
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                 dskFileName_, detail);
  }
  showWarning(detail);
}

void ProgramPlayoutController::playDsk() {
  if (!programPanel_ || !playlistModel_ || pendingDskOff_) {
    return;
  }
  // Observe EOS/errors before deciding between resume and restart. A paused
  // operator transport keeps completion pending in updateDskUi().
  const quint64 previousItemId = playlistModel_->dskItemId();
  player_.processBusMessages();
  updateDskUi();
  if (player_.dskStatus() != DualDeckPlayer::DskStatus::On ||
      playlistModel_->dskItemId() != previousItemId) {
    // An automatic TAKE already performed the action; retain its Start Mode.
    return;
  }
  if (nextDskTransition_.due) {
    dskManuallyPaused_ = false;
    setDskAnimationsPaused(false);
    updateDskUi();
    return;
  }
  const auto *current = dskStateMachine_.preparedMedia();
  const auto item = current ? playlistModel_->itemState(current->itemId)
                            : std::nullopt;
  if (!item) {
    return;
  }
  const bool restarting =
      dskStateMachine_.phase() == PlaylistItemPlayoutPhase::Ended ||
      dskEndOfStreamPending_ || dskTimedStillCompletionDue_ ||
      (dskTimedStillClock_.active() &&
       dskTimedStillClock_.positionMs() >= dskTimedStillClock_.durationMs());
  if (!restarting && !dskManuallyPaused_ &&
      (dskTimedStillClock_.active() ? dskTimedStillClock_.playing()
                                    : player_.dskIsPlaying())) {
    return; // Repeated Play must not reset the timed-still elapsed anchor.
  }
  if (!(restarting ? player_.restartDskFromIn(true) : player_.playDsk())) {
    failDsk(takeDskFailureDetail(QStringLiteral("Could not play the DSK media.")));
    return;
  }
  dskManuallyPaused_ = false;
  if (dskTimedStillClock_.active()) {
    if (restarting) {
      dskTimedStillClock_.restart(true);
    } else {
      dskTimedStillClock_.play();
    }
    dskTimedStillElapsedTimer_.restart();
  }
  if (restarting) {
    dskEndOfStreamPending_ = false;
    dskTimedStillCompletionDue_ = false;
    resetNextDskTransitionState(true);
    resetDskFadeState();
    startDskFadeIn(item->settings);
  }
  (void)dskStateMachine_.markActive();
  setDskAnimationsPaused(false);
  updateDskTransportControls();
}

void ProgramPlayoutController::pauseDsk() {
  if (!programPanel_ || pendingDskOff_ ||
      player_.dskStatus() != DualDeckPlayer::DskStatus::On ||
      !dskStateMachine_.preparedMedia()) {
    return;
  }
  if (!player_.pauseDsk()) {
    failDsk(takeDskFailureDetail(QStringLiteral("Could not pause the DSK media.")));
    return;
  }
  dskManuallyPaused_ = true;
  if (dskTimedStillClock_.active()) {
    dskTimedStillCompletionDue_ =
        dskTimedStillClock_.advance((std::max)(
            qint64{0}, dskTimedStillElapsedTimer_.restart())) ||
        dskTimedStillCompletionDue_;
    dskTimedStillClock_.pause();
  }
  setDskAnimationsPaused(true);
  updateDskTransportControls();
}

void ProgramPlayoutController::updateDskUi() {
  if (!programPanel_) {
    return;
  }
  QString eventDetail;
  const DualDeckPlayer::DskEvent event = player_.takeDskEvent(eventDetail);
  if (event == DualDeckPlayer::DskEvent::CueError) {
    if (dskCue_ && player_.dskCueMediaOffline())
      playlistModel_->setFileMediaOffline(dskCue_->itemId);
    if (player_.dskStatus() == DualDeckPlayer::DskStatus::On) {
      resetNextDskTransitionState(true);
      showWarning(eventDetail.isEmpty() ? player_.dskErrorDetail()
                                        : eventDetail);
    } else {
      setPendingDskOn(false);
      programPanel_->setDskOn(false);
      programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                    dskFileName_, eventDetail);
      showWarning(eventDetail);
    }
  } else if (event == DualDeckPlayer::DskEvent::Error) {
    if (player_.dskMediaOffline()) playlistModel_->setFileMediaOffline(playlistModel_->dskItemId());
    failDsk(eventDetail.isEmpty() ? player_.dskErrorDetail() : eventDetail);
    return;
  } else if (event == DualDeckPlayer::DskEvent::EndOfStream &&
             !dskTimedStillClock_.active()) {
    dskEndOfStreamPending_ = true;
  }
  if (player_.dskStatus() == DualDeckPlayer::DskStatus::Error &&
      dskStateMachine_.preparedMedia() &&
      dskStateMachine_.phase() != PlaylistItemPlayoutPhase::Error) {
    failDsk(takeDskFailureDetail(QStringLiteral("DSK playback failed.")));
    return;
  }

  if (player_.dskStatus() == DualDeckPlayer::DskStatus::On) {
    if (pendingDskOff_ || dskManuallyPaused_) {
      updateDskTransportControls();
      return;
    }
    const PlaylistPreparedMedia *current = dskStateMachine_.preparedMedia();
    const qint64 position = dskTimedStillClock_.active()
                                 ? dskTimedStillClock_.positionMs()
                                 : player_.dskPositionMs();
    const qint64 duration = dskTimedStillClock_.active()
                                 ? dskTimedStillClock_.durationMs()
                                 : player_.dskDurationMs();
    const qint64 endPosition = current && current->outPointMs
        ? *current->outPointMs : duration;
    maybeStartDskFadeOut(position, endPosition);
    maybePrepareNextDskItem(position, endPosition);
    if (dskTimedStillCompletionDue_ || dskEndOfStreamPending_) {
      dskTimedStillCompletionDue_ = false;
      dskEndOfStreamPending_ = false;
      handleDskCompletion();
      return;
    }
    if (player_.dskCueStatus() == DualDeckPlayer::DskStatus::Ready &&
        nextDskTransition_.due) {
      (void)takePreparedNextDskItem();
    }
    programPanel_->setDskOn(true);
    updateDskTransportControls();
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Ready,
                                  dskFileName_);
    lastDskStatus_ = DualDeckPlayer::DskStatus::On;
    return;
  }

  const DualDeckPlayer::DskStatus cueStatus = player_.dskCueStatus();
  if (cueStatus == DualDeckPlayer::DskStatus::Ready && pendingDskOn_) {
    (void)activatePendingDsk();
    return;
  }
  if (cueStatus == DualDeckPlayer::DskStatus::Empty &&
      lastDskStatus_ == DualDeckPlayer::DskStatus::Error) {
    return; // Keep the failure visible until a new CUE or explicit OFF.
  }
  lastDskStatus_ = cueStatus;
  switch (cueStatus) {
  case DualDeckPlayer::DskStatus::Empty:
    programPanel_->setDskOn(false);
    if (!pendingDskOn_) {
      programPanel_->setDskCueState(ProgramPanel::DskCueState::Empty);
    }
    break;
  case DualDeckPlayer::DskStatus::Loading:
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Loading,
                                  dskFileName_);
    break;
  case DualDeckPlayer::DskStatus::Ready:
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Ready,
                                  dskFileName_);
    break;
  case DualDeckPlayer::DskStatus::On:
    break;
  case DualDeckPlayer::DskStatus::Error:
    setPendingDskOn(false);
    programPanel_->setDskOn(false);
    programPanel_->setDskCueState(ProgramPanel::DskCueState::Error,
                                  dskFileName_, player_.dskErrorDetail());
    break;
  }
}

void ProgramPlayoutController::setPendingDskOn(bool pending) {
  pendingDskOn_ = pending;
  if (programPanel_) {
    programPanel_->setDskPendingOn(pending);
  }
}

QString ProgramPlayoutController::takeDskFailureDetail(
    const QString &fallback) {
  QString detail = player_.dskErrorDetail();
  QString eventDetail;
  const DualDeckPlayer::DskEvent event = player_.takeDskEvent(eventDetail);
  if ((event == DualDeckPlayer::DskEvent::Error ||
       event == DualDeckPlayer::DskEvent::CueError) &&
      !eventDetail.isEmpty()) {
    detail = eventDetail;
  }
  return detail.isEmpty() ? fallback : detail;
}

void ProgramPlayoutController::updateDskSelectionAvailability() {
  if (!programPanel_ || !playlistPanel_) {
    return;
  }
  const auto selected = playlistPanel_->selectedItemState();
  const bool conversionInProgress =
      selected && playlistModel_->itemConversionInProgress(selected->id);
  programPanel_->setDskSelectionAvailable(
      selected &&
      (conversionInProgress ||
       (selected->sourceType == PlaylistSourceType::File &&
        !selected->filePath.isEmpty() &&
        !playlistModel_->itemMediaOffline(selected->id))));
}

void ProgramPlayoutController::playOnAir() {
  if (row_.active && onAirStateMachine_.preparedMedia()) {
    if (row_.finishing) {
      row_.fresh = true; // PLAY after the end of the row: from its start
      row_.active = false;
    } else if (row_.phase != RowExtension::Phase::Playing) {
      // OUT 1 waits in black: only the row clock runs.
      if (!row_.running) {
        row_.baseMs = rowExtensionTimeMs();
        row_.clock.restart();
        row_.running = true;
        noteTimelineDiscontinuity();
      }
      if (programPanel_) programPanel_->setPlaybackState(true, true);
      return;
    }
  }
  if (nextTransition_.mode == PlaylistEndMode::Repeat) {
    nextTransition_.paused = false;
    if (nextTransition_.due) {
      (void)takePreparedNextItem();
      return;
    }
  }
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (onAirMedia && onAirTimedStillClock_.active()) {
    const DualDeckPlayer::ProgramFrameRestoreStatus restoreStatus =
        player_.restoreCurrentProgramFrame();
    if (restoreStatus ==
        DualDeckPlayer::ProgramFrameRestoreStatus::Error) {
      onAirTimedStillRestorePending_ = false;
      const QString detail =
          QStringLiteral("Could not restore the still image for playback.");
      setFault(detail);
      showWarning(detail);
      return;
    }
    if (restoreStatus ==
        DualDeckPlayer::ProgramFrameRestoreStatus::Loading) {
      onAirTimedStillRestorePending_ = true;
      if (programPanel_) {
        programPanel_->setPlaybackState(true, false);
      }
      return;
    }
    onAirTimedStillRestorePending_ = false;
    const bool restarting =
        onAirStateMachine_.phase() == PlaylistItemPlayoutPhase::Ended ||
        onAirTimedStillClock_.positionMs() >=
            onAirTimedStillClock_.durationMs();
    noteTimelineDiscontinuity(); // VidDeck 1.23.2: timed still resume/restart
    if (restarting) {
      onAirTimedStillClock_.restart(true);
      onAirTimedStillElapsedTimer_.restart();
      onAirTimedStillCompletionDue_ = false;
      if (playlistModel_) {
        const auto state = playlistModel_->itemState(onAirMedia->itemId);
        if (state) {
          startItemFadeIn(state->settings);
        }
      }
    } else {
      onAirTimedStillClock_.play();
      onAirTimedStillElapsedTimer_.restart();
    }
    (void)onAirStateMachine_.markActive();
    audioController_.setActive(false);
    if (programPanel_) {
      programPanel_->setPlaybackState(true, true);
    }
    clearFault();
    return;
  }
  bool restartingAtInPoint = false;
  if (onAirMedia) {
    const qint64 position = player_.positionMs();
    const bool atOutPoint =
        onAirMedia->outPointMs && position >= *onAirMedia->outPointMs;
    if (onAirStateMachine_.phase() == PlaylistItemPlayoutPhase::Ended ||
        atOutPoint) {
      restartingAtInPoint = true;
      if (!player_.seek(onAirMedia->inPointMs)) {
        const QString detail =
            QStringLiteral("Failed to seek to the In point before playback.");
        setFault(detail);
        showWarning(detail);
        synchronizeProgramPosition();
        return;
      }
      seekLockMs_ = onAirMedia->inPointMs;
      seekLockTicks_ = 20;
      if (programPanel_) {
        programPanel_->setTimelinePosition(*seekLockMs_);
        if (onAirMedia->outPointMs) {
          programPanel_->setRemainingTime(*onAirMedia->outPointMs -
                                          onAirMedia->inPointMs);
        }
      }
      if (playlistModel_) {
        const auto state = playlistModel_->itemState(onAirMedia->itemId);
        if (state) {
          startItemFadeIn(state->settings);
        } else {
          revealItemAfterRepeat();
        }
      }
    }
  }
  if (!player_.play()) {
    if (restartingAtInPoint) {
      revealItemAfterRepeat();
    }
    const QString detail = QStringLiteral("Playback failed.");
    setFault(detail);
    showWarning(detail);
    return;
  }
  if (onAirMedia) {
    (void)onAirStateMachine_.markActive();
  }
  audioController_.setActive(onAirMedia != nullptr &&
                             player_.currentSourceHasAudio());
  if (programPanel_) {
    programPanel_->setPlaybackState(onAirMedia != nullptr, true);
  }
  clearFault();
}

bool ProgramPlayoutController::stepOnAirFrames(int frameCount) {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media || frameCount == 0 || onAirTimedStillClock_.active()) {
    return false;
  }
  // VidDeck 1.35.6: a frame step no longer pauses a playing ON AIR clip
  // (Ctrl+Alt+Left/Right stopped the programme by accident); pause first.
  if (player_.isPlaying()) return false;
  const qint64 base = pendingSeekMs_.value_or(
      seekLockMs_.value_or(player_.positionMs()));
  if (base < 0) return false;
  const vtrpon::SourceTimecodeInfo info =
      vtrpon::cachedSourceTimecode(media->filePath).value_or(vtrpon::SourceTimecodeInfo{});
  const qint64 target = vtrpon::frameStepTargetMs(
      base, frameCount, info.fpsNumerator, info.fpsDenominator);
  if (nextTransition_.mode == PlaylistEndMode::Repeat) {
    nextTransition_.due = false;
    nextTransition_.paused = false;
  }
  pendingSeekMs_ = target;
  if (programPanel_) programPanel_->setTimelinePosition(target);
  return true;
}

void ProgramPlayoutController::pauseOnAir() {
  if (row_.active && !row_.finishing && row_.phase != RowExtension::Phase::Playing &&
      onAirStateMachine_.preparedMedia()) {
    if (row_.running) {
      row_.baseMs = rowExtensionTimeMs();
      row_.running = false;
      noteTimelineDiscontinuity();
    }
    if (programPanel_) programPanel_->setPlaybackState(true, false);
    return;
  }
  if (nextTransition_.mode == PlaylistEndMode::Repeat) {
    nextTransition_.paused = true;
  }
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillRestorePending_ = false;
    onAirTimedStillCompletionDue_ =
        onAirTimedStillClock_.advance(
            (std::max)(qint64{0}, onAirTimedStillElapsedTimer_.restart())) ||
        onAirTimedStillCompletionDue_;
    onAirTimedStillClock_.pause();
    noteTimelineDiscontinuity(); // VidDeck 1.23.2: timed still pause
    audioController_.setActive(false);
    if (programPanel_) {
      programPanel_->setPlaybackState(
          onAirStateMachine_.preparedMedia() != nullptr, false);
    }
    clearFault();
    return;
  }
  if (!player_.pause()) {
    const QString detail = QStringLiteral("Pause failed.");
    setFault(detail);
    showWarning(detail);
    return;
  }
  audioController_.setActive(false);
  if (programPanel_) {
    programPanel_->setPlaybackState(
        onAirStateMachine_.preparedMedia() != nullptr, false);
  }
  clearFault();
}

void ProgramPlayoutController::setPlaybackRate(double rate) {
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  const auto item = onAirMedia && playlistModel_
                        ? playlistModel_->itemState(onAirMedia->itemId)
                        : std::nullopt;
  const bool rateSupported =
      item && item->sourceType == PlaylistSourceType::File &&
      (item->mediaType == PlaylistMediaType::Video ||
       item->mediaType == PlaylistMediaType::Audio ||
       item->mediaType == PlaylistMediaType::Unknown) &&
      rate > 0.0;
  if (!rateSupported) {
    if (programPanel_) {
      programPanel_->setPlaybackRate(playbackRate_);
    }
    return;
  }

  if (!player_.setRate(rate)) {
    if (programPanel_) {
      programPanel_->setPlaybackRate(playbackRate_);
    }
    showWarning(QStringLiteral("Playback rate change failed."));
    return;
  }

  playbackRate_ = rate;
  if (programPanel_) {
    programPanel_->setPlaybackRate(playbackRate_);
  }
  clearFault();
}

void ProgramPlayoutController::togglePlayback() {
  if (onAirRowPlaying()) {
    pauseOnAir();
  } else {
    playOnAir();
  }
}

void ProgramPlayoutController::handleOnAirCompletion(qint64 endPosition) {
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (!onAirMedia || !programPanel_) {
    return;
  }
  if (rowExtensionTakesCompletion(onAirMedia)) {
    return;
  }
  if (row_.active) {
    // The row ends: END MODE. A repeat or a later PLAY starts the row again.
    row_.finishing = true;
    row_.running = false;
    row_.baseMs = row_.lengthMs;
  }
  const qint64 inPoint = onAirMedia->inPointMs;
  const qint64 rangeDuration =
      endPosition >= inPoint ? endPosition - inPoint : 0;

  const auto itemState = playlistModel_
                             ? playlistModel_->itemState(onAirMedia->itemId)
                             : std::nullopt;
  if (usesAlternatingRepeat()) {
    // Leave the old deck/frame intact until the other deck is genuinely Ready.
    // In particular, never seek the visible deck back to IN to retry a loop.
    nextTransition_.mode = PlaylistEndMode::Repeat;
    nextTransition_.due = true;
    maybePrepareNextItem(endPosition, endPosition);
    if (takePreparedNextItem()) {
      return;
    }
    if (onAirTimedStillClock_.active()) {
      onAirTimedStillClock_.holdAtEnd();
    } else {
      (void)player_.pause();
    }
    programPanel_->setTimelinePosition(endPosition);
    programPanel_->setRemainingTime(0);
    programPanel_->setPlaybackState(true, false);
    audioController_.setActive(false);
    return;
  }
  const bool fadeOutEnabled =
      itemState && itemState->settings.fadeOutEnabled;
  finishItemFadeForEnd(fadeOutEnabled);

  const auto endMode = onAirStateMachine_.finish();
  qInfo() << "AUTO PROGRAM completion item=" << onAirMedia->itemId
          << "endMode=" << (endMode ? static_cast<int>(*endMode) : -1)
          << "positionMs=" << endPosition;
  if (!endMode) {
    (void)player_.pause();
    audioController_.setActive(false);
    const QString detail =
        QStringLiteral("Could not retrieve the latest playlist clip information during end processing.");
    setFault(detail);
    showWarning(detail);
    return;
  }

  if (*endMode == PlaylistEndMode::Repeat) {
    const bool repeated = onAirTimedStillClock_.active()
                              ? (onAirTimedStillClock_.restart(true), true)
                              : player_.seek(inPoint) && player_.play();
    if (repeated) {
      if (onAirTimedStillClock_.active()) {
        noteTimelineDiscontinuity(); // VidDeck 1.23.2: timed still repeat
        onAirTimedStillElapsedTimer_.restart();
      }
      onAirTimedStillCompletionDue_ = false;
      if (itemState) {
        startItemFadeIn(itemState->settings);
      } else {
        revealItemAfterRepeat();
      }
      seekLockMs_ = inPoint;
      seekLockTicks_ = 20;
      programPanel_->setTimelinePosition(inPoint);
      programPanel_->setRemainingTime(rangeDuration);
      refreshOnAirEndModePresentation();
      clearFault();
      return;
    }
    player_.pause();
    onAirStateMachine_.fail();
    refreshOnAirEndModePresentation();
    const QString detail =
        QStringLiteral("Could not execute End Mode \"Repeat\".");
    setFault(detail);
    synchronizeProgramPosition();
    showWarning(detail);
    return;
  }

  selectNextItemAfterOnAir(onAirMedia->itemId);
  refreshOnAirEndModePresentation();

  if (playlistModel_ &&
      (*endMode == PlaylistEndMode::Next ||
       *endMode == PlaylistEndMode::Goto)) {
    playlistModel_->refreshMediaAvailability();
  }
  if (*endMode == PlaylistEndMode::Goto && itemState && playlistModel_ &&
      itemState->settings.gotoTargetItemId != 0 &&
      playlistModel_->itemMediaOffline(
          itemState->settings.gotoTargetItemId)) {
    clearOnAir();
    return;
  }

  if (*endMode == PlaylistEndMode::Stop) {
    clearOnAir();
    return;
  }

  if (*endMode == PlaylistEndMode::Next ||
      *endMode == PlaylistEndMode::Goto) {
    nextTransition_.mode = *endMode;
    nextTransition_.due = true;
    maybePrepareNextItem(endPosition, endPosition);
    if (takePreparedNextItem()) {
      return;
    }
    if (onAirStateMachine_.phase() == PlaylistItemPlayoutPhase::Error) {
      return;
    }
    programPanel_->setTimelinePosition(endPosition);
    programPanel_->setRemainingTime(0);
    audioController_.setActive(false);
    if (!nextTransition_.itemId) {
      failNextTransition(
          *endMode == PlaylistEndMode::Goto
              ? QStringLiteral("No eligible GOTO destination is selected or available.")
              : QStringLiteral("No eligible next playlist clip is available."));
    }
    return;
  }

  bool paused = true;
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillClock_.holdAtEnd();
  } else {
    paused = player_.pause();
  }
  if (paused && !onAirTimedStillClock_.active() &&
      !onAirMedia->outPointMs && endPosition > inPoint) {
    const qint64 holdPosition = (std::max)(inPoint, endPosition - qint64{1});
    paused = player_.seek(holdPosition) && player_.pause();
  }
  if (paused) {
    programPanel_->setTimelinePosition(endPosition);
    programPanel_->setRemainingTime(0);
    audioController_.setActive(false);
    clearFault();
    return;
  }
  onAirStateMachine_.fail();
  const QString detail =
      QStringLiteral("Could not execute End Mode \"Pause\".");
  setFault(detail);
  synchronizeProgramPosition();
  showWarning(detail);
}

void ProgramPlayoutController::updatePlaybackUi() {
  // Poll file repeat boundaries at display cadence; the ordinary UI path uses
  // 100 ms. The prepared first frame is retained throughout an EOS handoff.
  const int interval = usesAlternatingRepeat() ? 16 : 100;
  if (busTimer_.interval() != interval) {
    busTimer_.setInterval(interval);
  }
  const qint64 onAirElapsedMs = onAirTimedStillElapsedTimer_.isValid()
                                    ? (std::max)(
                                          qint64{0},
                                          onAirTimedStillElapsedTimer_.restart())
                                    : 0;
  const qint64 dskElapsedMs = dskTimedStillElapsedTimer_.isValid()
                                  ? (std::max)(
                                        qint64{0},
                                        dskTimedStillElapsedTimer_.restart())
                                  : 0;
  onAirTimedStillCompletionDue_ =
      onAirTimedStillClock_.advance(onAirElapsedMs) ||
      onAirTimedStillCompletionDue_;
  dskTimedStillCompletionDue_ =
      dskTimedStillClock_.advance(dskElapsedMs) ||
      dskTimedStillCompletionDue_;
  player_.processBusMessages();
  checkProgramOutputStall();
  updateCueUi();
  updateDskUi();
  if (!programPanel_) {
    return;
  }
  programPanel_->setPlaybackState(
      onAirStateMachine_.preparedMedia() != nullptr, programIsPlaying());
  const qint64 duration = programDurationMs();
  if (duration >= 0) {
    programPanel_->setTimelineDuration(duration);
  }
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (onAirMedia && playlistModel_ && duration > 0) {
    const auto item = playlistModel_->itemState(onAirMedia->itemId);
    if (item && item->sourceType == PlaylistSourceType::File &&
        item->mediaType != PlaylistMediaType::StillImage) {
      playlistModel_->setKnownMediaDuration(item->id, duration);
    }
  }
  if (!onAirMedia) {
    programPanel_->clearTotalRemainingTime();
  }
  refreshOnAirEndModePresentation();
  const qint64 endPosition = playbackEnd(duration);
  refreshShowTimeRange(endPosition);
  if (pendingSeekMs_) {
    qint64 target = *pendingSeekMs_;
    pendingSeekMs_.reset();
    if (onAirMedia && endPosition >= onAirMedia->inPointMs) {
      target = std::clamp(target, onAirMedia->inPointMs, endPosition);
    }
    const bool timedStillWasPlaying = onAirTimedStillClock_.playing();
    const bool seekSucceeded = onAirTimedStillClock_.active()
                                   ? (onAirTimedStillClock_.seek(target), true)
                                   : player_.seek(target);
    if (seekSucceeded) {
      if (onAirTimedStillClock_.active()) {
        noteTimelineDiscontinuity(); // VidDeck 1.23.2: timed still seek
        onAirTimedStillElapsedTimer_.restart();
        onAirTimedStillCompletionDue_ =
            timedStillWasPlaying &&
            onAirTimedStillClock_.positionMs() >=
                onAirTimedStillClock_.durationMs();
        if (onAirTimedStillCompletionDue_) {
          onAirTimedStillClock_.pause();
        }
      }
      seekLockMs_ = target;
      seekLockTicks_ = 20;
      if (onAirMedia) {
        (void)onAirStateMachine_.markActive();
      }
      clearFault();
    } else {
      const QString detail = QStringLiteral("ON AIR seek failed.");
      setFault(detail);
      showWarning(detail);
      synchronizeProgramPosition();
    }
  }

  const qint64 position = programPositionMs();
  if (updateRowExtension(onAirMedia, position, endPosition)) {
    return;
  }
  if (usesAlternatingRepeat() && !row_.active) {
    maybePrepareNextItem(position, endPosition);
  }
  // VidDeck 1.35.9: a clip held at its end (End Mode Pause, or NEXT/GOTO
  // waiting) shows the end. The last video frame can stop a little before
  // the file's length (a longer audio track); the player then reports where
  // the video stopped, and the counter would step back (e.g. 00.02 left).
  qint64 shownPosition = position;
  if (onAirMedia && endPosition >= 0 && position >= 0 && !programIsPlaying() &&
      onAirStateMachine_.phase() == PlaylistItemPlayoutPhase::Ended) {
    shownPosition = (std::max)(position, endPosition);
  }
  if (!programPanel_->isTimelineSliderDown() && position >= 0) {
    if (seekLockMs_ && qAbs(position - *seekLockMs_) > 1000 &&
        --seekLockTicks_ > 0) {
      programPanel_->setTimelinePosition(*seekLockMs_);
    } else {
      seekLockMs_.reset();
      programPanel_->setTimelinePosition(shownPosition);
    }
  }
  if (onAirMedia && endPosition >= 0 && position >= 0) {
    const qint64 displayedPosition =
        std::clamp(programPanel_->timelinePosition(),
                   onAirMedia->inPointMs, endPosition);
    const qint64 currentItemRemainingMs =
        endPosition - displayedPosition;
    programPanel_->setRemainingTime(currentItemRemainingMs);
    if (row_.active) {
      // VidDeck 1.25: the row ends with its longest clip.
      const qint64 rowRemaining = (std::max)(qint64{0}, row_.lengthMs - rowExtensionTimeMs());
      updateTotalRemainingTime(rowRemaining);
      if (!row_.finishing) maybePrepareNextItem(endPosition - rowRemaining, endPosition);
    } else {
      updateTotalRemainingTime(currentItemRemainingMs);
      maybeStartItemFadeOut(position, endPosition);
      maybePrepareNextItem(position, endPosition);
    }
  }

  QString detail;
  bool programAudioError = false;
  const DualDeckPlayer::Event event = player_.takeEvent(detail, &programAudioError);
  if (event == DualDeckPlayer::Event::Error) {
    if (programAudioError) {
      finishMacroTransportRequest(false, detail);
      emit programAudioOutputError(detail);
      return;
    }
    const auto item = onAirMedia ? playlistModel_->itemState(onAirMedia->itemId) : std::nullopt;
    if (item && item->sourceType == PlaylistSourceType::File && player_.onAirMediaOffline()) {
      playlistModel_->setFileMediaOffline(item->id);
      clearOnAir(); // Retire the unavailable file without a GUI-thread stop/seek.
      showWarning(QStringLiteral("MEDIA OFFLINE\n") + detail);
      return;
    }
    const bool stopped = player_.stop();
    onAirTimedStillRestorePending_ = false;
    if (onAirTimedStillClock_.active()) {
      if (stopped) {
        onAirTimedStillClock_.pause();
      } else {
        onAirTimedStillClock_.reset();
      }
      onAirTimedStillCompletionDue_ = false;
    }
    if (onAirMedia) {
      if (stopped) {
        (void)onAirStateMachine_.markEnded();
      } else {
        onAirStateMachine_.fail();
      }
    }
    if (stopped) {
      audioController_.setActive(false);
    }
    if (!stopped) {
      detail += QStringLiteral("\nThe playback pipeline also failed to stop.");
    }
    if (nextTransition_.itemId || nextTransition_.preparationAttempted || nextTransition_.due) {
      cancelNextTransition(false);
    }
    synchronizeProgramPosition();
    reportPlaybackError(detail);
    finishMacroTransportRequest(false, detail);
    return;
  }

  if (onAirTimedStillRestorePending_) {
    onAirTimedStillRestorePending_ = false;
    playOnAir();
  }
  updateMacroTransportRequest();

  if (usesAlternatingRepeat() && !nextTransition_.paused && !row_.active) {
    const qint64 crossfadeDuration = repeatCrossfadeDurationMs(endPosition);
    if (!nextTransition_.due && crossfadeDuration > 0 && programIsPlaying() &&
        position >= 0 && endPosition >= position &&
        endPosition - position <= crossfadeDuration * playbackRate_) {
      nextTransition_.mode = PlaylistEndMode::Repeat;
      nextTransition_.due = true;
    }
    if (nextTransition_.due && takePreparedNextItem()) {
      return;
    }
  }

  if (onAirTimedStillCompletionDue_) {
    onAirTimedStillCompletionDue_ = false;
    handleOnAirCompletion(endPosition);
    return;
  }

  if (event == DualDeckPlayer::Event::EndOfStream &&
      !onAirTimedStillClock_.active()) {
    handleOnAirCompletion(endPosition);
  }
}

// ---- VidDeck 1.25: ON AIR row longer than its OUT 1 clip -------------------

qint64 ProgramPlayoutController::onAirRowTimeMs() const {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media) return -1;
  if (row_.active && row_.itemId == media->itemId)
    return std::clamp<qint64>(rowExtensionTimeMs(), 0, row_.lengthMs);
  qint64 position = player_.positionMs();
  if (position < 0 && programPanel_) position = programPanel_->timelinePosition();
  return position >= 0 ? (std::max)(qint64{0}, position - media->inPointMs) : -1;
}

bool ProgramPlayoutController::onAirRowPlaying() const {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media) return false;
  if (row_.active && row_.itemId == media->itemId &&
      (row_.finishing || row_.phase != RowExtension::Phase::Playing))
    return row_.running && !row_.finishing;
  return programIsPlaying();
}

qint64 ProgramPlayoutController::onAirRowExtendedLengthMs() const {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  return media && row_.active && row_.itemId == media->itemId ? row_.lengthMs : -1;
}

void ProgramPlayoutController::rowHoldBlack() {
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillClock_.pause();
  } else {
    (void)player_.pause();
  }
  // Only the picture: the playlist keeps the row's ON AIR frame.
  itemFadeInAnimation_.stop();
  itemFadeOutAnimation_.stop();
  (void)player_.setItemVideoFadeProgress(0.0F);
  if (programPanel_) programPanel_->setItemFadeProgress(0.0);
  audioController_.setActive(false);
}

void ProgramPlayoutController::rowHoldFrame() {
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillClock_.pause();
  } else {
    (void)player_.pause();
  }
  revealItemAfterRepeat(); // the picture stays (no fade)
  audioController_.setActive(false);
}

void ProgramPlayoutController::rowHold(RowExtension::Phase phase) {
  const bool frame = phase == RowExtension::Phase::Before ? row_.holdFirst
                     : phase == RowExtension::Phase::After ? row_.holdLast : false;
  if (frame) rowHoldFrame();
  else rowHoldBlack();
}

void ProgramPlayoutController::rowStartOut1(const PlaylistPreparedMedia *media) {
  bool started = true;
  if (onAirTimedStillClock_.active()) {
    onAirTimedStillClock_.restart(true);
    onAirTimedStillElapsedTimer_.restart();
    onAirTimedStillCompletionDue_ = false;
  } else {
    started = player_.seek(media->inPointMs) && player_.play();
  }
  noteTimelineDiscontinuity();
  seekLockMs_ = media->inPointMs;
  seekLockTicks_ = 20;
  const auto state = playlistModel_ ? playlistModel_->itemState(media->itemId) : std::nullopt;
  // The first frame already shown (START MODE Pause): no fade in from black.
  if (state && !row_.holdFirst) startItemFadeIn(state->settings);
  else revealItemAfterRepeat();
  audioController_.setActive(started && !onAirTimedStillClock_.active() && player_.currentSourceHasAudio());
  if (!started) {
    const QString detail = QStringLiteral("Playback failed.");
    setFault(detail);
    showWarning(detail);
  }
}

namespace {
// VidDeck 1.26: OUT 1 starting inside a row is started this much before its
// time (its first frame shows about that much after the start).
constexpr qint64 kRowOut1StartLeadMs = 100;
} // namespace

bool ProgramPlayoutController::updateRowExtension(const PlaylistPreparedMedia *media,
                                                  qint64 position, qint64 endPosition) {
  if (!media || !rowTimelineProvider_) {
    row_ = RowExtension{};
    return false;
  }
  if (media->itemId != row_.itemId) {
    row_ = RowExtension{};
    row_.itemId = media->itemId;
    row_.fresh = true;
  }
  if (row_.finishing) {
    // END MODE Repeat or PLAY after the end started the row again.
    if (!programIsPlaying()) return false;
    row_.finishing = false;
    row_.active = false;
    row_.fresh = true;
  }
  const vtrpon::RowTimeline timeline = rowTimelineProvider_(media->itemId);
  const qint64 clipMs = timeline.clips[0].durationMs;
  const bool extended = timeline.active && timeline.longest != 0 && clipMs > 0 &&
                        timeline.lengthMs > clipMs + 40;
  const qint64 local = position >= 0 ? std::clamp<qint64>(position - media->inPointMs, 0, (std::max)(qint64{0}, clipMs)) : 0;
  if (!row_.active) {
    if (!extended) {
      row_.fresh = false;
      return false;
    }
    row_.active = true;
    row_.lengthMs = timeline.lengthMs;
    row_.clipMs = clipMs;
    row_.repeat = timeline.clips[0].mode == PlaylistRowTiming::Repeat;
    row_.startMs = vtrpon::rowClipStartMs(timeline, 0);
    row_.holdFirst = timeline.clips[0].holdFirst;
    row_.holdLast = timeline.clips[0].holdLast;
    row_.loops = 0;
    row_.clock.restart();
    row_.running = programIsPlaying();
    const bool atStart = row_.fresh || local < 300;
    row_.fresh = false;
    qInfo() << "MULTI ROW extended item=" << media->itemId << "rowMs=" << row_.lengthMs
            << "out1Ms=" << clipMs << "repeat=" << row_.repeat << "startMs=" << row_.startMs;
    if (row_.startMs > 0 && atStart) {
      // OUT 1 starts later in the row: black until then.
      row_.phase = RowExtension::Phase::Before;
      row_.baseMs = 0;
      const auto item = playlistModel_ ? playlistModel_->itemState(media->itemId) : std::nullopt;
      const bool wasPlaying = programIsPlaying() ||
                              (item && item->settings.startMode == PlaylistStartMode::Play);
      rowHold(RowExtension::Phase::Before);
      if (!onAirTimedStillClock_.active()) (void)player_.seek(media->inPointMs);
      row_.running = wasPlaying;
      if (programPanel_) programPanel_->setPlaybackState(true, wasPlaying);
    } else {
      row_.phase = RowExtension::Phase::Playing;
      row_.baseMs = (atStart ? 0 : local) + row_.startMs;
    }
    return false;
  }
  if (!extended && row_.phase == RowExtension::Phase::Playing) {
    // The clips changed and OUT 1 is now the longest: normal ON AIR.
    row_.active = false;
    return false;
  }
  if (extended) {
    row_.lengthMs = timeline.lengthMs;
    row_.clipMs = clipMs;
    row_.holdFirst = timeline.clips[0].holdFirst;
    row_.holdLast = timeline.clips[0].holdLast;
  }
  if (row_.phase == RowExtension::Phase::Playing) {
    // VidDeck 1.26: the row clock runs on its own (OUT 2 / OUT 3 follow it
    // and must not jump). It takes OUT 1's position while paused / at a
    // resume, and when OUT 1 was moved (seek, frame step).
    const bool playingNow = programIsPlaying();
    if (position >= 0 && !(seekLockMs_ && seekLockTicks_ > 0)) {
      const qint64 follow = (row_.repeat ? row_.loops * row_.clipMs : row_.startMs) + local;
      if (!playingNow || !row_.running || std::llabs(follow - rowExtensionTimeMs()) > 150) {
        row_.baseMs = follow;
        row_.clock.restart();
      }
    }
    row_.running = playingNow;
  } else if (row_.phase == RowExtension::Phase::Before && row_.running &&
             rowExtensionTimeMs() >= row_.startMs - kRowOut1StartLeadMs) {
    // OUT 1 needs a moment to show its first frame: started this much early.
    row_.baseMs = rowExtensionTimeMs();
    row_.clock.restart();
    row_.phase = RowExtension::Phase::Playing;
    rowStartOut1(media);
  }
  if (row_.running && rowExtensionTimeMs() >= row_.lengthMs - 20) {
    qInfo() << "MULTI ROW end item=" << media->itemId << "rowMs=" << row_.lengthMs;
    if (row_.phase == RowExtension::Phase::Playing) rowHoldBlack();
    row_.finishing = true;
    handleOnAirCompletion(endPosition);
    return true;
  }
  return false;
}

bool ProgramPlayoutController::seekOnAirRow(qint64 rowMs) {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media || !row_.active || row_.itemId != media->itemId || row_.finishing || row_.clipMs <= 0)
    return false;
  // Not into the very end: the row's end runs END MODE on its own clock.
  const qint64 target = std::clamp<qint64>(rowMs, 0, (std::max)(qint64{0}, row_.lengthMs - 120));
  using Phase = RowExtension::Phase;
  Phase phase = Phase::Playing;
  qint64 local = 0;
  int loops = row_.loops;
  if (row_.repeat) {
    loops = int(target / row_.clipMs);
    local = target % row_.clipMs;
  } else if (target < row_.startMs) {
    phase = Phase::Before;
  } else if (target >= row_.startMs + row_.clipMs) {
    phase = Phase::After;
  } else {
    local = target - row_.startMs;
  }
  const Phase was = row_.phase;
  qInfo() << "MULTI ROW seek item=" << media->itemId << "rowMs=" << target
          << "phase=" << int(phase) << "was=" << int(was) << "out1Ms=" << local;
  row_.baseMs = target;
  row_.clock.restart();
  row_.loops = loops;
  row_.phase = phase;
  noteTimelineDiscontinuity();
  if (onAirTimedStillClock_.active()) {
    // A still OUT 1 has no media position: only its black / picture.
    if (phase != Phase::Playing && (was == Phase::Playing || was != phase)) rowHold(phase);
    if (phase == Phase::Playing && was != Phase::Playing) rowStartOut1(media);
    return true;
  }
  if (phase != Phase::Playing) {
    if (was == Phase::Playing || was != phase) rowHold(phase);
    if (phase == Phase::Before) (void)player_.seek(media->inPointMs);
    // VidDeck 1.29: the last frame when it stays (END MODE Pause).
    if (phase == Phase::After && row_.holdLast)
      (void)player_.seek(media->inPointMs + (std::max)(qint64{0}, row_.clipMs - 40));
    return true;
  }
  const qint64 position = media->inPointMs + local;
  bool ok = player_.seek(position);
  if (was != Phase::Playing) {
    // From black: the picture and the sound come back at this frame.
    if (row_.running) ok = player_.play() && ok;
    const auto state = playlistModel_ ? playlistModel_->itemState(media->itemId) : std::nullopt;
    if (state) startItemFadeIn(state->settings);
    else revealItemAfterRepeat();
    audioController_.setActive(ok && row_.running && player_.currentSourceHasAudio());
  }
  seekLockMs_ = position;
  seekLockTicks_ = 20;
  if (programPanel_) programPanel_->setTimelinePosition(position);
  return ok;
}

bool ProgramPlayoutController::rowExtensionTakesCompletion(const PlaylistPreparedMedia *media) {
  if (!row_.active || row_.finishing || row_.itemId != media->itemId ||
      row_.phase != RowExtension::Phase::Playing ||
      rowExtensionTimeMs() >= row_.lengthMs - 40) {
    return false;
  }
  onAirTimedStillCompletionDue_ = false;
  if (row_.repeat) {
    // OUT 1 loops inside the row (no END MODE, no play count).
    const bool looped = onAirTimedStillClock_.active()
                            ? (onAirTimedStillClock_.restart(true), true)
                            : player_.seek(media->inPointMs) && player_.play();
    if (looped) {
      ++row_.loops;
      row_.baseMs = rowExtensionTimeMs(); // continuous (OUT 2 / OUT 3 follow it)
      row_.clock.restart();
      noteTimelineDiscontinuity();
      if (onAirTimedStillClock_.active()) onAirTimedStillElapsedTimer_.restart();
      seekLockMs_ = media->inPointMs;
      seekLockTicks_ = 20;
      if (programPanel_) programPanel_->setTimelinePosition(media->inPointMs);
      return true;
    }
  }
  // Once: black after OUT 1 until the row ends.
  row_.phase = RowExtension::Phase::After;
  row_.baseMs = rowExtensionTimeMs(); // continuous (OUT 2 / OUT 3 follow it)
  row_.clock.restart();
  row_.running = true;
  if (onAirTimedStillClock_.active()) onAirTimedStillClock_.holdAtEnd();
  rowHold(RowExtension::Phase::After);
  return true;
}

void ProgramPlayoutController::reportPlaybackError(const QString &detail) {
  setFault(detail);
  if (userInfoCenter_) {
    userInfoCenter_->showError(QStringLiteral("PROGRAM"),
        vtrpon::LocalizedText("program.error.gstreamer_playback"), detail);
  }
}

void ProgramPlayoutController::refreshOnAirEndModePresentation() {
  if (!programPanel_ || !playlistModel_) {
    return;
  }
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  const auto item = onAirMedia
                        ? playlistModel_->itemState(onAirMedia->itemId)
                        : std::nullopt;
  if (!item) {
    programPanel_->clearEndMode();
    return;
  }
  const int currentPlayCount = onAirStateMachine_.currentPlayCount();
  playlistModel_->setItemCurrentPlayCount(item->id, currentPlayCount);
  programPanel_->setEndMode(item->settings, currentPlayCount);
}

void ProgramPlayoutController::toggleFtb() {
  ftbTargetCovered_ = !ftbTargetCovered_;
  emit ftbChanged(ftbTargetCovered_);
  ftbAnimation_.stop();
  ftbAnimation_.setStartValue(ftbCoverage_);
  ftbAnimation_.setEndValue(ftbTargetCovered_ ? 1.0 : 0.0);
  ftbBlinkRed_ = true;
  if (programPanel_) {
    programPanel_->setFtbButtonActive(true);
  }
  ftbBlinkTimer_.start();
  ftbAnimation_.start();
}

void ProgramPlayoutController::applyFtbCoverage(qreal coverage) {
  ftbAudioReleaseTimer_.stop();
  ftbCoverage_ = qBound<qreal>(0.0, coverage, 1.0);
  player_.setFtbCoverage(ftbCoverage_);
  emit ftbCoverageChanged(ftbCoverage_);
}

void ProgramPlayoutController::resetFtb() {
  const bool wasCovered = ftbTargetCovered_;
  const bool audioMuted = ftbCoverage_ > 0.0;
  ftbAnimation_.stop();
  ftbBlinkTimer_.stop();
  ftbTargetCovered_ = false;
  ftbBlinkRed_ = false;
  if (audioMuted) {
    // Only reached from OFF AIR: the decks were just muted upstream, but up
    // to a few hundred ms of their audio is still queued before the master
    // volume. Lifting FTB on the master now would play that audio as a burst.
    ftbCoverage_ = 0.0;
    player_.setFtbCoverage(0.0, false);
    emit ftbCoverageChanged(0.0);
    ftbAudioReleaseTimer_.start();
  } else {
    applyFtbCoverage(0.0);
  }
  if (programPanel_) {
    programPanel_->setFtbButtonActive(false);
  }
  if (wasCovered) {
    emit ftbChanged(false);
  }
}

void ProgramPlayoutController::showWarning(const QString &text) {
  if (userInfoCenter_) {
    static constexpr auto knownWarnings =
        std::to_array<std::pair<const char *, const char *>>({
            {"A clip currently ON AIR cannot be deleted.", "program.warning.delete_on_air"},
            {"A clip currently in DSK cannot be deleted.", "program.warning.delete_dsk"},
            {"The clip cannot be deleted because DSK could not be turned off.", "program.warning.delete_dsk_off_failed"},
            {"The clip cannot be deleted because its preparation could not be released.", "program.warning.delete_cue_release_failed"},
            {"Failed to switch OFF AIR. The playback state was not changed.", "program.warning.off_air_failed"},
            {"Select a clip to take ON AIR.", "program.warning.select_on_air_item"},
            {"Could not take the selected clip ON AIR.", "program.warning.take_cue_failed"},
            {"Could not retrieve the playlist clip to take ON AIR.", "program.warning.retrieve_on_air_item"},
            {"Could not retrieve the latest clip information when ON AIR started.", "program.warning.retrieve_on_air_latest"},
            {"The clip was taken ON AIR, but Start Mode \"Play\" could not be started.", "program.warning.start_play_failed"},
            {"Select a valid playlist clip to send to DSK.", "program.warning.select_dsk_item"},
            {"Could not prepare the DSK clip.", "program.warning.dsk_cue_failed"},
            {"Could not display DSK.", "program.warning.dsk_display_failed"},
            {"Could not execute DSK End Mode \"Stop\".", "program.warning.dsk_end_stop_failed"},
            {"Could not execute DSK End Mode \"Pause\".", "program.warning.dsk_end_pause_failed"},
            {"Could not execute DSK End Mode \"Repeat\".", "program.warning.dsk_end_repeat_failed"},
            {"Could not execute DSK End Mode \"Next\".", "program.warning.dsk_end_next_failed"},
            {"Could not turn DSK off.", "program.warning.dsk_off_failed"},
            {"A playback error occurred in DSK.", "program.warning.dsk_playback_error"},
            {"Failed to seek to the In point before playback.", "program.warning.seek_in_failed"},
            {"Playback failed.", "program.warning.playback_failed"},
            {"Pause failed.", "program.warning.pause_failed"},
            {"Playback rate change failed.", "program.warning.playback_rate_failed"},
            {"Could not retrieve the latest playlist clip information during end processing.", "program.warning.retrieve_end_item"},
            {"Could not execute End Mode \"Repeat\".", "program.warning.end_repeat_failed"},
            {"Could not execute End Mode \"Stop\".", "program.warning.end_stop_failed"},
            {"Could not execute End Mode \"Pause\".", "program.warning.end_pause_failed"},
            {"Could not execute End Mode \"Next\".", "program.warning.end_next_failed"},
            {"ON AIR seek failed.", "program.warning.seek_failed"},
        });
    for (const auto &[english, id] : knownWarnings) {
      if (text == QLatin1StringView(english)) {
        userInfoCenter_->showWarning(QStringLiteral("PROGRAM"),
                                     vtrpon::LocalizedText(id));
        return;
      }
    }
    userInfoCenter_->showWarning(QStringLiteral("PROGRAM"), text);
  }
}

void ProgramPlayoutController::setFault(const QString &detail) {
  if (programPanel_) {
    programPanel_->setProgramFault(detail);
  }
  if (playlistModel_ && playlistModel_->onAirItemId() != 0) {
    playlistModel_->setOnAirError(detail);
  }
}

void ProgramPlayoutController::clearFault() {
  if (programPanel_) {
    programPanel_->clearProgramFault();
  }
  if (playlistModel_ && playlistModel_->onAirItemId() != 0 &&
      !playlistModel_->onAirErrorDetail().isEmpty()) {
    playlistModel_->setOnAirError(QString());
  }
}

void ProgramPlayoutController::synchronizeProgramPosition() {
  if (!programPanel_) {
    return;
  }
  const qint64 duration = programDurationMs();
  if (duration >= 0) {
    programPanel_->setTimelineDuration(duration);
  }
  refreshShowTimeRange(playbackEnd(duration));
  const qint64 position = programPositionMs();
  if (position >= 0) {
    programPanel_->setTimelinePosition(position);
  }
  if (onAirStateMachine_.preparedMedia()) {
    const qint64 endPosition = playbackEnd(duration);
    if (endPosition >= 0 && position >= 0) {
      const qint64 currentItemRemainingMs =
          (std::max)(qint64{0}, endPosition - position);
      programPanel_->setRemainingTime(currentItemRemainingMs);
      updateTotalRemainingTime(currentItemRemainingMs);
    }
  }
}

void ProgramPlayoutController::updateTotalRemainingTime(
    qint64 currentItemRemainingMs) {
  if (!programPanel_ || !programPanel_->totalRemainingNeeded()) {
    if (programPanel_) {
      programPanel_->clearTotalRemainingTime();
    }
    return;
  }
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (!playlistModel_ || !onAirMedia) {
    programPanel_->clearTotalRemainingTime();
    return;
  }

  const PlaylistTotalRemaining total = playlistModel_->totalRemainingForPlayout(
      onAirMedia->itemId,
      PlaylistMapPlaybackProgress{
          (std::max)(currentItemRemainingMs, qint64{0}),
          (std::max)(onAirStateMachine_.currentPlayCount(), 1), playbackRate_});
  if (total.infinite) {
    programPanel_->setTotalRemainingInfinite();
    return;
  }
  if (!total.durationMs) {
    programPanel_->clearTotalRemainingTime();
    return;
  }
  programPanel_->setTotalRemainingTime(*total.durationMs);
}

// VidDeck 1.17 ShowTime: the ON AIR counters run from Start to End of the
// clip on air (playback itself stays IN -> OUT). Read each tick, so a change
// applied while on air shows at once.
void ProgramPlayoutController::refreshShowTimeRange(qint64 endPosition) {
  if (!programPanel_) return;
  std::optional<PlaylistShowTimeRange> range;
  const PlaylistPreparedMedia *onAirMedia = onAirStateMachine_.preparedMedia();
  if (onAirMedia && playlistModel_ && endPosition >= 0 &&
      !onAirTimedStillClock_.active()) {
    const auto item = playlistModel_->itemState(onAirMedia->itemId);
    if (item && playlistShowTimeActive(item->settings))
      range = playlistShowTimeRange(item->settings, endPosition);
  }
  programPanel_->setShowTimeRange(range);
}

qint64 ProgramPlayoutController::playbackEnd(qint64 duration) const {
  const PlaylistPreparedMedia *onAirMedia =
      onAirStateMachine_.preparedMedia();
  if (!onAirMedia) {
    return duration;
  }
  qint64 endPosition = onAirMedia->outPointMs.value_or(duration);
  if (duration >= 0 && endPosition >= 0) {
    endPosition = (std::min)(endPosition, duration);
  }
  return endPosition;
}

qint64 ProgramPlayoutController::programPositionMs() const {
  return onAirTimedStillClock_.active()
             ? onAirTimedStillClock_.positionMs()
             : player_.positionMs();
}

qint64 ProgramPlayoutController::programDurationMs() const {
  return onAirTimedStillClock_.active()
             ? onAirTimedStillClock_.durationMs()
             : player_.durationMs();
}

bool ProgramPlayoutController::programIsPlaying() const {
  return onAirTimedStillClock_.active()
             ? onAirTimedStillClock_.playing()
             : player_.isPlaying();
}

// VidDeck 1.23.2: redundancy health / Program stall detection.
qint64 ProgramPlayoutController::onAirPresentedPositionMs() const {
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media || onAirTimedStillClock_.active()) {
    return -1;
  }
  if (playlistModel_) {
    const auto item = playlistModel_->itemState(media->itemId);
    if (item && item->mediaType == PlaylistMediaType::StillImage) {
      return -1;
    }
  }
  return player_.presentedPositionMs();
}

quint64 ProgramPlayoutController::onAirTimelineEpoch() const {
  // Both counters only grow; their sum changes whenever either does.
  return player_.timelineEpoch() +
         controllerTimelineEpoch_.load(std::memory_order_relaxed);
}

bool ProgramPlayoutController::programRenderAlive() const {
  const DualDeckPlayer::ProgramOutputHealth health =
      player_.programOutputHealth();
  return vtrpon::programRenderAliveFor(health.compositorRunning,
                                       health.renderAgeMs);
}

bool ProgramPlayoutController::programOutputStalled() const {
  return evaluateProgramOutputStall() !=
         static_cast<int>(vtrpon::ProgramStall::None);
}

int ProgramPlayoutController::evaluateProgramOutputStall() const {
  const DualDeckPlayer::ProgramOutputHealth health =
      player_.programOutputHealth();
  vtrpon::ProgramStallInputs in;
  in.compositorRunning = health.compositorRunning;
  in.renderAgeMs = health.renderAgeMs;
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  const PlaylistItemPlayoutPhase phase = onAirStateMachine_.phase();
  in.onAir = media != nullptr && health.onAirDeck >= 0 &&
             (phase == PlaylistItemPlayoutPhase::Prepared ||
              phase == PlaylistItemPlayoutPhase::Active);
  if (in.onAir) {
    in.playing = !onAirTimedStillClock_.active() && player_.isPlaying();
    in.hasVideo = health.onAirHasVideo;
    in.reopening = health.onAirReopening;
    in.ftbCovered = ftbCoverage_ >= 1.0;
    in.rate = playbackRate_;
    in.timelineChangeAgeMs = player_.timelineChangeAgeMs();
    in.frameAgeMs = health.onAirFrameAgeMs;
    in.frameIntervalMs = health.onAirFrameIntervalMs;
    if (playlistModel_) {
      const auto item = playlistModel_->itemState(media->itemId);
      in.stillImage = item && item->mediaType == PlaylistMediaType::StillImage;
    }
    // The video branch ended before the audio (or sparse video reached its
    // last frame): PLAYING without new frames is expected then.
    in.ended = health.onAirAtEnd || health.onAirVideoEos;
    if (in.playing && in.hasVideo && !in.ended && !in.stillImage) {
      // End-hold: a clip waiting at its end for NEXT/GOTO stays PLAYING
      // without frames. Only checked when everything else says "stalled".
      in.ended = onAirNearEnd(in.frameIntervalMs);
    }
  }
  return static_cast<int>(vtrpon::evaluateProgramStall(in));
}

bool ProgramPlayoutController::onAirNearEnd(qint64 frameIntervalMs) const {
  const qint64 end = playbackEnd(player_.durationMs());
  const qint64 position = player_.positionMs();
  const qint64 margin =
      (std::max)(qint64{500}, 2 * (std::max)(qint64{0}, frameIntervalMs));
  return end >= 0 && position >= 0 && position >= end - margin;
}

bool ProgramPlayoutController::onAirTimelineJudgeable() const {
  // VidDeck 1.23.2: read on the UI thread like the other ON AIR state;
  // the player parts are atomics / non-blocking compositor reads.
  // VidDeck 1.25: OUT 1 waiting in black inside a longer row is not judged.
  if (row_.active && (row_.finishing || row_.phase != RowExtension::Phase::Playing)) return false;
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!media || onAirStateMachine_.phase() != PlaylistItemPlayoutPhase::Active ||
      onAirTimedStillClock_.active()) {
    return false;
  }
  if (playlistModel_) {
    const auto item = playlistModel_->itemState(media->itemId);
    if (!item || item->mediaType == PlaylistMediaType::StillImage) return false;
  }
  const DualDeckPlayer::ProgramOutputHealth health = player_.programOutputHealth();
  if (health.onAirDeck < 0 || health.onAirAtEnd || health.onAirVideoEos ||
      health.onAirSoftwareResumePending || health.onAirPreparing) {
    return false;
  }
  return !onAirNearEnd(health.onAirFrameIntervalMs);
}

void ProgramPlayoutController::checkProgramOutputStall() {
  const auto stall =
      static_cast<vtrpon::ProgramStall>(evaluateProgramOutputStall());
  if (stall == vtrpon::ProgramStall::None) {
    return;
  }
  const DualDeckPlayer::ProgramOutputHealth health =
      player_.programOutputHealth();
  // One report per ON AIR clip (a TAKE or OFF AIR starts a new one).
  if (stallReported_ && stallReportedTakeSerial_ == health.takeSerial) {
    return;
  }
  stallReported_ = true;
  stallReportedTakeSerial_ = health.takeSerial;
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  qWarning().noquote()
      << "PROGRAM_STALL kind=" + QString::fromLatin1(vtrpon::programStallName(stall))
      << "item=" + QString::number(media ? media->itemId : 0)
      << "phase=" + QString::number(static_cast<int>(onAirStateMachine_.phase()))
      << "playing=" + QString::number(programIsPlaying() ? 1 : 0)
      << "rate=" + QString::number(playbackRate_)
      << "ftb=" + QString::number(ftbCoverage_)
      << "positionMs=" + QString::number(player_.positionMs())
      << "presentedMs=" + QString::number(onAirPresentedPositionMs())
      << "epoch=" + QString::number(onAirTimelineEpoch())
      << "sinceChangeMs=" + QString::number(player_.timelineChangeAgeMs())
      << "cue=" + QString::number(cue_ ? cue_->itemId : 0)
      << "cueState=" + QString::number(static_cast<int>(lastCueStatus_))
      << player_.programOutputDiagnostics();
  if (userInfoCenter_) {
    userInfoCenter_->showError(
        QStringLiteral("PROGRAM"),
        QStringLiteral("ON AIR output stopped. Take the next clip; if it does "
                       "not recover, restart VidDeck."));
  }
}

void ProgramPlayoutController::selectNextItemAfterOnAir(quint64 itemId, bool adaptive) {
  // A newer request (another TAKE, OFF AIR, end of item) replaces a pending
  // one.
  ++nextStandbyGeneration_;
  nextStandbyTimer_.stop();
  if (!autoSelectNextItemAfterOnAir_ || !playlistPanel_ || itemId == 0) {
    return;
  }
  if (const auto item = playlistModel_ ? playlistModel_->itemState(itemId) : std::nullopt;
      item && playlistModel_->isLibraryPlaylist(item->playlistNumber)) {
    return;
  }
  if (adaptive) {
    // VidDeck NEXT STANDBY: the next row is selected (and so preloaded)
    // only when the new ON AIR item plays steadily, so its start-up and the
    // standby's decoding do not compete. Heavy media simply take longer.
    nextStandbyItemId_ = itemId;
    nextStandbySelection_ = playlistPanel_->selectedItemId();
    nextStandbyStartPositionMs_ = -1;
    nextStandbyStableSinceMs_ = -1;
    const auto stats = player_.fullscreenOutputStats();
    nextStandbyDropped_ = stats.onAirDroppedFrames;
    nextStandbyLate_ = stats.latePresents;
    nextStandbyClock_.start();
    if (nextStandbyTimer_.interval() != 100) {
      nextStandbyTimer_.setInterval(100);
      connect(&nextStandbyTimer_, &QTimer::timeout, this,
              &ProgramPlayoutController::checkNextStandbyReady, Qt::UniqueConnection);
    }
    nextStandbyTimer_.start();
    return;
  }
  const quint64 generation = nextStandbyGeneration_;
  const QPointer<PlaylistPanel> guardedPlaylistPanel = playlistPanel_;
  QTimer::singleShot(0, this, [this, guardedPlaylistPanel, itemId, generation] {
    if (generation != nextStandbyGeneration_) return;
    if (guardedPlaylistPanel) {
      QScopedValueRollback<bool> automaticSelection(internalAutoSelection_, true);
      (void)guardedPlaylistPanel->selectNextItemAfter(itemId);
    }
  });
}

void ProgramPlayoutController::checkNextStandbyReady() {
  constexpr qint64 kMinimumWaitMs = 300;   // never during the TAKE itself
  constexpr qint64 kSteadyPlayMs = 500;    // media time that must have played
  constexpr qint64 kStableWindowMs = 400;  // no new dropped / late frames
  constexpr qint64 kMaximumWaitMs = 5000;  // give up waiting, select anyway
  const qint64 elapsed = nextStandbyClock_.elapsed();
  const PlaylistPreparedMedia *media = onAirStateMachine_.preparedMedia();
  if (!playlistPanel_ || !media || media->itemId != nextStandbyItemId_) {
    nextStandbyTimer_.stop(); // ON AIR changed: nothing to do
    return;
  }
  if (playlistPanel_->selectedItemId() != nextStandbySelection_) {
    nextStandbyTimer_.stop(); // the operator picked another row
    return;
  }
  bool ready = false;
  if (elapsed >= kMaximumWaitMs) {
    ready = true;
  } else if (elapsed >= kMinimumWaitMs
             && crossfadeAnimation_.state() != QAbstractAnimation::Running) {
    if (!programIsPlaying()) {
      ready = true; // paused / still: no running decode to protect
    } else {
      const qint64 position = player_.positionMs();
      if (nextStandbyStartPositionMs_ < 0 && position >= 0)
        nextStandbyStartPositionMs_ = position;
      const auto stats = player_.fullscreenOutputStats();
      const bool hiccup = stats.onAirDroppedFrames != nextStandbyDropped_
          || stats.latePresents != nextStandbyLate_;
      nextStandbyDropped_ = stats.onAirDroppedFrames;
      nextStandbyLate_ = stats.latePresents;
      if (hiccup || nextStandbyStableSinceMs_ < 0) nextStandbyStableSinceMs_ = elapsed;
      const bool played = nextStandbyStartPositionMs_ >= 0
          && position - nextStandbyStartPositionMs_ >= kSteadyPlayMs;
      ready = played && elapsed - nextStandbyStableSinceMs_ >= kStableWindowMs;
    }
  }
  if (!ready) return;
  nextStandbyTimer_.stop();
  qInfo().noquote() << QStringLiteral("NEXT STANDBY after %1 ms (item=%2)")
                           .arg(elapsed).arg(nextStandbyItemId_);
  QScopedValueRollback<bool> automaticSelection(internalAutoSelection_, true);
  (void)playlistPanel_->selectNextItemAfter(nextStandbyItemId_);
}

void ProgramPlayoutController::setBackgroundColor(const QColor &color) {
  player_.setBackgroundColor(color);
}

void ProgramPlayoutController::requestProgramOutputDevice(const QString &id) { player_.requestProgramOutputDevice(id); }
void ProgramPlayoutController::reopenProgramOutputDevice() { player_.reopenProgramOutputDevice(); }
QString ProgramPlayoutController::appliedProgramOutputDevice() const { return player_.appliedProgramOutputDevice(); }
QString ProgramPlayoutController::programOutputDeviceStatusKey() const { return player_.programOutputDeviceStatusKey(); }
bool ProgramPlayoutController::programAudioOutputReady() const { return player_.programAudioOutputReady(); }
