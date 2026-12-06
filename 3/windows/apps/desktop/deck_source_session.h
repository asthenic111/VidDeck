#pragma once

#include "dual_deck_player.h"
#include "async_pipeline_stop.h"
#include "async_file_preparation.h"
#include <QDeadlineTimer>
#include <vector>
#include <optional>

#include <gst/gst.h>

class ProgramGpuCompositor;

// Owns the media resources of one physical deck. PROGRAM/CUE selection,
// compositing layers and output gains remain the player's responsibility.
class DeckSourceSession final
{
public:
    enum class Type { None, File };
    using PreparationState = DualDeckPlayer::CueStatus;
    struct PreparationResult {
        PreparationState state = PreparationState::Empty;
        QString errorDetail;
        // Only a failed File PAUSED transition asks the coordinator to prefer
        // a queued File bus error over the state-operation fallback detail.
        bool fileStateChangeFailed = false;
    };
    struct ReleaseResult {
        bool succeeded = false;
        bool detached = false;
        bool ownershipReleased = false;
        // Source stop confirmation is independent of detachment/ownership.
        bool stopConfirmed = false;
    };

    DeckSourceSession() = default;
    ~DeckSourceSession();
    DeckSourceSession(const DeckSourceSession &) = delete;
    DeckSourceSession &operator=(const DeckSourceSession &) = delete;

    bool initialize(int deckIndex, int width, int height,
                    GstBusSyncHandler callback = nullptr,
                    gpointer userData = nullptr,
                    guintptr videoWindow = 0, guintptr monitorWindow = 0);
    void attachCompositor(ProgramGpuCompositor *compositor);
    PreparationResult prepare(const DualDeckPlayer::DeckSource &source,
                              double itemVolume = 1.0,
                              GstClock *audioClock = nullptr);
    PreparationResult refreshPreparation();
    ReleaseResult clearForReplacement();
    // Retire a loading/failed File graph without ever reusing its playbin.
    bool replaceFilePipeline();
    ReleaseResult standbyAfterTake();
    ReleaseResult clearAfterOffAir();
    // VidDeck 1.23.1: a GPU decoder of this clip reported an error.
    bool hardwareDecodeFailed() const;
    bool softwareDecodeOnly() const { return softwareDecodeOnly_; }
    // Opens the current clip again with software decoders only (once per
    // CUE). With resumePositionMs >= 0 the new graph seeks there when ready
    // and resumes PLAYING if resumePlaying (an ON AIR clip). False when the
    // clip was already decoded in software or could not be reopened.
    bool retryFileInSoftware(qint64 resumePositionMs = -1, bool resumePlaying = false);
    bool softwareResumePending() const { return softwareResume_.has_value(); }
    // PLAYING was requested (still true after a streaming error, when
    // sourceIsPlaying() already reports false).
    bool transportTargetPlaying() const;
    void cancelSoftwareResume() { softwareResume_.reset(); }

    bool setFileState(GstState state);
    bool seek(qint64 positionMs);
    bool setRate(double rate);
    qint64 positionMs() const;
    qint64 durationMs() const;
    bool sourceIsPlaying() const;
    void setItemVolume(double volume);

