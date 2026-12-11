#include "audio_channel_map.h"
#include "audio_loudness.h"
#include "program_audio_output.h"
#include "program_audio_bridge.h"
#include "audio_delay.h"
#include "audio_effects.h"
#include "network_video.h"
#include "audio_drift_follow.h"
#include "audio_idle_silence.h"

#include <QDebug>
#include <QMetaObject>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>

namespace {
// The extra outputs the pipeline carries. VidDeck 1.39.4: an output routed
// to NDI is left out while NDI output is off (Settings > NDI).
QList<vtrpon::AudioIoOutput> activeExtraOutputs(const vtrpon::AudioRoutingConfig &config) {
    QList<vtrpon::AudioIoOutput> outputs;
    if (!config.multichannel) return outputs;
    const bool ndi = vtrpon::ndiOutputEnabledSetting();
    for (const auto &output : config.outputs)
        if (output.enabled && (ndi || output.deviceId != vtrpon::ndiAudioDeviceId())) outputs.append(output);
    return outputs;
}
} // namespace

namespace {

constexpr GstClockTime kShutdownStateTimeout = 2 * GST_SECOND;

// Maps a buffer's scheduled running time onto the NDI output clock
// (the audio mixer can produce buffers ahead of the sink).
qint64 scheduledOutputTimecode(GstPad *pad, GstBuffer *buffer, GstElement *pipeline) {
    qint64 timecode = vtrpon::networkVideoTimecode();
    auto *event = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
    auto *clock = gst_element_get_clock(pipeline);
    if (event && clock && GST_BUFFER_PTS_IS_VALID(buffer)) {
        const GstSegment *segment = nullptr;
        gst_event_parse_segment(event, &segment);
        const auto running = segment && segment->format == GST_FORMAT_TIME
            ? gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer))
            : GST_CLOCK_TIME_NONE;
        const auto base = gst_element_get_base_time(pipeline);
        if (GST_CLOCK_TIME_IS_VALID(running) && GST_CLOCK_TIME_IS_VALID(base))
            timecode += (qint64(base + running) - qint64(gst_clock_get_time(clock))) / 100;
    }
    if (event) gst_event_unref(event);
    if (clock) gst_object_unref(clock);
    return timecode;
}

} // namespace

struct ProgramAudioOutput::BusCallbacks {
    std::mutex mutex;
    QObject *context = nullptr;
    ProgramAudioOutput *owner = nullptr;
    GstBusSyncHandler callback = nullptr;
    gpointer userData = nullptr;
    bool latencyQueued = false;
};

struct ProgramAudioOutput::DeviceChange {
    std::atomic_bool done{false};
    bool succeeded = false;
    bool outputReady = false;
    QString id;
};

ProgramAudioOutput::WordClockStatus ProgramAudioOutput::wordClockStatus() const
{
    WordClockStatus status;
    if (!programOutput_ || !programOutputReady_) return status;
    GstElement *follow = gst_bin_get_by_name(GST_BIN(programOutput_), "program-audio-follow");
    if (!follow) return status;
    gboolean active = FALSE, synced = FALSE;
    g_object_get(follow, "active", &active, "synced", &synced, "ppm", &status.ppm,
                 "error-ms", &status.errorMs, "progress", &status.progress, nullptr);
    gst_object_unref(follow);
    status.available = true;
    status.active = active;
    status.synced = active && synced;
    return status;
}

ProgramAudioOutput::~ProgramAudioOutput()
{
    if (!stop()) {
        qWarning() << "Skipping unsafe Program audio output release after"
                      " shutdown could not be confirmed";
        return;
    }

    if (programBus_) {
        gst_object_unref(programBus_);
    }
    for (GstElement *element : {programAudioVolume_, programAudioLevel_, programAudioLimiter_}) {
        if (element) {
            gst_object_unref(element);
        }
    }
    for (GstElement *level : programItemAudioLevels_) {
        if (level) {
            gst_object_unref(level);
        }
    }
    for (GstElement *volume : takeVolumes_) {
        if (volume) {
            gst_object_unref(volume);
        }
    }
    if (programOutput_) {
        gst_object_unref(programOutput_);
    }
}

