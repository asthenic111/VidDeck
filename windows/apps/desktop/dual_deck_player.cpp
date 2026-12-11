#include <chrono>
#include "audio_channel_map.h"
#include <mutex>
#include "dual_deck_player.h"
#include "audio_loudness.h"
#include "audio_output_settings.h"
#include "program_audio_output.h"
#include "program_audio_meter.h"
#include "deck_source_session.h"
#include "program_fullscreen_layout.h"

#include "dsk_playback.h"
#include "program_gpu_compositor.h"

#include <QDebug>
#include <QPalette>
#include <QStackedLayout>
#include <QWidget>

#include <gst/gst.h>
#include <gst/video/videooverlay.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <thread>

namespace {

constexpr int kNoPendingEventDeck = -2;
constexpr gint64 kProgramFrameRestoreTimeoutUs = 2 * G_TIME_SPAN_SECOND;

} // namespace

// Coordinates PROGRAM/CUE selection, compositor layers and aggregate shutdown.
// Each playback component owns its pipelines and material-specific state.
class DualDeckPlayer::Impl final
{
public:
    Impl(QWidget *videoWindow, QWidget *monitorWindow,
         bool use4kProgramOutput)
        : videoWindow_(videoWindow)
        , monitorWindow_(monitorWindow)
        , outputGeometry_(use4kProgramOutput
              ? ProgramGpuCompositor::OutputGeometry{3840, 2160}
              : ProgramGpuCompositor::OutputGeometry{})
    {
        if (!initializeVideoSurfaces()
            || !initializeDeck(0) || !initializeDeck(1)
            || !programAudioOutput_.initialize(
                &Impl::handleBusSync, this,
                vtrpon::savedProgramOutputDeviceId())) {
            return;
        }
        if (!dsk_.initialize()) {
            return;
        }

        audioMeter_.setOutputSources(programAudioOutput_.masterLevel());
        GstClock *clock = gst_system_clock_obtain();
        if (clock) {
            gst_pipeline_use_clock(GST_PIPELINE(programAudioOutput_.pipeline()), clock);
            for (Deck &deck : decks_) {
                gst_pipeline_use_clock(GST_PIPELINE(deck.pipeline()), clock);
            }
            for (int index = 0; index < 2; ++index) {
                gst_pipeline_use_clock(GST_PIPELINE(dsk_.pipeline(index)), clock);
            }
            gst_object_unref(clock);
        }

        videoLayout_->setCurrentWidget(gpuVideoSurface_);
        monitorLayout_->setCurrentWidget(gpuMonitorSurface_);
        gpuVideoSurface_->raise();
        gpuMonitorSurface_->raise();
        programGpuCompositor_ = std::make_unique<ProgramGpuCompositor>(
            static_cast<std::uintptr_t>(gpuVideoSurface_->winId()),
            static_cast<std::uintptr_t>(gpuMonitorSurface_->winId()),
            outputGeometry_);
        if (!programGpuCompositor_->start()) {
            qWarning() << "Failed to start the ON AIR GPU compositor";
            return;
        }
        // VidDeck 1.26: keystone of the NDI output set earlier.
        for (int output = 0; output < 2; ++output) {
            const auto &[homography, enabled] = extraKeystones_[size_t(output)];
            if (enabled) programGpuCompositor_->setExtraOutputKeystone(output, homography, enabled);
        }
        // VidDeck 1.38.0: preview output windows set earlier.
        if (!previewTargets_.empty()) programGpuCompositor_->setPreviewOutputTargets(previewTargets_);
        for (int index = 0; index < static_cast<int>(decks_.size()); ++index) {
            decks_[index].attachCompositor(programGpuCompositor_.get());
            if (!programGpuCompositor_->configureDeckInput(
                    index, decks_[index].pipeline(), decks_[index].appSink())) {
                qWarning() << "Failed to connect Deck" << index
                           << "to the ON AIR GPU compositor";
                return;
            }
        }
        for (int index = 0; index < 2; ++index) {
            if (!programGpuCompositor_->configureDskInput(
                    index, dsk_.pipeline(index), dsk_.appSink(index))) {
                qWarning() << "Failed to connect DSK" << index
                           << "to the ON AIR GPU compositor";
                return;
            }
        }
        dsk_.attachCompositor(programGpuCompositor_.get());
        available_ = true;
        // Device activation can block inside the driver, including on the
        // first launch. Use the same PROGRAM-only worker as an idle change.
        updateProgramOutputDevice();
    }

    ~Impl()
    {
        shutdown();
        detachCallbacks();
        if (!shutdownConfirmed_) {
            // A live GStreamer streaming thread can still own references into
            // this object. The process is already exiting, so leaking the
            // backend is safer than freeing callback storage that may still be
            // in use.
            qWarning() << "Skipping unsafe dual-deck backend release after"
                          " shutdown could not be confirmed";
            return;
        }

        for (Deck &deck : decks_) {
            deck.releaseResourcesAfterConfirmedShutdown();
        }
    }

    bool isAvailable() const { return available_ && !shutDown_; }

    VideoFrameCapture captureStillFrame() const {
        if (isAvailable() && programGpuCompositor_) return programGpuCompositor_->captureStillFrame();
        return {};
    }

    FullscreenOutputStats fullscreenOutputStats() const
    {
        if (isAvailable() && programGpuCompositor_
            && programGpuCompositor_->isAvailable()) {
            FullscreenOutputStats stats{QSize(static_cast<int>(outputGeometry_.width),
                          static_cast<int>(outputGeometry_.height)),
                    programGpuCompositor_->presentedFrameCount()};
            const int deck = currentDeck_.load(std::memory_order_relaxed);
            stats.onAirDroppedFrames = programGpuCompositor_->deckDroppedFrames(deck);
            stats.latePresents = programGpuCompositor_->latePresentCount();
            stats.audioLatencyMs = programAudioLatencyMs();
            const auto &routing = programAudioOutput_.routing();
            stats.audioDelayMs = (masterDelayFramesValue_ + deckDelayFramesValue_[size_t(deck)]) * 1000 / 30
                + routing.mainDelayMs;
            if (routing.multichannel)
                for (const auto &output : routing.outputs)
                    if (output.enabled)
                        stats.extraOutputDelaysMs << output.delayMs
                            + (masterDelayFramesValue_ + deckDelayFramesValue_[size_t(deck)]) * 1000 / 30;
            return stats;
        }
        return {};
    }

    bool canReleaseAfterShutdown() const
    {
        return shutdownWorkerDone_.load(std::memory_order_acquire) && shutdownConfirmed_;
    }

    void requestProgramOutputDevice(const QString &id)
    {
        if (!shutDown_) programAudioOutput_.requestDevice(id);
    }

    void reopenProgramOutputDevice()
    {
        if (!shutDown_) programAudioOutput_.requestReopen();
    }

    QString appliedProgramOutputDevice() const
    {
        return programAudioOutput_.appliedDevice();
    }

    QString programOutputDeviceStatusKey() const
    {
        return programAudioOutput_.deviceStatusKey();
    }

    bool programAudioOutputReady() const { return programAudioOutput_.ready(); }

    void updateProgramOutputDevice()
    {
        const bool mayChange = !shutDown_ && (!programAudioOutput_.ready() || (stopped_ && !crossfadeActive_));
        programAudioOutput_.updateDevice(mayChange);
    }

    void refreshWindowHandles()
    {
        if (!isAvailable()) return;
    }

    bool prepareCompositorShutdown()
    {
        available_ = false;
        if (!compositorShutdownPrepared_) {
            // Detach consumers before the deck inputs are released.
            if (programGpuCompositor_ && !programGpuCompositor_->prepareShutdown()) return false;
            compositorShutdownPrepared_ = true;
        }
        return true;
    }

    void requestShutdown()
    {
        if (!shutDown_) {
            shutDown_ = true;
            available_ = false;
            resetAudioLevelForDeck(-1);
        }
        if (shutdownWorkerStarted_) return;
        if (!prepareCompositorShutdown()) return;
        detachCallbacks();
        if (programAudioOutput_.deviceOperationPending()) return;
        for (const Deck &deck : decks_) if (deck.retirementPending()) return;
        if (dsk_.retirementPending()) return;
        shutdownWorkerStarted_ = true;
        // UI producers and callbacks are quiescent. Keep Impl alive until this
        // terminal worker publishes completion; no QObject/widget work here.
        try {
            std::thread([this] {
                finishShutdown();
                shutdownWorkerDone_.store(true, std::memory_order_release);
            }).detach();
        } catch (const std::system_error &error) {
            shutdownWorkerStarted_ = false;
            qCritical() << "Could not start player shutdown worker:" << error.what();
        }
    }

