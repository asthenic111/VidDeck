#pragma once

#include "audio_channel_map.h"

#include <QList>
#include <QString>

#include <array>

namespace vtrpon {

// Sources an extra output (IO) can take channels from.
// VidDeck 1.28.0 removed the BGM player (and its source).
enum class AudioRouteSource { Deck = 0, ProgramMix = 1 };
inline constexpr int kAudioRouteSourceCount = 2;
inline constexpr int kMaximumExtraAudioOutputs = 4;

using AudioMatrix = std::array<float, kAudioBusChannels * kAudioBusChannels>;

// One additional output device. Its channels are filled from the deck bus
// (media channels 1-16 of the ON AIR decks) and the stereo PROGRAM mix.
// VidDeck 1.14.2: an extra output whose deviceId is this goes to the main
// NDI output (all its channels) instead of a Windows audio device.
inline QString ndiAudioDeviceId() { return QStringLiteral("vtrpon:ndi"); }

struct AudioIoOutput {
  QString deviceId;   // WASAPI endpoint id (empty = system default)
  QString deviceName;
  int channels = 2;   // 1-16
  int delayMs = 0;    // alignment delay
  bool enabled = true;
  std::array<AudioMatrix, kAudioRouteSourceCount> matrices{};
  bool operator==(const AudioIoOutput &) const = default;
};

struct AudioRoutingConfig {
  // false = factory default: plain 2 ch stereo from media channels 1/2.
  bool multichannel = false;
  // Media channels -> PROGRAM L/R (the main ON AIR output). Default 1->L, 2->R.
  AudioMatrix mainMatrix{};
  int mainDelayMs = 0;
  // ON AIR master per-channel trims (tenths of dB, -600 = off .. +120).
  std::array<int, kAudioBusChannels> masterTrimTenthsDb{};
  QList<AudioIoOutput> outputs;
  // EDIT preview (PFL): first channel of its pair on the PFL device
  // (0 = channels 1/2, 2 = 3/4, ...).
  int pflChannelOffset = 0;
  bool operator==(const AudioRoutingConfig &) const = default;
};

AudioMatrix defaultStereoMatrix();
AudioRoutingConfig defaultAudioRoutingConfig();
AudioRoutingConfig savedAudioRoutingConfig();
void saveAudioRoutingConfig(const AudioRoutingConfig &config);
// Structural parts (devices, channel counts, source wiring) are applied when
// the PROGRAM audio output is created; gains and delays apply immediately.
bool audioRoutingNeedsRestart(const AudioRoutingConfig &before, const AudioRoutingConfig &after);

// VidDeck 1.8: channels of an item that play. mask -1 = automatic (1/2 in
// 2CH mode, all in 16CH mode).
int effectiveItemChannelMask(int mask, bool multichannel);
// Per-channel trims with unchecked channels muted.
std::array<float, kAudioBusChannels> itemChannelGains(const std::array<int, kAudioBusChannels> &trimTenthsDb,
                                                      int mask, bool multichannel);
// Same, using the saved 2CH / 16CH mode.
std::array<float, kAudioBusChannels> itemChannelGains(const std::array<int, kAudioBusChannels> &trimTenthsDb,
                                                      int mask);

// The main stereo matrix actually used (ignores customisation when the
// multichannel mode is off).
AudioMatrix effectiveMainMatrix(const AudioRoutingConfig &config);

float trimTenthsDbToGain(int tenthsDb);
std::array<float, kAudioBusChannels> trimGains(const std::array<int, kAudioBusChannels> &tenthsDb);

} // namespace vtrpon
