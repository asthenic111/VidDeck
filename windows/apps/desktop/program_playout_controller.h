#pragma once

#include <functional>

#include "dual_deck_player.h"
#include "multi_row_timeline.h"
#include "language_text.h"
#include "playlist_item.h"
#include "playlist_item_playout_state_machine.h"
#include "program_audio_controller.h"
#include "timed_still_playout_clock.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>

#include <atomic>
#include <memory>
#include <optional>

class PlaylistModel;
class PlaylistPanel;
class ProgramPanel;
class UserInfoCenter;
class QWidget;

class ProgramPlayoutController final : public QObject {
  Q_OBJECT

public:
  ProgramPlayoutController(QWidget *videoWindow, ProgramPanel *programPanel,
                           PlaylistPanel *playlistPanel,
                           PlaylistModel *playlistModel,
                           UserInfoCenter *userInfoCenter,
                           bool use4kProgramOutput,
                           QObject *parent = nullptr);
  ~ProgramPlayoutController() override;

  void setBackgroundColor(const QColor &color);
  VideoFrameCapture captureStillFrame() const { return player_.captureStillFrame(); }
  bool isAvailable() const;
  DualDeckPlayer::FullscreenOutputStats fullscreenOutputStats() const;
  // VidDeck multichannel audio.
  std::array<double, 16> onAirChannelPeaks() const { return player_.onAirChannelPeaks(); }
  int onAirSourceChannels() const;
  // Re-applies the ON AIR item's channel trims (after an EDIT change).
  void refreshOnAirChannelTrims();
  // VidDeck: EDIT changes to the ON AIR row's volume and delay apply live.
  void applyOnAirItemAudio(const PlaylistItemSettings &settings);
  void applyAudioRouting(const vtrpon::AudioRoutingConfig &config) {
    player_.applyAudioRouting(config);
    refreshOnAirChannelTrims(); // automatic channel masks follow 2CH / 16CH
  }
  qint64 programAudioLatencyMs() const { return player_.programAudioLatencyMs(); }
  DualDeckPlayer::WordClockStatus programWordClockStatus() const { return player_.programWordClockStatus(); }
  // VidDeck multi-output.
  double playbackRate() const { return playbackRate_; }
  bool onAirPlaying() const { return onAirStateMachine_.preparedMedia() && programIsPlaying(); }
  // VidDeck 1.25 (MULTI): timeline of a row (OUT 1 / OUT 2 / OUT 3 clips).
  // When an OUT 2 / OUT 3 clip is longer than OUT 1, the row runs on its own
  // clock: OUT 1 waits in black / loops / ends in black by its row timing,
  // and END MODE runs when the row (its longest clip) ends.
  void setRowTimelineProvider(std::function<vtrpon::RowTimeline(quint64)> provider) {
    rowTimelineProvider_ = std::move(provider);
  }
  // Time since the start of the ON AIR row (-1 = nothing ON AIR) and whether
  // the row is running (also while OUT 1 waits in black).
  // VidDeck 1.26: the item END MODE NEXT / GOTO goes to (0 = none).
  quint64 nextTransitionItemId() const { return nextTransition_.itemId.value_or(0); }
  qint64 onAirRowTimeMs() const;
  bool onAirRowPlaying() const;
  // Length of the ON AIR row when it is longer than its OUT 1 clip, else -1.
  qint64 onAirRowExtendedLengthMs() const;
  // VidDeck 1.26 (redundancy): moves the ON AIR row (longer than its OUT 1
  // clip) to `rowMs` on its clock: OUT 1 black before / after its span,
  // or at the matching frame (REPEAT: the matching loop). OUT 2 / OUT 3
  // follow the row clock. False when the ON AIR item has no such row.
  bool seekOnAirRow(qint64 rowMs);
  // VidDeck 1.18 sync: the selected (standby) item's CUE is prepared.
  bool selectedItemCueReady();
  // VidDeck: media position of the ON AIR deck (-1 when nothing is ON AIR).
  qint64 onAirMediaPositionMs() const {
    return onAirStateMachine_.preparedMedia() ? player_.positionMs() : -1;
  }
  // VidDeck 1.23.2 (redundancy health) -- interface used by SyncRuntime.
  // Media position (ms) of the ON AIR frame last actually presented on the
  // Program output; -1 when unknown / nothing ON AIR. Unlike
  // onAirMediaPositionMs() it stops when the picture stops.
  // Taken from the media time of the deck frame the Program compositor last
  // drew (stream time of that sample, the time base of positionMs()). Still
  // images report -1; audio-only clips report the player position.
  qint64 onAirPresentedPositionMs() const;
  // Incremented on every intentional discontinuity of the ON AIR timeline
  // (TAKE, seek, repeat/loop wrap, frame step, rate change, pause/resume,
  // library take/return, OFF AIR). Thread-safe.
  quint64 onAirTimelineEpoch() const;
  // ON AIR, playing, and no new Program frame for about a second, or the
  // Program compositor stopped rendering. See program_output_health.h.
  bool programOutputStalled() const;
  // The Program compositor is rendering (also while OFF AIR, black). False
  // when the compositor is not running.
  bool programRenderAlive() const;
  // VidDeck 1.23.2: false while the ON AIR timeline must not be judged by a
  // peer: not Active (preparing/ending), EOS pending or within the end
  // margin, end-hold, software-decoder reopen/resume pending, file
  // preparation active. SyncRuntime sends timed=false then.
  bool onAirTimelineJudgeable() const;
  void setOutputKeystone(const std::array<float, 9> &homography, bool enabled) {
    player_.setOutputKeystone(homography, enabled);
  }
  void setOutputCrosshatch(bool enabled) { player_.setOutputCrosshatch(enabled); }
  // VidDeck 1.38.0: preview output windows.
  void setPreviewOutputTargets(const std::vector<DualDeckPlayer::PreviewOutputWindow> &windows) {
    player_.setPreviewOutputTargets(windows);
  }
  void setExtraOutputKeystone(int output, const std::array<float, 9> &homography, bool enabled) {
    player_.setExtraOutputKeystone(output, homography, enabled);
  }
  void setExtraOutputCrosshatch(int output, bool enabled) { player_.setExtraOutputCrosshatch(output, enabled); }
  void setMasterClipLimit(bool enabled, double ceilingDb) { player_.setMasterClipLimit(enabled, ceilingDb); }
  double masterClipLimitReductionDb() const { return player_.masterClipLimitReductionDb(); }
  // VidDeck MAL (Media Asset Library): emergency replacement of ON AIR.
  // TAKE puts a library item ON AIR with the ON AIR crossfade setting and
  // remembers the interrupted playlist row; RETURN puts that row back from
  // the interrupted position (OFF AIR when nothing was interrupted).
  bool takeLibraryItem(quint64 itemId);
  bool returnFromLibrary();
  bool libraryItemOnAir() const;
  quint64 libraryPendingTakeItemId() const { return pendingDirectTakeItemId_.value_or(0); }
  bool canRemoveItem(quint64 itemId);
  bool prepareForItemRemoval(quint64 itemId);
  void refreshWindowHandles();
  void shutdown();
  void requestShutdown();
  bool shutdownComplete();
  void setAutoSelectNextItemAfterOnAir(bool enabled);
  void setAllowSameItemOnAirRetake(bool enabled);
  // VidDeck 1.16.1: called just before a clip is taken (or prepared for an
  // automatic NEXT/GOTO/REPEAT) ON AIR. Returns true when it changed the
  // clip (EDIT applied its unsaved settings and released the clip).
  void setBeforeOnAirHook(std::function<bool(quint64)> hook) { beforeOnAirHook_ = std::move(hook); }
  void requestProgramOutputDevice(const QString &id);
  // VidDeck 1.23.1: reopen the ON AIR audio sink on the current Windows
  // default device; video keeps playing.
  void reopenProgramOutputDevice();
  QString appliedProgramOutputDevice() const;
  QString programOutputDeviceStatusKey() const;
  bool programAudioOutputReady() const;
  void reportPlaybackError(const QString &detail);
  bool validateMacroTarget(quint64 itemId, QString *error = nullptr) const;
  bool requestMacroCue(quint64 requestId, quint64 itemId,
                       QString *error = nullptr);
  bool requestMacroTake(quint64 requestId, quint64 itemId, bool requireReady,
                        bool crossfade, qint64 crossfadeDurationMs,
                        QString *error = nullptr);
  void cancelMacroRequests();
  bool executeMacroTransport(const QString &operation, QString *error = nullptr);
  bool requestMacroTransport(quint64 requestId, const QString &operation,
                             QString *error = nullptr);
  bool setMacroPlaybackRate(double rate, QString *error = nullptr);

public slots:
  void clearOnAir();
  void playOnAir();
  void pauseOnAir();
  bool stepOnAirFrames(int frameCount);
  void setPlaybackRate(double rate);
  void togglePlayback();
  void toggleFtb();
  void toggleDsk();
  void playDsk();
  void pauseDsk();
  void takeSelectedPlaylistItemOnAir();

signals:
  void programAudioOutputError(const QString &detail);
  void onAirChanged(bool onAir);
  void ftbChanged(bool active);
  // VidDeck 1.32.0: the FTB level (0..1) as it fades, for outputs 2 / 3.
  void ftbCoverageChanged(qreal coverage);
  void macroRequestFinished(quint64 requestId, bool success, const QString &detail);
  void macroIntervention(const QString &reason);
  void macroReservationFailed(const QString &detail);
  void libraryStateChanged();

private:
  friend class ProgramPlayoutTransitionTest;