    bool shutdownComplete()
    {
        if (shutDown_ && !shutdownWorkerStarted_) requestShutdown();
        return shutdownWorkerDone_.load(std::memory_order_acquire);
    }

    void shutdown() { requestShutdown(); }

    void finishShutdown()
    {
        bool decksConfirmed = true;
        for (Deck &deck : decks_) {
            decksConfirmed = deck.stopPipelinesForShutdown() && decksConfirmed;
        }
        // Native managers have already completed on their own workers.
        const bool dskConfirmed = dsk_.shutdown();
        const bool programOutputConfirmed = programAudioOutput_.stop();
        bool gpuConfirmed = true;
        if (programGpuCompositor_) {
            gpuConfirmed = decksConfirmed && dskConfirmed
                && programGpuCompositor_->stop();
        }
        shutdownConfirmed_ = decksConfirmed && programOutputConfirmed
            && dskConfirmed && gpuConfirmed;
    }

    bool cue(const DeckSource &source)
    {
        switch (source.type) {
        case DeckSource::Type::File:
            return available_ && !source.locator.isEmpty() && source.inPointMs >= 0
                && (source.outPointMs < 0 || source.outPointMs > source.inPointMs)
                && std::isfinite(source.playbackRate) && source.playbackRate > 0.0
                && prepareCueSource(source);
        }
        return false;
    }

    bool prepareCueSource(const DeckSource &source)
    {
        const int currentDeck = currentDeck_.load(std::memory_order_relaxed);
        const int targetDeck = currentDeck == 0 ? 1 : 0;
        cueDeck_ = targetDeck;
        programAudioOutput_.setDeckAudible(targetDeck, false);
        if (source.type == DeckSource::Type::File) {
        }
        GstClock *clock = gst_system_clock_obtain();
        const auto result = decks_[targetDeck].prepare(source, itemVolume_, clock);
        if (clock) gst_object_unref(clock);
        cueStatus_ = result.state;
        cueErrorDetail_ = result.errorDetail;
        if (cueStatus_ == CueStatus::Error) {
            if (result.fileStateChangeFailed) {
                pollBus(decks_[targetDeck].bus(), targetDeck);
                qWarning() << "Failed to set CUE deck state to"
                           << gst_element_state_get_name(GST_STATE_PAUSED) << ':'
                           << cueErrorDetail_;
            }
            return false;
        }
        return true;
    }


    bool clearCue()
    {
        if (!isAvailable()) {
            return false;
        }
        if (cueDeck_ >= 0
            && cueDeck_ != currentDeck_.load(std::memory_order_relaxed)) {
            const bool retireFile = decks_[cueDeck_].sourceType() == DeckSourceType::File
                && (cueStatus_ == CueStatus::Loading || cueStatus_ == CueStatus::Error);
            if (retireFile ? !decks_[cueDeck_].replaceFilePipeline() : !clearDeckSource(
                    cueDeck_,
                    QStringLiteral("Could not release the standby player."))) {
                if (retireFile) cueErrorDetail_ = QStringLiteral(
                    "Could not safely replace the standby player. Current ON AIR output continues.");
                return false;
            }
            programAudioOutput_.setDeckAudible(cueDeck_, false);
        }
        cueDeck_ = -1;
        cueStatus_ = CueStatus::Empty;
        cueErrorDetail_.clear();
        return true;
    }

    CueStatus cueStatus()
    {
        if (!isAvailable()) {
            return CueStatus::Error;
        }
        return cueStatus_;
    }

    QString cueErrorDetail() const { return cueErrorDetail_; }
    bool cueMediaOffline() const { return cueDeck_ >= 0 && decks_[cueDeck_].mediaOffline(); }
    bool onAirMediaOffline() const {
        const int deck = currentDeck_.load(std::memory_order_relaxed);
        return deck >= 0 && decks_[deck].mediaOffline();
    }
    bool dskMediaOffline() const {
        return dsk_.mediaOffline();
    }
    bool dskCueMediaOffline() const {
        return dsk_.cueMediaOffline();
    }

