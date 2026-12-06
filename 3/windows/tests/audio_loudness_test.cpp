// VidDeck: vtrponloudness follows ITU-R BS.1770-4. A 1 kHz sine at -20 dBFS
// peak on both channels measures -20.0 LUFS (the K-weighting gain at 1 kHz is
// cancelled by the -0.691 offset); one channel alone is 3.01 dB lower.
#include "audio_loudness.h"

#include <gst/gst.h>

#include <cmath>
#include <cstdio>

namespace {

double measure(const char *description) {
  GError *error = nullptr;
  GstElement *pipeline = gst_parse_launch(description, &error);
  if (error) {
    std::fprintf(stderr, "parse: %s\n", error->message);
    g_error_free(error);
    return 999.0;
  }
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  GstBus *bus = gst_element_get_bus(pipeline);
  GstMessage *message = gst_bus_timed_pop_filtered(
      bus, 10 * GST_SECOND, GstMessageType(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
  const bool ok = message && GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS;
  if (message) gst_message_unref(message);
  gst_object_unref(bus);
  // Read before NULL: stopping resets the meter to the floor.
  const double value = ok ? vtrpon::readMomentaryLoudness(pipeline, "meter") : 999.0;
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(pipeline);
  return value;
}

bool near(const char *label, double value, double expected, double tolerance) {
  const bool ok = std::abs(value - expected) <= tolerance;
  std::printf("%s: %.2f LUFS (expected %.2f) %s\n", label, value, expected,
              ok ? "PASS" : "FAIL");
  return ok;
}

} // namespace

int main(int argc, char *argv[]) {
  gst_init(&argc, &argv);
  if (!vtrpon::registerAudioLoudness()) {
    std::fprintf(stderr, "FAIL: register vtrponloudness\n");
    return 1;
  }
  bool ok = true;
  // 2 s of tone; the last 400 ms window is full and steady.
  ok &= near("1 kHz -20 dBFS stereo",
             measure("audiotestsrc wave=sine freq=1000 volume=0.1 num-buffers=96 "
                     "samplesperbuffer=1000 ! audio/x-raw,format=F32LE,rate=48000,"
                     "channels=2,layout=interleaved ! vtrponloudness name=meter ! "
                     "fakesink sync=false"),
             -20.0, 0.1);
  ok &= near("silence",
             measure("audiotestsrc wave=silence num-buffers=96 samplesperbuffer=1000 ! "
                     "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
                     "vtrponloudness name=meter ! fakesink sync=false"),
             vtrpon::kLoudnessFloorLufs, 0.01);
  return ok ? 0 : 1;
}