  // Media preparation key. Start/End modes are resolved by item ID when the
  // corresponding transition fires, so mode-only edits do not rebuild CUE.
  struct CueRequest {
    quint64 itemId = 0;
    QString path;
    QString displayName;
    PlaylistSourceType sourceType = PlaylistSourceType::File;
    qint64 inPointMs = 0;
    std::optional<qint64> outPointMs = std::nullopt;
    double playbackRate = 1.0;
    // Part of the preparation key: changing it re-prepares the CUE deck.
    PlaylistAspectMode aspectMode = PlaylistAspectMode::Fit;

    bool operator==(const CueRequest &) const = default;
  };

  enum class PlayoutTarget { Program, Dsk };

  struct NextTransitionState {
    std::optional<quint64> itemId;
    std::optional<PlaylistEndMode> mode;
    std::optional<CueRequest> request;
    bool preparationAttempted = false;
    bool due = false;
    bool paused = false;
  };

  struct MacroRequest {
    quint64 requestId = 0;
    bool take = false;
    bool crossfade = false;
    qint64 crossfadeDurationMs = kDefaultItemFadeDurationMs;
  };
  struct MacroTransportRequest {
    quint64 requestId = 0;
    quint64 itemId = 0;
  };

  void updateMacroRequest();
  void updateMacroTransportRequest();
  void finishMacroTransportRequest(bool success, const QString &detail = {});
  void finishMacroRequest(bool success, const QString &detail = {});
  void interruptMacroReservation(const QString &reason);
  void failMacroReservation(const QString &detail);

