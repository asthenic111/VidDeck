#include "audio_drift_follow.h"

#include <gst/audio/audio.h>
#include <gst/audio/audio-resampler.h>
#include <gst/audio/gstaudiobasesink.h>

#include <QDebug>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <deque>
#include <mutex>
#include <vector>

namespace {

constexpr double kMaxCorrection = 1000e-6;  // 1000 ppm = 1.7 cents
// The device clock wasapi2sink reports counts the frames handed to Windows,
// not the frames played: it moves in 10 ms steps and wanders a few ms with
// the fill of the Windows buffer (measured on a USB interface: +-8 ms, a
// 6 ms sawtooth every ~2 minutes). Only its long-term rate is the word
// clock, so the loop reacts slowly: the reading is smoothed over
// kDefaultResponse seconds and the rate change stays within ~100 ppm.
constexpr double kDefaultResponse = 30.0;    // s
constexpr double kJump = 0.025;              // s: larger offsets are set in one step
constexpr double kOutlier = 0.030;           // s: single readings this far off are ignored
constexpr double kOutlierHold = 2.0;         // s: ...unless they stay there
constexpr int kRateScale = 100;              // 0.2 ppm steps at 48 kHz
constexpr double kLogInterval = 600.0;       // s
// VidDeck 1.36.1: "synced" for the status bar. After the device starts, the
// reading settles and the loop pulls in for a few minutes (on a USB
// interface: up to ~100 ppm and ~5 ms for 3-4 minutes); a clip taken in
// that time can be heard. Synced means the loop has settled: at least
// kSyncMinimum seconds of measurement, no jump for kSyncQuiet seconds, the
// error within kSyncError and the rate change steady within kSyncPpm over
// kSyncWindow seconds. Once synced it stays so until a jump or the device
// restarts: the rate keeps moving a little with the reading, which is not
// a loss of sync.
constexpr double kSyncMinimum = 60.0;        // s
constexpr double kSyncQuiet = 10.0;          // s
constexpr double kSyncError = 0.002;         // s (the reading itself wanders a few ms)
constexpr double kSyncPpm = 20e-6;
constexpr double kSyncWindow = 30.0;         // s
// Never keep the operator waiting: following without a jump for this long
// counts as synced even if the error or rate still moves (2026-12-10: two
// PCs sat near the 2 ms limit (-1.9 ms) for minutes; a few ms is
// neither audible nor visible).
constexpr double kSyncLongest = 180.0;       // s
constexpr double kSyncLongestQuiet = 30.0;   // s

struct FollowState {
    std::mutex mutex;
    GstAudioInfo info{};
    bool haveCaps = false;
    GstAudioResampler *resampler = nullptr;
    int baseRate = 0;
    int outRate = 0;
    gsize lookahead = 0;
    // Timelines: input position and output position, both in ns.
    bool started = false;
    GstClockTime inBase = 0;
    guint64 inSamples = 0;
    gint64 outBase = 0;
    guint64 outSamples = 0;
    bool pendingDiscont = false;
    // Device clock measurement.
    bool resolved = false;
    GstAudioBaseSink *sink = nullptr;
    bool haveMeasure = false;
    double measured = 0.0;
    GstClockTime calibration[4]{};
    double lastNow = -1.0;
    double outlierSince = -1.0;
    double integral = 0.0;
    double correction = 0.0;
    double lastLog = -1.0;
    double measureStart = -1.0;
    double lastJump = -1.0;
    std::deque<std::pair<double, double>> rateHistory;  // (time, correction), one per second
    std::vector<guint8> zeros;
    // Readable from other threads.
    std::atomic<bool> active{false};
    std::atomic<double> ppm{0.0};
    std::atomic<double> errorMs{0.0};
    std::atomic<double> offsetMs{0.0};
    std::atomic<double> rawMs{0.0};
    std::atomic<bool> measureOnly{false};
    std::atomic<double> response{kDefaultResponse};
    std::atomic<guint> jumps{0};
    std::atomic<bool> synced{false};
    std::atomic<double> progress{0.0};  // 0..1 toward synced, for the status bar
    std::atomic<double> testPpm{std::numeric_limits<double>::quiet_NaN()};

