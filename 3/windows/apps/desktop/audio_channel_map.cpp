#include "audio_channel_map.h"

#include <gst/base/gstbasetransform.h>

#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int kBus = vtrpon::kAudioBusChannels;

struct MapState {
    std::mutex mutex;
    guint outChannels = 2;
    guint inChannels = 2;
    bool padMode = false;
    std::array<float, kBus * kBus> matrix{};
    std::array<float, kBus> gains{};
    guint delayMs = 0;
    std::string matrixText = "1:1:1;2:2:1";
    std::string gainsText;
    // Delay line for the output (interleaved, outChannels wide).
    std::vector<float> delayLine;
    size_t cursor = 0;

    MapState() {
        gains.fill(1.0F);
        parseMatrix(matrixText);
    }
    void parseMatrix(const std::string &text) {
        matrix.fill(0.0F);
        const QStringList entries = QString::fromStdString(text).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString &entry : entries) {
            const QStringList parts = entry.split(QLatin1Char(':'));
            if (parts.size() < 2) continue;
            const int in = parts.at(0).toInt() - 1;
            const int out = parts.at(1).toInt() - 1;
            const float gain = parts.size() > 2 ? parts.at(2).toFloat() : 1.0F;
            if (in < 0 || in >= kBus || out < 0 || out >= kBus) continue;
            matrix[size_t(in * kBus + out)] = gain;
        }
    }
    void parseGains(const std::string &text) {
        gains.fill(1.0F);
        const QStringList values = QString::fromStdString(text).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (int i = 0; i < values.size() && i < kBus; ++i) {
            bool ok = false;
            const float value = values.at(i).toFloat(&ok);
            if (ok && value >= 0.0F) gains[size_t(i)] = value;
        }
    }
    void resetDelay() {
        const size_t length = size_t(delayMs) * 48 * outChannels;
        delayLine.assign(length, 0.0F);
        cursor = 0;
    }
};

struct VtrponChannelMap { GstBaseTransform parent; MapState *state; };
struct VtrponChannelMapClass { GstBaseTransformClass parent; };
G_DEFINE_TYPE(VtrponChannelMap, vtrpon_channel_map, GST_TYPE_BASE_TRANSFORM)

enum : guint { PropOutChannels = 1, PropPadMode, PropMatrix, PropGains, PropDelayMs, PropInChannels };

MapState &stateOf(gpointer object) { return *reinterpret_cast<VtrponChannelMap *>(object)->state; }

void setProperty(GObject *object, guint id, const GValue *value, GParamSpec *spec) {
    auto &state = stateOf(object);
    std::lock_guard lock(state.mutex);
    switch (id) {
    case PropOutChannels: state.outChannels = g_value_get_uint(value); state.resetDelay(); break;
    case PropPadMode: state.padMode = g_value_get_boolean(value); break;
    case PropMatrix: {
        const char *text = g_value_get_string(value);
        state.matrixText = text ? text : "";
        state.parseMatrix(state.matrixText);
        break;
    }
    case PropGains: {
        const char *text = g_value_get_string(value);
        state.gainsText = text ? text : "";
        state.parseGains(state.gainsText);
        break;
    }
    case PropDelayMs:
        if (state.delayMs != g_value_get_uint(value)) {
            state.delayMs = g_value_get_uint(value);
            state.resetDelay();
        }
        break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); break;
    }
}

void getProperty(GObject *object, guint id, GValue *value, GParamSpec *spec) {
    auto &state = stateOf(object);
    std::lock_guard lock(state.mutex);
    switch (id) {
    case PropOutChannels: g_value_set_uint(value, state.outChannels); break;
    case PropPadMode: g_value_set_boolean(value, state.padMode); break;
    case PropMatrix: g_value_set_string(value, state.matrixText.c_str()); break;
    case PropGains: g_value_set_string(value, state.gainsText.c_str()); break;
    case PropDelayMs: g_value_set_uint(value, state.delayMs); break;
    case PropInChannels: g_value_set_uint(value, state.inChannels); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); break;
    }
}