bool ProgramAudioOutput::initialize(GstBusSyncHandler callback, gpointer userData,
                                    const QString &initialDeviceId,
                                    const char *sinkFactory)
{
    if (programOutput_ || shutdownRequested_) {
        return false;
    }
    if (!vtrpon::registerProgramAudioBridge() || !vtrpon::registerAudioDelay() || !vtrpon::registerAudioLimiter()
        || !vtrpon::registerAudioLoudness() || !vtrpon::registerAudioChannelMap()
        || !vtrpon::registerAudioDriftFollow()) {
        qWarning() << "Failed to register the PROGRAM audio transport";
        return false;
    }
    if (!sinkFactory) {
        sinkFactory = "wasapi2sink";
    }
    // VidDeck: decks arrive as a 16 ch bus. Each deck gets the master
    // per-channel trims, then the main stereo mix (default: media 1/2 -> L/R).
    // With multichannel routing, the bus and the stereo mix also feed
    // up to four extra output devices through their own channel matrices.
    routing_ = vtrpon::savedAudioRoutingConfig();
    extraOutputs_ = activeExtraOutputs(routing_);
    const bool extra = !extraOutputs_.isEmpty();
    const QString bus16 = QStringLiteral(
        "audio/x-raw,format=F32LE,rate=48000,channels=16,"
        "channel-mask=(bitmask)0x0,layout=interleaved");
    const QString stereo = QStringLiteral(
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    const QString mainMatrix = vtrpon::audioMatrixText(vtrpon::effectiveMainMatrix(routing_));
    const QString trims = vtrpon::audioGainsText(vtrpon::trimGains(routing_.masterTrimTenthsDb));
    const QString queue = QStringLiteral(
        "queue max-size-buffers=0 max-size-bytes=0 max-size-time=200000000 ! ");
    bool needMixTee = false;
    for (const auto &output : extraOutputs_)
        needMixTee = needMixTee || vtrpon::audioMatrixText(output.matrices[1]).size() > 0;
    QString description = QStringLiteral(
        "audiomixer name=program-audio-mixer "
        "force-live=true ignore-inactive-pads=true ! "
        "audioconvert ! audioresample ! %1 ! "
        "vtrponaudiodelay name=program-audio-delay ! "
        "volume name=program-audio-volume ! "
        "vtrponaudiolimiter name=program-audio-limiter ! "
        "level name=program-audio-level post-messages=true "
        "interval=5000000 ! "
        "vtrponloudness name=program-audio-loudness ! ")
        .arg(stereo);
    if (needMixTee) description += QStringLiteral("tee name=program-mix-tee ! ") + queue;
    description += QStringLiteral(
        "vtrponchannelmap name=program-io-delay pad-mode=true out-channels=2 delay-ms=%1 ! "
        "vtrpondriftfollow name=program-audio-follow ! "
        "%2 name=program-audio-output ")
        .arg(routing_.mainDelayMs).arg(QString::fromLatin1(sinkFactory));
    for (const char *deck : {"deck-a", "deck-b"}) {
        const QString name = QString::fromLatin1(deck);
        description += QStringLiteral(
            "vtrponaudiosrc name=%1-audio-source channel=%1-audio channels=16 "
            "buffer-time=200000000 latency-time=10000000 ! %2 ! "
            "vtrponchannelmap name=%1-master-trim pad-mode=true out-channels=16 "
            "input-gains=\"%3\" ! "
            "level name=%1-bus-level post-messages=true interval=50000000 ! ")
            .arg(name, bus16, trims);
        if (extra) description += QStringLiteral("tee name=%1-bus-tee ! ").arg(name) + queue;
        description += QStringLiteral(
            "vtrponchannelmap name=%1-downmix out-channels=2 matrix=\"%2\" ! %3 ! "
            "vtrponaudiodelay name=%1-item-delay ! "
            "level name=%1-item-audio-level post-messages=true "
            "interval=5000000 ! "
            "vtrponloudness name=%1-item-loudness ! "
            "volume name=%1-take-volume volume=0.0 ! "
            "program-audio-mixer. ")
            .arg(name, mainMatrix, stereo);
        if (extra) {
            description += QStringLiteral("%1-bus-tee. ! ").arg(name) + queue + QStringLiteral(
                "vtrponaudiodelay name=%1-item-delay-mc ! "
                "volume name=%1-take-volume-mc volume=0.0 ! program-mc-mixer. ").arg(name);
        }
    }
    if (extra) {
        description += QStringLiteral(
            "audiomixer name=program-mc-mixer force-live=true ignore-inactive-pads=true ! %1 ! "
            "vtrponaudiodelay name=program-mc-delay ! "
            "volume name=program-mc-volume ! tee name=program-mc-tee ").arg(bus16);
        for (int index = 0; index < extraOutputs_.size(); ++index) {
            const auto &output = extraOutputs_.at(index);
            const QString caps = output.channels > 2
                ? QStringLiteral("audio/x-raw,format=F32LE,rate=48000,channels=%1,"
                                 "channel-mask=(bitmask)0x0,layout=interleaved").arg(output.channels)
                : QStringLiteral("audio/x-raw,format=F32LE,rate=48000,channels=%1,"
                                 "layout=interleaved").arg(output.channels);
            const QString io = QStringLiteral("io-%1").arg(index + 1);
            // VidDeck 1.14.2: an output routed to NDI ends in a clocked
            // fakesink; a probe on it sends the channels to the NDI output.
            const bool toNdi = output.deviceId == vtrpon::ndiAudioDeviceId();
            const QString sink = toNdi
                ? QStringLiteral("%1 ! fakesink sync=true async=false").arg(caps)
                : QString::fromLatin1(sinkFactory);
            // VidDeck 1.36.0: a device follows its word clock smoothly
            // (audio_drift_follow.h); NDI is stamped from the PC clock.
            const QString follow = toNdi ? QString()
                : QStringLiteral("vtrpondriftfollow name=%1-follow ! ").arg(io);
            description += QStringLiteral(
                "audiomixer name=%1-mixer force-live=true ignore-inactive-pads=true ! %2 ! "
                "vtrponchannelmap name=%1-delay pad-mode=true out-channels=%3 delay-ms=%4 ! "
                "%6audioconvert ! audioresample ! %5 name=%1-output ")
                .arg(io, caps).arg(output.channels).arg(output.delayMs)
                .arg(sink, follow);
            const QStringList tees{QStringLiteral("program-mc-tee"), QStringLiteral("program-mix-tee")};
            const QStringList kinds{QStringLiteral("deck"), QStringLiteral("mix")};
            for (int source = 0; source < vtrpon::kAudioRouteSourceCount; ++source) {
                const QString matrix = vtrpon::audioMatrixText(output.matrices[size_t(source)]);
                if (source > 0 && matrix.isEmpty()) continue;
                description += tees.at(source) + QStringLiteral(". ! ") + queue + QStringLiteral(
                    "vtrponchannelmap name=%1-%2 out-channels=%3 matrix=\"%4\" ! ")
                    .arg(io, kinds.at(source)).arg(output.channels).arg(matrix);
                description += io + QStringLiteral("-mixer. ");
            }
        }
    }

    GError *parseError = nullptr;
    programOutput_ = gst_parse_launch(description.toUtf8().constData(),
                                      &parseError);
    if (parseError) {
        qWarning() << "Failed to create dual-deck Program output:"
                   << parseError->message;
        g_error_free(parseError);
    }
    if (!programOutput_ || !GST_IS_PIPELINE(programOutput_)) {
        return false;
    }

    vtrpon::keepSkewCorrectionWhileIdle(programOutput_, "program-audio-output");
    for (int index = 0; index < extraOutputs_.size(); ++index) {
        if (extraOutputs_.at(index).deviceId == vtrpon::ndiAudioDeviceId()) continue;
        const QByteArray name = QStringLiteral("io-%1-output").arg(index + 1).toUtf8();
        vtrpon::keepSkewCorrectionWhileIdle(programOutput_, name.constData());
    }
    requestedProgramDevice_ = initialDeviceId;
    appliedProgramDevice_ = requestedProgramDevice_;
    if (GstElement *sink = gst_bin_get_by_name(GST_BIN(programOutput_),
                                              "program-audio-output")) {
        const auto id = appliedProgramDevice_.toUtf8();
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "device")) {
            g_object_set(sink, "device", id.isEmpty() ? nullptr : id.constData(),
                         nullptr);
        }
        gst_object_unref(sink);
    }
    for (int index = 0; index < extraOutputs_.size(); ++index) {
        const QByteArray name = QStringLiteral("io-%1-output").arg(index + 1).toUtf8();
        if (GstElement *sink = gst_bin_get_by_name(GST_BIN(programOutput_), name.constData())) {
            const QByteArray id = extraOutputs_.at(index).deviceId.toUtf8();
            if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "device"))
                g_object_set(sink, "device", id.isEmpty() ? nullptr : id.constData(), nullptr);
            gst_object_unref(sink);
        }
    }
    // VidDeck 1.14.2: the first extra output routed to NDI replaces the
    // stereo PROGRAM mix on the NDI output.
    bool routedNdi = false;
    for (int index = 0; index < extraOutputs_.size() && !routedNdi; ++index) {
        if (extraOutputs_.at(index).deviceId != vtrpon::ndiAudioDeviceId()) continue;
        const QByteArray name = QStringLiteral("io-%1-output").arg(index + 1).toUtf8();
        GstElement *sink = gst_bin_get_by_name(GST_BIN(programOutput_), name.constData());
        if (!sink) continue;
        if (GstPad *pad = gst_element_get_static_pad(sink, "sink")) {
            const int channels = extraOutputs_.at(index).channels;
            gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
                [](GstPad *pad, GstPadProbeInfo *info, gpointer user) -> GstPadProbeReturn {
                    auto *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
                    GstElement *pipeline = GST_ELEMENT(GST_ELEMENT_PARENT(GST_PAD_PARENT(pad)));
                    if (!pipeline) return GST_PAD_PROBE_OK;
                    const qint64 timecode = scheduledOutputTimecode(pad, buffer, pipeline);
                    vtrpon::publishNetworkAudio(buffer, timecode, GPOINTER_TO_INT(user),
                                                vtrpon::NetworkAudioSource::Routed);
                    return GST_PAD_PROBE_OK;
                }, GINT_TO_POINTER(channels), nullptr);
            gst_object_unref(pad);
            routedNdi = true;
            qInfo().noquote() << "AUDIO_ROUTING NDI audio from extra output" << index + 1
                              << "channels" << channels;
        }
        gst_object_unref(sink);
    }
    vtrpon::setNetworkAudioSource(routedNdi ? vtrpon::NetworkAudioSource::Routed
                                            : vtrpon::NetworkAudioSource::Program);

    takeVolumes_[0] = gst_bin_get_by_name(
        GST_BIN(programOutput_), "deck-a-take-volume");
    takeVolumes_[1] = gst_bin_get_by_name(
        GST_BIN(programOutput_), "deck-b-take-volume");
    programItemAudioLevels_[0] = gst_bin_get_by_name(
        GST_BIN(programOutput_), "deck-a-item-audio-level");
    programItemAudioLevels_[1] = gst_bin_get_by_name(
        GST_BIN(programOutput_), "deck-b-item-audio-level");
    programAudioVolume_ = gst_bin_get_by_name(
        GST_BIN(programOutput_), "program-audio-volume");
    programAudioLimiter_ = gst_bin_get_by_name(
        GST_BIN(programOutput_), "program-audio-limiter");
    if (programAudioLimiter_)
        g_object_set(programAudioLimiter_, "enabled", clipLimitEnabled_,
                     "ceiling", clipLimitCeilingDb_, nullptr);
    programAudioLevel_ = gst_bin_get_by_name(
        GST_BIN(programOutput_), "program-audio-level");
    if (programAudioLevel_) {
        auto *pad = gst_element_get_static_pad(programAudioLevel_, "src");
        if (pad) {
            gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
                [](GstPad *pad, GstPadProbeInfo *info, gpointer pipeline) -> GstPadProbeReturn {
                    auto *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
                    const qint64 timecode = scheduledOutputTimecode(pad, buffer, GST_ELEMENT(pipeline));
                    vtrpon::publishNetworkAudio(buffer, timecode);
                    return GST_PAD_PROBE_OK;
                }, programOutput_, nullptr);
            gst_object_unref(pad);
        }
    }
    if (!takeVolumes_[0] || !takeVolumes_[1]
        || !programItemAudioLevels_[0] || !programItemAudioLevels_[1]
        || !programAudioVolume_ || !programAudioLevel_ || !programAudioLimiter_) {
        return false;
    }


    programBus_ = gst_element_get_bus(programOutput_);
    if (!programBus_) {
        return false;
    }
    busCallbacks_ = std::make_shared<BusCallbacks>();
    busCallbacks_->context = &callbackContext_;
    busCallbacks_->owner = this;
    busCallbacks_->callback = callback;
    busCallbacks_->userData = userData;
    gst_bus_set_sync_handler(programBus_, &ProgramAudioOutput::handleBusSync,
        new std::shared_ptr<BusCallbacks>(busCallbacks_), [](gpointer data) {
            delete static_cast<std::shared_ptr<BusCallbacks> *>(data);
        });
    return true;
}

