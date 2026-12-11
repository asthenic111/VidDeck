#pragma once

#include "audio_routing_settings.h"
#include <array>
#include <cstdint>
#include <vector>
#include "video_frame_capture.h"

#include <QColor>

#include <QString>
#include <QSize>

#include <memory>

class QWidget;

class DualDeckPlayer final
{
public:
    struct AudioLevel {
        double leftPeakDb = -60.0;
        double rightPeakDb = -60.0;
        // VidDeck 1.36.11: RMS for the VU meter.
        double leftRmsDb = -60.0;
        double rightRmsDb = -60.0;
        bool clipped = false;
    };

    struct AudioLevels {
        AudioLevel input;
        AudioLevel itemPostFader;
        AudioLevel masterOutput;
    };

    struct FullscreenOutputStats {
        QSize resolution; // Empty when fullscreen output is unavailable.
        quint64 presentedFrames = 0;
        // VidDeck playout health.
        quint64 onAirDroppedFrames = 0; // missing frames of the ON AIR deck
        quint64 latePresents = 0;       // fullscreen frames shown too long
        qint64 audioLatencyMs = -1;     // PROGRAM audio pipeline latency
        int audioDelayMs = 0;           // ITEM + MASTER delay + main output delay
        QList<int> extraOutputDelaysMs; // enabled extra outputs
    };

    enum class Event { None, EndOfStream, Error };
    enum class DskEvent { None, EndOfStream, CueError, Error };
    enum class CueStatus { Empty, Loading, Ready, Error };
    enum class TakeCueFailure { None, AudioOutputChanging, AudioOutputUnavailable, Other };
    enum class DskStatus { Empty, Loading, Ready, On, Error };
    enum class ClearMediaResult { Unavailable, Failed, Cleared };
    enum class ProgramFrameRestoreStatus { Ready, Loading, Error };
    struct DeckSource {
        enum class Type { File };
        // File sources only: Fit adds bars, Stretch fills non-uniformly,
        // Fill crops the overflow while keeping the picture's aspect ratio.
        enum class AspectMode { Fit, Stretch, Fill };

        Type type = Type::File;
        QString locator;
        qint64 inPointMs = 0;
        qint64 outPointMs = -1;
        double playbackRate = 1.0;
        AspectMode aspectMode = AspectMode::Fit;
    };

    DualDeckPlayer(QWidget *videoWindow, QWidget *monitorWindow,
                   bool use4kProgramOutput = false);
    ~DualDeckPlayer();

    DualDeckPlayer(const DualDeckPlayer &) = delete;
    DualDeckPlayer &operator=(const DualDeckPlayer &) = delete;

    VideoFrameCapture captureStillFrame() const;
    bool isAvailable() const;
    FullscreenOutputStats fullscreenOutputStats() const;
    void shutdown();
    void requestShutdown();
    bool shutdownComplete();
    void refreshWindowHandles();

    bool cue(const DeckSource &source);
    bool clearCue();
    CueStatus cueStatus();
    QString cueErrorDetail() const;
    bool cueMediaOffline() const;
    bool onAirMediaOffline() const;
    bool takeCue(bool crossfade = false,
                 float itemVideoFadeProgress = 1.0F,
                 TakeCueFailure *failure = nullptr);
    bool crossfadeActive() const;
    int currentDeckIndex() const;
    bool setCrossfadeProgress(float progress);
    bool setItemVideoFadeProgress(float progress);
    ClearMediaResult clearMedia();

    bool cueDsk(const QString &filePath, qint64 inPointMs = 0,
                qint64 outPointMs = -1);
    bool takeDskCue(bool playOnShow, bool crossfade = false,
                    float videoOpacity = 1.0F);
    bool dskCrossfadeActive() const;
    bool setDskCrossfadeProgress(float progress);
    bool setDskVideoOpacity(float opacity);
    bool clearDskCue();
    bool clearDsk();
    bool playDsk();
    bool pauseDsk();
    bool dskIsPlaying() const;
    bool pauseDskAtEnd();
    bool restartDskFromIn(bool play);
    DskStatus dskStatus();
    DskStatus dskCueStatus();
    qint64 dskPositionMs() const;
    qint64 dskDurationMs() const;
    QString dskErrorDetail() const;
    bool dskCueMediaOffline() const;
    bool dskMediaOffline() const;
    DskEvent takeDskEvent(QString &detail);