    void releaseSink() {
        if (sink) gst_object_unref(sink);
        sink = nullptr;
        resolved = false;
    }
    void resetSync() {
        measureStart = -1.0;
        lastJump = -1.0;
        rateHistory.clear();
        synced = false;
        progress = 0.0;
    }
    void freeResampler() {
        if (resampler) gst_audio_resampler_free(resampler);
        resampler = nullptr;
    }
    // Offset applied so far: where the content now leaving sits on the
    // output timeline, minus where it sat on the input timeline.
    double offsetSeconds() const {
        const double rate = GST_AUDIO_INFO_RATE(&info);
        const double out = double(outBase) / GST_SECOND + double(outSamples) / rate;
        const double in = double(inBase) / GST_SECOND
            + (double(inSamples) - double(lookahead)) / rate;
        return out - in;
    }
};

struct VtrponDriftFollow {
    GstElement parent;
    GstPad *sinkpad;
    GstPad *srcpad;
    FollowState *state;
};
struct VtrponDriftFollowClass { GstElementClass parent; };
G_DEFINE_TYPE(VtrponDriftFollow, vtrpon_drift_follow, GST_TYPE_ELEMENT)

enum { PropActive = 1, PropPpm, PropErrorMs, PropOffsetMs, PropJumps, PropTestPpm, PropRawMs, PropMeasureOnly, PropResponse, PropSynced, PropProgress };

FollowState &stateOf(gpointer object) { return *reinterpret_cast<VtrponDriftFollow *>(object)->state; }

QString elementName(GstObject *object) {
    gchar *name = gst_object_get_name(object);
    const QString text = QString::fromUtf8(name ? name : "");
    g_free(name);
    return text;
}

// The device sink downstream: across audioconvert / audioresample / caps.
GstAudioBaseSink *findAudioSink(GstPad *srcpad) {
    GstPad *pad = GST_PAD(gst_object_ref(srcpad));
    for (int depth = 0; depth < 8; ++depth) {
        GstPad *peer = gst_pad_get_peer(pad);
        gst_object_unref(pad);
        if (!peer) return nullptr;
        GstElement *element = gst_pad_get_parent_element(peer);
        gst_object_unref(peer);
        if (!element) return nullptr;
        if (GST_IS_AUDIO_BASE_SINK(element)) return GST_AUDIO_BASE_SINK(element);
        GstIterator *it = gst_element_iterate_src_pads(element);
        GValue item = G_VALUE_INIT;
        GstPad *next = nullptr;
        int count = 0;
        while (gst_iterator_next(it, &item) == GST_ITERATOR_OK) {
            ++count;
            if (!next) next = GST_PAD(g_value_dup_object(&item));
            g_value_reset(&item);
        }
        g_value_unset(&item);
        gst_iterator_free(it);
        gst_object_unref(element);
        if (count != 1 || !next) {
            if (next) gst_object_unref(next);
            return nullptr;
        }
        pad = next;
    }
    gst_object_unref(pad);
    return nullptr;
}

bool createResampler(FollowState &state) {
    state.freeResampler();
    const int rate = GST_AUDIO_INFO_RATE(&state.info);
    state.baseRate = rate * kRateScale;
    // Start one step off 1:1 so the filter is designed for variable rates.
    state.outRate = state.baseRate + 1;
    GstStructure *options = gst_structure_new_empty("vtrpon-drift-follow");
    gst_audio_resampler_options_set_quality(GST_AUDIO_RESAMPLER_METHOD_KAISER, 6,
                                            state.baseRate, state.outRate, options);
    gst_structure_set(options,
        GST_AUDIO_RESAMPLER_OPT_FILTER_MODE, GST_TYPE_AUDIO_RESAMPLER_FILTER_MODE,
        GST_AUDIO_RESAMPLER_FILTER_MODE_INTERPOLATED, nullptr);
    state.resampler = gst_audio_resampler_new(GST_AUDIO_RESAMPLER_METHOD_KAISER,
        GST_AUDIO_RESAMPLER_FLAG_VARIABLE_RATE, GST_AUDIO_FORMAT_F32,
        GST_AUDIO_INFO_CHANNELS(&state.info), state.baseRate, state.outRate, options);
    gst_structure_free(options);
    state.lookahead = state.resampler ? gst_audio_resampler_get_max_latency(state.resampler) : 0;
    return state.resampler != nullptr;
}

void restartTimeline(FollowState &state, GstClockTime ts, double offset) {
    state.started = true;
    state.inBase = ts;
    state.inSamples = 0;
    state.outBase = gint64(ts) + gint64(std::llround(offset * GST_SECOND));
    state.outSamples = 0;
    if (state.resampler) {
        gst_audio_resampler_reset(state.resampler);
        state.lookahead = gst_audio_resampler_get_max_latency(state.resampler);
    }
    state.pendingDiscont = true;
}

// Reads the device clock against the pipeline clock and returns the rate
// change to apply. Called with the state lock held, once per buffer.
double followDeviceClock(VtrponDriftFollow *self, FollowState &state) {
    const double test = state.testPpm.load();
    if (!std::isnan(test)) {
        state.active = true;
        state.synced = true;
        return test * 1e-6;
    }
    if (!state.resolved) {
        state.resolved = true;
        state.sink = findAudioSink(self->srcpad);
        if (state.sink) {
            // This element now keeps the sound in step; the sink must not
            // also move it in 20 ms jumps.
            g_object_set(state.sink, "slave-method", GST_AUDIO_BASE_SINK_SLAVE_NONE, nullptr);
            qInfo().noquote() << QStringLiteral("Audio word clock follow: %1 -> %2 (smooth rate change, no 20 ms jumps)")
                                     .arg(elementName(GST_OBJECT(self)), elementName(GST_OBJECT(state.sink)));
        }
    }
    if (!state.sink) return 0.0;
    GstClock *pipelineClock = gst_element_get_clock(GST_ELEMENT(self));
    GstClock *deviceClock = state.sink->provided_clock;
    GstAudioRingBuffer *ring = state.sink->ringbuffer;
    const bool running = pipelineClock && deviceClock && pipelineClock != deviceClock && ring
        && g_atomic_int_get(&ring->state) == GST_AUDIO_RING_BUFFER_STATE_STARTED;
    if (!running) {
        if (pipelineClock) gst_object_unref(pipelineClock);
        state.active = false;
        state.resetSync();
        return state.correction;
    }
    const GstClockTime device = gst_clock_get_time(deviceClock);
    const GstClockTime system = gst_clock_get_time(pipelineClock);
    gst_object_unref(pipelineClock);
    GstClockTime calibration[4]{};
    gst_clock_get_calibration(deviceClock, &calibration[0], &calibration[1], &calibration[2], &calibration[3]);
    const double now = double(system) / GST_SECOND;
    const double raw = (double(device) - double(system)) / GST_SECOND;
    state.rawMs = raw * 1000.0;
    const double dt = state.lastNow < 0.0 ? 0.0 : std::clamp(now - state.lastNow, 0.0, 1.0);
    state.lastNow = now;
    state.active = true;

    // The sink set a new calibration (device restarted, new caps): the
    // reading starts over.
    if (!state.haveMeasure || !std::equal(std::begin(calibration), std::end(calibration),
                                          std::begin(state.calibration))) {
        std::copy(std::begin(calibration), std::end(calibration), std::begin(state.calibration));
        state.haveMeasure = true;
        state.measured = raw;
        state.outlierSince = -1.0;
        state.resetSync();
        state.measureStart = now;
    } else if (std::abs(raw - state.measured) > kOutlier) {
        if (state.outlierSince < 0.0) state.outlierSince = now;
        if (now - state.outlierSince >= kOutlierHold) {
            state.measured = raw;
            state.outlierSince = -1.0;
        }
    } else {
        state.outlierSince = -1.0;
        state.measured += (raw - state.measured) * std::min(1.0, dt / state.response.load());
    }

    if (state.outSamples == 0) return state.correction;  // filter still filling
    if (state.measureOnly.load()) return 0.0;
    const double applied = state.offsetSeconds();
    // Loop gains from the response time: critically damped PI.
    const double response = state.response.load();
    const double kp = 0.6 / response;
    const double ki = kp * kp / 4.0;
    // The smoothed reading trails a steady drift by response * rate; the
    // integral is that rate once settled, so add it back.
    double error = state.measured + response * state.integral - applied;
    if (std::abs(error) > kJump) {
        // Too far to follow smoothly (seconds at 1000 ppm): set it at once.
        state.outBase += gint64(std::llround(error * GST_SECOND));
        state.pendingDiscont = true;
        state.jumps.fetch_add(1);
        state.lastJump = now;
        if (state.synced.exchange(false))
            qWarning().noquote() << QStringLiteral("Audio word clock follow: %1 no longer synced")
                                        .arg(elementName(GST_OBJECT(self)));
        qWarning().noquote() << QStringLiteral("Audio word clock follow: %1 set %2 ms at once")
                                    .arg(elementName(GST_OBJECT(self)))
                                    .arg(error * 1000.0, 0, 'f', 1);
        error = 0.0;
    }
    state.integral = std::clamp(state.integral + ki * error * dt, -kMaxCorrection, kMaxCorrection);
    state.correction = std::clamp(kp * error + state.integral, -kMaxCorrection, kMaxCorrection);
    state.errorMs = error * 1000.0;
    state.offsetMs = state.offsetSeconds() * 1000.0;
    if (state.rateHistory.empty() || now - state.rateHistory.back().first >= 1.0)
        state.rateHistory.emplace_back(now, state.correction);
    while (!state.rateHistory.empty() && now - state.rateHistory.front().first > kSyncWindow + 0.5)
        state.rateHistory.pop_front();
    if (!state.synced.load() && state.measureStart >= 0.0 && now - state.measureStart >= kSyncLongest
        && (state.lastJump < 0.0 || now - state.lastJump >= kSyncLongestQuiet)) {
        state.synced = true;
        qInfo().noquote() << QStringLiteral("Audio word clock follow: %1 synced after %2 s, time limit (rate %3 ppm, error %4 ms)")
                                 .arg(elementName(GST_OBJECT(self)))
                                 .arg(now - state.measureStart, 0, 'f', 0)
                                 .arg(state.correction * 1e6, 0, 'f', 1)
                                 .arg(error * 1000.0, 0, 'f', 2);
    }
    if (!state.synced.load() && state.measureStart >= 0.0 && now - state.measureStart >= kSyncMinimum
        && (state.lastJump < 0.0 || now - state.lastJump >= kSyncQuiet) && std::abs(error) <= kSyncError
        && state.rateHistory.size() >= 2
        && state.rateHistory.back().first - state.rateHistory.front().first >= kSyncWindow - 0.5) {
        const auto [low, high] = std::minmax_element(state.rateHistory.begin(), state.rateHistory.end(),
            [](const auto &a, const auto &b) { return a.second < b.second; });
        if (high->second - low->second <= kSyncPpm) {
            state.synced = true;
            qInfo().noquote() << QStringLiteral("Audio word clock follow: %1 synced after %2 s (rate %3 ppm, error %4 ms)")
                                     .arg(elementName(GST_OBJECT(self)))
                                     .arg(now - state.measureStart, 0, 'f', 0)
                                     .arg(state.correction * 1e6, 0, 'f', 1)
                                     .arg(error * 1000.0, 0, 'f', 2);
        }
    }
    state.progress = state.synced.load() ? 1.0
        : state.measureStart < 0.0 ? 0.0
        : std::clamp((now - state.measureStart) / kSyncLongest, 0.0, 0.99);
    if (state.lastLog < 0.0) state.lastLog = now;
    if (now - state.lastLog >= kLogInterval) {
        state.lastLog = now;
        qInfo().noquote() << QStringLiteral("Audio word clock follow: %1 rate %2 ppm, offset %3 ms, error %4 ms")
                                 .arg(elementName(GST_OBJECT(self)))
                                 .arg(state.correction * 1e6, 0, 'f', 1)
                                 .arg(state.offsetMs.load(), 0, 'f', 2)
                                 .arg(error * 1000.0, 0, 'f', 2);
    }
    return state.correction;
}

GstFlowReturn chain(GstPad *, GstObject *parent, GstBuffer *buffer) {
    auto *self = reinterpret_cast<VtrponDriftFollow *>(parent);
    FollowState &state = *self->state;
    std::unique_lock lock(state.mutex);
    if (!state.haveCaps || !state.resampler) {
        lock.unlock();
        return gst_pad_push(self->srcpad, buffer);
    }
    const int bpf = GST_AUDIO_INFO_BPF(&state.info);
    const int rate = GST_AUDIO_INFO_RATE(&state.info);
    const gsize frames = gst_buffer_get_size(buffer) / gsize(bpf);
    if (frames == 0) {
        lock.unlock();
        gst_buffer_unref(buffer);
        return GST_FLOW_OK;
    }
    GstClockTime ts = GST_BUFFER_PTS(buffer);
    const GstClockTime inNext = state.inBase + gst_util_uint64_scale_int(state.inSamples, GST_SECOND, rate);
    if (!GST_CLOCK_TIME_IS_VALID(ts)) ts = state.started ? inNext : 0;
    if (state.started) {
        // A buffer wholly in the past adds nothing to the stream. A live
        // audiomixer sends one when a source becomes active after a long
        // idle (a GAP from the segment start to now); taken as a jump back
        // it pushed the input timeline negative and made the sink resync
        // right at the start of the clip.
        const GstClockTime duration = GST_BUFFER_DURATION_IS_VALID(buffer)
            ? std::max(GST_BUFFER_DURATION(buffer), gst_util_uint64_scale_int(frames, GST_SECOND, rate))
            : gst_util_uint64_scale_int(frames, GST_SECOND, rate);
        if (ts + duration <= inNext + GST_MSECOND) {
            lock.unlock();
            gst_buffer_unref(buffer);
            return GST_FLOW_OK;
        }
        // Such a GAP can also reach a little past now (pts 0, duration up to
        // the next block): it is silence, so it simply continues from now.
        if (GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP) && ts + GST_MSECOND < inNext) ts = inNext;
    }
    if (!state.started) {
        // After a flush or new caps the offset followed so far is kept.
        restartTimeline(state, ts, state.outSamples > 0 ? state.offsetSeconds() : 0.0);
    } else if (GST_BUFFER_IS_DISCONT(buffer)
               || std::abs(GstClockTimeDiff(ts) - GstClockTimeDiff(inNext)) > GstClockTimeDiff(GST_MSECOND)) {
        // A gap or jump in the input: move both timelines, keep the filter.
        const GstClockTimeDiff shift = GstClockTimeDiff(ts) - GstClockTimeDiff(inNext);
        state.inBase = GstClockTime(GstClockTimeDiff(state.inBase) + shift);
        state.outBase += shift;
        state.pendingDiscont = true;
    }

