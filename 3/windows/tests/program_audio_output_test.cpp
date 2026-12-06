#include "audio_channel_map.h"
#include "program_audio_output.h"
#include "program_audio_device_follower.h"
#include "audio_delay_pcm_checks.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <gst/gst.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <mutex>

namespace {
bool require(bool condition, const char *message)
{
    if (!condition) std::cerr << "FAIL: " << message << '\n';
    return condition;
}

void pump(int milliseconds)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < milliseconds) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
}

// Observe actual PCM after the PROGRAM master stage. The sink is always a
// fakesink, so this test never opens the user's audio device.
class PcmMeasurement {
public:
    explicit PcmMeasurement(GstElement *level)
        : pad_(level ? gst_element_get_static_pad(level, "src") : nullptr)
    {
        if (pad_) probe_ = gst_pad_add_probe(pad_, GST_PAD_PROBE_TYPE_BUFFER,
                                           &PcmMeasurement::capture, this, nullptr);
    }
    ~PcmMeasurement()
    {
        if (pad_) {
            if (probe_) gst_pad_remove_probe(pad_, probe_);
            gst_object_unref(pad_);
        }
    }
    bool available() const { return pad_ && probe_; }

    bool expectRms(double expected, const char *message, double tolerance = -1.0)
    {
        // Let already queued buffers leave the master stage before measuring
        // the next control setting.
        pump(100);
        {
            std::lock_guard lock(mutex_);
            sumSquares_ = 0;
            samples_ = 0;
            invalidFormat_ = false;
        }
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 1500) {
            {
                std::lock_guard lock(mutex_);
                if (samples_ >= 14400 || invalidFormat_) break;
            }
            pump(5);
        }
        std::lock_guard lock(mutex_);
        const double rms = samples_ ? std::sqrt(sumSquares_ / samples_) : -1.0;
        std::cout << message << ": rms=" << rms << " expected=" << expected
                  << " samples=" << samples_ << '\n';
        if (tolerance < 0.0) tolerance = expected == 0 ? 0.0001 : 0.006 + expected * 0.05;
        return require(!invalidFormat_ && samples_ >= 14400
                           && std::abs(rms - expected) <= tolerance, message);
    }

private:
    static GstPadProbeReturn capture(GstPad *pad, GstPadProbeInfo *info, gpointer data)
    {
        auto *self = static_cast<PcmMeasurement *>(data);
        GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
        GstCaps *caps = gst_pad_get_current_caps(pad);
        const GstStructure *structure = caps ? gst_caps_get_structure(caps, 0) : nullptr;
        const char *format = structure ? gst_structure_get_string(structure, "format") : nullptr;
        const bool supported = format && std::strcmp(format, "F32LE") == 0;
        if (caps) gst_caps_unref(caps);
        if (!supported) {
            std::lock_guard lock(self->mutex_);
            self->invalidFormat_ = true;
            return GST_PAD_PROBE_OK;
        }
        GstMapInfo map{};
        if (buffer && gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            double squares = 0;
            const auto samples = map.size / sizeof(float);
            for (gsize index = 0; index < samples; ++index) {
                float sample;
                std::memcpy(&sample, map.data + index * sizeof(float), sizeof(float));
                squares += static_cast<double>(sample) * sample;
            }
            gst_buffer_unmap(buffer, &map);
            std::lock_guard lock(self->mutex_);
            self->sumSquares_ += squares;
            self->samples_ += samples;
        }
        return GST_PAD_PROBE_OK;
    }

    GstPad *pad_ = nullptr;
    gulong probe_ = 0;
    std::mutex mutex_;
    double sumSquares_ = 0;
    gsize samples_ = 0;
    bool invalidFormat_ = false;
};