GstBusSyncReply ProgramAudioOutput::handleBusSync(GstBus *bus, GstMessage *message,
                                                 gpointer userData)
{
    const auto callbacks = *static_cast<std::shared_ptr<BusCallbacks> *>(userData);
    if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_LATENCY) {
        std::lock_guard<std::mutex> lock(callbacks->mutex);
        if (callbacks->context && !callbacks->latencyQueued) {
            callbacks->latencyQueued = true;
            // Never recalculate from a GStreamer posting thread: latency queries
            // can wait for streaming locks held by that same thread. The Qt
            // event also runs before the player's next 100 ms bus polling tick.
            const bool queued = QMetaObject::invokeMethod(callbacks->context, [callbacks] {
                ProgramAudioOutput *owner = nullptr;
                {
                    std::lock_guard<std::mutex> lock(callbacks->mutex);
                    callbacks->latencyQueued = false;
                    owner = callbacks->owner;
                }
                // The context and owner are constructed and destroyed on this
                // thread. Detach invalidates the owner before context teardown.
                if (owner) owner->updateLatency();
            }, Qt::QueuedConnection);
            if (!queued) callbacks->latencyQueued = false;
        }
    }
    return callbacks->callback
        ? callbacks->callback(bus, message, callbacks->userData) : GST_BUS_PASS;
}