GstCaps *transformCaps(GstBaseTransform *base, GstPadDirection direction, GstCaps *caps,
                       GstCaps *filter) {
    guint outChannels = 2;
    {
        auto &state = stateOf(base);
        std::lock_guard lock(state.mutex);
        outChannels = state.outChannels;
    }
    GstCaps *result = gst_caps_new_empty();
    for (guint i = 0; i < gst_caps_get_size(caps); ++i) {
        GstStructure *structure = gst_structure_copy(gst_caps_get_structure(caps, i));
        gst_structure_remove_field(structure, "channel-mask");
        if (direction == GST_PAD_SINK) {
            gst_structure_set(structure, "channels", G_TYPE_INT, int(outChannels), nullptr);
            // Audio sinks (wasapi2sink) require a mask for stereo; wider
            // outputs are unpositioned (plain channel numbers).
            if (outChannels == 2)
                gst_structure_set(structure, "channel-mask", gst_bitmask_get_type(), guint64(0x3), nullptr);
            else if (outChannels > 2)
                gst_structure_set(structure, "channel-mask", gst_bitmask_get_type(), guint64(0), nullptr);
        } else {
            gst_structure_set(structure, "channels", gst_int_range_get_type(), 1, kBus, nullptr);
        }
        gst_caps_append_structure(result, structure);
    }
    if (filter) {
        GstCaps *intersected = gst_caps_intersect_full(filter, result, GST_CAPS_INTERSECT_FIRST);
        gst_caps_unref(result);
        result = intersected;
    }
    return result;
}

gboolean setCaps(GstBaseTransform *base, GstCaps *incaps, GstCaps *) {
    gint channels = 0;
    if (!gst_structure_get_int(gst_caps_get_structure(incaps, 0), "channels", &channels)
        || channels < 1 || channels > kBus) return FALSE;
    auto &state = stateOf(base);
    std::lock_guard lock(state.mutex);
    state.inChannels = guint(channels);
    return TRUE;
}

gboolean transformSize(GstBaseTransform *base, GstPadDirection direction, GstCaps *, gsize size,
                       GstCaps *, gsize *othersize) {
    auto &state = stateOf(base);
    std::lock_guard lock(state.mutex);
    const gsize inFrame = state.inChannels * sizeof(float);
    const gsize outFrame = state.outChannels * sizeof(float);
    if (direction == GST_PAD_SINK) *othersize = size / inFrame * outFrame;
    else *othersize = size / outFrame * inFrame;
    return TRUE;
}

gboolean reset(GstBaseTransform *base) {
    auto &state = stateOf(base);
    std::lock_guard lock(state.mutex);
    state.resetDelay();
    return TRUE;
}

gboolean sinkEvent(GstBaseTransform *base, GstEvent *event) {
    switch (GST_EVENT_TYPE(event)) {
    case GST_EVENT_FLUSH_STOP:
    case GST_EVENT_STREAM_START:
        reset(base);
        break;
    default: break;
    }
    return GST_BASE_TRANSFORM_CLASS(vtrpon_channel_map_parent_class)->sink_event(base, event);
}