    const double correction = followDeviceClock(self, state);
    if (!state.sink && std::isnan(state.testPpm.load())) {
        // No audio device downstream (NDI, fakesink): pass through.
        lock.unlock();
        return gst_pad_push(self->srcpad, buffer);
    }
    int outRate = int(std::llround(double(state.baseRate) * (1.0 + correction)));
    // VidDeck 1.36.3: never exactly 1:1. The resampler takes another path at
    // equal rates, and every switch between the two paths is a click: in
    // the field the rate hovered around 0 ppm and the sound crackled for as
    // long as it did. One 0.2 ppm step off is inaudible; the loop absorbs it.
    if (outRate == state.baseRate) outRate = state.baseRate + 1;
    if (outRate != state.outRate) {
        state.outRate = outRate;
        gst_audio_resampler_update(state.resampler, state.baseRate, outRate, nullptr);
    }
    state.ppm = correction * 1e6;

    const gsize outFrames = gst_audio_resampler_get_out_frames(state.resampler, frames);
    GstMapInfo inMap{};
    const bool gap = GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP);
    gpointer in[1]{};
    if (gap) {
        if (state.zeros.size() < frames * gsize(bpf)) state.zeros.assign(frames * gsize(bpf), 0);
        in[0] = state.zeros.data();
    } else if (gst_buffer_map(buffer, &inMap, GST_MAP_READ)) {
        in[0] = inMap.data;
    } else {
        lock.unlock();
        gst_buffer_unref(buffer);
        return GST_FLOW_ERROR;
    }
    GstBuffer *out = outFrames ? gst_buffer_new_allocate(nullptr, outFrames * gsize(bpf), nullptr) : nullptr;
    GstMapInfo outMap{};
    if (out && gst_buffer_map(out, &outMap, GST_MAP_WRITE)) {
        gpointer outPtr[1]{outMap.data};
        gst_audio_resampler_resample(state.resampler, in, frames, outPtr, outFrames);
        gst_buffer_unmap(out, &outMap);
    } else {
        // Still filling the filter: feed it, nothing comes out yet.
        guint8 scratch = 0;
        gpointer outPtr[1]{&scratch};
        gst_audio_resampler_resample(state.resampler, in, frames, outPtr, 0);
    }
    if (inMap.data) gst_buffer_unmap(buffer, &inMap);
    state.inSamples += frames;
    if (!out) {
        lock.unlock();
        gst_buffer_unref(buffer);
        return GST_FLOW_OK;
    }
    const gint64 start = state.outBase + gint64(gst_util_uint64_scale_int(state.outSamples, GST_SECOND, rate));
    state.outSamples += outFrames;
    const gint64 stop = state.outBase + gint64(gst_util_uint64_scale_int(state.outSamples, GST_SECOND, rate));
    gst_buffer_copy_into(out, buffer, GstBufferCopyFlags(GST_BUFFER_COPY_FLAGS | GST_BUFFER_COPY_META), 0, gsize(-1));
    GST_BUFFER_FLAG_UNSET(out, GST_BUFFER_FLAG_GAP);
    GST_BUFFER_FLAG_UNSET(out, GST_BUFFER_FLAG_DISCONT);
    if (state.pendingDiscont) {
        GST_BUFFER_FLAG_SET(out, GST_BUFFER_FLAG_DISCONT);
        state.pendingDiscont = false;
    }
    GST_BUFFER_PTS(out) = GstClockTime(std::max<gint64>(start, 0));
    GST_BUFFER_DTS(out) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DURATION(out) = GstClockTime(std::max<gint64>(stop - std::max<gint64>(start, 0), 0));
    GST_BUFFER_OFFSET(out) = GST_BUFFER_OFFSET_NONE;
    GST_BUFFER_OFFSET_END(out) = GST_BUFFER_OFFSET_NONE;
    state.offsetMs = state.offsetSeconds() * 1000.0;
    lock.unlock();
    gst_buffer_unref(buffer);
    return gst_pad_push(self->srcpad, out);
}