void ProgramAudioOutput::updateLatency()
{
    latencyUpdatePending_ = true;
    if (shutdownRequested_ || !programOutput_ || !programOutputReady_
        || programDeviceChange_) {
        return;
    }
    latencyUpdatePending_ = false;
    if (!gst_bin_recalculate_latency(GST_BIN(programOutput_))) {
        qWarning() << "Could not update PROGRAM audio latency";
    }
    // VidDeck: cache the configured latency for the status bar so it never
    // queries the pipeline while a device change rebuilds it.
    GstQuery *query = gst_query_new_latency();
    if (gst_element_query(programOutput_, query)) {
        gboolean live = FALSE;
        GstClockTime minimum = 0;
        gst_query_parse_latency(query, &live, &minimum, nullptr);
        if (GST_CLOCK_TIME_IS_VALID(minimum)) latencyMs_.store(qint64(minimum / GST_MSECOND));
    }
    gst_query_unref(query);
}

GstElement *ProgramAudioOutput::itemLevel(int deckIndex) const
{
    return deckIndex >= 0 && deckIndex < static_cast<int>(programItemAudioLevels_.size())
        ? programItemAudioLevels_[deckIndex] : nullptr;
}

void ProgramAudioOutput::requestDevice(const QString &id)
{
    if (shutdownRequested_) {
        return;
    }
    requestedProgramDevice_ = id;
    programDeviceFailed_ = false;
}