    bool takeCue(bool crossfade, float itemVideoFadeProgress, TakeCueFailure *failure)
    {
        if (failure) *failure = TakeCueFailure::Other;
        if (!isAvailable()) {
            return false;
        }
        if (!programGpuCompositor_->isAvailable()) {
            return false;
        }
        pollBuses();
        refreshCueStatus();
        if (cueDeck_ < 0 || cueStatus_ != CueStatus::Ready) {
            return false;
        }

        const int incomingDeck = cueDeck_;
        const int outgoingDeck = currentDeck_.load(std::memory_order_relaxed);
        Deck &incoming = decks_[incomingDeck];
        itemVideoFadeProgress_ =
            std::clamp(itemVideoFadeProgress, 0.0F, 1.0F);
        programGpuCompositor_->setItemFadeProgress(itemVideoFadeProgress_);
        const bool useCrossfade = crossfade
            && outgoingDeck >= 0 && outgoingDeck != incomingDeck
            && incoming.hasVideo() && decks_[outgoingDeck].hasVideo();

        if (!programGpuCompositor_->setDeckLayers(
                incoming.hasVideo() ? incomingDeck : -1,
                useCrossfade ? 0.0F : 1.0F,
                outgoingDeck >= 0 && decks_[outgoingDeck].hasVideo()
                    ? outgoingDeck : -1,
                useCrossfade ? 1.0F : 0.0F)) {
            return false;
        }
        if (!useCrossfade && outgoingDeck >= 0 && outgoingDeck != incomingDeck
            && !setDeckStandby(
                outgoingDeck,
                QStringLiteral("Could not stop the previous ON AIR deck."))) {
            (void)programGpuCompositor_->setDeckLayers(
                decks_[outgoingDeck].hasVideo() ? outgoingDeck : -1, 1.0F,
                -1, 0.0F);
            return false;
        }
        if (outgoingDeck >= 0 && outgoingDeck != incomingDeck) {
            programAudioOutput_.setDeckAudible(outgoingDeck, false);
        }
        currentDeck_.store(incomingDeck, std::memory_order_relaxed);
        programFrameClearedForStop_ = false;
        programFrameRestorePending_ = false;
        programFrameRestoreStartedUs_ = 0;
        programAudioOutput_.setDeckAudible(incomingDeck, incoming.hasAudio());
        programAudioOutput_.setFtbCoverage(ftbCoverage_);
        crossfadeActive_ = useCrossfade;
        crossfadeIncomingDeck_ = useCrossfade ? incomingDeck : -1;
        crossfadeOutgoingDeck_ = useCrossfade ? outgoingDeck : -1;
        if (outgoingDeck >= 0 && pendingEventDeck_ == outgoingDeck) {
            pendingEvent_ = Event::None;
            pendingEventDetail_.clear();
            pendingEventDeck_ = kNoPendingEventDeck;
        }
        if (pendingEventDeck_ == kNoPendingEventDeck) {
            pendingEvent_ = Event::None;
            pendingEventDetail_.clear();
        }

        cueDeck_ = -1;
        cueStatus_ = CueStatus::Empty;
        cueErrorDetail_.clear();
        stopped_ = false;
        resetAudioLevelForDeck(incomingDeck, incoming.hasAudio());
        // VidDeck 1.23.1: support aid. With GST_DEBUG_DUMP_DOT_DIR set, every
        // TAKE writes the graph it puts ON AIR and the PROGRAM audio graph
        // (negotiated caps, decoder, converters). No-op otherwise.
        GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(incoming.pipeline()),
            GST_DEBUG_GRAPH_SHOW_ALL, incomingDeck == 0 ? "viddeck-take-deck-a" : "viddeck-take-deck-b");
        GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(programAudioOutput_.pipeline()),
            GST_DEBUG_GRAPH_SHOW_ALL, "viddeck-take-program-audio");
        if (failure) *failure = TakeCueFailure::None;
        takeSerial_.fetch_add(1, std::memory_order_relaxed);
        noteTimelineChange();
        return true;
    }

    bool crossfadeActive() const { return crossfadeActive_; }
    int currentDeckIndex() const { return currentDeck_.load(std::memory_order_relaxed); }

    bool setCrossfadeProgress(float progress)
    {
        if (!crossfadeActive_) {
            return false;
        }
        const float clamped = std::clamp(progress, 0.0F, 1.0F);
        if (!programGpuCompositor_->setDeckLayers(
                crossfadeIncomingDeck_, clamped,
                crossfadeOutgoingDeck_, 1.0F - clamped)) {
            return false;
        }
        if (clamped >= 1.0F) {
            // VidDeck 1.23.1: the outgoing deck is already invisible and
            // muted here. If it cannot be released now (its deck still has
            // several retired graphs stopping), finish the crossfade anyway:
            // it used to stay "active" for good, and every later CUE waited
            // for it until OFF AIR. The next CUE on that deck replaces the
            // graph again (and reports a failure there if it still cannot).
            if (crossfadeOutgoingDeck_ >= 0
                && !setDeckStandby(
                    crossfadeOutgoingDeck_,
                    QStringLiteral(
                        "Could not stop the previous ON AIR deck after the crossfade."))) {
                qWarning() << "Crossfade finished; the outgoing deck"
                           << crossfadeOutgoingDeck_ << "is released by its next CUE";
            }
            crossfadeActive_ = false;
            crossfadeIncomingDeck_ = -1;
            crossfadeOutgoingDeck_ = -1;
        }
        return true;
    }

    bool setItemVideoFadeProgress(float progress)
    {
        const bool hasCurrentInput =
            currentDeck_.load(std::memory_order_relaxed) >= 0;
        if (!isAvailable() || !hasCurrentInput) {
            return false;
        }
        itemVideoFadeProgress_ = std::clamp(progress, 0.0F, 1.0F);
        programGpuCompositor_->setItemFadeProgress(itemVideoFadeProgress_);
        return true;
    }

    ClearMediaResult clearMedia()
    {
        if (!available_) {
            return ClearMediaResult::Unavailable;
        }

        if (!programGpuCompositor_->setDeckLayers(-1, 0.0F, -1, 0.0F)) {
            return ClearMediaResult::Failed;
        }

        // Program is visibly blank from this point and OFF AIR is therefore
        // committed. Remaining source detach/teardown work is best-effort:
        // returning Failed after this point would leave a black Program while
        // the controller still advertised ON AIR.
        for (int index = 0; index < static_cast<int>(decks_.size()); ++index) {
            programAudioOutput_.setDeckAudible(index, false);
            (void)decks_[index].clearAfterOffAir();
        }

        currentDeck_.store(-1, std::memory_order_relaxed);
        programFrameClearedForStop_ = false;
        programFrameRestorePending_ = false;
        programFrameRestoreStartedUs_ = 0;
        crossfadeActive_ = false;
        crossfadeIncomingDeck_ = -1;
        crossfadeOutgoingDeck_ = -1;
        itemVideoFadeProgress_ = 1.0F;
        programAudioOutput_.setFtbCoverage(ftbCoverage_);
        programGpuCompositor_->setItemFadeProgress(itemVideoFadeProgress_);
        cueDeck_ = -1;
        cueStatus_ = CueStatus::Empty;
        cueErrorDetail_.clear();
        stopped_ = true;
        pendingEvent_ = Event::None;
        pendingEventDetail_.clear();
        pendingEventDeck_ = kNoPendingEventDeck;
        resetAudioLevelForDeck(-1);
        takeSerial_.fetch_add(1, std::memory_order_relaxed);
        noteTimelineChange();
        return ClearMediaResult::Cleared;
    }

    bool cueDsk(const QString &filePath, qint64 inPointMs,
                qint64 outPointMs)
    {
        return isAvailable() && dsk_.cue(filePath, inPointMs, outPointMs);
    }

    bool takeDskCue(bool playOnShow, bool crossfade,
                    float videoOpacity)
    {
        dsk_.pollBus();
        return isAvailable() && dsk_.takeCue(playOnShow, crossfade, videoOpacity);
    }

    bool dskCrossfadeActive() const
    {
        return dsk_.crossfadeActive();
    }

    bool setDskCrossfadeProgress(float progress)
    {
        return isAvailable() && dsk_.setCrossfadeProgress(progress);
    }

    bool setDskVideoOpacity(float opacity)
    {
        return isAvailable() && dsk_.setVideoOpacity(opacity);
    }

    bool clearDskCue()
    {
        return isAvailable() && dsk_.clearCue();
    }

    bool clearDsk()
    {
        return isAvailable() && dsk_.clear();
    }

    bool playDsk()
    {
        return isAvailable() && dsk_.play();
    }

    bool pauseDsk()
    {
        return isAvailable() && dsk_.pause();
    }

    bool dskIsPlaying() const
    {
        return isAvailable() && dsk_.isPlaying();
    }

    bool pauseDskAtEnd()
    {
        return isAvailable() && dsk_.pauseAtEnd();
    }

    bool restartDskFromIn(bool play)
    {
        return isAvailable() && dsk_.restartFromIn(play);
    }

    DskStatus dskStatus()
    {
        return dsk_.status();
    }

    DskStatus dskCueStatus()
    {
        return dsk_.cueStatus();
    }

    qint64 dskPositionMs() const
    {
        return dsk_.positionMs();
    }

    qint64 dskDurationMs() const
    {
        return dsk_.durationMs();
    }

    QString dskErrorDetail() const
    {
        return dsk_.errorDetail();
    }

    DskEvent takeDskEvent(QString &detail)
    {
        return dsk_.takeEvent(detail);
    }

    bool play()
    {
        if (!isAvailable()) {
            return false;
        }
        Deck *deck = currentDeck();
        if (!deck) {
            return false;
        }
        if (deck->sourceType() != DeckSourceType::File) {
            return false;
        }
        pollBuses();
        if (pendingEvent_ == Event::EndOfStream
            && pendingEventDeck_
                == currentDeck_.load(std::memory_order_relaxed)) {
            pendingEvent_ = Event::None;
            pendingEventDetail_.clear();
            pendingEventDeck_ = kNoPendingEventDeck;
            if (!stop()) {
                return false;
            }
        }

        const bool wasPlaying = deck->sourceIsPlaying();
        audioMeter_.setDeckCollecting(true);
        if (programFrameClearedForStop_) {
            programGpuCompositor_->setDeckFrameUpdatesEnabled(
                currentDeck_.load(std::memory_order_relaxed), true);
        }
        if (!setCurrentState(GST_STATE_PLAYING)) {
            if (programFrameClearedForStop_) {
                (void)programGpuCompositor_->suspendDeckFrameUpdatesAndClear(
                    currentDeck_.load(std::memory_order_relaxed));
            }
            audioMeter_.setActive(false);
            audioMeter_.setDeckCollecting(false);
            return false;
        }

        programFrameClearedForStop_ = false;
        programFrameRestorePending_ = false;
        programFrameRestoreStartedUs_ = 0;
        stopped_ = false;
        if (!wasPlaying) {
            noteTimelineChange();
        }
        return true;
    }

    bool pause()
    {
        if (!isAvailable()) {
            return false;
        }
        audioMeter_.reset(true);
        Deck *deck = currentDeck();
        if (!deck) {
            return false;
        }
        if (deck->sourceType() != DeckSourceType::File) {
            return false;
        }
        const bool wasPlaying = deck->sourceIsPlaying();
        if (!setCurrentState(GST_STATE_PAUSED)) {
            return false;
        }
        if (wasPlaying) {
            noteTimelineChange();
        }
        return true;
    }

    bool isPlaying() const
    {
        if (!isAvailable()) return false;
        const Deck *deck = currentDeck();
        if (!deck) return false;
        return deck->sourceType() == DeckSourceType::File && deck->sourceIsPlaying();
    }

    bool currentSourceHasAudio() const
    {
        const Deck *deck = currentDeck();
        return deck && deck->hasAudio();
    }

    bool stop()
    {
        if (!isAvailable()) {
            return false;
        }
        audioMeter_.reset();
        Deck *deck = currentDeck();
        if (!deck) {
            return false;
        }
        programFrameRestorePending_ = false;
        programFrameRestoreStartedUs_ = 0;
        if (deck->sourceType() != DeckSourceType::File) {
            return false;
        }
        if (!setCurrentState(GST_STATE_READY)) {
            return false;
        }
        stopped_ = true;
        noteTimelineChange();
        return true;
    }

    bool stopAtInAndClearProgramFrame()
    {
        if (!isAvailable()) {
            return false;
        }
        const int deckIndex = currentDeck_.load(std::memory_order_relaxed);
        Deck *deck = currentDeck();
        if (!deck || deck->sourceType() != DeckSourceType::File || deckIndex < 0
            || !stop()) {
            return false;
        }
        if (!programGpuCompositor_->suspendDeckFrameUpdatesAndClear(
                deckIndex)) {
            programGpuCompositor_->setDeckFrameUpdatesEnabled(deckIndex, true);
            return false;
        }
        if (!pause()) {
            programGpuCompositor_->setDeckFrameUpdatesEnabled(deckIndex, true);
            return false;
        }
        programFrameClearedForStop_ = true;
        stopped_ = true;
        return true;
    }

    DualDeckPlayer::ProgramFrameRestoreStatus restoreCurrentProgramFrame()
    {
        if (!isAvailable()) {
            return DualDeckPlayer::ProgramFrameRestoreStatus::Error;
        }
        const int deckIndex = currentDeck_.load(std::memory_order_relaxed);
        Deck *deck = currentDeck();
        if (!deck || deck->sourceType() != DeckSourceType::File || deckIndex < 0) {
            return DualDeckPlayer::ProgramFrameRestoreStatus::Error;
        }
        const auto failRestore = [this, deckIndex] {
            (void)programGpuCompositor_->suspendDeckFrameUpdatesAndClear(
                deckIndex);
            programFrameRestorePending_ = false;
            programFrameRestoreStartedUs_ = 0;
            programFrameClearedForStop_ = true;
            stopped_ = true;
            return DualDeckPlayer::ProgramFrameRestoreStatus::Error;
        };
        if (!programFrameClearedForStop_ && !stopped_
            && !programFrameRestorePending_) {
            return DualDeckPlayer::ProgramFrameRestoreStatus::Ready;
        }
        if (!programFrameRestorePending_) {
            if (!setCurrentState(GST_STATE_READY)) {
                return failRestore();
            }
            programGpuCompositor_->setDeckFrameUpdatesEnabled(deckIndex, true);
            if (!setCurrentState(GST_STATE_PAUSED)) {
                return failRestore();
            }
            programFrameRestorePending_ = true;
            programFrameRestoreStartedUs_ = g_get_monotonic_time();
        }
        GstState restoredState = GST_STATE_VOID_PENDING;
        GstState pendingState = GST_STATE_VOID_PENDING;
        const GstStateChangeReturn restoreResult = gst_element_get_state(
            deck->pipeline(), &restoredState, &pendingState, 0);
        if (restoreResult == GST_STATE_CHANGE_FAILURE) {
            return failRestore();
        }
        if (restoredState != GST_STATE_PAUSED
            || pendingState != GST_STATE_VOID_PENDING
            || !programGpuCompositor_->deckFrameReady(deckIndex)
        ) {
            if (programFrameRestoreStartedUs_ <= 0 ||
                g_get_monotonic_time() - programFrameRestoreStartedUs_ >=
                    kProgramFrameRestoreTimeoutUs) {
                return failRestore();
            }
            return DualDeckPlayer::ProgramFrameRestoreStatus::Loading;
        }
        if (pendingEvent_ == Event::EndOfStream
            && pendingEventDeck_ == deckIndex) {
            pendingEvent_ = Event::None;
            pendingEventDetail_.clear();
            pendingEventDeck_ = kNoPendingEventDeck;
        }
        const bool restored = programFrameRestorePending_;
        programFrameRestorePending_ = false;
        programFrameRestoreStartedUs_ = 0;
        programFrameClearedForStop_ = false;
        stopped_ = false;
        if (restored) {
            noteTimelineChange();
        }
        return DualDeckPlayer::ProgramFrameRestoreStatus::Ready;
    }

    qint64 positionMs() const
    {
        const Deck *deck = currentDeck();
        if (!isAvailable() || !deck || deck->sourceType() != DeckSourceType::File) return -1;
        return stopped_ ? deck->inPointMs() : deck->positionMs();
    }

    qint64 durationMs() const
    {
        const Deck *deck = currentDeck();
        return isAvailable() && deck ? deck->durationMs() : -1;
    }

    bool seek(qint64 positionMs)
    {
        if (!isAvailable()) {
            return false;
        }
        pollBuses();
        const int deckIndex = currentDeck_.load(std::memory_order_relaxed);
        Deck *deck = currentDeck();
        if (!deck || deck->sourceType() != DeckSourceType::File) {
            return false;
        }
        const bool wasActive =
            audioMeter_.active();
        audioMeter_.reset(true);
        audioMeter_.setActive(wasActive);
        const bool succeeded = deck->seek(positionMs);
        if (succeeded) {
            noteTimelineChange();
            stopped_ = false;
            if (pendingEvent_ == Event::EndOfStream
                && pendingEventDeck_ == deckIndex) {
                pendingEvent_ = Event::None;
                pendingEventDetail_.clear();
                pendingEventDeck_ = kNoPendingEventDeck;
            }
        }
        return succeeded;
    }

    bool setRate(double rate)
    {
        Deck *deck = currentDeck();
        if (!isAvailable() || !deck || !deck->setRate(rate)) {
            return false;
        }
        noteTimelineChange();
        return true;
    }

    // VidDeck 1.23.2: ON AIR timeline epoch and Program output health.
    void noteTimelineChange()
    {
        timelineEpoch_.fetch_add(1, std::memory_order_relaxed);
        timelineChangedUs_.store(g_get_monotonic_time(), std::memory_order_relaxed);
    }

    quint64 timelineEpoch() const
    {
        return timelineEpoch_.load(std::memory_order_relaxed);
    }

    qint64 timelineChangeAgeMs() const
    {
        const gint64 changed = timelineChangedUs_.load(std::memory_order_relaxed);
        return changed > 0 ? (std::max)(gint64{0}, g_get_monotonic_time() - changed) / 1000 : -1;
    }

    qint64 presentedPositionMs() const
    {
        const int deckIndex = currentDeck_.load(std::memory_order_relaxed);
        const Deck *deck = currentDeck();
        if (!isAvailable() || !deck || deck->sourceType() != DeckSourceType::File) {
            return -1;
        }
        if (!deck->hasVideo()) {
            return positionMs(); // audio only: what is heard is the position
        }
        return programGpuCompositor_
            ? qint64(programGpuCompositor_->deckPresentedPositionMs(deckIndex)) : -1;
    }

    DualDeckPlayer::ProgramOutputHealth programOutputHealth() const
    {
        DualDeckPlayer::ProgramOutputHealth result;
        const int deckIndex = currentDeck_.load(std::memory_order_relaxed);
        result.onAirDeck = deckIndex;
        const Deck *deck = currentDeck();
        result.onAirHasVideo = deck && deck->sourceType() == DeckSourceType::File
            && deck->hasVideo();
        result.onAirAtEnd = deckIndex >= 0 && pendingEvent_ == Event::EndOfStream
            && pendingEventDeck_ == deckIndex;
        result.onAirSoftwareResumePending = deck && deck->softwareResumePending();
        result.onAirPreparing = deck && deck->filePreparationActive();
        result.onAirReopening = result.onAirSoftwareResumePending || result.onAirPreparing;
        result.takeSerial = takeSerial_.load(std::memory_order_relaxed);
        if (!isAvailable() || !programGpuCompositor_) {
            return result;
        }
        const ProgramGpuCompositor::Health health = programGpuCompositor_->health();
        result.compositorRunning = health.running;
        result.renderAgeMs = health.renderAgeMs;
        result.renderCount = health.renderCount;
        if (deckIndex >= 0 && deckIndex < 2) {
            result.onAirFrameAgeMs = health.deckFrameAgeMs[size_t(deckIndex)];
            result.onAirFrameIntervalMs = health.deckFrameIntervalMs[size_t(deckIndex)];
            result.onAirVideoEos = health.deckVideoEos[size_t(deckIndex)];
        }
        return result;
    }

    QString programOutputDiagnostics() const
    {
        static const char *const kCueStatus[] = {"empty", "loading", "ready", "error"};
        QString text = QStringLiteral("onAirDeck=%1 cueDeck=%2 cueStatus=%3 crossfade=%4 stopped=%5 epoch=%6")
            .arg(currentDeck_.load(std::memory_order_relaxed)).arg(cueDeck_)
            .arg(QLatin1String(kCueStatus[std::clamp(int(cueStatus_), 0, 3)]))
            .arg(crossfadeActive_ ? 1 : 0).arg(stopped_ ? 1 : 0)
            .arg(timelineEpoch());
        if (programGpuCompositor_) {
            const ProgramGpuCompositor::Health h = programGpuCompositor_->health();
            text += QStringLiteral(" render{running=%1 count=%2 ageMs=%3 presents=%4 phase=%5 phaseAgeMs=%6 thread=%7 pendingReleases=%8}")
                .arg(h.running ? 1 : 0).arg(h.renderCount).arg(h.renderAgeMs)
                .arg(h.presentCount).arg(QLatin1String(h.drawPhase)).arg(h.drawPhaseAgeMs)
                .arg(h.drawThreadId).arg(qulonglong(h.pendingReleases));
            for (int index = 0; index < 2; ++index) {
                text += QStringLiteral(" deck%1{frames=%2 ageMs=%3 intervalMs=%4 updates=%5 callbacks=%6 videoEos=%7 %8}")
                    .arg(QLatin1Char(index == 0 ? 'A' : 'B'))
                    .arg(h.deckFrames[size_t(index)]).arg(h.deckFrameAgeMs[size_t(index)])
                    .arg(h.deckFrameIntervalMs[size_t(index)])
                    .arg(h.deckUpdatesEnabled[size_t(index)] ? 1 : 0)
                    .arg(h.deckActiveCallbacks[size_t(index)])
                    .arg(h.deckVideoEos[size_t(index)] ? 1 : 0)
                    .arg(decks_[size_t(index)].diagnostics());
            }
            return text;
        }
        for (int index = 0; index < 2; ++index) {
            text += QStringLiteral(" deck%1{%2}").arg(QLatin1Char(index == 0 ? 'A' : 'B'))
                .arg(decks_[size_t(index)].diagnostics());
        }
        return text;
    }

    AudioLevels audioLevels()
    {
        const Deck *deck = currentDeck();
        return audioMeter_.levels(deck ? deck->audioPipeline() : nullptr, programAudioOutput_.pipeline());
    }

    DualDeckPlayer::Loudness momentaryLoudness()
    {
        GstElement *pipeline = programAudioOutput_.pipeline();
        DualDeckPlayer::Loudness result;
        result.item = vtrpon::readMomentaryLoudness(
            pipeline, currentDeckIndex() == 1 ? "deck-b-item-loudness"
                                              : "deck-a-item-loudness");
        result.master = vtrpon::readMomentaryLoudness(pipeline, "program-audio-loudness");
        return result;
    }

    void setBackgroundColor(const QColor &color)
    {
        if (programGpuCompositor_)
            programGpuCompositor_->setBackgroundColor(color.rgb());
    }

    void setFtbAudioCoverage(qreal coverage)
    {
        programAudioOutput_.setFtbCoverage(qBound<qreal>(0.0, coverage, 1.0));
    }

    void setFtbCoverage(qreal coverage, bool includeAudio)
    {
        ftbCoverage_ = qBound<qreal>(0.0, coverage, 1.0);
        if (programGpuCompositor_) {
            programGpuCompositor_->setFtbCoverage(
                static_cast<float>(ftbCoverage_));
        }
        if (includeAudio) programAudioOutput_.setFtbCoverage(ftbCoverage_);
    }

    void setMasterVolume(double volume)
    {
        programAudioOutput_.setMasterVolume(volume);
    }

    void setMasterDelayFrames(int frames)
    {
        masterDelayFramesValue_ = frames;
        programAudioOutput_.setMasterDelayFrames(frames);
    }
    void setItemDelayFrames(int frames) {
        const int deck = currentDeck_.load(std::memory_order_relaxed);
        deckDelayFramesValue_[size_t(deck)] = frames;
        programAudioOutput_.setDeckDelayFrames(deck, frames);
    }
    void setCueDelayFrames(int frames)
    {
        deckDelayFramesValue_[size_t(cueDeck_)] = frames;
        programAudioOutput_.setDeckDelayFrames(cueDeck_, frames);
    }
    void setCueChannelTrims(const QString &gains) { decks_[size_t(cueDeck_)].setChannelTrimGains(gains); }
    void setOnAirChannelTrims(const QString &gains)
    {
        decks_[size_t(currentDeck_.load(std::memory_order_relaxed))].setChannelTrimGains(gains);
    }
    std::array<double, vtrpon::kAudioBusChannels> onAirChannelPeaks()
    {
        std::lock_guard lock(channelPeaksMutex_);
        const size_t deck = size_t(currentDeck_.load(std::memory_order_relaxed));
        // Paused/stopped decks post no level messages: let the meters fall.
        if (std::chrono::steady_clock::now() - channelPeakTimes_[deck] > std::chrono::milliseconds(300)) {
            std::array<double, vtrpon::kAudioBusChannels> silent{};
            silent.fill(-60.0);
            return silent;
        }
        return channelPeaks_[deck];
    }
    int onAirSourceChannels() const
    {
        return decks_[size_t(currentDeck_.load(std::memory_order_relaxed))].sourceChannels();
    }
    void applyAudioRouting(const vtrpon::AudioRoutingConfig &config) { programAudioOutput_.applyRouting(config); }
    void setOutputKeystone(const std::array<float, 9> &homography, bool enabled)
    {
        if (programGpuCompositor_) programGpuCompositor_->setOutputKeystone(homography, enabled);
    }
    void setPreviewOutputTargets(const std::vector<ProgramGpuCompositor::PreviewTarget> &targets)
    {
        previewTargets_ = targets;
        if (programGpuCompositor_) programGpuCompositor_->setPreviewOutputTargets(targets);
    }

    void setOutputCrosshatch(bool enabled)
    {
        if (programGpuCompositor_) programGpuCompositor_->setOutputCrosshatch(enabled);
    }
    void setExtraOutputKeystone(int output, const std::array<float, 9> &homography, bool enabled)
    {
        extraKeystones_[size_t(output & 1)] = {homography, enabled};
        if (programGpuCompositor_) programGpuCompositor_->setExtraOutputKeystone(output, homography, enabled);
    }
    void setExtraOutputCrosshatch(int output, bool enabled)
    {
        if (programGpuCompositor_) programGpuCompositor_->setExtraOutputCrosshatch(output, enabled);
    }
    // Re-applied when the compositor is created again.
    std::array<std::pair<std::array<float, 9>, bool>, 2> extraKeystones_{};
    qint64 programAudioLatencyMs() const { return programAudioOutput_.latencyMs(); }
    DualDeckPlayer::WordClockStatus programWordClockStatus() const
    {
        const auto status = programAudioOutput_.wordClockStatus();
        return {status.available, status.active, status.synced, status.ppm, status.errorMs, status.progress};
    }

    void setMasterClipLimit(bool enabled, double ceilingDb)
    {
        programAudioOutput_.setMasterClipLimit(enabled, ceilingDb);
    }

    double masterClipLimitReductionDb() const
    {
        return programAudioOutput_.masterClipLimitReductionDb();
    }

    void setItemVolume(double volume)
    {
        itemVolume_ = std::clamp(volume, 0.0, 2.0);
        if (Deck *deck = currentDeck()) deck->setItemVolume(itemVolume_);
    }

    void setMasterMuted(bool muted)
    {
        programAudioOutput_.setMasterMuted(muted);
    }

    void processBusMessages()
    {
        updateProgramOutputDevice();
        if (!isAvailable()) {
            return;
        }
        pollBuses();
        refreshCueStatus();
        if (pendingEvent_ != Event::Error && programGpuCompositor_) {
            std::string detail;
            if (programGpuCompositor_->takeRuntimeError(detail)) {
                pendingEvent_ = Event::Error;
                pendingEventDetail_ = QStringLiteral(
                    "An error occurred in the ON AIR GPU output.\n")
                    + QString::fromUtf8(detail);
                pendingEventDeck_ = kNoPendingEventDeck;
            }
        }
    }

    Event takeEvent(QString &detail, bool *programAudioError)
    {
        const Event result = pendingEvent_;
        if (programAudioError)
            *programAudioError = result == Event::Error && pendingEventDeck_ == -1;
        detail = pendingEventDetail_;
        pendingEvent_ = Event::None;
        pendingEventDetail_.clear();
        pendingEventDeck_ = kNoPendingEventDeck;
        return result;
    }