gboolean sinkEvent(GstPad *pad, GstObject *parent, GstEvent *event) {
    auto *self = reinterpret_cast<VtrponDriftFollow *>(parent);
    FollowState &state = *self->state;
    switch (GST_EVENT_TYPE(event)) {
    case GST_EVENT_CAPS: {
        GstCaps *caps = nullptr;
        gst_event_parse_caps(event, &caps);
        std::lock_guard lock(state.mutex);
        state.haveCaps = gst_audio_info_from_caps(&state.info, caps)
            && GST_AUDIO_INFO_FORMAT(&state.info) == GST_AUDIO_FORMAT_F32
            && createResampler(state);
        state.started = false;
        break;
    }
    case GST_EVENT_FLUSH_STOP: {
        std::lock_guard lock(state.mutex);
        state.started = false;  // the offset and the measured drift are kept
        break;
    }
    case GST_EVENT_GAP: {
        std::lock_guard lock(state.mutex);
        GstClockTime ts = GST_CLOCK_TIME_NONE, duration = GST_CLOCK_TIME_NONE;
        gst_event_parse_gap(event, &ts, &duration);
        const gint64 offset = state.started ? std::llround(state.offsetSeconds() * GST_SECOND) : 0;
        if (GST_CLOCK_TIME_IS_VALID(ts) && offset != 0) {
            gst_event_unref(event);
            event = gst_event_new_gap(GstClockTime(std::max<gint64>(gint64(ts) + offset, 0)), duration);
        }
        break;
    }
    default:
        break;
    }
    return gst_pad_event_default(pad, parent, event);
}

