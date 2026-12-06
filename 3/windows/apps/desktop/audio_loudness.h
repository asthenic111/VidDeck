#pragma once

#include <gst/gst.h>

namespace vtrpon {

// VidDeck: "vtrponloudness" is a pass-through element for stereo F32LE at
// 48 kHz that measures momentary loudness per ITU-R BS.1770-4 (K-weighting,
// 400 ms window updated every 100 ms). The latest value is exposed through
// the read-only "momentary" property in LUFS (-70 when silent or reset).
bool registerAudioLoudness();
// Reads "momentary" from the named element inside bin; -70 when missing.
double readMomentaryLoudness(GstElement *bin, const char *name);

inline constexpr double kLoudnessFloorLufs = -70.0;

} // namespace vtrpon
