#pragma once

#include "audio_channel_map.h"
#include <array>
#include "video_frame_capture.h"

#include <QString>
#include <QtGlobal>

#include <memory>

class QWidget;
class EditPflFeed;

class EditPlayer final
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

    enum class Event { None, EndOfStream, ScanBoundary, Error, MediaOffline };
    // Same meaning as PlaylistAspectMode; the preview canvas is 16:9.
    enum class AspectMode { Fit, Stretch, Fill };

    explicit EditPlayer(QWidget *videoWindow);
    ~EditPlayer();

    EditPlayer(const EditPlayer &) = delete;
    EditPlayer &operator=(const EditPlayer &) = delete;

    VideoFrameCapture captureStillFrame() const;
    bool isAvailable() const;
    bool hasMedia() const;
    bool mediaOffline() const;
    bool isBusy() const;
    bool isPlaying() const;
    void requestShutdown();
    bool shutdownComplete() const;
    void shutdown();
    void refreshWindowHandle();

    bool load(const QString &filePath);
    bool unload();
    bool play();
    bool pause();
    bool stop();
    qint64 positionMs() const;
    qint64 durationMs() const;
    qint64 frameDurationMs() const;
    qint64 frameStepTargetMs(qint64 positionMs, int frameCount) const;
    bool seek(qint64 positionMs);
    bool seekAccurate(qint64 positionMs);
    bool startForwardScan(double speed);
    bool stopForwardScan(bool resumePlayback, bool boundaryReached,
                         qint64 &positionMs);
    bool setNominalVolume(double linearGain);
    // VidDeck multichannel: per-channel trims (comma separated linear gains),
    // the stereo mix matrix ("in:out:gain;..."), 16 channel peaks (dBFS) and
    // the media's channel count (0 when nothing is loaded).
    bool setChannelTrimGains(const QString &gainsText);
    bool setDownmixMatrix(const QString &matrixText);
    std::array<double, vtrpon::kAudioBusChannels> channelPeaksDb() const;
    int sourceChannels() const;
    bool setNominalDelayFrames(int frames);
    bool setAspectMode(AspectMode mode);
    std::shared_ptr<EditPflFeed> pflFeed() const;
    AudioLevel inputAudioLevel() const;
    AudioLevel audioLevel() const;
    // VidDeck: ITU-R BS.1770 momentary loudness of the post-fader EDIT audio.
    double momentaryLoudness() const;
    void processBusMessages();
    Event takeEvent(QString &detail);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
