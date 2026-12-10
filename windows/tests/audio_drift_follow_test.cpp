// VidDeck 1.36.0: vtrpondriftfollow keeps the sound on the PC clock when the
// audio device's word clock runs fast or slow, without 20 ms jumps.
//
// 1. Placement: with a fixed rate change and no sink, a tick that enters at
//    content time t leaves at t + offset-ms (the output timestamps carry
//    exactly the offset the resampler has applied).
// 2. A drifting device: a test audio sink plays 600 ppm fast or slow against
//    the PC clock. The time each 1 s tick is actually played must stay put
//    (no slow drift, no jumps), and the follower must not set an offset at
//    once. Set VIDDECK_TEST_WITHOUT_FOLLOW=1 to see the sink's own 20 ms
//    correction instead (that run fails).
#include "audio_drift_follow.h"

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/audio/audio.h>
#include <gst/audio/gstaudiosink.h>

#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace {

bool require(bool condition, const char *message)
{
    if (!condition) std::cerr << "FAIL: " << message << '\n';
    return condition;
}

constexpr int kRate = 48000;
constexpr int kChannels = 2;

// ---- A test audio device that plays at rate * ratio on the PC clock ----

struct TestDevice {
    GstAudioSink parent;
    double ratio;
    GstClock *clock;
    GstClockTime start;
    std::atomic<guint64> *accepted;
    int bpf;
    int silent;
    std::mutex *mutex;
    std::vector<double> *ticks;  // play time of each tick onset, seconds on the PC clock
};
struct TestDeviceClass { GstAudioSinkClass parent; };
G_DEFINE_TYPE(TestDevice, test_device, GST_TYPE_AUDIO_SINK)

gboolean deviceOpen(GstAudioSink *) { return TRUE; }
gboolean deviceClose(GstAudioSink *) { return TRUE; }
gboolean devicePrepare(GstAudioSink *sink, GstAudioRingBufferSpec *spec)
{
    auto *device = reinterpret_cast<TestDevice *>(sink);
    device->bpf = GST_AUDIO_INFO_BPF(&spec->info);
    device->start = GST_CLOCK_TIME_NONE;
    device->accepted->store(0);
    device->silent = 0;
    return TRUE;
}
gboolean deviceUnprepare(GstAudioSink *) { return TRUE; }
// Frames handed over but not yet played: like a WASAPI device, the sink's
// clock (frames done minus this delay) then follows the device smoothly.
double playedFrames(TestDevice *device)
{
    if (!GST_CLOCK_TIME_IS_VALID(device->start)) return 0.0;
    const double elapsed = double(gst_clock_get_time(device->clock) - device->start) / GST_SECOND;
    return elapsed * kRate * device->ratio;
}
guint deviceDelay(GstAudioSink *sink)
{
    auto *device = reinterpret_cast<TestDevice *>(sink);
    const double queued = double(device->accepted->load()) - playedFrames(device);
    return queued > 0.0 ? guint(queued) : 0;
}
void deviceReset(GstAudioSink *) {}

gint deviceWrite(GstAudioSink *sink, gpointer data, guint length)
{
    auto *device = reinterpret_cast<TestDevice *>(sink);
    const guint frames = length / guint(device->bpf);
    if (!GST_CLOCK_TIME_IS_VALID(device->start)) device->start = gst_clock_get_time(device->clock);
    const double frameSeconds = 1.0 / (kRate * device->ratio);
    const double start = double(device->start) / GST_SECOND;
    const guint64 first = device->accepted->load();
    const auto *samples = static_cast<const float *>(data);
    for (guint i = 0; i < frames; ++i) {
        const float value = std::abs(samples[i * kChannels]);
        if (value > 0.05F && device->silent > kRate / 100) {
            std::lock_guard lock(*device->mutex);
            device->ticks->push_back(start + double(first + i) * frameSeconds);
        }
        device->silent = value > 0.05F ? 0 : device->silent + 1;
    }
    // Block like a device with room for one more segment: until the
    // previous one has been played, then take this one.
    for (;;) {
        const double queued = double(first) - playedFrames(device);
        if (queued <= 0.0) break;
        g_usleep(std::max<gulong>(gulong(queued * frameSeconds * 1e6 / 2), 200));
    }
    device->accepted->store(first + frames);
    return gint(length);
}