    bool play();
    bool pause();
    bool isPlaying() const;
    bool currentSourceHasAudio() const;
    bool stop();
    bool stopAtInAndClearProgramFrame();
    // Re-prerolls a file source after Stop cleared its Program frame, while
    // keeping the media pipeline paused. Used by timed still images so Play
    // resumes their logical clock without sending the image decoder to EOS.
    ProgramFrameRestoreStatus restoreCurrentProgramFrame();
    qint64 positionMs() const;
    qint64 durationMs() const;
    // VidDeck 1.23.2 (Program health).
    // Media position (ms) of the ON AIR deck's frame last drawn on Program,
    // -1 when unknown. Audio-only sources report positionMs().
    qint64 presentedPositionMs() const;
    // Incremented on every intentional ON AIR timeline discontinuity made
    // through this player (TAKE, OFF AIR, seek, rate, play/pause/stop, frame
    // restore, software decoder retry). Thread-safe.
    quint64 timelineEpoch() const;
    // Milliseconds since the last epoch change (-1: never). Thread-safe.
    qint64 timelineChangeAgeMs() const;
    struct ProgramOutputHealth {
        bool compositorRunning = false;
        qint64 renderAgeMs = -1;      // since the last Program render
        quint64 renderCount = 0;
        int onAirDeck = -1;
        bool onAirHasVideo = false;
        qint64 onAirFrameAgeMs = -1;  // since the ON AIR deck's last frame
        qint64 onAirFrameIntervalMs = -1;
        bool onAirAtEnd = false;      // end of stream reported, not yet taken
        bool onAirReopening = false;  // decoder retry reopening the clip
        bool onAirSoftwareResumePending = false; // software retry not resumed yet
        bool onAirPreparing = false;  // file preparation (open/preroll) active
        bool onAirVideoEos = false;   // video branch ended (audio may go on)
        quint64 takeSerial = 0;       // changes on every TAKE and OFF AIR
    };
    ProgramOutputHealth programOutputHealth() const;
    // One line of deck/compositor state for PROGRAM_STALL reports.
    QString programOutputDiagnostics() const;
    bool seek(qint64 positionMs);
    bool setRate(double rate);
    AudioLevels audioLevels();
    // VidDeck: ITU-R BS.1770 momentary loudness (LUFS) of the ON AIR item,
    // master output.
    struct Loudness { double item = -70.0; double master = -70.0; };
    Loudness momentaryLoudness();
    void setFtbCoverage(qreal coverage);
    void setFtbCoverage(qreal coverage, bool includeAudio);
    // VidDeck: the audio side of FTB on its own (OFF AIR releases it late).
    void setFtbAudioCoverage(qreal coverage);
    void setBackgroundColor(const QColor &color);
    void setMasterVolume(double volume);
    void setMasterDelayFrames(int frames);
    void setItemDelayFrames(int frames);
    void setCueDelayFrames(int frames);
    // VidDeck multichannel audio.
    void setCueChannelTrims(const QString &gains);
    void setOnAirChannelTrims(const QString &gains);
    std::array<double, vtrpon::kAudioBusChannels> onAirChannelPeaks() const;
    int onAirSourceChannels() const;
    void applyAudioRouting(const vtrpon::AudioRoutingConfig &config);
    qint64 programAudioLatencyMs() const;
    struct WordClockStatus { bool available = false; bool active = false; bool synced = false; double ppm = 0.0; double errorMs = 0.0; double progress = 0.0; };
    WordClockStatus programWordClockStatus() const;
    // Keystone of the fullscreen ON AIR output (output -> source homography).
    void setOutputKeystone(const std::array<float, 9> &homography, bool enabled);
    void setOutputCrosshatch(bool enabled);
    // VidDeck 1.38.0: preview output windows (OUT 1 + preview overlay).
    struct PreviewOutputWindow {
        std::uintptr_t window = 0;
        bool guides = false;
    };
    void setPreviewOutputTargets(const std::vector<PreviewOutputWindow> &windows);
    // VidDeck 1.26: keystone of the NDI program output (index 1; 0 was DeckLink).
    void setExtraOutputKeystone(int output, const std::array<float, 9> &homography, bool enabled);
    void setExtraOutputCrosshatch(int output, bool enabled);
    void setItemVolume(double volume);
    void setMasterMuted(bool muted);
    // VidDeck audio clip limit on the master (after the master fader).
    void setMasterClipLimit(bool enabled, double ceilingDb);
    double masterClipLimitReductionDb() const;
    void requestProgramOutputDevice(const QString &id);
    // VidDeck 1.23.1: reopen the ON AIR audio sink (new Windows default).
    void reopenProgramOutputDevice();
    QString appliedProgramOutputDevice() const;
    QString programOutputDeviceStatusKey() const;
    bool programAudioOutputReady() const;
    // Called by the ordinary bus timer, independently of audio level sampling.
    void processBusMessages();
    Event takeEvent(QString &detail, bool *programAudioError = nullptr);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
