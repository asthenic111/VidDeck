#include "audio_loudness.h"

#include <gst/base/gstbasetransform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {

constexpr int kChannels = 2;
constexpr int kBlockFrames = 4800;  // 100 ms at 48 kHz
constexpr int kWindowBlocks = 4;    // 400 ms momentary window

// ITU-R BS.1770-4 K-weighting at 48 kHz: pre-filter (high shelf) then the
// RLB high-pass. Coefficients from the recommendation, a0 normalised to 1.
struct Biquad {
  double b0, b1, b2, a1, a2;
  double z1 = 0.0, z2 = 0.0;
  double process(double x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  void clear() { z1 = z2 = 0.0; }
};
Biquad shelf() {
  return {1.53512485958697, -2.69169618940638, 1.19839281085285,
          -1.69065929318241, 0.73248077421585};
}
Biquad highPass() {
  return {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
}

struct LoudnessState {
  std::mutex mutex;
  std::array<Biquad, kChannels> stage1{shelf(), shelf()};
  std::array<Biquad, kChannels> stage2{highPass(), highPass()};
  std::array<double, kChannels> blockSum{};
  int blockFrames = 0;
  std::array<std::array<double, kChannels>, kWindowBlocks> blocks{};
  int blockCount = 0;
  int blockCursor = 0;
  std::atomic<double> momentary{vtrpon::kLoudnessFloorLufs};

  void clear() {
    for (auto &f : stage1) f.clear();
    for (auto &f : stage2) f.clear();
    blockSum.fill(0.0);
    blockFrames = 0;
    for (auto &b : blocks) b.fill(0.0);
    blockCount = 0;
    blockCursor = 0;
    momentary.store(vtrpon::kLoudnessFloorLufs);
  }

  void finishBlock() {
    for (int c = 0; c < kChannels; ++c)
      blocks[blockCursor][c] = blockSum[c] / kBlockFrames;
    blockCursor = (blockCursor + 1) % kWindowBlocks;
    blockCount = std::min(blockCount + 1, kWindowBlocks);
    blockSum.fill(0.0);
    blockFrames = 0;
    // Channel weights G = 1.0 for left and right.
    double sum = 0.0;
    for (int b = 0; b < blockCount; ++b)
      for (int c = 0; c < kChannels; ++c) sum += blocks[b][c];
    const double meanSquare = sum / kWindowBlocks;
    momentary.store(meanSquare > 0.0
        ? std::max(vtrpon::kLoudnessFloorLufs, -0.691 + 10.0 * std::log10(meanSquare))
        : vtrpon::kLoudnessFloorLufs);
  }

  void add(const float *interleaved, gsize frames) {
    for (gsize i = 0; i < frames; ++i) {
      for (int c = 0; c < kChannels; ++c) {
        const double k = stage2[c].process(stage1[c].process(interleaved[i * kChannels + c]));
        blockSum[c] += k * k;
      }
      if (++blockFrames == kBlockFrames) finishBlock();
    }
  }
};

struct VtrponLoudness { GstBaseTransform parent; LoudnessState *state; };
struct VtrponLoudnessClass { GstBaseTransformClass parent; };
G_DEFINE_TYPE(VtrponLoudness, vtrpon_loudness, GST_TYPE_BASE_TRANSFORM)

void getProperty(GObject *object, guint id, GValue *value, GParamSpec *spec) {
  if (id != 1) { G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec); return; }
  g_value_set_double(value, reinterpret_cast<VtrponLoudness *>(object)->state->momentary.load());
}

gboolean reset(GstBaseTransform *base) {
  auto &state = *reinterpret_cast<VtrponLoudness *>(base)->state;
  std::lock_guard lock(state.mutex);
  state.clear();
  return TRUE;
}

gboolean sinkEvent(GstBaseTransform *base, GstEvent *event) {
  switch (GST_EVENT_TYPE(event)) {
  case GST_EVENT_FLUSH_STOP:
  case GST_EVENT_STREAM_START:
    reset(base);
    break;
  default:
    break;
  }
  return GST_BASE_TRANSFORM_CLASS(vtrpon_loudness_parent_class)->sink_event(base, event);
}

GstFlowReturn transform(GstBaseTransform *base, GstBuffer *buffer) {
  auto &state = *reinterpret_cast<VtrponLoudness *>(base)->state;
  std::lock_guard lock(state.mutex);
  GstMapInfo map{};
  if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) return GST_FLOW_ERROR;
  const gsize frames = map.size / (kChannels * sizeof(float));
  if (GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP)) {
    static const std::array<float, kChannels * 256> zeros{};
    for (gsize done = 0; done < frames;) {
      const gsize n = std::min<gsize>(256, frames - done);
      state.add(zeros.data(), n);
      done += n;
    }
  } else {
    state.add(reinterpret_cast<const float *>(map.data), frames);
  }
  gst_buffer_unmap(buffer, &map);
  return GST_FLOW_OK;
}

void finalize(GObject *object) {
  delete reinterpret_cast<VtrponLoudness *>(object)->state;
  G_OBJECT_CLASS(vtrpon_loudness_parent_class)->finalize(object);
}

void vtrpon_loudness_class_init(VtrponLoudnessClass *klass) {
  auto *object = G_OBJECT_CLASS(klass);
  object->get_property = getProperty;
  object->finalize = finalize;
  g_object_class_install_property(object, 1,
      g_param_spec_double("momentary", "Momentary loudness",
          "ITU-R BS.1770 momentary loudness (400 ms) in LUFS",
          -200.0, 20.0, vtrpon::kLoudnessFloorLufs,
          static_cast<GParamFlags>(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS)));
  auto *element = GST_ELEMENT_CLASS(klass);
  gst_element_class_set_static_metadata(element, "Loudness meter", "Filter/Analyzer/Audio",
      "Measures ITU-R BS.1770 momentary loudness of stereo PCM", "VidDeck");
  GstCaps *caps = gst_caps_from_string(
      "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
  gst_element_class_add_pad_template(element, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, caps));
  gst_element_class_add_pad_template(element, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, caps));
  gst_caps_unref(caps);
  auto *base = GST_BASE_TRANSFORM_CLASS(klass);
  base->start = reset;
  base->stop = reset;
  base->sink_event = sinkEvent;
  base->transform_ip = transform;
  base->passthrough_on_same_caps = FALSE;
}

void vtrpon_loudness_init(VtrponLoudness *loudness) {
  loudness->state = new LoudnessState;
  gst_base_transform_set_in_place(GST_BASE_TRANSFORM(loudness), TRUE);
  gst_base_transform_set_gap_aware(GST_BASE_TRANSFORM(loudness), TRUE);
}

} // namespace

bool vtrpon::registerAudioLoudness() {
  if (!gst_is_initialized()) return false;
  static std::once_flag once;
  static bool registered = false;
  std::call_once(once, [] {
    registered = gst_element_register(nullptr, "vtrponloudness", GST_RANK_NONE,
                                      vtrpon_loudness_get_type());
  });
  return registered;
}

double vtrpon::readMomentaryLoudness(GstElement *bin, const char *name) {
  if (!bin || !GST_IS_BIN(bin)) return kLoudnessFloorLufs;
  GstElement *element = gst_bin_get_by_name(GST_BIN(bin), name);
  if (!element) return kLoudnessFloorLufs;
  double value = kLoudnessFloorLufs;
  g_object_get(element, "momentary", &value, nullptr);
  gst_object_unref(element);
  return value;
}