GstFlowReturn transform(GstBaseTransform *base, GstBuffer *input, GstBuffer *output) {
    auto &state = stateOf(base);
    std::lock_guard lock(state.mutex);
    GstMapInfo in{}, out{};
    if (!gst_buffer_map(input, &in, GST_MAP_READ)) return GST_FLOW_ERROR;
    if (!gst_buffer_map(output, &out, GST_MAP_WRITE)) {
        gst_buffer_unmap(input, &in);
        return GST_FLOW_ERROR;
    }
    const guint inCh = state.inChannels;
    const guint outCh = state.outChannels;
    const gsize frames = in.size / (inCh * sizeof(float));
    const bool gap = GST_BUFFER_FLAG_IS_SET(input, GST_BUFFER_FLAG_GAP);
    const auto *src = reinterpret_cast<const float *>(in.data);
    auto *dst = reinterpret_cast<float *>(out.data);
    const bool delayed = !state.delayLine.empty();
    // VidDeck 1.34.3: channels switched off (AUDIO CH unchecked, gain 0)
    // are not read at all; with every channel off the buffer is silence
    // (GAP) without a per-sample pass.
    struct Active { guint in, out; float gain; };
    std::array<Active, kBus> padActive{};
    guint padCount = 0;
    std::array<guint, kBus> mixInputs{};
    std::array<std::array<guint, kBus>, kBus> mixOutputs{};
    std::array<guint, kBus> mixOutputCount{};
    guint mixCount = 0;
    if (state.padMode) {
        for (guint o = 0; o < outCh && o < guint(kBus); ++o) {
            const guint i = (o == 1 && inCh == 1) ? 0 : o;
            if (i < inCh && state.gains[o] != 0.0F) padActive[padCount++] = {i, o, state.gains[o]};
        }
    } else {
        for (guint i = 0; i < inCh && i < guint(kBus); ++i) {
            if (state.gains[i] == 0.0F) continue;
            const float *row = state.matrix.data() + size_t(i) * kBus;
            guint n = 0;
            for (guint o = 0; o < outCh; ++o)
                if (row[o] != 0.0F) mixOutputs[mixCount][n++] = o;
            if (n == 0) continue;
            mixOutputCount[mixCount] = n;
            mixInputs[mixCount++] = i;
        }
    }
    const bool nothing = gap || (state.padMode ? padCount == 0 : mixCount == 0);
    if (nothing && !delayed) {
        std::fill_n(dst, std::min<gsize>(out.size / sizeof(float), frames * outCh), 0.0F);
        gst_buffer_unmap(output, &out);
        gst_buffer_unmap(input, &in);
        GST_BUFFER_FLAG_SET(output, GST_BUFFER_FLAG_GAP);
        return GST_FLOW_OK;
    }
    bool silent = true;
    float frame[kBus];
    for (gsize f = 0; f < frames && (f + 1) * outCh * sizeof(float) <= out.size; ++f) {
        const float *s = src + f * inCh;
        for (guint o = 0; o < outCh; ++o) frame[o] = 0.0F;
        if (!nothing) {
            if (state.padMode) {
                for (guint k = 0; k < padCount; ++k)
                    frame[padActive[k].out] = s[padActive[k].in] * padActive[k].gain;
            } else {
                for (guint k = 0; k < mixCount; ++k) {
                    const guint i = mixInputs[k];
                    const float v = s[i] * state.gains[i];
                    if (v == 0.0F) continue;
                    const float *row = state.matrix.data() + size_t(i) * kBus;
                    for (guint n = 0; n < mixOutputCount[k]; ++n) {
                        const guint o = mixOutputs[k][n];
                        frame[o] += v * row[o];
                    }
                }
            }
        }
        float *d = dst + f * outCh;
        for (guint o = 0; o < outCh; ++o) {
            float value = frame[o];
            if (delayed) {
                float &slot = state.delayLine[state.cursor + o];
                const float old = slot;
                slot = value;
                value = old;
            }
            d[o] = value;
            silent = silent && value == 0.0F;
        }
        if (delayed) {
            state.cursor += outCh;
            if (state.cursor >= state.delayLine.size()) state.cursor = 0;
        }
    }
    gst_buffer_unmap(output, &out);
    gst_buffer_unmap(input, &in);
    if (silent) GST_BUFFER_FLAG_SET(output, GST_BUFFER_FLAG_GAP);
    else GST_BUFFER_FLAG_UNSET(output, GST_BUFFER_FLAG_GAP);
    return GST_FLOW_OK;
}

void finalize(GObject *object) {
    delete reinterpret_cast<VtrponChannelMap *>(object)->state;
    G_OBJECT_CLASS(vtrpon_channel_map_parent_class)->finalize(object);
}