gboolean srcQuery(GstPad *pad, GstObject *parent, GstQuery *query) {
    if (GST_QUERY_TYPE(query) != GST_QUERY_LATENCY) return gst_pad_query_default(pad, parent, query);
    if (!gst_pad_query_default(pad, parent, query)) return FALSE;
    auto *self = reinterpret_cast<VtrponDriftFollow *>(parent);
    FollowState &state = *self->state;
    GstClockTime extra = 0;
    {
        std::lock_guard lock(state.mutex);
        if (state.haveCaps && state.resampler)
            extra = gst_util_uint64_scale_int(state.lookahead, GST_SECOND, GST_AUDIO_INFO_RATE(&state.info));
    }
    gboolean live = FALSE;
    GstClockTime minimum = 0, maximum = 0;
    gst_query_parse_latency(query, &live, &minimum, &maximum);
    gst_query_set_latency(query, live, minimum + extra,
                          GST_CLOCK_TIME_IS_VALID(maximum) ? maximum + extra : maximum);
    return TRUE;
}

GstStateChangeReturn changeState(GstElement *element, GstStateChange transition) {
    FollowState &state = stateOf(element);
    if (transition == GST_STATE_CHANGE_READY_TO_PAUSED) {
        std::lock_guard lock(state.mutex);
        state.started = false;
        state.inSamples = 0;
        state.outSamples = 0;
        state.haveMeasure = false;
        state.lastNow = -1.0;
        state.integral = 0.0;
        state.correction = 0.0;
        state.resetSync();
    }
    const GstStateChangeReturn result =
        GST_ELEMENT_CLASS(vtrpon_drift_follow_parent_class)->change_state(element, transition);
    if (transition == GST_STATE_CHANGE_PAUSED_TO_READY) {
        std::lock_guard lock(state.mutex);
        state.releaseSink();
        state.active = false;
        state.resetSync();
    }
    return result;
}