void test_device_class_init(TestDeviceClass *klass)
{
    auto *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_set_static_metadata(element, "Test device", "Sink/Audio", "Plays at a set rate", "VidDeck");
    GstCaps *caps = gst_caps_from_string("audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    gst_element_class_add_pad_template(element, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
    auto *audio = GST_AUDIO_SINK_CLASS(klass);
    audio->open = deviceOpen;
    audio->close = deviceClose;
    audio->prepare = devicePrepare;
    audio->unprepare = deviceUnprepare;
    audio->write = deviceWrite;
    audio->delay = deviceDelay;
    audio->reset = deviceReset;
}
void test_device_init(TestDevice *) {}

// ---- 1. placement with a fixed rate change ----

bool tickPlacement(double ppm)
{
    const gchar *text =
        "audiotestsrc wave=ticks freq=1000 volume=0.8 samplesperbuffer=480 num-buffers=1100 ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        "vtrpondriftfollow name=follow ! appsink name=out sync=false";
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(text, &error);
    if (error) { std::cerr << error->message << '\n'; g_error_free(error); return false; }
    GstElement *follow = gst_bin_get_by_name(GST_BIN(pipeline), "follow");
    g_object_set(follow, "test-ppm", ppm, nullptr);
    GstElement *out = gst_bin_get_by_name(GST_BIN(pipeline), "out");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    std::vector<double> onsets;
    int silent = kRate;
    while (GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(out))) {
        GstBuffer *buffer = gst_sample_get_buffer(sample);
        GstMapInfo map{};
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            const auto *samples = reinterpret_cast<const float *>(map.data);
            const gsize frames = map.size / (sizeof(float) * kChannels);
            const double start = double(GST_BUFFER_PTS(buffer)) / GST_SECOND;
            for (gsize i = 0; i < frames; ++i) {
                const float value = std::abs(samples[i * kChannels]);
                if (value > 0.05F && silent > kRate / 100) onsets.push_back(start + double(i) / kRate);
                silent = value > 0.05F ? 0 : silent + 1;
            }
            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(out);
    gst_object_unref(follow);
    gst_object_unref(pipeline);

    bool ok = require(onsets.size() >= 10, "ticks come out of the follower");
    double worst = 0.0;
    for (size_t n = 1; n < onsets.size(); ++n) {
        // The first tick starts at content 0; tick n at n s. With a fixed
        // rate change r the offset grows as r * t.
        const double expected = double(n) + double(n) * ppm * 1e-6;
        worst = std::max(worst, std::abs(onsets[n] - expected - (onsets[0])));
    }
    std::cout << "placement at " << ppm << " ppm: worst " << worst * 1e6 << " us\n";
    ok = require(worst < 60e-6, "each tick leaves at its content time plus the applied offset") && ok;
    return ok;
}

// ---- 1b. a GAP from the past (a source becoming active after an idle) ----

// A live audiomixer sends one GAP buffer from the segment start to now when a
// source starts after a long idle. The follower must not take it as a jump
// back in time (1.36.0 before the fix: the input timeline went negative and
// the sink was told to resync right at the start of the clip).
bool staleGap()
{
    const gchar *text =
        "appsrc name=in format=time is-live=false "
        "caps=audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        "vtrpondriftfollow name=follow ! appsink name=out sync=false";
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(text, &error);
    if (error) { std::cerr << error->message << std::endl; g_error_free(error); return false; }
    GstElement *in = gst_bin_get_by_name(GST_BIN(pipeline), "in");
    GstElement *follow = gst_bin_get_by_name(GST_BIN(pipeline), "follow");
    GstElement *out = gst_bin_get_by_name(GST_BIN(pipeline), "out");
    g_object_set(follow, "test-ppm", 0.0, nullptr);
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    constexpr GstClockTime block = 10 * GST_MSECOND;
    const gsize bytes = gsize(kRate / 100) * kChannels * sizeof(float);
    auto push = [&](GstClockTime pts, GstClockTime duration, bool gap) {
        GstBuffer *buffer = gst_buffer_new_allocate(nullptr, bytes, nullptr);
        gst_buffer_memset(buffer, 0, 0, bytes);
        GST_BUFFER_PTS(buffer) = pts;
        GST_BUFFER_DURATION(buffer) = duration;
        if (gap) GST_BUFFER_FLAG_SET(buffer, GST_BUFFER_FLAG_GAP);
        gst_app_src_push_buffer(GST_APP_SRC(in), buffer);
    };
    GstClockTime pts = 0;
    for (int i = 0; i < 100; ++i, pts += block) push(pts, block, true);
    push(0, pts + block, true);       // from the segment start to the next block
    pts += block;
    push(0, pts / 2, true);           // wholly in the past
    for (int i = 0; i < 100; ++i, pts += block) push(pts, block, false);
    gst_app_src_end_of_stream(GST_APP_SRC(in));

    bool ok = true;
    GstClockTime next = GST_CLOCK_TIME_NONE;
    int buffers = 0, disconts = 0;
    double worstStep = 0.0;
    while (GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(out))) {
        GstBuffer *buffer = gst_sample_get_buffer(sample);
        if (buffers > 0 && GST_BUFFER_IS_DISCONT(buffer)) ++disconts;
        if (GST_CLOCK_TIME_IS_VALID(next))
            worstStep = std::max(worstStep, std::abs(double(GST_BUFFER_PTS(buffer)) - double(next)) / GST_SECOND);
        next = GST_BUFFER_PTS(buffer) + GST_BUFFER_DURATION(buffer);
        ++buffers;
        gst_sample_unref(sample);
    }
    guint jumps = 0;
    g_object_get(follow, "jumps", &jumps, nullptr);
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(out);
    gst_object_unref(follow);
    gst_object_unref(in);
    gst_object_unref(pipeline);
    std::cout << "stale gap: " << buffers << " buffers, " << disconts << " discont, worst step "
              << worstStep * 1e3 << " ms, jumps " << jumps << std::endl;
    ok = require(buffers >= 190, "the stream continues") && ok;
    ok = require(disconts == 0, "a GAP from the past does not resync the sink") && ok;
    ok = require(worstStep < 0.001, "the output timeline stays continuous") && ok;
    ok = require(jumps == 0, "no offset is set at once") && ok;
    return ok;
}