private:
    using DeckSourceType = DeckSourceSession::Type;
    using Deck = DeckSourceSession;

    void resetAudioLevelForDeck(int deckIndex, bool collectPreroll = false)
    {
        GstElement *inputLevel = nullptr;
        GstElement *itemLevel = nullptr;
        if (deckIndex >= 0 && deckIndex < static_cast<int>(decks_.size())) {
            const Deck &deck = decks_[deckIndex];
            inputLevel = deck.inputAudioLevel();
            if (deck.sourceType() == DeckSourceType::File)
                itemLevel = programAudioOutput_.itemLevel(deckIndex);
        }
        audioMeter_.setDeckRoute(inputLevel, itemLevel, collectPreroll);
    }

    bool clearDeckSource(int deckIndex, const QString &errorDetail)
    {
        if (deckIndex < 0 || deckIndex >= static_cast<int>(decks_.size())) return false;
        const auto result = decks_[deckIndex].clearForReplacement();
        if (!result.succeeded) {
            cueStatus_ = CueStatus::Error;
            cueErrorDetail_ = errorDetail;
        }
        return result.succeeded;
    }

    bool setDeckStandby(int deckIndex, const QString &errorDetail)
    {
        if (deckIndex < 0 || deckIndex >= static_cast<int>(decks_.size())) return false;
        const auto result = decks_[deckIndex].standbyAfterTake();
        if (!result.succeeded) {
            cueErrorDetail_ = errorDetail;
            qWarning() << errorDetail;
        }
        return result.succeeded;
    }

    void detachCallbacks()
    {
        if (callbacksDetached_) return;
        callbacksDetached_ = true;
        for (Deck &deck : decks_) deck.detachCallbacks();
        programAudioOutput_.detachCallbacks();
        dsk_.detachCallbacks();
    }

    QWidget *addVideoSurface(QWidget *parent, QStackedLayout *layout,
                             const QString &name)
    {
        auto *surface = new QWidget(parent);
        surface->setObjectName(name);
        surface->setFocusPolicy(Qt::NoFocus);
        surface->setAttribute(Qt::WA_NativeWindow);
        surface->setAttribute(Qt::WA_OpaquePaintEvent);
        surface->setAttribute(Qt::WA_TransparentForMouseEvents);
        surface->setAutoFillBackground(true);
        QPalette palette = surface->palette();
        palette.setColor(QPalette::Window, Qt::black);
        surface->setPalette(palette);
        layout->addWidget(surface);
        surface->winId();
        return surface;
    }

    bool initializeVideoSurfaces()
    {
        if (!videoWindow_ || !monitorWindow_
            || videoWindow_->layout() || monitorWindow_->layout()) {
            return false;
        }

        // The fullscreen window holds a black backdrop and a content widget.
        // ProgramFullscreenLayout either stretches the content over the
        // whole display or keeps the canvas aspect ratio with black bars.
        auto *videoBackdrop = new QWidget(videoWindow_);
        videoBackdrop->setObjectName(QStringLiteral("program-fullscreen-backdrop"));
        videoBackdrop->setFocusPolicy(Qt::NoFocus);
        videoBackdrop->setAttribute(Qt::WA_TransparentForMouseEvents);
        videoBackdrop->setAutoFillBackground(true);
        QPalette backdropPalette = videoBackdrop->palette();
        backdropPalette.setColor(QPalette::Window, Qt::black);
        videoBackdrop->setPalette(backdropPalette);
        auto *videoContent = new QWidget(videoWindow_);
        videoContent->setObjectName(QStringLiteral("program-fullscreen-content"));
        videoContent->setFocusPolicy(Qt::NoFocus);
        videoContent->setAttribute(Qt::WA_TransparentForMouseEvents);
        const QSize canvas(static_cast<int>(outputGeometry_.width),
                           static_cast<int>(outputGeometry_.height));
        new vtrpon::ProgramFullscreenLayout(
            videoWindow_, canvas, videoBackdrop, videoContent);

        videoLayout_ = new QStackedLayout(videoContent);
        videoLayout_->setContentsMargins(0, 0, 0, 0);
        videoLayout_->setStackingMode(QStackedLayout::StackAll);
        monitorLayout_ = new QStackedLayout(monitorWindow_);
        monitorLayout_->setContentsMargins(0, 0, 0, 0);
        monitorLayout_->setStackingMode(QStackedLayout::StackAll);

        gpuVideoSurface_ = addVideoSurface(
            videoContent, videoLayout_, QStringLiteral("program-gpu-output"));
        gpuMonitorSurface_ = addVideoSurface(
            monitorWindow_, monitorLayout_, QStringLiteral("monitor-gpu-output"));
        return true;
    }


    bool initializeDeck(int index)
    {
        return decks_[index].initialize(index,
            static_cast<int>(outputGeometry_.width), static_cast<int>(outputGeometry_.height),
            &Impl::handleBusSync, this);
    }

    Deck *currentDeck()
    {
        const int index = currentDeck_.load(std::memory_order_relaxed);
        return index >= 0 ? &decks_[index] : nullptr;
    }

    const Deck *currentDeck() const
    {
        const int index = currentDeck_.load(std::memory_order_relaxed);
        return index >= 0 ? &decks_[index] : nullptr;
    }

    bool setCurrentState(GstState state)
    {
        Deck *deck = currentDeck();
        if (!deck || deck->sourceType() != DeckSourceType::File) {
            return false;
        }

        if (deck->setFileState(state)) return true;
        pollBuses();
        if (pendingEvent_ == Event::Error
            && !pendingEventDetail_.isEmpty()) {
            qWarning() << "Failed to set current deck state to"
                       << gst_element_state_get_name(state) << ':'
                       << pendingEventDetail_;
        }
        return false;
    }

    void refreshCueStatus()
    {
        if (cueStatus_ != CueStatus::Loading) return;
        if (cueDeck_ < 0) {
            cueStatus_ = CueStatus::Error;
            cueErrorDetail_ = QStringLiteral("No standby player is available.");
            return;
        }
        const auto result = decks_[cueDeck_].refreshPreparation();
        cueStatus_ = result.state;
        cueErrorDetail_ = result.errorDetail;
    }

    void drainBus(GstBus *bus)
    {
        if (!bus) {
            return;
        }
        while (GstMessage *message = gst_bus_pop(bus)) {
            gst_message_unref(message);
        }
    }

    void pollBuses()
    {
        if (programAudioOutput_.deviceChanging()) drainBus(programAudioOutput_.bus());
        else pollBus(programAudioOutput_.bus(), -1);
        for (int index = 0; index < static_cast<int>(decks_.size()); ++index) {
            if (decks_[index].softwareResumePending()) refreshSoftwareResume(index);
            if (!decks_[index].filePreparationActive()) pollBus(decks_[index].bus(), index);
        }
        dsk_.pollBus();
    }

    // VidDeck 1.23.1: a GPU decoder failed on a deck that is CUEd or ON AIR.
    // Reopen that clip with software decoders (once) instead of failing; an
    // ON AIR clip continues from its position. Returns true when retrying.
    bool retryDeckInSoftware(int deckIndex)
    {
        Deck &deck = decks_[size_t(deckIndex)];
        if (!deck.hardwareDecodeFailed() || deck.softwareDecodeOnly()) return false;
        const bool onAir = deckIndex == currentDeck_.load(std::memory_order_relaxed);
        const bool cued = deckIndex == cueDeck_ && cueStatus_ != CueStatus::Empty;
        if (!onAir && !cued) return false;
        qint64 resumeMs = -1;
        bool resumePlaying = false;
        if (onAir) {
            resumeMs = deck.positionMs();
            if (resumeMs < 0) resumeMs = deck.inPointMs();
            resumePlaying = deck.transportTargetPlaying();
        }
        if (!deck.retryFileInSoftware(resumeMs, resumePlaying)) return false;
        if (onAir) noteTimelineChange();
        if (cued && !onAir) {
            cueStatus_ = CueStatus::Loading;
            cueErrorDetail_.clear();
        }
        return true;
    }

    void refreshSoftwareResume(int deckIndex)
    {
        Deck &deck = decks_[size_t(deckIndex)];
        const auto result = deck.refreshPreparation();
        if (result.state != CueStatus::Error) {
            // VidDeck 1.23.2: the resume jumps the position to resumeMs.
            if (!deck.softwareResumePending()
                && deckIndex == currentDeck_.load(std::memory_order_relaxed)) {
                noteTimelineChange();
            }
            return;
        }
        // Software decoding failed too: report it as before.
        deck.cancelSoftwareResume();
        if (deckIndex == currentDeck_.load(std::memory_order_relaxed)) {
            pendingEventDetail_ = result.errorDetail;
            pendingEvent_ = Event::Error;
            pendingEventDeck_ = deckIndex;
        }
    }

    void pollBus(GstBus *bus, int deckIndex)
    {
        if (deckIndex >= 0 && bus == decks_[deckIndex].bus()
            && decks_[deckIndex].filePreparationActive()) return;
        if (!bus) {
            return;
        }
        while (GstMessage *message = gst_bus_pop(bus)) {
            const GstMessageType type = GST_MESSAGE_TYPE(message);
            if (type == GST_MESSAGE_STATE_CHANGED) {
              GstState oldState, newState, pendingState;
              gst_message_parse_state_changed(message, &oldState, &newState,
                                              &pendingState);
              qDebug() << "GST_STATE" << GST_MESSAGE_SRC_NAME(message)
                       << gst_element_state_get_name(oldState) << "->"
                       << gst_element_state_get_name(newState) << "pending="
                       << gst_element_state_get_name(pendingState);
            }
            if (type == GST_MESSAGE_LATENCY) {
                // PROGRAM owns its latency updates in ProgramAudioOutput;
                // this bus loop handles only the producing deck pipelines.
                GstElement *pipeline = deckIndex < 0
                    ? nullptr
                    : (bus == decks_[deckIndex].bus()
                           ? decks_[deckIndex].pipeline()
                           : decks_[deckIndex].audioPipeline());
                if (pipeline && !gst_bin_recalculate_latency(GST_BIN(pipeline))) {
                    qWarning() << "Could not update audio pipeline latency";
                }
            } else if (type == GST_MESSAGE_ERROR) {
                if (deckIndex >= 0 && retryDeckInSoftware(deckIndex)) {
                    // The failed graph (and this bus) is retired now.
                    gst_message_unref(message);
                    return;
                }
                if (deckIndex < 0) programAudioOutput_.reportFailure();
                GError *error = nullptr;
                gchar *debug = nullptr;
                gst_message_parse_error(message, &error, &debug);
                qWarning().noquote()
                    << "GST_BUS" << (error ? error->message : "Unknown error")
                    << (debug ? debug : "");
                const QString detail = QString::fromUtf8(
                    error ? error->message : "Unknown GStreamer error");
                if (deckIndex >= 0 && AsyncFilePreparation::isOfflineError(error))
                    decks_[deckIndex].reportFileOffline();
                g_clear_error(&error);
                g_free(debug);

                if (deckIndex >= 0 && deckIndex == cueDeck_
                    && cueStatus_ != CueStatus::Empty) {
                    cueStatus_ = CueStatus::Error;
                    cueErrorDetail_ = detail;
                } else if (deckIndex < 0 ||
                           deckIndex == currentDeck_.load(
                                            std::memory_order_relaxed)) {
                    pendingEventDetail_ = detail;
                    pendingEvent_ = Event::Error;
                    pendingEventDeck_ = deckIndex;
                }
            } else if (type == GST_MESSAGE_EOS
                       && deckIndex >= 0
                       && decks_[deckIndex].sourceType()
                           == DeckSourceType::File
                       && deckIndex
                           == currentDeck_.load(std::memory_order_relaxed)
                       && pendingEvent_ != Event::Error) {
                pendingEvent_ = Event::EndOfStream;
                pendingEventDeck_ = deckIndex;
            }
            gst_message_unref(message);
        }
    }

    static GstBusSyncReply handleBusSync(GstBus *, GstMessage *message,
                                         gpointer data)
    {
        auto *player = static_cast<Impl *>(data);
        const GstStructure *structure = gst_message_get_structure(message);
        if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ELEMENT && structure
            && gst_structure_has_name(structure, "level")) {
            const char *name = GST_MESSAGE_SRC(message) ? GST_OBJECT_NAME(GST_MESSAGE_SRC(message)) : nullptr;
            const int busDeck = g_strcmp0(name, "deck-a-bus-level") == 0 ? 0
                : g_strcmp0(name, "deck-b-bus-level") == 0 ? 1 : -1;
            if (busDeck >= 0) {
                std::array<double, vtrpon::kAudioBusChannels> peaks{};
                if (vtrpon::readLevelPeaks(structure, peaks) > 0) {
                    std::lock_guard lock(player->channelPeaksMutex_);
                    player->channelPeaks_[size_t(busDeck)] = peaks;
                    player->channelPeakTimes_[size_t(busDeck)] = std::chrono::steady_clock::now();
                }
                gst_message_unref(message);
                return GST_BUS_DROP;
            }
            player->audioMeter_.update(message);
            gst_message_unref(message);
            return GST_BUS_DROP;
        }

        if (!gst_is_video_overlay_prepare_window_handle_message(message)) {
            return GST_BUS_PASS;
        }

        return GST_BUS_PASS;
    }

    bool belongsToSink(GstObject *object, GstElement *sink) const
    {
        return object && sink
            && (object == GST_OBJECT(sink)
                || gst_object_has_as_ancestor(object, GST_OBJECT(sink)));
    }

    void applyWindowHandle(GstObject *object, guintptr windowHandle)
    {
        if (object && windowHandle != 0 && GST_IS_VIDEO_OVERLAY(object)) {
            gst_video_overlay_set_window_handle(
                GST_VIDEO_OVERLAY(object), windowHandle);
        }
    }

    QWidget *videoWindow_ = nullptr;
    QWidget *monitorWindow_ = nullptr;
    QStackedLayout *videoLayout_ = nullptr;
    QStackedLayout *monitorLayout_ = nullptr;
    QWidget *gpuVideoSurface_ = nullptr;
    QWidget *gpuMonitorSurface_ = nullptr;
    bool compositorShutdownPrepared_ = false;
    ProgramGpuCompositor::OutputGeometry outputGeometry_;
    std::unique_ptr<ProgramGpuCompositor> programGpuCompositor_;
    std::vector<ProgramGpuCompositor::PreviewTarget> previewTargets_;
    DskPlayback dsk_;
    std::array<Deck, 2> decks_;
    ProgramAudioOutput programAudioOutput_;
    std::atomic_int currentDeck_ = {-1};
    std::atomic<quint64> timelineEpoch_ = {0};
    std::atomic<quint64> takeSerial_ = {0};
    std::atomic<gint64> timelineChangedUs_ = {0};
    int cueDeck_ = -1;
    bool crossfadeActive_ = false;
    int crossfadeIncomingDeck_ = -1;
    int crossfadeOutgoingDeck_ = -1;
    float itemVideoFadeProgress_ = 1.0F;
    CueStatus cueStatus_ = CueStatus::Empty;
    QString cueErrorDetail_;
    bool available_ = false;
    bool shutDown_ = false;
    bool shutdownWorkerStarted_ = false;
    std::atomic_bool shutdownWorkerDone_{false};
    bool callbacksDetached_ = false;
    bool shutdownConfirmed_ = false;
    bool stopped_ = true;
    bool programFrameClearedForStop_ = false;
    bool programFrameRestorePending_ = false;
    gint64 programFrameRestoreStartedUs_ = 0;
    ProgramAudioMeter audioMeter_;
    std::mutex channelPeaksMutex_;
    int masterDelayFramesValue_ = 0;
    std::array<int, 2> deckDelayFramesValue_{};
    std::array<std::chrono::steady_clock::time_point, 2> channelPeakTimes_{};
    std::array<std::array<double, vtrpon::kAudioBusChannels>, 2> channelPeaks_ = [] {
        std::array<std::array<double, vtrpon::kAudioBusChannels>, 2> peaks{};
        for (auto &deck : peaks) deck.fill(-60.0);
        return peaks;
    }();
    double itemVolume_ = 1.0;
    double ftbCoverage_ = 0.0;
    Event pendingEvent_ = Event::None;
    QString pendingEventDetail_;
    int pendingEventDeck_ = kNoPendingEventDeck;
};

