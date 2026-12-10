#pragma once

#include <gst/gst.h>

namespace vtrpon {

// VidDeck 1.36.0: follows an audio device's word clock with a smooth rate
// change instead of the audio sink's 20 ms jumps.
//
// Every pipeline runs on the PC clock. An audio device plays at its own word
// clock, a few dozen ppm off (a USB interface: about 40 ppm, 20 ms every
// 8 minutes). GStreamer's audio sink (slave-method=skew) corrects that by
// dropping or repeating 20 ms of sound at once, which can be heard as a click
// or a short crackle while a clip plays.
//
// "vtrpondriftfollow" sits right before the device sink (audioconvert and
// audioresample may follow it). When it finds a GStreamer audio sink
// downstream whose clock is not the pipeline clock, it turns the sink's own
// correction off (slave-method=none) and keeps the sound in step itself:
// it measures how far the device clock has moved from the PC clock, smooths
// the measurement over "response" seconds (default 30: wasapi2sink's clock
// counts frames handed to Windows and wanders a few ms), and changes the
// sample rate with a band-limited resampler so the sound is never cut (on a
// USB interface: within about +-100 ppm, 0.2 cents; at most 1000 ppm).
// The output timestamps carry the measured offset, so every sample still
// leaves the device at its PC-clock time (the picture stays in sync).
// Only an offset above 25 ms (a device that restarted) is fixed in one step.
//
// Without an audio sink downstream (NDI, fakesink) it passes buffers through.
//
// Readable properties for tests and logs: "active", "ppm" (applied rate
// change), "error-ms" (filtered offset still to follow), "offset-ms" (offset
// applied so far), "jumps", "raw-ms" (last reading), "synced" (1.36.1: the
// loop has settled after the device started; shown in the status bar). For tests and tuning:
// "test-ppm" forces a fixed rate change without a sink, "measure-only" reads
// the clocks without changing anything, "response" sets the loop time.
bool registerAudioDriftFollow();

} // namespace vtrpon