void ProgramAudioOutput::requestReopen()
{
    if (shutdownRequested_) {
        return;
    }
    reopenRequested_ = true;
    programDeviceFailed_ = false;
}

void ProgramAudioOutput::reportFailure()
{
    // The audio graph alone failed. Producers/video keep their system clock.
    programOutputReady_ = false;
    programDeviceFailed_ = true;
}

QString ProgramAudioOutput::deviceStatusKey() const
{
    if (programDeviceChange_) {
        return QStringLiteral("settings.output.applying");
    }
    if (programDeviceFailed_) {
        return QStringLiteral("settings.output.failed");
    }
    if (requestedProgramDevice_ != appliedProgramDevice_) {
        return QStringLiteral("settings.output.pending");
    }
    return QStringLiteral("settings.output.applied");
}

bool ProgramAudioOutput::deviceChanging() const
{
    return static_cast<bool>(programDeviceChange_);
}

bool ProgramAudioOutput::deviceOperationPending() const
{
    return programDeviceChange_
        && !programDeviceChange_->done.load(std::memory_order_acquire);
}

void ProgramAudioOutput::updateDevice(bool mayChange)
{
    if (programDeviceChange_) {
        if (!programDeviceChange_->done.load(std::memory_order_acquire)) {
            return;
        }
        // A failed open belongs to this explicit device-setting operation;
        // do not turn its stale bus error into an ON AIR media failure.
        drainBus();
        if (programDeviceChange_->succeeded) {
            appliedProgramDevice_ = programDeviceChange_->id;
        } else {
            programDeviceFailed_ = true;
        }
        programOutputReady_ = programDeviceChange_->outputReady;
        programDeviceChange_.reset();
        if (latencyUpdatePending_) updateLatency();
    }
    // A reopen (the Windows default device changed or was lost) is not
    // deferred to idle: ON AIR audio continues on the new device at once.
    if (shutdownRequested_ || programDeviceFailed_ || !programOutput_
        || (programOutputReady_ && requestedProgramDevice_ == appliedProgramDevice_
            && !reopenRequested_)
        || (!mayChange && !reopenRequested_)) {
        return;
    }
    const bool reopening = reopenRequested_;
    reopenRequested_ = false;
    GstElement *sink = gst_bin_get_by_name(GST_BIN(programOutput_),
                                          "program-audio-output");
    const bool hasDeviceProperty = sink
        && g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "device");
    if (!sink || (!hasDeviceProperty && !requestedProgramDevice_.isEmpty())) {
        if (sink) {
            gst_object_unref(sink);
        }
        programDeviceFailed_ = true;
        return;
    }
    auto change = std::make_shared<DeviceChange>();
    change->id = requestedProgramDevice_;
    programDeviceChange_ = change;
    if (reopening) {
        qInfo().noquote() << "AUDIO_DEVICE reopening the ON AIR audio output on"
                          << (change->id.isEmpty() ? QStringLiteral("the Windows default device")
                                                   : change->id)
                          << "ready=" << programOutputReady_;
    }
    auto *pipeline = GST_ELEMENT(gst_object_ref(programOutput_));
    const auto previous = appliedProgramDevice_.toUtf8();
    const bool restorePrevious = programOutputReady_;
    // Healthy output changes wait for idle. A failed output may recover while
    // independent video/producer graphs continue on the system clock. The worker
    // owns its references and never accesses the player or this object.
    try {
    std::thread([change, pipeline, sink, previous, restorePrevious, hasDeviceProperty] {
        GstState current = GST_STATE_VOID_PENDING;
        const auto stopped = gst_element_set_state(pipeline, GST_STATE_NULL);
        const auto settled = stopped == GST_STATE_CHANGE_FAILURE ? GST_STATE_CHANGE_FAILURE
            : gst_element_get_state(pipeline, &current, nullptr, 2 * GST_SECOND);
        if (settled != GST_STATE_CHANGE_FAILURE && current == GST_STATE_NULL) {
            const auto id = change->id.toUtf8();
            if (hasDeviceProperty) {
                g_object_set(sink, "device", id.isEmpty() ? nullptr : id.constData(), nullptr);
            }
            const auto started = gst_element_set_state(pipeline, GST_STATE_PLAYING);
            current = GST_STATE_VOID_PENDING;
            change->succeeded = started != GST_STATE_CHANGE_FAILURE
                && gst_element_get_state(pipeline, &current, nullptr, 2 * GST_SECOND) != GST_STATE_CHANGE_FAILURE
                && current == GST_STATE_PLAYING;
            change->outputReady = change->succeeded;
            if (!change->succeeded && restorePrevious) {
                if (gst_element_set_state(pipeline, GST_STATE_NULL) != GST_STATE_CHANGE_FAILURE
                    && gst_element_get_state(pipeline, &current, nullptr, 2 * GST_SECOND) != GST_STATE_CHANGE_FAILURE
                    && current == GST_STATE_NULL) {
                    if (hasDeviceProperty) {
                        g_object_set(sink, "device", previous.isEmpty() ? nullptr : previous.constData(), nullptr);
                    }
                    current = GST_STATE_VOID_PENDING;
                    change->outputReady = gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE
                        && gst_element_get_state(pipeline, &current, nullptr, 2 * GST_SECOND) != GST_STATE_CHANGE_FAILURE
                        && current == GST_STATE_PLAYING;
                }
            }
        }
        gst_object_unref(sink);
        gst_object_unref(pipeline);
        change->done.store(true, std::memory_order_release);
    }).detach();
    } catch (const std::system_error &error) {
        gst_object_unref(sink);
        gst_object_unref(pipeline);
        change->outputReady = programOutputReady_;
        change->done.store(true, std::memory_order_release);
        qWarning() << "Could not start program audio device worker:" << error.what();
    }
}