DualDeckPlayer::DualDeckPlayer(QWidget *videoWindow, QWidget *monitorWindow,
                               bool use4kProgramOutput)
    : impl_(std::make_unique<Impl>(videoWindow, monitorWindow,
                                  use4kProgramOutput))
{
}

DualDeckPlayer::~DualDeckPlayer()
{
    if (!impl_) {
        return;
    }
    impl_->shutdown();
    if (!impl_->canReleaseAfterShutdown()) {
        // Keep the Impl storage itself alive if GStreamer did not confirm a
        // terminal state. Streaming callbacks may still hold its addresses.
        (void)impl_.release();
    }
}

bool DualDeckPlayer::isAvailable() const { return impl_->isAvailable(); }

VideoFrameCapture DualDeckPlayer::captureStillFrame() const { return impl_->captureStillFrame(); }

DualDeckPlayer::FullscreenOutputStats DualDeckPlayer::fullscreenOutputStats() const
{
    return impl_->fullscreenOutputStats();
}
void DualDeckPlayer::requestShutdown() { impl_->requestShutdown(); }
bool DualDeckPlayer::shutdownComplete() { return impl_->shutdownComplete(); }

void DualDeckPlayer::shutdown() { impl_->shutdown(); }
void DualDeckPlayer::refreshWindowHandles()
{
    impl_->refreshWindowHandles();
}
bool DualDeckPlayer::cue(const DeckSource &source)
{
    return impl_->cue(source);
}
bool DualDeckPlayer::clearCue() { return impl_->clearCue(); }
DualDeckPlayer::CueStatus DualDeckPlayer::cueStatus()
{
    return impl_->cueStatus();
}
bool DualDeckPlayer::onAirMediaOffline() const { return impl_->onAirMediaOffline(); }
bool DualDeckPlayer::dskMediaOffline() const { return impl_->dskMediaOffline(); }
bool DualDeckPlayer::cueMediaOffline() const { return impl_->cueMediaOffline(); }
bool DualDeckPlayer::dskCueMediaOffline() const { return impl_->dskCueMediaOffline(); }