void setProperty(GObject *object, guint id, const GValue *value, GParamSpec *spec) {
    if (id == PropTestPpm) stateOf(object).testPpm = g_value_get_double(value);
    else if (id == PropMeasureOnly) stateOf(object).measureOnly = g_value_get_boolean(value);
    else if (id == PropResponse) stateOf(object).response = g_value_get_double(value);
    else G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
}

void getProperty(GObject *object, guint id, GValue *value, GParamSpec *spec) {
    FollowState &state = stateOf(object);
    switch (id) {
    case PropActive: g_value_set_boolean(value, state.active.load()); break;
    case PropPpm: g_value_set_double(value, state.ppm.load()); break;
    case PropErrorMs: g_value_set_double(value, state.errorMs.load()); break;
    case PropOffsetMs: g_value_set_double(value, state.offsetMs.load()); break;
    case PropJumps: g_value_set_uint(value, state.jumps.load()); break;
    case PropTestPpm: g_value_set_double(value, state.testPpm.load()); break;
    case PropRawMs: g_value_set_double(value, state.rawMs.load()); break;
    case PropMeasureOnly: g_value_set_boolean(value, state.measureOnly.load()); break;
    case PropResponse: g_value_set_double(value, state.response.load()); break;
    case PropSynced: g_value_set_boolean(value, state.synced.load()); break;
    case PropProgress: g_value_set_double(value, state.progress.load()); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); break;
    }
}