  CueRequest cueRequestFor(const PlaylistItemState &item) const;
  bool takeCueOnAir(const PlaylistItemState &item);
  bool takeCueOnAir(const PlaylistItemState &item, bool crossfade,
                    qint64 crossfadeDurationMs);
  void startCrossfade(qint64 durationMs);
  void startItemFadeIn(const PlaylistItemSettings &settings);
  void maybeStartItemFadeOut(qint64 positionMs, qint64 endPositionMs);
  void finishItemFadeForEnd(bool fadeOutEnabled);
  void revealItemAfterRepeat();
  void applyItemFadeProgress();
  void applyOnAirHighlightProgress(qreal itemProgress);
  void finishOnAirHighlightCrossfade();
  void resetItemFadeState();
  void scheduleSelectedItemCue();
  void scheduleCueRequest(std::optional<CueRequest> requestedCue, bool retryFailed = false);
  bool cueReplacementMustWait();
  void applyPendingCue();
  void beginPendingCue();
  void updateCueUi();
  void maybePrepareNextItem(qint64 positionMs, qint64 endPositionMs);
  bool maybePrepareNextItem(PlayoutTarget target, qint64 positionMs,
                            qint64 endPositionMs);
  std::optional<PlaylistItemState> preparedNextItem(PlayoutTarget target) const;
  bool takePreparedNextItem();
  bool usesAlternatingRepeat() const;
  bool ownsAutomaticTransitionCue(const CueRequest &request) const;
  qint64 repeatCrossfadeDurationMs(qint64 endPositionMs) const;
  bool takePreparedRepeatItem(const PlaylistItemState &item);
  void cancelNextTransition(bool restoreSelectedCue,
                            PlayoutTarget target = PlayoutTarget::Program);
  void resetNextTransitionState();
  void failNextTransition(const QString &detail);
  void handleOnAirCompletion(qint64 playbackEnd);
  void updatePlaybackUi();
  void refreshOnAirEndModePresentation();
  CueRequest dskRequestFor(const PlaylistItemState &item) const;
  bool cueSelectedPlaylistItemToDsk();
  bool cuePlaylistItemToDsk(const PlaylistItemState &item, bool pendingOn);
  bool activatePendingDsk();
  bool takePreparedNextDskItem();
  void maybePrepareNextDskItem(qint64 positionMs, qint64 endPositionMs);
  void resetNextDskTransitionState(bool clearCue);
  void handleDskCompletion();
  void startDskCrossfade(qint64 durationMs);
  void startDskFadeIn(const PlaylistItemSettings &settings);
  void maybeStartDskFadeOut(qint64 positionMs, qint64 endPositionMs);
  void applyDskFadeProgress();
  void resetDskFadeState();
  void setDskAnimationsPaused(bool paused);
  void updateDskTransportControls();
  void failDsk(const QString &detail);
  void beginDskOff();
  void finishDskOff();
  void setPendingDskOn(bool pending);
  QString takeDskFailureDetail(const QString &fallback);
  void updateDskUi();
  void updateDskSelectionAvailability();
  void applyFtbCoverage(qreal coverage);
  void resetFtb();
  void showWarning(const QString &text);
  void setFault(const QString &detail);
  void clearFault();
  void synchronizeProgramPosition();
  // VidDeck 1.23.2: Program stall detection and its one-shot report.
  int evaluateProgramOutputStall() const;
  bool onAirNearEnd(qint64 frameIntervalMs) const;
  void checkProgramOutputStall();
  void noteTimelineDiscontinuity() {
    controllerTimelineEpoch_.fetch_add(1, std::memory_order_relaxed);
  }
  std::atomic<quint64> controllerTimelineEpoch_{0};
  quint64 stallReportedTakeSerial_ = 0;
  bool stallReported_ = false;
  void updateTotalRemainingTime(qint64 currentItemRemainingMs);
  qint64 playbackEnd(qint64 duration) const;
  void refreshShowTimeRange(qint64 endPosition);
  qint64 programPositionMs() const;
  qint64 programDurationMs() const;
  bool programIsPlaying() const;
  // adaptive: wait until the new ON AIR item plays steadily (see
  // checkNextStandbyReady) before selecting and preloading the next row.
  void selectNextItemAfterOnAir(quint64 itemId, bool adaptive = false);
  void checkNextStandbyReady();
  quint64 nextStandbyGeneration_ = 0;
  QTimer nextStandbyTimer_;
  QElapsedTimer nextStandbyClock_;
  // VidDeck 1.25: ON AIR row longer than its OUT 1 clip.
  struct RowExtension {
    enum class Phase { Before, Playing, After };
    quint64 itemId = 0;
    bool active = false;
    bool fresh = false;      // restart from the row start (END MODE Repeat, PLAY after the end)
    bool finishing = false;  // the row reached its end
    Phase phase = Phase::Playing;
    qint64 lengthMs = 0;     // the row (longest clip)
    qint64 clipMs = 0;       // OUT 1 IN -> OUT
    qint64 startMs = 0;      // OUT 1 start in the row (Once)
    bool repeat = false;
    int loops = 0;
    qint64 baseMs = 0;
    QElapsedTimer clock;
    bool running = false;
    // VidDeck 1.29: first frame before OUT 1 starts (START MODE Pause),
    // last frame after it ends (END MODE Pause); else black.
    bool holdFirst = false;
    bool holdLast = false;
  };
  RowExtension row_;
  std::function<vtrpon::RowTimeline(quint64)> rowTimelineProvider_;
  qint64 rowExtensionTimeMs() const {
    return row_.baseMs + (row_.running && row_.clock.isValid() ? row_.clock.elapsed() : 0);
  }
  // true: the tick must stop (the row ended and END MODE ran).
  bool updateRowExtension(const PlaylistPreparedMedia *media, qint64 position, qint64 endPosition);
  bool rowExtensionTakesCompletion(const PlaylistPreparedMedia *media);
  void rowHoldBlack();
  void rowHoldFrame();                      // VidDeck 1.29: paused, picture stays
  void rowHold(RowExtension::Phase phase);  // black or the frame, as the clip says
  void rowStartOut1(const PlaylistPreparedMedia *media);
  quint64 nextStandbyItemId_ = 0;
  quint64 nextStandbySelection_ = 0;
  qint64 nextStandbyStartPositionMs_ = -1;
  quint64 nextStandbyDropped_ = 0;
  quint64 nextStandbyLate_ = 0;
  qint64 nextStandbyStableSinceMs_ = -1;