QString DualDeckPlayer::cueErrorDetail() const
{
    return impl_->cueErrorDetail();
}
bool DualDeckPlayer::takeCue(bool crossfade, float itemVideoFadeProgress,
                             TakeCueFailure *failure)
{
    return impl_->takeCue(crossfade, itemVideoFadeProgress, failure);
}

bool DualDeckPlayer::crossfadeActive() const
{
    return impl_->crossfadeActive();
}

int DualDeckPlayer::currentDeckIndex() const { return impl_->currentDeckIndex(); }

bool DualDeckPlayer::setCrossfadeProgress(float progress)
{
    return impl_->setCrossfadeProgress(progress);
}

bool DualDeckPlayer::setItemVideoFadeProgress(float progress)
{
    return impl_->setItemVideoFadeProgress(progress);
}

DualDeckPlayer::ClearMediaResult DualDeckPlayer::clearMedia()
{
    return impl_->clearMedia();
}
bool DualDeckPlayer::cueDsk(const QString &filePath, qint64 inPointMs,
                            qint64 outPointMs)
{
    return impl_->cueDsk(filePath, inPointMs, outPointMs);
}
bool DualDeckPlayer::takeDskCue(bool playOnShow, bool crossfade,
                                float videoOpacity)
{
    return impl_->takeDskCue(playOnShow, crossfade, videoOpacity);
}
bool DualDeckPlayer::dskCrossfadeActive() const
{
    return impl_->dskCrossfadeActive();
}
bool DualDeckPlayer::setDskCrossfadeProgress(float progress)
{
    return impl_->setDskCrossfadeProgress(progress);
}
bool DualDeckPlayer::setDskVideoOpacity(float opacity)
{
    return impl_->setDskVideoOpacity(opacity);
}
bool DualDeckPlayer::clearDskCue() { return impl_->clearDskCue(); }
bool DualDeckPlayer::playDsk() { return impl_->playDsk(); }
bool DualDeckPlayer::pauseDsk() { return impl_->pauseDsk(); }
bool DualDeckPlayer::dskIsPlaying() const { return impl_->dskIsPlaying(); }
bool DualDeckPlayer::pauseDskAtEnd() { return impl_->pauseDskAtEnd(); }
bool DualDeckPlayer::restartDskFromIn(bool play)
{
    return impl_->restartDskFromIn(play);
}
DualDeckPlayer::DskStatus DualDeckPlayer::dskStatus()
{
    return impl_->dskStatus();
}
DualDeckPlayer::DskStatus DualDeckPlayer::dskCueStatus()
{
    return impl_->dskCueStatus();
}
qint64 DualDeckPlayer::dskPositionMs() const
{
    return impl_->dskPositionMs();
}
qint64 DualDeckPlayer::dskDurationMs() const
{
    return impl_->dskDurationMs();
}
bool DualDeckPlayer::clearDsk() { return impl_->clearDsk(); }
QString DualDeckPlayer::dskErrorDetail() const
{
    return impl_->dskErrorDetail();
}
DualDeckPlayer::DskEvent DualDeckPlayer::takeDskEvent(QString &detail)
{
    return impl_->takeDskEvent(detail);
}
bool DualDeckPlayer::play() { return impl_->play(); }
bool DualDeckPlayer::pause() { return impl_->pause(); }
bool DualDeckPlayer::isPlaying() const { return impl_->isPlaying(); }
bool DualDeckPlayer::currentSourceHasAudio() const
{
    return impl_->currentSourceHasAudio();
}
bool DualDeckPlayer::stop() { return impl_->stop(); }
bool DualDeckPlayer::stopAtInAndClearProgramFrame()
{
    return impl_->stopAtInAndClearProgramFrame();
}
DualDeckPlayer::ProgramFrameRestoreStatus
DualDeckPlayer::restoreCurrentProgramFrame()
{
    return impl_->restoreCurrentProgramFrame();
}
qint64 DualDeckPlayer::positionMs() const { return impl_->positionMs(); }
qint64 DualDeckPlayer::presentedPositionMs() const { return impl_->presentedPositionMs(); }
quint64 DualDeckPlayer::timelineEpoch() const { return impl_->timelineEpoch(); }
qint64 DualDeckPlayer::timelineChangeAgeMs() const { return impl_->timelineChangeAgeMs(); }
DualDeckPlayer::ProgramOutputHealth DualDeckPlayer::programOutputHealth() const
{
    return impl_->programOutputHealth();
}
QString DualDeckPlayer::programOutputDiagnostics() const
{
    return impl_->programOutputDiagnostics();
}
qint64 DualDeckPlayer::durationMs() const { return impl_->durationMs(); }
bool DualDeckPlayer::seek(qint64 positionMs) { return impl_->seek(positionMs); }
bool DualDeckPlayer::setRate(double rate) { return impl_->setRate(rate); }
DualDeckPlayer::AudioLevels DualDeckPlayer::audioLevels()
{
    return impl_->audioLevels();
}