// ---- 1c. the rate change moving every buffer (a clean sine stays clean) ----

// VidDeck 1.36.3: in the field the applied rate hovered around 0 ppm and
// crossed a 0.2 ppm step back and forth. Every crossing updates the
// resampler; the sound must not click when it does.
bool rateWobble(double low, double high)
{
    const gchar *text =
        "audiotestsrc wave=sine freq=997 volume=0.8 samplesperbuffer=480 num-buffers=2000 ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        "vtrpondriftfollow name=follow ! appsink name=out sync=false";
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(text, &error);
    if (error) { std::cerr << error->message << std::endl; g_error_free(error); return false; }
    GstElement *follow = gst_bin_get_by_name(GST_BIN(pipeline), "follow");
    g_object_set(follow, "test-ppm", low, nullptr);
    GstPad *pad = gst_element_get_static_pad(follow, "sink");
    struct Wobble { GstElement *follow; double low, high; guint64 n = 0; } wobble{follow, low, high};
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, [](GstPad *, GstPadProbeInfo *, gpointer data) {
        auto *w = static_cast<Wobble *>(data);
        g_object_set(w->follow, "test-ppm", (w->n++ % 2) ? w->high : w->low, nullptr);
        return GST_PAD_PROBE_OK;
    }, &wobble, nullptr);
    gst_object_unref(pad);
    GstElement *out = gst_bin_get_by_name(GST_BIN(pipeline), "out");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    // A 997 Hz sine at 0.8: |second difference| <= 0.8 * (2 pi 997 / 48000)^2 = 0.0136.
    double previous[2] = {0.0, 0.0};
    guint64 frames = 0, clicks = 0;
    double worst = 0.0;
    while (GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(out))) {
        GstBuffer *buffer = gst_sample_get_buffer(sample);
        GstMapInfo map{};
        if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
            const auto *samples = reinterpret_cast<const float *>(map.data);
            const gsize count = map.size / (sizeof(float) * kChannels);
            for (gsize i = 0; i < count; ++i, ++frames) {
                const double value = samples[i * kChannels];
                if (frames >= 2000) {  // past the filter start
                    const double d2 = std::abs(value - 2.0 * previous[1] + previous[0]);
                    worst = std::max(worst, d2);
                    if (d2 > 0.02) ++clicks;
                }
                previous[0] = previous[1];
                previous[1] = value;
            }
            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(out);
    gst_object_unref(follow);
    gst_object_unref(pipeline);
    std::cout << "rate wobble " << low << " / " << high << " ppm: " << frames << " frames, worst step "
              << worst << ", clicks " << clicks << std::endl;
    return require(clicks == 0, "a rate change every buffer does not click");
}