void finalize(GObject *object) {
    FollowState *state = reinterpret_cast<VtrponDriftFollow *>(object)->state;
    state->releaseSink();
    state->freeResampler();
    delete state;
    G_OBJECT_CLASS(vtrpon_drift_follow_parent_class)->finalize(object);
}

void vtrpon_drift_follow_class_init(VtrponDriftFollowClass *klass) {
    auto *object = G_OBJECT_CLASS(klass);
    object->set_property = setProperty;
    object->get_property = getProperty;
    object->finalize = finalize;
    const auto readable = static_cast<GParamFlags>(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
    g_object_class_install_property(object, PropActive,
        g_param_spec_boolean("active", "Active", "Following an audio device clock", FALSE, readable));
    g_object_class_install_property(object, PropPpm,
        g_param_spec_double("ppm", "Rate change", "Applied rate change in ppm", -1e6, 1e6, 0.0, readable));
    g_object_class_install_property(object, PropErrorMs,
        g_param_spec_double("error-ms", "Error", "Filtered offset still to follow (ms)", -1e9, 1e9, 0.0, readable));
    g_object_class_install_property(object, PropOffsetMs,
        g_param_spec_double("offset-ms", "Offset", "Offset applied so far (ms)", -1e9, 1e9, 0.0, readable));
    g_object_class_install_property(object, PropJumps,
        g_param_spec_uint("jumps", "Jumps", "Offsets set at once", 0, G_MAXUINT, 0, readable));
    g_object_class_install_property(object, PropTestPpm,
        g_param_spec_double("test-ppm", "Test rate change", "Fixed rate change without a sink (tests)",
                            -1e6, 1e6, 0.0,
                            static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));
    g_object_class_install_property(object, PropRawMs,
        g_param_spec_double("raw-ms", "Reading", "Last device clock reading minus the PC clock (ms)",
                            -1e12, 1e12, 0.0, readable));
    g_object_class_install_property(object, PropMeasureOnly,
        g_param_spec_boolean("measure-only", "Measure only", "Read the clocks but change nothing (tests)", FALSE,
                             static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));
    g_object_class_install_property(object, PropResponse,
        g_param_spec_double("response", "Response", "Smoothing and loop time in seconds", 0.5, 600.0,
                            kDefaultResponse, static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)));
    g_object_class_install_property(object, PropSynced,
        g_param_spec_boolean("synced", "Synced", "The loop has settled after the device started", FALSE, readable));
    g_object_class_install_property(object, PropProgress,
        g_param_spec_double("progress", "Progress", "0..1 toward synced (time limit based, 1 when synced)",
                            0.0, 1.0, 0.0, readable));
    auto *element = GST_ELEMENT_CLASS(klass);
    element->change_state = changeState;
    gst_element_class_set_static_metadata(element, "Audio word clock follow", "Filter/Effect/Audio",
        "Follows the audio device clock with a smooth rate change", "VidDeck");
    GstCaps *caps = gst_caps_from_string(
        "audio/x-raw,format=F32LE,rate=[8000,192000],channels=[1,64],layout=interleaved");
    gst_element_class_add_pad_template(element, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, caps));
    gst_element_class_add_pad_template(element, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
}

