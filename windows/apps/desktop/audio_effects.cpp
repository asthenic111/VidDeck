#include "audio_effects.h"

#include <gst/base/gstbasetransform.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

// ---- VidDeck: audio clip limit (master) -----------------------------------
// Zero-latency peak limiter: when a stereo frame would exceed the ceiling the
// gain drops at once (no overshoot, no look-ahead delay, so A/V timing is
// unchanged) and recovers with a 150 ms release.
namespace {
enum LimiterProperty { LimitEnabled = 1, LimitCeiling, LimitReduction };
struct LimiterState {
    std::atomic_bool enabled{true};
    std::atomic<double> ceilingDb{-1.0};
    std::atomic<double> heldReductionDb{0.0};
    double gain = 1.0;
};
struct VtrponAudioLimiter { GstBaseTransform parent; LimiterState *state; };
struct VtrponAudioLimiterClass { GstBaseTransformClass parent; };
G_DEFINE_TYPE(VtrponAudioLimiter, vtrpon_audio_limiter, GST_TYPE_BASE_TRANSFORM)

void limiterSetProperty(GObject *object, guint id, const GValue *value, GParamSpec *spec) {
    auto &state = *reinterpret_cast<VtrponAudioLimiter *>(object)->state;
    switch (id) {
    case LimitEnabled: state.enabled = g_value_get_boolean(value); break;
    case LimitCeiling: state.ceilingDb = std::clamp(g_value_get_double(value), -12.0, 0.0); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); break;
    }
}

void limiterGetProperty(GObject *object, guint id, GValue *value, GParamSpec *spec) {
    auto &state = *reinterpret_cast<VtrponAudioLimiter *>(object)->state;
    switch (id) {
    case LimitEnabled: g_value_set_boolean(value, state.enabled.load()); break;
    case LimitCeiling: g_value_set_double(value, state.ceilingDb.load()); break;
    case LimitReduction: g_value_set_double(value, state.heldReductionDb.load()); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); break;
    }
}

GstFlowReturn limiterTransform(GstBaseTransform *base, GstBuffer *buffer) {
    auto &state = *reinterpret_cast<VtrponAudioLimiter *>(base)->state;
    constexpr double kSampleRate = 48000.0;
    GstMapInfo map{};
    if (!gst_buffer_map(buffer, &map, GST_MAP_READWRITE)) return GST_FLOW_OK;
    const size_t frames = map.size / (2 * sizeof(float));
    double deepest = 1.0;
    if (state.enabled.load() && !GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP)) {
        const double ceiling = std::pow(10.0, state.ceilingDb.load() / 20.0);
        const double release = 1.0 - std::exp(-1.0 / (0.150 * kSampleRate));
        auto *samples = reinterpret_cast<float *>(map.data);
        double gain = state.gain;
        for (size_t frame = 0; frame < frames; ++frame) {
            float &left = samples[2 * frame];
            float &right = samples[2 * frame + 1];
            const double peak = std::max(std::fabs(double(left)), std::fabs(double(right)));
            const double target = peak > ceiling ? ceiling / peak : 1.0;
            if (target < gain) gain = target;
            else gain += (target - gain) * release;
            deepest = std::min(deepest, gain);
            left = float(left * gain);
            right = float(right * gain);
        }
        state.gain = gain;
    } else {
        state.gain = 1.0;
    }
    gst_buffer_unmap(buffer, &map);
    // Hold the deepest reduction for the indicator; it falls at 20 dB/s.
    const double reduction = deepest < 1.0 ? -20.0 * std::log10(deepest) : 0.0;
    const double decayed = std::max(0.0, state.heldReductionDb.load() - 20.0 * frames / kSampleRate);
    state.heldReductionDb = std::max(reduction, decayed);
    return GST_FLOW_OK;
}

gboolean limiterReset(GstBaseTransform *base) {
    auto &state = *reinterpret_cast<VtrponAudioLimiter *>(base)->state;
    state.gain = 1.0;
    state.heldReductionDb = 0.0;
    return TRUE;
}

void limiterFinalize(GObject *object) {
    delete reinterpret_cast<VtrponAudioLimiter *>(object)->state;
    G_OBJECT_CLASS(vtrpon_audio_limiter_parent_class)->finalize(object);
}

void vtrpon_audio_limiter_class_init(VtrponAudioLimiterClass *klass) {
    auto *object = G_OBJECT_CLASS(klass);
    object->set_property = limiterSetProperty;
    object->get_property = limiterGetProperty;
    object->finalize = limiterFinalize;
    constexpr auto flags = static_cast<GParamFlags>(
        G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | GST_PARAM_MUTABLE_PLAYING);
    g_object_class_install_property(object, LimitEnabled,
        g_param_spec_boolean("enabled", "Enabled", "Audio clip limit on", TRUE, flags));
    g_object_class_install_property(object, LimitCeiling,
        g_param_spec_double("ceiling", "Ceiling", "Peak ceiling in dBFS", -12.0, 0.0, -1.0, flags));
    g_object_class_install_property(object, LimitReduction,
        g_param_spec_double("gain-reduction", "Gain reduction",
            "Recent deepest gain reduction in dB (held, falls at 20 dB/s)", 0.0, 200.0, 0.0,
            static_cast<GParamFlags>(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS)));
    auto *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_set_static_metadata(element, "Audio clip limit", "Filter/Effect/Audio",
        "Zero-latency stereo peak limiter", "VidDeck");
    GstCaps *caps = gst_caps_from_string(
        "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    gst_element_class_add_pad_template(element, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, caps));
    gst_element_class_add_pad_template(element, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
    auto *base = GST_BASE_TRANSFORM_CLASS(klass);
    base->start = limiterReset;
    base->stop = limiterReset;
    base->transform_ip = limiterTransform;
}

void vtrpon_audio_limiter_init(VtrponAudioLimiter *limiter) {
    limiter->state = new LimiterState;
    gst_base_transform_set_in_place(GST_BASE_TRANSFORM(limiter), TRUE);
    gst_base_transform_set_gap_aware(GST_BASE_TRANSFORM(limiter), TRUE);
}
} // namespace

bool vtrpon::registerAudioLimiter() {
    if (!gst_is_initialized()) return false;
    static std::once_flag once;
    static bool registered = false;
    std::call_once(once, [] {
        registered = gst_element_register(nullptr, "vtrponaudiolimiter", GST_RANK_NONE,
                                          vtrpon_audio_limiter_get_type());
    });
    return registered;
}