class ToneInputs {
public:
    bool start()
    {
        // Different frequencies distinguish independent A/B inputs while
        // allowing their mixed RMS to be checked without depending on phase.
        GError *error = nullptr;
        // Deck B sends the 16 ch bus like a real deck (VidDeck multichannel).
        if (!vtrpon::registerAudioChannelMap()) return false;
        pipeline_ = gst_parse_launch(
            "audiotestsrc name=eq-test-tone is-live=true wave=sine freq=400 volume=0.2 samplesperbuffer=480 ! "
            "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
            "vtrponaudiosink channel=deck-a-audio sync=true async=false "
            "audiotestsrc is-live=true wave=sine freq=800 volume=0.4 samplesperbuffer=480 ! "
            "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
            "vtrponchannelmap pad-mode=true out-channels=16 ! "
            "vtrponaudiosink channel=deck-b-audio sync=true async=false", &error);
        if (error) {
            std::cerr << "Tone pipeline: " << error->message << '\n';
            g_error_free(error);
            return false;
        }
        return pipeline_ && gst_element_set_state(pipeline_, GST_STATE_PLAYING)
            != GST_STATE_CHANGE_FAILURE;
    }
    void setDeckAFrequency(double frequency)
    {
        GstElement *tone = gst_bin_get_by_name(GST_BIN(pipeline_), "eq-test-tone");
        g_object_set(tone, "freq", frequency, nullptr);
        gst_object_unref(tone);
    }
    ~ToneInputs()
    {
        if (pipeline_) {
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            gst_element_get_state(pipeline_, nullptr, nullptr, 2 * GST_SECOND);
            gst_object_unref(pipeline_);
        }
    }

private:
    GstElement *pipeline_ = nullptr;
};

bool awaitDevice(ProgramAudioOutput &output)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (output.deviceChanging() && elapsed.elapsed() < 5000) {
        pump(5);
        output.updateDevice(true);
    }
    return require(!output.deviceChanging() && output.ready(),
                   "asynchronous output open reaches ready");
}

// VidDeck 1.23.1: what wasapi2sink posts when the endpoint disappears
// (HDMI unplugged). Popped like the player's PROGRAM bus poll does.
QString simulateDeviceInvalidated(ProgramAudioOutput &output)
{
    GstElement *sink = gst_bin_get_by_name(GST_BIN(output.pipeline()), "program-audio-output");
    if (!sink) return {};
    GError *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_WRITE,
                                        "Failed to write to device");
    gst_element_post_message(sink, gst_message_new_error(GST_OBJECT(sink), error,
        "AUDCLNT_E_DEVICE_INVALIDATED, hr: 0x88890004"));
    g_error_free(error);
    gst_object_unref(sink);
    QString detail;
    if (GstMessage *message = gst_bus_pop_filtered(output.bus(), GST_MESSAGE_ERROR)) {
        GError *posted = nullptr;
        gst_message_parse_error(message, &posted, nullptr);
        detail = QString::fromUtf8(posted ? posted->message : "");
        g_clear_error(&posted);
        gst_message_unref(message);
        output.reportFailure();
    }
    return detail;
}

struct FollowerProbe {
    int reopens = 0;
    QList<bool> restarts;
    QStringList switched;
    void reset() { reopens = 0; restarts.clear(); switched.clear(); }
};