// ---- 2. a drifting device ----

struct DriftRun {
    double ratio = 1.0;
    std::mutex mutex;
    std::vector<double> ticks;
    std::atomic<guint64> accepted{0};
    double ppm = 0.0;
    double errorMs = 0.0;
    guint jumps = 0;
    bool active = false;
    bool started = false;
};

void runDrift(DriftRun &run, double seconds, bool withFollow)
{
    GstElement *pipeline = gst_pipeline_new(nullptr);
    GstClock *clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(pipeline), clock);
    GstElement *source = gst_element_factory_make("audiotestsrc", nullptr);
    g_object_set(source, "is-live", TRUE, "wave", 8 /* ticks */, "freq", 1000.0, "volume", 0.8,
                 "samplesperbuffer", 480, nullptr);
    GstElement *filter = gst_element_factory_make("capsfilter", nullptr);
    GstCaps *caps = gst_caps_from_string("audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    g_object_set(filter, "caps", caps, nullptr);
    gst_caps_unref(caps);
    GstElement *follow = gst_element_factory_make(withFollow ? "vtrpondriftfollow" : "identity", "follow");
    // The test device reports its clock smoothly, so a fast loop is used
    // to keep the test short (real devices: the slow default).
    if (withFollow) g_object_set(follow, "response", 2.0, nullptr);
    GstElement *device = GST_ELEMENT(g_object_new(test_device_get_type(), nullptr));
    auto *test = reinterpret_cast<TestDevice *>(device);
    test->ratio = run.ratio;
    test->clock = clock;
    test->mutex = &run.mutex;
    test->ticks = &run.ticks;
    test->accepted = &run.accepted;
    gst_bin_add_many(GST_BIN(pipeline), source, filter, follow, device, nullptr);
    run.started = gst_element_link_many(source, filter, follow, device, nullptr)
        && gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE;
    if (run.started) {
        std::this_thread::sleep_for(std::chrono::milliseconds(int(seconds * 1000)));
        if (withFollow) {
            gboolean active = FALSE;
            g_object_get(follow, "ppm", &run.ppm, "error-ms", &run.errorMs, "jumps", &run.jumps,
                         "active", &active, nullptr);
            run.active = active;
        }
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    gst_object_unref(clock);
}

bool checkDrift(DriftRun &run, double settle, bool withFollow)
{
    const double driftPpm = (run.ratio - 1.0) * 1e6;
    bool ok = require(run.started, "drift pipeline starts");
    std::vector<double> ticks;
    {
        std::lock_guard lock(run.mutex);
        ticks = run.ticks;
    }
    ok = require(ticks.size() >= 30, "the device plays the ticks") && ok;
    if (!ok) return false;
    // Tick n belongs at PC time base + n s: the remainder must stay put.
    std::vector<double> late;
    for (size_t n = 0; n < ticks.size(); ++n) late.push_back(ticks[n] - ticks[0] - double(n));
    double lowest = 1e9, highest = -1e9;
    for (size_t n = size_t(settle); n < late.size(); ++n) {
        lowest = std::min(lowest, late[n]);
        highest = std::max(highest, late[n]);
    }
    if (std::getenv("VIDDECK_TEST_SHOW_TICKS")) {
        for (size_t n = 0; n < late.size(); ++n) std::cout << int(n) << ':' << late[n] * 1000.0 << ' ';
        std::cout << std::endl;
    }
    std::cout << "device " << driftPpm << " ppm: tick time after " << settle << " s varies "
              << (highest - lowest) * 1000.0 << " ms (from " << lowest * 1000.0 << " to "
              << highest * 1000.0 << " ms)";
    if (withFollow) std::cout << ", follower " << run.ppm << " ppm, error " << run.errorMs << " ms, jumps " << run.jumps;
    std::cout << '\n';
    if (withFollow) {
        ok = require(run.active, "the follower found the device sink") && ok;
        ok = require(run.jumps == 0, "the follower never sets an offset at once") && ok;
        ok = require(std::abs(run.ppm - driftPpm) < 120.0, "the rate change matches the device") && ok;
    }
    ok = require(highest - lowest < 0.0025, "each tick is played at its PC-clock time (no drift, no 20 ms jump)") && ok;
    if (withFollow) {
        // Settled: the last 10 ticks are played at one time.
        const auto tail = std::minmax_element(late.end() - 10, late.end());
        ok = require(*tail.second - *tail.first < 0.0003, "the tick time has settled (within 0.3 ms)") && ok;
    }
    return ok;
}

} // namespace