  QPointer<QWidget> videoWindow_;
  QPointer<ProgramPanel> programPanel_;
  QPointer<PlaylistPanel> playlistPanel_;
  QPointer<PlaylistModel> playlistModel_;
  UserInfoCenter *userInfoCenter_ = nullptr;
  PlaylistItemPlayoutStateMachine onAirStateMachine_;
  PlaylistItemPlayoutStateMachine dskStateMachine_;
  DualDeckPlayer player_;
  ProgramAudioController audioController_;
  QTimer busTimer_;
  QTimer ftbBlinkTimer_;
  // VidDeck: after OFF AIR under FTB the master stays silent until the
  // audio already queued behind the deck mutes has drained (no noise burst).
  QTimer ftbAudioReleaseTimer_;
  QElapsedTimer onAirTimedStillElapsedTimer_;
  QElapsedTimer dskTimedStillElapsedTimer_;
  QVariantAnimation ftbAnimation_;
  QVariantAnimation crossfadeAnimation_;
  QVariantAnimation itemFadeInAnimation_;
  QVariantAnimation itemFadeOutAnimation_;
  QVariantAnimation dskCrossfadeAnimation_;
  QVariantAnimation dskFadeInAnimation_;
  QVariantAnimation dskFadeOutAnimation_;
  std::optional<qint64> pendingSeekMs_ = std::nullopt;
  std::optional<qint64> seekLockMs_ = std::nullopt;
  int seekLockTicks_ = 0;
  struct OnAirItemAudio { int volume = 0; int delay = 0; };
  std::optional<OnAirItemAudio> onAirItemAudio_;
  std::optional<CueRequest> pendingCue_ = std::nullopt;
  std::optional<CueRequest> cue_ = std::nullopt;
  // Ownership survives a completed CUE so a later timed TAKE cannot silently
  // use a spare deck replaced by selection or automatic END MODE preparation.
  std::optional<CueRequest> macroCueOwner_;
  std::optional<MacroRequest> macroRequest_;
  std::optional<MacroTransportRequest> macroTransportRequest_;
  bool cueReplacementPending_ = false;
  // VidDeck 1.23.1: UI ticks spent retrying a CUE replacement that the
  // standby deck refused while its retired graphs were still stopping.
  int cueClearRetryTicks_ = 0;
  NextTransitionState nextTransition_;
  NextTransitionState nextDskTransition_;
  std::optional<CueRequest> dskCue_ = std::nullopt;
  std::optional<quint64> pendingTakeItemId_ = std::nullopt;
  // VidDeck MAL: TAKE of an item that is not the selected playlist row.
  std::optional<quint64> pendingDirectTakeItemId_ = std::nullopt;
  struct LibraryReturn { quint64 itemId = 0; qint64 positionMs = 0; };
  std::optional<LibraryReturn> libraryReturn_;
  // The next CUE of this item starts here instead of its IN point (RETURN).
  std::optional<LibraryReturn> cueStartOverride_;
  bool startDirectTake(quint64 itemId);
  void setPendingDirectTake(std::optional<quint64> itemId);
  TimedStillPlayoutClock onAirTimedStillClock_;
  TimedStillPlayoutClock dskTimedStillClock_;
  DualDeckPlayer::CueStatus lastCueStatus_ = DualDeckPlayer::CueStatus::Empty;
  DualDeckPlayer::DskStatus lastDskStatus_ =
      DualDeckPlayer::DskStatus::Empty;
  QString dskFileName_;
  bool pendingDskOn_ = false;
  bool pendingDskOff_ = false;
  bool dskManuallyPaused_ = false;
  bool dskEndOfStreamPending_ = false;
  qreal ftbCoverage_ = 0.0;
  qreal itemFadeInProgress_ = 1.0;
  qreal itemFadeOutProgress_ = 1.0;
  qreal crossfadeProgress_ = 1.0;
  qreal crossfadeOutgoingStartOpacity_ = 0.0;
  qreal dskFadeInProgress_ = 1.0;
  qreal dskFadeOutProgress_ = 1.0;
  quint64 crossfadeOutgoingItemId_ = 0;
  bool itemFadeOutStarted_ = false;
  bool dskFadeOutStarted_ = false;
  bool ftbTargetCovered_ = false;
  bool ftbBlinkRed_ = false;
  bool autoSelectNextItemAfterOnAir_ = false;
  bool internalAutoSelection_ = false;
  bool allowSameItemOnAirRetake_ = false;
  std::function<bool(quint64)> beforeOnAirHook_;
  bool runBeforeOnAirHook(quint64 itemId) { return beforeOnAirHook_ && itemId != 0 && beforeOnAirHook_(itemId); }
  bool shutdown_ = false;
  bool onAirTimedStillRestorePending_ = false;
  bool onAirTimedStillCompletionDue_ = false;
  bool dskTimedStillCompletionDue_ = false;
  double playbackRate_ = 1.0;
};
