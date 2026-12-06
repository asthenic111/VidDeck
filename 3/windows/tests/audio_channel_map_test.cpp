#include <algorithm>
// vtrponchannelmap: padding, routing matrix, per-channel trims and delay.
#include "audio_channel_map.h"
#include "audio_routing_settings.h"

#include <QCoreApplication>

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int failures = 0;
void check(bool condition, const char *what, int line) {
  if (!condition) {
    std::fprintf(stderr, "channel map check failed line %d: %s\n", line, what);
    ++failures;
  }
}
#define CHECK(x) check((x), #x, __LINE__)

bool near(float a, float b) { return std::fabs(a - b) < 1e-5F; }

// Pushes `frames` frames of `inChannels` (sample = channel + 1, frame-constant)
// through the description and returns the interleaved output.
std::vector<float> run(const QString &element, int inChannels, int frames, int &outChannels) {
  const QString caps = inChannels > 2
      ? QStringLiteral("audio/x-raw,format=F32LE,rate=48000,channels=%1,channel-mask=(bitmask)0x0,layout=interleaved").arg(inChannels)
      : QStringLiteral("audio/x-raw,format=F32LE,rate=48000,channels=%1,layout=interleaved").arg(inChannels);
  const QString description = QStringLiteral(
      "appsrc name=src format=time caps=\"%1\" ! %2 ! appsink name=sink sync=false")
      .arg(caps, element);
  GError *error = nullptr;
  GstElement *pipeline = gst_parse_launch(description.toUtf8().constData(), &error);
  if (!pipeline) {
    std::fprintf(stderr, "pipeline: %s\n", error ? error->message : "?");
    if (error) g_error_free(error);
    return {};
  }
  GstElement *src = gst_bin_get_by_name(GST_BIN(pipeline), "src");
  GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  std::vector<float> input(size_t(frames * inChannels));
  for (int f = 0; f < frames; ++f)
    for (int c = 0; c < inChannels; ++c) input[size_t(f * inChannels + c)] = float(c + 1) * 0.01F;
  GstBuffer *buffer = gst_buffer_new_memdup(input.data(), input.size() * sizeof(float));
  GST_BUFFER_PTS(buffer) = 0;
  GST_BUFFER_DURATION(buffer) = gst_util_uint64_scale(frames, GST_SECOND, 48000);
  gst_app_src_push_buffer(GST_APP_SRC(src), buffer);
  gst_app_src_end_of_stream(GST_APP_SRC(src));
  std::vector<float> output;
  outChannels = 0;
  while (GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(sink))) {
    gint channels = 0;
    gst_structure_get_int(gst_caps_get_structure(gst_sample_get_caps(sample), 0), "channels", &channels);
    outChannels = channels;
    GstMapInfo map{};
    GstBuffer *out = gst_sample_get_buffer(sample);
    if (gst_buffer_map(out, &map, GST_MAP_READ)) {
      const auto *values = reinterpret_cast<const float *>(map.data);
      output.insert(output.end(), values, values + map.size / sizeof(float));
      gst_buffer_unmap(out, &map);
    }
    gst_sample_unref(sample);
  }
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(src);
  gst_object_unref(sink);
  gst_object_unref(pipeline);
  return output;
}

} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  gst_init(&argc, &argv);
  CHECK(vtrpon::registerAudioChannelMap());

  // Pad: 4 channels -> 16, channel i stays i.
  int out = 0;
  auto padded = run(QStringLiteral("vtrponchannelmap pad-mode=true out-channels=16"), 4, 48, out);
  CHECK(out == 16);
  CHECK(padded.size() == size_t(48 * 16));
  if (padded.size() >= 16) {
    CHECK(near(padded[0], 0.01F) && near(padded[3], 0.04F));
    CHECK(near(padded[4], 0.0F) && near(padded[15], 0.0F));
  }
  // Mono is also copied to channel 2.
  auto mono = run(QStringLiteral("vtrponchannelmap pad-mode=true out-channels=16"), 1, 48, out);
  CHECK(mono.size() >= 2 && near(mono[0], 0.01F) && near(mono[1], 0.01F));

  // Default stereo matrix: 1->L, 2->R, others ignored.
  auto stereo = run(QStringLiteral("vtrponchannelmap out-channels=2 matrix=\"1:1:1;2:2:1\""), 8, 48, out);
  CHECK(out == 2);
  CHECK(stereo.size() >= 2 && near(stereo[0], 0.01F) && near(stereo[1], 0.02F));

  // Routing 3->1 and 4->2 with a trim of 0.5 on channel 3.
  auto routed = run(QStringLiteral(
      "vtrponchannelmap out-channels=2 matrix=\"3:1:1;4:2:1\" input-gains=\"1,1,0.5,1\""), 4, 48, out);
  CHECK(routed.size() >= 2 && near(routed[0], 0.015F) && near(routed[1], 0.04F));

  // Stereo output must carry the stereo mask: real sinks (wasapi2sink)
  // reject caps without it, which broke ON AIR audio once.
  auto masked = run(QStringLiteral(
      "vtrponchannelmap out-channels=2 ! audio/x-raw,channels=2,channel-mask=(bitmask)0x3"), 16, 48, out);
  CHECK(out == 2 && masked.size() == size_t(48 * 2));

  // Sum: channels 1 and 2 into one output.
  auto summed = run(QStringLiteral("vtrponchannelmap out-channels=1 matrix=\"1:1:1;2:1:1\""), 2, 48, out);
  CHECK(out == 1 && summed.size() >= 1 && near(summed[0], 0.03F));

  // VidDeck 1.34.3: AUDIO CH unchecked (gain 0): that channel is not taken in.
  auto selected = run(QStringLiteral(
      "vtrponchannelmap pad-mode=true out-channels=16 input-gains=\"1,0,1,0\""), 4, 48, out);
  CHECK(selected.size() == size_t(48 * 16));
  if (selected.size() == size_t(48 * 16)) {
    CHECK(near(selected[0], 0.01F) && near(selected[1], 0.0F));
    CHECK(near(selected[2], 0.03F) && near(selected[3], 0.0F));
    CHECK(near(selected[47 * 16 + 2], 0.03F) && near(selected[47 * 16 + 3], 0.0F));
  }
  // Every channel off: silence of the full length.
  auto none = run(QStringLiteral(
      "vtrponchannelmap pad-mode=true out-channels=16 input-gains=\"0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\""), 4, 48, out);
  CHECK(none.size() == size_t(48 * 16));
  CHECK(std::all_of(none.begin(), none.end(), [](float v) { return v == 0.0F; }));
  // Mix: channel 1 off, only channel 2 reaches the output.
  auto mixOff = run(QStringLiteral(
      "vtrponchannelmap out-channels=2 matrix=\"1:1:1;2:2:1;1:2:1\" input-gains=\"0,1\""), 2, 48, out);
  CHECK(mixOff.size() >= 2 && near(mixOff[0], 0.0F) && near(mixOff[1], 0.02F));

  // Delay: 1 ms = 48 frames of silence first.
  auto delayed = run(QStringLiteral("vtrponchannelmap pad-mode=true out-channels=2 delay-ms=1"), 2, 96, out);
  CHECK(delayed.size() == size_t(96 * 2));
  if (delayed.size() == size_t(96 * 2)) {
    CHECK(near(delayed[0], 0.0F) && near(delayed[47 * 2], 0.0F));
    CHECK(near(delayed[48 * 2], 0.01F) && near(delayed[48 * 2 + 1], 0.02F));
  }

  // Settings helpers.
  CHECK(vtrpon::audioMatrixText(vtrpon::defaultStereoMatrix()) == QStringLiteral("1:1:1;2:2:1"));
  CHECK(near(vtrpon::trimTenthsDbToGain(-60), 0.501187F));
  CHECK(vtrpon::trimTenthsDbToGain(-600) == 0.0F);
  vtrpon::AudioRoutingConfig config = vtrpon::defaultAudioRoutingConfig();
  vtrpon::AudioRoutingConfig changed = config;
  changed.multichannel = true;
  changed.outputs.append(vtrpon::AudioIoOutput{});
  CHECK(vtrpon::audioRoutingNeedsRestart(config, changed));
  vtrpon::AudioRoutingConfig delayOnly = changed;
  delayOnly.outputs[0].delayMs = 40;
  CHECK(!vtrpon::audioRoutingNeedsRestart(changed, delayOnly));

  if (failures == 0) std::printf("audio channel map: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