// Manual check on the real default audio device (not part of ctest):
// VIDDECK_TEST_REAL_DEVICE=<seconds> plays silence through wasapi2sink and
// prints the measured word clock difference every 30 s.
int realDevice(int seconds)
{
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(
        "audiotestsrc is-live=true wave=silence samplesperbuffer=480 ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
        "vtrpondriftfollow name=follow ! audioconvert ! audioresample ! wasapi2sink name=device", &error);
    if (error) { std::cerr << error->message << std::endl; g_error_free(error); return 1; }
    GstClock *clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(pipeline), clock);
    gst_object_unref(clock);
    GstElement *follow = gst_bin_get_by_name(GST_BIN(pipeline), "follow");
    if (std::getenv("VIDDECK_TEST_MEASURE_ONLY")) g_object_set(follow, "measure-only", TRUE, nullptr);
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    if (const char *rawFile = std::getenv("VIDDECK_TEST_RAW_FILE")) {
        // Readings every 5 ms for tuning: time (s) and reading (ms).
        FILE *out = std::fopen(rawFile, "w");
        GstClock *system = gst_system_clock_obtain();
        const GstClockTime begin = gst_clock_get_time(system);
        while (gst_clock_get_time(system) - begin < GstClockTime(seconds) * GST_SECOND) {
            double raw = 0.0;
            g_object_get(follow, "raw-ms", &raw, nullptr);
            if (out) std::fprintf(out, "%.4f %.4f%c", double(gst_clock_get_time(system) - begin) / GST_SECOND, raw, 10);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        gst_object_unref(system);
        if (out) std::fclose(out);
        seconds = 0;
    }
    for (int t = 30; t <= seconds; t += 30) {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        gboolean active = FALSE;
        double ppm = 0.0, errorMs = 0.0, offsetMs = 0.0;
        guint jumps = 0;
        g_object_get(follow, "active", &active, "ppm", &ppm, "error-ms", &errorMs,
                     "offset-ms", &offsetMs, "jumps", &jumps, nullptr);
        std::cout << t << " s: active " << active << ", rate " << ppm << " ppm, offset " << offsetMs
                  << " ms, error " << errorMs << " ms, jumps " << jumps << std::endl;
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(follow);
    gst_object_unref(pipeline);
    return 0;
}

int main(int argc, char **argv)
{
    timeBeginPeriod(1);
    gst_init(&argc, &argv);
    bool ok = require(vtrpon::registerAudioDriftFollow(), "the follower registers");
    if (const char *real = std::getenv("VIDDECK_TEST_REAL_DEVICE")) return realDevice(std::atoi(real));
    ok = tickPlacement(0.0) && ok;
    ok = tickPlacement(800.0) && ok;
    ok = tickPlacement(-800.0) && ok;
    ok = staleGap() && ok;
    ok = rateWobble(-0.1, 0.1) && ok;
    ok = rateWobble(0.0, 0.3) && ok;
    ok = rateWobble(12.0, 12.3) && ok;
    ok = rateWobble(-40.0, 40.0) && ok;

    const bool withFollow = std::getenv("VIDDECK_TEST_WITHOUT_FOLLOW") == nullptr;
    DriftRun fast, slow;
    fast.ratio = 1.0 + 600e-6;
    slow.ratio = 1.0 - 600e-6;
    constexpr double seconds = 50.0;
    std::thread a([&] { runDrift(fast, seconds, withFollow); });
    std::thread b([&] { runDrift(slow, seconds, withFollow); });
    a.join();
    b.join();
    ok = checkDrift(fast, 25.0, withFollow) && ok;
    ok = checkDrift(slow, 25.0, withFollow) && ok;
    timeEndPeriod(1);
    if (!ok) return 1;
    std::cout << "audio drift follow: all checks passed\n";
    return 0;
}
