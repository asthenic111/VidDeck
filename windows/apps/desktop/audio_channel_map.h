#pragma once

#include <QString>
#include <QVector>

#include <gst/gst.h>

#include <array>

namespace vtrpon {

// Width of the multichannel program bus (source channels 1-16).
inline constexpr int kAudioBusChannels = 16;
inline constexpr int kMaximumIoDelayMs = 2000;

// "vtrponchannelmap": F32LE 48 kHz, 1-16 channels in, out-channels out.
//  pad-mode=true  : channel i -> i, missing channels silent; a mono source is
//                   also copied to channel 2 so the default stereo pair works.
//  pad-mode=false : out[o] = sum(in[i] * input-gains[i] * matrix[i][o]).
//  delay-ms       : signal delay applied to the output (per-output alignment).
bool registerAudioChannelMap();

// matrix text: "in:out:gain;..." with 1-based channel numbers.
QString audioMatrixText(const std::array<float, kAudioBusChannels * kAudioBusChannels> &matrix);
QString audioGainsText(const std::array<float, kAudioBusChannels> &gains);

// Reads per-channel peak values (dBFS, floor -60) from a "level" message
// structure. Returns the number of channels read (0 on failure).
int readLevelPeaks(const GstStructure *structure, std::array<double, kAudioBusChannels> &peaksDb);

} // namespace vtrpon