bool checkDefaultDeviceFollow(ProgramAudioOutput &output, PcmMeasurement &pcm, double rms)
{
    bool ok = true;
    const QList<AudioOutputDevice> before{{QStringLiteral("{HDMI}"), QStringLiteral("HDMI Monitor")},
                                          {QStringLiteral("{SPK}"), QStringLiteral("Speakers")}};
    const QList<AudioOutputDevice> unplugged{{QStringLiteral("{SPK}"), QStringLiteral("Speakers")}};
    ProgramAudioDeviceFollower follower;
    FollowerProbe probe;
    QObject::connect(&follower, &ProgramAudioDeviceFollower::reopenRequested, [&] {
        ++probe.reopens;
        output.requestReopen();
    });
    QObject::connect(&follower, &ProgramAudioDeviceFollower::restartRecommended,
                     [&](bool followed) { probe.restarts << followed; });
    QObject::connect(&follower, &ProgramAudioDeviceFollower::switchedToDefault,
                     [&](const QString &name, bool) { probe.switched << name; });
    const ProgramAudioDeviceFollower::Context followDefault{{}, true};
    const ProgramAudioDeviceFollower::Context followOff{{}, false};
    const ProgramAudioDeviceFollower::Context selected{QStringLiteral("{HDMI}"), true};
    ok &= require(!follower.devicesRefreshed(before, QStringLiteral("{HDMI}"), followDefault)
                      && probe.reopens == 0 && probe.restarts.isEmpty(),
                  "an enumeration without a device event changes nothing");

    // 1. Follow ON, System Default: the sink is rebuilt on the new default.
    QString detail = simulateDeviceInvalidated(output);
    ok &= require(!detail.isEmpty() && !output.ready()
                      && output.deviceStatusKey() == QStringLiteral("settings.output.failed"),
                  "a WASAPI device-invalidated error fails the PROGRAM audio output");
    follower.deviceLost(detail, output.appliedDevice(), followDefault);
    output.updateDevice(true);
    ok &= require(!output.deviceChanging(), "a failed output waits for the device enumeration");
    ok &= require(follower.devicesRefreshed(unplugged, QStringLiteral("{SPK}"), followDefault),
                  "the loss is handled by following the new default device");
    ok &= require(probe.reopens == 1 && probe.restarts == QList<bool>{true}
                      && probe.switched == QStringList{QStringLiteral("Speakers")},
                  "follow ON reopens once, names the new device and recommends a restart");
    ok &= require(output.reopenPending(), "the PROGRAM output has a reopen pending");
    output.updateDevice(false); // ON AIR: not idle, the reopen is not deferred
    ok &= require(output.deviceChanging(), "the reopen starts while ON AIR is busy");
    ok &= awaitDevice(output);
    ok &= require(output.appliedDevice().isEmpty()
                      && output.deviceStatusKey() == QStringLiteral("settings.output.applied"),
                  "the sink is rebuilt on the Windows default device");
    ok &= pcm.expectRms(rms, "ON AIR audio continues after the default device changed");

    // 2. Follow OFF: no reopen, restart banner for a disconnected device.
    probe.reset();
    follower.devicesRefreshed(before, QStringLiteral("{HDMI}"), followOff);
    detail = simulateDeviceInvalidated(output);
    follower.deviceLost(detail, output.appliedDevice(), followOff);
    ok &= require(!follower.devicesRefreshed(unplugged, QStringLiteral("{SPK}"), followOff),
                  "follow OFF leaves the loss to the unavailable notice");
    output.updateDevice(true);
    ok &= require(probe.reopens == 0 && probe.restarts == QList<bool>{false}
                      && probe.switched.isEmpty() && !output.deviceChanging() && !output.ready(),
                  "follow OFF does not move ON AIR audio; a restart is still offered");
    follower.defaultDeviceChanged(QStringLiteral("{SPK}"), followOff);
    ok &= require(probe.reopens == 0, "follow OFF ignores a default device change");

    // 3. A selected device is never replaced by the default device.
    probe.reset();
    follower.devicesRefreshed(before, QStringLiteral("{HDMI}"), selected);
    follower.deviceLost(detail, QStringLiteral("{HDMI}"), selected);
    ok &= require(!follower.devicesRefreshed(unplugged, QStringLiteral("{SPK}"), selected)
                      && probe.reopens == 0 && probe.restarts == QList<bool>{false},
                  "a selected device is not switched to the default device");
    follower.defaultDeviceChanged(QStringLiteral("{SPK}"), selected);
    ok &= require(probe.reopens == 0, "a selected device ignores default device changes");
    output.requestDevice({}); // recover for the next case
    output.updateDevice(true);
    ok &= awaitDevice(output);

    // 4. The Windows default changed (IMMNotificationClient) while healthy:
    //    reopen at once; old device removed -> restart banner.
    probe.reset();
    follower.devicesRefreshed(before, QStringLiteral("{HDMI}"), followDefault);
    follower.defaultDeviceChanged(QStringLiteral("{SPK}"), followDefault);
    ok &= require(probe.reopens == 1 && output.reopenPending(),
                  "a default device change reopens without waiting for an error");
    output.updateDevice(false);
    ok &= require(output.deviceChanging(), "a healthy ON AIR output is reopened at once");
    ok &= awaitDevice(output);
    ok &= require(!follower.devicesRefreshed(before, QStringLiteral("{HDMI}"), followDefault)
                      && follower.pending() && probe.switched.isEmpty(),
                  "an enumeration from before the change waits for a fresh one");
    ok &= require(follower.devicesRefreshed(unplugged, QStringLiteral("{SPK}"), followDefault)
                      && probe.reopens == 1 && probe.restarts == QList<bool>{true}
                      && probe.switched == QStringList{QStringLiteral("Speakers")},
                  "the removed default device is reported once with a restart banner");
    ok &= pcm.expectRms(rms, "ON AIR audio continues after the notification reopen");

    // 5. A deliberate default change (old device still there): no banner.
    probe.reset();
    const QList<AudioOutputDevice> withUsb{{QStringLiteral("{SPK}"), QStringLiteral("Speakers")},
                                           {QStringLiteral("{USB}"), QStringLiteral("USB Audio")}};
    follower.devicesRefreshed(withUsb, QStringLiteral("{SPK}"), followDefault);
    follower.defaultDeviceChanged(QStringLiteral("{USB}"), followDefault);
    output.updateDevice(false);
    ok &= awaitDevice(output);
    ok &= require(follower.devicesRefreshed(withUsb, QStringLiteral("{USB}"), followDefault)
                      && probe.restarts.isEmpty()
                      && probe.switched == QStringList{QStringLiteral("USB Audio")},
                  "a deliberate default change moves audio without a restart banner");

    // 6. The new default fails again right after an error reopen: no loop.
    probe.reset();
    follower.deviceLost(simulateDeviceInvalidated(output), {}, followDefault);
    ok &= require(follower.devicesRefreshed(withUsb, QStringLiteral("{USB}"), followDefault)
                      && probe.reopens == 1, "an error on the default device reopens it");
    output.updateDevice(false);
    ok &= awaitDevice(output);
    follower.deviceLost(simulateDeviceInvalidated(output), {}, followDefault);
    ok &= require(!follower.devicesRefreshed(withUsb, QStringLiteral("{USB}"), followDefault)
                      && probe.reopens == 1 && !probe.restarts.isEmpty() && !probe.restarts.last(),
                  "a device that fails again at once is not reopened in a loop");
    output.requestDevice({});
    output.updateDevice(true);
    ok &= awaitDevice(output);
    return ok;
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    gst_init(nullptr, nullptr);
    if (!checkAudioDelayPcm()) return 1;
    ProgramAudioOutput output;
    if (!require(output.initialize(nullptr, nullptr, {}, "fakesink"),
                 "PROGRAM output initializes with no physical audio sink")) return 1;
    if (!require(!output.ready(), "initialization does not open the output")) return 1;
    output.updateDevice(false);
    if (!require(!output.deviceChanging() && !output.ready(),
                 "caller idle policy defers output startup")) return 1;
    output.updateDevice(true);
    if (!require(output.deviceChanging(), "opening blocks starts until the result is polled")
        || !awaitDevice(output)) return 1;
    bool ok = require(output.deviceStatusKey() == QStringLiteral("settings.output.applied"),
                      "successful opening reports the applied state");

    ToneInputs tones;
    if (!require(tones.start(), "two independent timestamped audio inputs start")) return 1;
    {
        PcmMeasurement pcm(output.masterLevel());
        if (!require(pcm.available(), "master-stage PCM observation is attached")) return 1;
        pump(350);
        constexpr double rootTwo = 1.4142135623730951;
        ok &= pcm.expectRms(0.0, "both deck take gates start silent");

        output.setDeckAudible(0, true);
        ok &= pcm.expectRms(0.2 / rootTwo, "deck A reaches PROGRAM while deck B remains in CUE");
        // VidDeck audio clip limit, after the master fader (+6 dB here).
        tones.setDeckAFrequency(400.0);
        output.setMasterVolume(2.0);
        output.setMasterClipLimit(false, -12.0);
        ok &= pcm.expectRms(0.4 / rootTwo, "clip limit OFF passes the +6 dB master", 0.01);
        output.setMasterClipLimit(true, -12.0);
        const double ceiling = std::pow(10.0, -12.0 / 20.0);
        ok &= pcm.expectRms(ceiling / rootTwo, "clip limit holds peaks at the -12 dBFS ceiling", 0.02);
        ok &= require(output.masterClipLimitReductionDb() > 3.0,
                      "clip limit reports its gain reduction");
        output.setMasterClipLimit(true, -1.0);
        output.setMasterVolume(1.0);
        pump(1000); // the 150 ms release recovers fully
        ok &= pcm.expectRms(0.2 / rootTwo, "clip limit is transparent below the ceiling", 0.008);
        output.setMasterMuted(true);
        ok &= pcm.expectRms(0.0, "MASTER mute silences the limited master");
        output.setMasterMuted(false);
        ok &= pcm.expectRms(0.2 / rootTwo, "unmute restores nominal PCM", 0.008);
        tones.setDeckAFrequency(400.0);
        output.setDeckAudible(0, false);
        ok &= pcm.expectRms(0.0, "closing the ITEM take gate silences PROGRAM");
        output.setDeckAudible(0, true);
        ok &= pcm.expectRms(0.2 / rootTwo, "next flat ITEM restores nominal PCM");
        output.setDeckAudible(0, false);
        output.setDeckAudible(1, true);
        ok &= pcm.expectRms(0.4 / rootTwo, "TAKE selects deck B and closes deck A");
        output.setDeckAudible(1, false);
        ok &= pcm.expectRms(0.0, "closing both take gates returns PROGRAM to silence");

        output.setDeckAudible(0, true);
        const double mixedRms = 0.2 / rootTwo;
        ok &= pcm.expectRms(mixedRms, "deck A reaches PROGRAM again");
        output.setMasterVolume(0.5);
        ok &= pcm.expectRms(mixedRms * 0.5, "MASTER scales PROGRAM");
        output.setFtbCoverage(0.5);
        ok &= pcm.expectRms(mixedRms * 0.25, "FTB multiplies MASTER for the complete mix");
        output.setMasterMuted(true);
        ok &= pcm.expectRms(0.0, "MASTER mute silences PROGRAM");
        output.setMasterMuted(false);
        ok &= pcm.expectRms(mixedRms * 0.25, "unmute preserves MASTER and FTB levels");
        output.setFtbCoverage(1.0);
        ok &= pcm.expectRms(0.0, "full FTB silences the complete mix");
        output.setFtbCoverage(0.0);
        output.setMasterVolume(1.0);

        // The fake sink has no device property. This exercises a rejected
        // explicit selection without probing any real endpoint or changing
        // persisted user settings.
        output.requestDevice(QStringLiteral("program-audio-test-unsupported-device"));
        output.updateDevice(false);
        ok &= require(!output.deviceChanging() && output.ready()
                          && output.deviceStatusKey() == QStringLiteral("settings.output.pending"),
                      "busy PROGRAM leaves a requested device pending");
        ok &= pcm.expectRms(mixedRms, "a deferred device request preserves the current output");
        output.updateDevice(true);
        ok &= require(!output.deviceChanging() && output.ready() && output.appliedDevice().isEmpty()
                          && output.deviceStatusKey() == QStringLiteral("settings.output.failed"),
                      "unsupported device selection fails without replacing the applied device");
        ok &= pcm.expectRms(mixedRms, "a rejected device request preserves current PROGRAM audio");
        output.requestDevice({});
        output.updateDevice(true);
        ok &= require(output.ready()
                          && output.deviceStatusKey() == QStringLiteral("settings.output.applied"),
                      "requesting the applied device clears a previous failure");
        ok &= awaitDevice(output);
        ok &= checkDefaultDeviceFollow(output, pcm, mixedRms);

        // Keep the probe's callback context alive until streaming has stopped;
        // removing the probe alone is not our shutdown confirmation boundary.
        output.detachCallbacks();
        ok &= require(output.stop(), "PROGRAM output confirms shutdown before releasing its PCM observer");
    }
    output.detachCallbacks();
    ok &= require(output.stop(), "PROGRAM output shutdown remains idempotent");
    std::cout << "PROGRAM audio output contract: " << (ok ? "PASS" : "FAIL") << '\n';
    return ok ? 0 : 1;
}