DualDeckPlayer::Loudness DualDeckPlayer::momentaryLoudness()
{
    return impl_->momentaryLoudness();
}
void DualDeckPlayer::setBackgroundColor(const QColor &color)
{
    impl_->setBackgroundColor(color);
}

void DualDeckPlayer::setFtbCoverage(qreal coverage)
{
    impl_->setFtbCoverage(coverage, true);
}
void DualDeckPlayer::setFtbCoverage(qreal coverage, bool includeAudio)
{
    impl_->setFtbCoverage(coverage, includeAudio);
}
void DualDeckPlayer::setFtbAudioCoverage(qreal coverage)
{
    impl_->setFtbAudioCoverage(coverage);
}
void DualDeckPlayer::setMasterVolume(double volume)
{
    impl_->setMasterVolume(volume);
}

void DualDeckPlayer::setMasterDelayFrames(int frames) { impl_->setMasterDelayFrames(frames); }
void DualDeckPlayer::setItemDelayFrames(int frames) { impl_->setItemDelayFrames(frames); }
void DualDeckPlayer::setCueDelayFrames(int frames) { impl_->setCueDelayFrames(frames); }
void DualDeckPlayer::setCueChannelTrims(const QString &gains) { impl_->setCueChannelTrims(gains); }
void DualDeckPlayer::setOnAirChannelTrims(const QString &gains) { impl_->setOnAirChannelTrims(gains); }
std::array<double, vtrpon::kAudioBusChannels> DualDeckPlayer::onAirChannelPeaks() const
{
    return impl_->onAirChannelPeaks();
}
int DualDeckPlayer::onAirSourceChannels() const { return impl_->onAirSourceChannels(); }
void DualDeckPlayer::applyAudioRouting(const vtrpon::AudioRoutingConfig &config)
{
    impl_->applyAudioRouting(config);
}
qint64 DualDeckPlayer::programAudioLatencyMs() const { return impl_->programAudioLatencyMs(); }
DualDeckPlayer::WordClockStatus DualDeckPlayer::programWordClockStatus() const
{
    return impl_->programWordClockStatus();
}
void DualDeckPlayer::setOutputKeystone(const std::array<float, 9> &homography, bool enabled)
{
    impl_->setOutputKeystone(homography, enabled);
}
void DualDeckPlayer::setPreviewOutputTargets(const std::vector<PreviewOutputWindow> &windows)
{
    std::vector<ProgramGpuCompositor::PreviewTarget> targets;
    for (const auto &window : windows) targets.push_back({window.window, window.guides});
    impl_->setPreviewOutputTargets(targets);
}