    Type sourceType() const { return sourceType_; }
    void reportFileOffline() { if (sourceType_ == Type::File) mediaOffline_ = true; }
    bool mediaOffline() const { return mediaOffline_; }
    bool filePreparationActive() const { return fileRequest_.has_value() || bool(filePreparation_); }
    bool filePreparationPending() const { return fileRequest_.has_value() || (filePreparation_ && !filePreparation_->done()); }
    bool hasVideo() const { return hasVideo_; }
    bool hasAudio() const { return hasAudio_; }
    qint64 inPointMs() const { return inPointMs_; }
    qint64 outPointMs() const { return outPointMs_; }
    // Borrowed references: valid while this deck retains its resources.
    GstElement *pipeline() const { return playbin_; }
    GstBus *bus() const { return bus_; }
    GstElement *inputAudioLevel() const;
    // VidDeck multichannel: per-channel trims of the loaded item and the
    // media's channel count (0 when unknown).
    void setChannelTrimGains(const QString &gainsText);
    int sourceChannels() const;
    // Configured latency of the deck pipeline (video and audio sinks render
    // with it), or -1 when unknown.
    qint64 pipelineLatencyMs() const;
    GstElement *audioPipeline() const;
    GstElement *appSink() const;
    GstElement *videoSink() const;
    GstElement *monitorSink() const;
    guintptr videoWindowHandle() const { return videoWindowHandle_; }
    guintptr monitorWindowHandle() const { return monitorWindowHandle_; }
    void setNativeWindowHandles(guintptr videoWindow, guintptr monitorWindow);
    void detachCallbacks();
    bool stopPipelinesForShutdown();
    bool retirementPending() const;
    // VidDeck 1.23.2: one-line state for PROGRAM_STALL reports. Reads the
    // playbin state under its object lock only (never waits for a state
    // change or a streaming thread).
    QString diagnostics() const;
    // Call only after aggregate producer/compositor shutdown is confirmed.
    void releaseResourcesAfterConfirmedShutdown();

private:
    friend class DeckSourceSessionTest;
    struct BusCallbacks;
    static GstBusSyncReply handleFileBusSync(GstBus *, GstMessage *, gpointer);
    bool prepareFile(const QString &path, qint64 inPointMs, qint64 outPointMs,
                     double playbackRate,
                     DualDeckPlayer::DeckSource::AspectMode aspectMode =
                         DualDeckPlayer::DeckSource::AspectMode::Fit);
    // Applies the File item's aspect mode to the current video output bin.
    void applyFileAspectMode();
    bool beginSource(Type type);
    void refreshPreparationState();
    GstElement *makeVideoOutput(const QString &deckName);
    static void applyWindowHandle(GstObject *object, guintptr windowHandle);
    static bool stopPipeline(GstElement *pipeline, const char *description);
    static void drainBus(GstBus *bus);
    bool fileStopConfirmed() const;

    int index_ = -1;
    int outputWidth_ = 1920;
    int outputHeight_ = 1080;
    GstBusSyncHandler callback_ = nullptr;
    gpointer callbackData_ = nullptr;
    GstElement *playbin_ = nullptr;
    GstElement *inputAudioLevel_ = nullptr;
    GstElement *itemAudioVolume_ = nullptr;
    GstBus *bus_ = nullptr;
    std::shared_ptr<BusCallbacks> fileBusCallbacks_;
    std::vector<std::shared_ptr<AsyncPipelineStop>> retiredFiles_;
    std::shared_ptr<AsyncFilePreparation> filePreparation_;
    std::optional<AsyncFilePreparation::Request> fileRequest_;
    bool mediaOffline_ = false;
    QDeadlineTimer preparationDeadline_{QDeadlineTimer::Forever};
    guintptr videoWindowHandle_ = 0;
    guintptr monitorWindowHandle_ = 0;
    Type sourceType_ = Type::None;
    bool hasVideo_ = false;
    bool hasAudio_ = false;
    qint64 inPointMs_ = 0;
    qint64 outPointMs_ = -1;
    double playbackRate_ = 1.0;
    DualDeckPlayer::DeckSource::AspectMode aspectMode_ =
        DualDeckPlayer::DeckSource::AspectMode::Fit;
    PreparationState preparationState_ = PreparationState::Empty;
    struct FileSource {
        QString path;
        qint64 inPointMs = 0;
        qint64 outPointMs = -1;
        double playbackRate = 1.0;
        DualDeckPlayer::DeckSource::AspectMode aspectMode =
            DualDeckPlayer::DeckSource::AspectMode::Fit;
    };
    std::optional<FileSource> lastFile_;
    bool softwareDecodeOnly_ = false;
    struct SoftwareResume { qint64 positionMs = 0; bool playing = false; };
    std::optional<SoftwareResume> softwareResume_;
    QString preparationError_;
    bool rangeSeekIssued_ = false;
    bool fileStateChangeFailed_ = false;
    bool pipelinesStopped_ = false;
    GstElement *appSink_ = nullptr;
    ProgramGpuCompositor *programGpuCompositor_ = nullptr;
};