void ProgramAudioOutput::setDeckAudible(int deckIndex, bool audible)
{
    if (deckIndex >= 0 && deckIndex < static_cast<int>(takeVolumes_.size())
        && takeVolumes_[deckIndex]) {
        if (!audible) vtrpon::clearAudioDelay(programOutput_,
            deckIndex == 0 ? "deck-a-item-delay" : "deck-b-item-delay");
        g_object_set(takeVolumes_[deckIndex], "volume", audible ? 1.0 : 0.0,
                     nullptr);
        if (GstElement *mc = gst_bin_get_by_name(GST_BIN(programOutput_),
                deckIndex == 0 ? "deck-a-take-volume-mc" : "deck-b-take-volume-mc")) {
            if (!audible) vtrpon::clearAudioDelay(programOutput_,
                deckIndex == 0 ? "deck-a-item-delay-mc" : "deck-b-item-delay-mc");
            g_object_set(mc, "volume", audible ? 1.0 : 0.0, nullptr);
            gst_object_unref(mc);
        }
    }
}

void ProgramAudioOutput::applyRouting(const vtrpon::AudioRoutingConfig &config)
{
    if (!programOutput_) return;
    const auto setString = [this](const QString &element, const char *property, const QString &value) {
        if (GstElement *e = gst_bin_get_by_name(GST_BIN(programOutput_), element.toUtf8().constData())) {
            g_object_set(e, property, value.toUtf8().constData(), nullptr);
            gst_object_unref(e);
        }
    };
    const auto setUint = [this](const QString &element, const char *property, guint value) {
        if (GstElement *e = gst_bin_get_by_name(GST_BIN(programOutput_), element.toUtf8().constData())) {
            g_object_set(e, property, value, nullptr);
            gst_object_unref(e);
        }
    };
    const QString trims = vtrpon::audioGainsText(vtrpon::trimGains(config.masterTrimTenthsDb));
    const QString mainMatrix = vtrpon::audioMatrixText(vtrpon::effectiveMainMatrix(config));
    for (const char *deck : {"deck-a", "deck-b"}) {
        setString(QString::fromLatin1(deck) + QStringLiteral("-master-trim"), "input-gains", trims);
        setString(QString::fromLatin1(deck) + QStringLiteral("-downmix"), "matrix", mainMatrix);
    }
    setUint(QStringLiteral("program-io-delay"), "delay-ms", guint(config.mainDelayMs));
    // Extra outputs keep their structure until restart; update what matches.
    const QList<vtrpon::AudioIoOutput> enabled = activeExtraOutputs(config);
    for (int index = 0; index < extraOutputs_.size() && index < enabled.size(); ++index) {
        const auto &output = enabled.at(index);
        if (output.deviceId != extraOutputs_.at(index).deviceId
            || output.channels != extraOutputs_.at(index).channels) continue;
        const QString io = QStringLiteral("io-%1").arg(index + 1);
        setUint(io + QStringLiteral("-delay"), "delay-ms", guint(output.delayMs));
        setString(io + QStringLiteral("-deck"), "matrix", vtrpon::audioMatrixText(output.matrices[0]));
        setString(io + QStringLiteral("-mix"), "matrix", vtrpon::audioMatrixText(output.matrices[1]));
    }
    routing_ = config;
}