void vtrpon_channel_map_class_init(VtrponChannelMapClass *klass) {
    auto *object = G_OBJECT_CLASS(klass);
    object->set_property = setProperty;
    object->get_property = getProperty;
    object->finalize = finalize;
    const auto playing = static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
                                                  | GST_PARAM_MUTABLE_PLAYING);
    const auto ready = static_cast<GParamFlags>(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
                                                | GST_PARAM_MUTABLE_READY);
    g_object_class_install_property(object, PropOutChannels,
        g_param_spec_uint("out-channels", "Output channels", "Output channel count", 1, kBus, 2, ready));
    g_object_class_install_property(object, PropPadMode,
        g_param_spec_boolean("pad-mode", "Pad mode", "Map channel i to i (mono to 1 and 2)", FALSE, playing));
    g_object_class_install_property(object, PropMatrix,
        g_param_spec_string("matrix", "Matrix", "in:out:gain;... (1-based)", "1:1:1;2:2:1", playing));
    g_object_class_install_property(object, PropGains,
        g_param_spec_string("input-gains", "Input gains", "Comma separated linear gains per input channel", "", playing));
    g_object_class_install_property(object, PropDelayMs,
        g_param_spec_uint("delay-ms", "Delay", "Output delay in milliseconds", 0,
                          vtrpon::kMaximumIoDelayMs, 0, playing));
    g_object_class_install_property(object, PropInChannels,
        g_param_spec_uint("in-channels", "Input channels", "Negotiated input channel count", 1, kBus, 2,
                          static_cast<GParamFlags>(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS)));
    auto *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_set_static_metadata(element, "Channel map", "Filter/Converter/Audio",
        "Routes, trims and delays up to 16 audio channels", "VidDeck");
    GstCaps *caps = gst_caps_from_string(
        "audio/x-raw,format=F32LE,rate=48000,channels=[1,16],layout=interleaved");
    gst_element_class_add_pad_template(element, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, caps));
    gst_element_class_add_pad_template(element, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
    auto *base = GST_BASE_TRANSFORM_CLASS(klass);
    base->transform_caps = transformCaps;
    base->set_caps = setCaps;
    base->transform_size = transformSize;
    base->transform = transform;
    base->start = reset;
    base->stop = reset;
    base->sink_event = sinkEvent;
    base->passthrough_on_same_caps = FALSE;
}

void vtrpon_channel_map_init(VtrponChannelMap *map) {
    map->state = new MapState;
    gst_base_transform_set_gap_aware(GST_BASE_TRANSFORM(map), TRUE);
}

} // namespace

bool vtrpon::registerAudioChannelMap() {
    if (!gst_is_initialized()) return false;
    static std::once_flag once;
    static bool registered = false;
    std::call_once(once, [] {
        registered = gst_element_register(nullptr, "vtrponchannelmap", GST_RANK_NONE,
                                          vtrpon_channel_map_get_type());
    });
    return registered;
}

QString vtrpon::audioMatrixText(const std::array<float, kAudioBusChannels * kAudioBusChannels> &matrix) {
    QStringList entries;
    for (int in = 0; in < kAudioBusChannels; ++in)
        for (int out = 0; out < kAudioBusChannels; ++out) {
            const float gain = matrix[size_t(in * kAudioBusChannels + out)];
            if (gain != 0.0F)
                entries << QStringLiteral("%1:%2:%3").arg(in + 1).arg(out + 1).arg(double(gain), 0, 'g', 6);
        }
    return entries.join(QLatin1Char(';'));
}

QString vtrpon::audioGainsText(const std::array<float, kAudioBusChannels> &gains) {
    QStringList values;
    for (float gain : gains) values << QString::number(double(gain), 'g', 6);
    return values.join(QLatin1Char(','));
}

int vtrpon::readLevelPeaks(const GstStructure *structure, std::array<double, kAudioBusChannels> &peaksDb) {
    peaksDb.fill(-60.0);
    if (!structure || !gst_structure_has_name(structure, "level")) return 0;
    const GValue *values = gst_structure_get_value(structure, "peak");
    if (!values) return 0;
    const auto clampDb = [](double value) { return std::isfinite(value) ? std::max(value, -60.0) : -60.0; };
    static const GType glibArrayType = g_type_from_name("GValueArray");
    int count = 0;
    if (G_VALUE_HOLDS(values, gst_value_array_get_type())) {
        count = int(std::min<guint>(gst_value_array_get_size(values), guint(kAudioBusChannels)));
        for (int i = 0; i < count; ++i) {
            const GValue *v = gst_value_array_get_value(values, guint(i));
            if (v && G_VALUE_HOLDS_DOUBLE(v)) peaksDb[size_t(i)] = clampDb(g_value_get_double(v));
        }
    } else if (glibArrayType != G_TYPE_INVALID && g_type_is_a(G_VALUE_TYPE(values), glibArrayType)) {
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        const auto *array = static_cast<const GValueArray *>(g_value_get_boxed(values));
        count = array ? int(std::min<guint>(array->n_values, guint(kAudioBusChannels))) : 0;
        for (int i = 0; i < count; ++i)
            if (G_VALUE_HOLDS_DOUBLE(&array->values[i]))
                peaksDb[size_t(i)] = clampDb(g_value_get_double(&array->values[i]));
G_GNUC_END_IGNORE_DEPRECATIONS
    }
    return count;
}
