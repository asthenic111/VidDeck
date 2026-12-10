#pragma once

#include <atomic>
#include "audio_routing_settings.h"
#include <QStringList>
#include <QObject>
#include <QString>
#include <gst/gst.h>

#include <array>
#include <memory>

// Owns the PROGRAM mix/output graph. The player decides when the output is
// idle enough to change devices and owns the bus callback context.
class ProgramAudioOutput final
{
public:
    ProgramAudioOutput() = default;
    ~ProgramAudioOutput();
    ProgramAudioOutput(const ProgramAudioOutput &) = delete;
    ProgramAudioOutput &operator=(const ProgramAudioOutput &) = delete;

    bool initialize(GstBusSyncHandler callback, gpointer userData,
                    const QString &initialDeviceId,
                    const char *sinkFactory = nullptr);

    // Borrowed references remain valid until confirmed shutdown and destruction.
    GstElement *pipeline() const { return programOutput_; }
    GstBus *bus() const { return programBus_; }
    GstElement *itemLevel(int deckIndex) const;
    GstElement *masterLevel() const { return programAudioLevel_; }

    void requestDevice(const QString &id);
    // VidDeck 1.23.1: open the requested device again even while it is
    // healthy and ON AIR (an empty id opens the current Windows default).
    // Only the PROGRAM audio graph restarts; decks/video keep playing.
    void requestReopen();
    bool reopenPending() const { return reopenRequested_; }
    QString appliedDevice() const { return appliedProgramDevice_; }
    QString deviceStatusKey() const;
    void updateDevice(bool mayChange);
    bool deviceChanging() const;
    bool deviceOperationPending() const;
    bool ready() const { return programOutputReady_; }
    void reportFailure();

    void setDeckAudible(int deckIndex, bool audible);
    // Gains, matrices and delays update live; devices/channel counts of the
    // extra outputs are fixed when the pipeline is created.
    void applyRouting(const vtrpon::AudioRoutingConfig &config);
    GstElement *busLevel(int deckIndex) const;
    QStringList extraOutputSinkNames() const;
    const vtrpon::AudioRoutingConfig &routing() const { return routing_; }
    // Last configured PROGRAM latency (-1 until the pipeline reported one).
    qint64 latencyMs() const { return latencyMs_.load(); }
    // VidDeck 1.36.1: the word clock follow of the main output, for the
    // status bar. available = false when there is no follow element.
    struct WordClockStatus {
        bool available = false;
        bool active = false;   // following a running audio device
        bool synced = false;   // the loop has settled after the device started
        double ppm = 0.0;      // applied rate change
        double errorMs = 0.0;  // offset still to follow
        double progress = 0.0; // VidDeck 1.36.2: 0..1 toward synced (3 minute limit)
    };
    WordClockStatus wordClockStatus() const;
    void setMasterVolume(double volume);
    void setMasterDelayFrames(int frames);
    void setDeckDelayFrames(int deck, int frames);
    // VidDeck audio clip limit after the master fader (kept across rebuilds).
    void setMasterClipLimit(bool enabled, double ceilingDb);
    double masterClipLimitReductionDb() const;
    void setMasterMuted(bool muted);
    void setFtbCoverage(double coverage);

    void detachCallbacks();
    // False means references must be retained, including the player's callback
    // context. Never race a device worker or release an unconfirmed pipeline.
    bool stop();

private:
    struct BusCallbacks;
    struct DeviceChange;
    static GstBusSyncReply handleBusSync(GstBus *bus, GstMessage *message,
                                        gpointer userData);
    void updateLatency();
    void applyProgramVolume();
    void drainBus();

    GstElement *programOutput_ = nullptr;
    GstBus *programBus_ = nullptr;
    std::array<GstElement *, 2> takeVolumes_ = {};
    std::array<GstElement *, 2> programItemAudioLevels_ = {};
    GstElement *programAudioVolume_ = nullptr;
    GstElement *programAudioLimiter_ = nullptr;
    bool clipLimitEnabled_ = true;
    double clipLimitCeilingDb_ = -1.0;
    GstElement *programAudioLevel_ = nullptr;
    QString requestedProgramDevice_;
    QString appliedProgramDevice_;
    std::shared_ptr<DeviceChange> programDeviceChange_;
    std::shared_ptr<BusCallbacks> busCallbacks_;
    QObject callbackContext_;
    bool latencyUpdatePending_ = false;
    bool programDeviceFailed_ = false;
    bool reopenRequested_ = false;
    bool programOutputReady_ = false;
    bool shutdownRequested_ = false;
    bool shutdownConfirmed_ = false;
    double masterVolume_ = 1.0;
    double ftbCoverage_ = 0.0;
    bool masterMuted_ = false;
    vtrpon::AudioRoutingConfig routing_;
    std::atomic<qint64> latencyMs_{-1};
    QList<vtrpon::AudioIoOutput> extraOutputs_;
};