GstElement *ProgramAudioOutput::busLevel(int deckIndex) const
{
    if (!programOutput_ || deckIndex < 0 || deckIndex > 1) return nullptr;
    // Borrowed reference: the element lives as long as the pipeline.
    GstElement *level = gst_bin_get_by_name(GST_BIN(programOutput_),
        deckIndex == 0 ? "deck-a-bus-level" : "deck-b-bus-level");
    if (level) gst_object_unref(level);
    return level;
}

QStringList ProgramAudioOutput::extraOutputSinkNames() const
{
    QStringList names;
    for (int index = 0; index < extraOutputs_.size(); ++index)
        names << QStringLiteral("io-%1-output").arg(index + 1);
    return names;
}

void ProgramAudioOutput::setMasterDelayFrames(int frames)
{
    vtrpon::setAudioDelayFrames(programOutput_, "program-audio-delay", frames);
    vtrpon::setAudioDelayFrames(programOutput_, "program-mc-delay", frames);
}

void ProgramAudioOutput::setDeckDelayFrames(int deck, int frames)
{
    if (deck < 0 || deck > 1) return;
    vtrpon::setAudioDelayFrames(programOutput_, deck == 0 ? "deck-a-item-delay" : "deck-b-item-delay", frames);
    vtrpon::setAudioDelayFrames(programOutput_, deck == 0 ? "deck-a-item-delay-mc" : "deck-b-item-delay-mc", frames);
}