void DualDeckPlayer::setOutputCrosshatch(bool enabled)
{
    impl_->setOutputCrosshatch(enabled);
}
void DualDeckPlayer::setExtraOutputKeystone(int output, const std::array<float, 9> &homography, bool enabled)
{
    impl_->setExtraOutputKeystone(output, homography, enabled);
}
void DualDeckPlayer::setExtraOutputCrosshatch(int output, bool enabled)
{
    impl_->setExtraOutputCrosshatch(output, enabled);
}

void DualDeckPlayer::setItemVolume(double volume)
{
    impl_->setItemVolume(volume);
}
void DualDeckPlayer::setMasterMuted(bool muted)
{
    impl_->setMasterMuted(muted);
}
void DualDeckPlayer::setMasterClipLimit(bool enabled, double ceilingDb)
{
    impl_->setMasterClipLimit(enabled, ceilingDb);
}
double DualDeckPlayer::masterClipLimitReductionDb() const
{
    return impl_->masterClipLimitReductionDb();
}
void DualDeckPlayer::requestProgramOutputDevice(const QString &id) { impl_->requestProgramOutputDevice(id); }
void DualDeckPlayer::reopenProgramOutputDevice() { impl_->reopenProgramOutputDevice(); }
QString DualDeckPlayer::appliedProgramOutputDevice() const { return impl_->appliedProgramOutputDevice(); }
QString DualDeckPlayer::programOutputDeviceStatusKey() const { return impl_->programOutputDeviceStatusKey(); }
bool DualDeckPlayer::programAudioOutputReady() const { return impl_->programAudioOutputReady(); }
void DualDeckPlayer::processBusMessages() { impl_->processBusMessages(); }
DualDeckPlayer::Event DualDeckPlayer::takeEvent(QString &detail, bool *programAudioError)
{
    return impl_->takeEvent(detail, programAudioError);
}