void vtrpon_drift_follow_init(VtrponDriftFollow *self) {
    self->state = new FollowState;
    auto *klass = GST_ELEMENT_GET_CLASS(self);
    self->sinkpad = gst_pad_new_from_template(gst_element_class_get_pad_template(klass, "sink"), "sink");
    gst_pad_set_chain_function(self->sinkpad, chain);
    gst_pad_set_event_function(self->sinkpad, sinkEvent);
    GST_PAD_SET_PROXY_CAPS(self->sinkpad);
    GST_PAD_SET_PROXY_ALLOCATION(self->sinkpad);
    gst_element_add_pad(GST_ELEMENT(self), self->sinkpad);
    self->srcpad = gst_pad_new_from_template(gst_element_class_get_pad_template(klass, "src"), "src");
    gst_pad_set_query_function(self->srcpad, srcQuery);
    GST_PAD_SET_PROXY_CAPS(self->srcpad);
    gst_element_add_pad(GST_ELEMENT(self), self->srcpad);
}

} // namespace

bool vtrpon::registerAudioDriftFollow() {
    if (!gst_is_initialized()) return false;
    static std::once_flag once;
    static bool registered = false;
    std::call_once(once, [] {
        registered = gst_element_register(nullptr, "vtrpondriftfollow", GST_RANK_NONE,
                                          vtrpon_drift_follow_get_type());
    });
    return registered;
}