void ProgramAudioOutput::setMasterVolume(double volume)
{
    masterVolume_ = std::clamp(volume, 0.0, 2.0);
    applyProgramVolume();
}

void ProgramAudioOutput::setMasterClipLimit(bool enabled, double ceilingDb)
{
    clipLimitEnabled_ = enabled;
    clipLimitCeilingDb_ = std::clamp(ceilingDb, -12.0, 0.0);
    if (programAudioLimiter_)
        g_object_set(programAudioLimiter_, "enabled", clipLimitEnabled_,
                     "ceiling", clipLimitCeilingDb_, nullptr);
}

double ProgramAudioOutput::masterClipLimitReductionDb() const
{
    if (!programAudioLimiter_) return 0.0;
    gdouble reduction = 0.0;
    g_object_get(programAudioLimiter_, "gain-reduction", &reduction, nullptr);
    return reduction;
}

void ProgramAudioOutput::setMasterMuted(bool muted)
{
    masterMuted_ = muted;
    applyProgramVolume();
}

void ProgramAudioOutput::setFtbCoverage(double coverage)
{
    ftbCoverage_ = qBound(0.0, coverage, 1.0);
    applyProgramVolume();
}

void ProgramAudioOutput::applyProgramVolume()
{
    if (programAudioVolume_) {
        const gdouble ftbGain = 1.0 - ftbCoverage_;
        const gdouble muteGain = masterMuted_ ? 0.0 : 1.0;
        g_object_set(programAudioVolume_, "volume",
                     masterVolume_ * ftbGain * muteGain, nullptr);
        // Multichannel outputs follow the same master volume / FTB / mute.
        if (GstElement *e = gst_bin_get_by_name(GST_BIN(programOutput_), "program-mc-volume")) {
            g_object_set(e, "volume", masterVolume_ * ftbGain * muteGain, nullptr);
            gst_object_unref(e);
        }
    }
}

void ProgramAudioOutput::drainBus()
{
    if (!programBus_) {
        return;
    }
    while (GstMessage *message = gst_bus_pop(programBus_)) {
        gst_message_unref(message);
    }
}

void ProgramAudioOutput::detachCallbacks()
{
    if (busCallbacks_) {
        // Serialize context invalidation with the posting thread's invokeMethod.
        // GStreamer retains the shared callback data for any in-flight handler.
        std::lock_guard<std::mutex> lock(busCallbacks_->mutex);
        busCallbacks_->context = nullptr;
        busCallbacks_->owner = nullptr;
    }
    if (programBus_) {
        gst_bus_set_sync_handler(programBus_, nullptr, nullptr, nullptr);
    }
}

bool ProgramAudioOutput::stop()
{
    shutdownRequested_ = true;
    detachCallbacks();
    if (shutdownConfirmed_) {
        return true;
    }
    if (deviceOperationPending()) {
        return false;
    }
    if (!programOutput_) {
        shutdownConfirmed_ = true;
        return true;
    }
    if (gst_element_set_state(programOutput_, GST_STATE_NULL)
        == GST_STATE_CHANGE_FAILURE) {
        qWarning() << "program output" << "rejected GST_STATE_NULL";
        return false;
    }
    GstState current = GST_STATE_VOID_PENDING;
    GstState pending = GST_STATE_VOID_PENDING;
    const GstStateChangeReturn result = gst_element_get_state(
        programOutput_, &current, &pending, kShutdownStateTimeout);
    if (result == GST_STATE_CHANGE_FAILURE || current != GST_STATE_NULL) {
        qWarning() << "program output" << "did not reach GST_STATE_NULL; current="
                   << gst_element_state_get_name(current) << "pending="
                   << gst_element_state_get_name(pending);
        return false;
    }
    shutdownConfirmed_ = true;
    return true;
}
