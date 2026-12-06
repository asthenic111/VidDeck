#pragma once


#include <QString>
#include <QtGlobal>

#include <optional>
#include <array>
#include <algorithm>
#include <cmath>

enum class PlaylistStartMode { Pause, Play };
enum class PlaylistEndMode { Stop, Pause, Repeat, Next, Goto };
enum class PlaylistRepeatEndMode { Stop, Pause, Next, Goto };
enum class PlaylistCueState { None, Pending, Loading, Ready, Error };
enum class PlaylistMediaType {
  Unknown,
  Video,
  Audio,
  StillImage,
};
// VidDeck 1.14.4: PDF and PowerPoint sources were removed; every item is a
// media file (video, still image or audio).
enum class PlaylistSourceType { File };
enum class PlaylistItemColor { Default, Red, Yellow, Blue, Green };
// How a File item's picture is mapped onto the 16:9 ON AIR canvas.
// Fit keeps the aspect ratio with bars (previous behavior), Stretch fills the
// canvas non-uniformly, and Fill keeps the aspect ratio and crops the overflow.
enum class PlaylistAspectMode { Fit, Stretch, Fill };
// VidDeck 1.25 (MULTI): how a clip shorter than its row plays. Once = one
// pass from rowStartMs of the row (black before and after); Repeat = loops
// for the whole row. The longest clip of the row always plays from 0.
enum class PlaylistRowTiming { Once, Repeat };
// VidDeck 1.26 (OUT 1 clip of a MULTI row): how long the row lasts when an
// OUT 2 / OUT 3 clip is longer than OUT 1. Longest: the row runs to the end
// of the longest clip (OUT 1 follows its row timing). Out1: the row ends
// with OUT 1 (longer clips are cut; END MODE, Fade Out and Crossfade of
// OUT 1 work as in a normal row).
enum class PlaylistRowLength { Longest, Out1 };
// Pending items wait for the background media probe.
enum class PlaylistItemConversionStage {
  AnalysisWaiting,
  Analyzing,
};

struct PlaylistItemConversionState {
  PlaylistItemConversionStage stage = PlaylistItemConversionStage::AnalysisWaiting;
  int progressPermille = 0;

  bool operator==(const PlaylistItemConversionState &) const = default;
};

inline constexpr qint64 kDefaultItemFadeDurationMs = 1000;
inline constexpr qint64 kMinimumItemFadeDurationMs = 100;
inline constexpr qint64 kMaximumItemFadeDurationMs = 60000;
inline constexpr int kInfiniteItemRepeatCount = 0;
inline constexpr int kMaximumItemRepeatCount = 9999;
inline constexpr int kMinimumItemVolumeTenthsDb = -960;
inline constexpr int kMaximumItemVolumeTenthsDb = 60;
inline constexpr int kDefaultItemVolumeTenthsDb = 0;

struct PlaylistItemSettings {
  qint64 inPointMs = 0;
  std::optional<qint64> outPointMs = std::nullopt;
  PlaylistStartMode startMode = PlaylistStartMode::Pause;
  PlaylistEndMode endMode = PlaylistEndMode::Pause;
  bool fadeInEnabled = false;
  qint64 fadeInDurationMs = kDefaultItemFadeDurationMs;
  bool fadeOutEnabled = false;
  qint64 fadeOutDurationMs = kDefaultItemFadeDurationMs;
  bool endCrossfadeEnabled = false;
  qint64 endCrossfadeDurationMs = kDefaultItemFadeDurationMs;
  quint64 gotoTargetItemId = 0;
  int repeatCount = kInfiniteItemRepeatCount;
  PlaylistRepeatEndMode repeatEndMode = PlaylistRepeatEndMode::Pause;
  int nominalVolumeTenthsDb = kDefaultItemVolumeTenthsDb;
  int nominalAudioDelayFrames = 0; // 0 = OFF, 1 ... 6 at 30 fps.
  // VidDeck: per media channel trims (1-16), tenths of dB; -600 = off.
  std::array<int, 16> channelTrimTenthsDb{};
  // VidDeck 1.8: media channels that play (bit i = channel i + 1).
  // -1 = automatic: channels 1/2 in 2CH mode, every channel in 16CH mode.
  int audioChannelMask = -1;
  PlaylistAspectMode aspectMode = PlaylistAspectMode::Fit;
  // VidDeck 1.11: source position of the playlist / Filler thumbnail frame
  // (video files). nullopt = automatic (near the start, skipping black).
  std::optional<qint64> thumbnailPositionMs = std::nullopt;
  // VidDeck 1.17 ShowTime: Start / End of the counters (remaining and
  // elapsed time) inside IN / OUT. Playback still runs IN -> OUT.
  // nullopt = the IN / OUT point.
  std::optional<qint64> showStartMs = std::nullopt;
  std::optional<qint64> showEndMs = std::nullopt;
  // VidDeck 1.25 (MULTI only): see PlaylistRowTiming. rowStartMs counts
  // from the start of the row (the longest clip's IN).
  PlaylistRowTiming rowTiming = PlaylistRowTiming::Once;
  qint64 rowStartMs = 0;
  // VidDeck 1.26 (OUT 1 clip only): see PlaylistRowLength.
  PlaylistRowLength rowLength = PlaylistRowLength::Longest;

  bool operator==(const PlaylistItemSettings &) const = default;
};

// VidDeck 1.17 ShowTime: the counter range, clamped into IN .. OUT.
// outEndMs is the effective OUT (the media end when OUT is not set).
struct PlaylistShowTimeRange {
  qint64 startMs = 0;
  qint64 endMs = 0;

  bool operator==(const PlaylistShowTimeRange &) const = default;
};

inline bool playlistShowTimeActive(const PlaylistItemSettings &settings) {
  return settings.showStartMs.has_value() || settings.showEndMs.has_value();
}

inline PlaylistShowTimeRange playlistShowTimeRange(const PlaylistItemSettings &settings,
                                                   qint64 outEndMs) {
  const qint64 in = (std::max)(settings.inPointMs, qint64{0});
  const qint64 out = (std::max)(outEndMs, in);
  const qint64 start = std::clamp(settings.showStartMs.value_or(in), in, out);
  const qint64 end = std::clamp(settings.showEndMs.value_or(out), start, out);
  return {start, end};
}

struct PlaylistItemRegistration {
  QString filePath;
  QString displayName;
  PlaylistSourceType sourceType = PlaylistSourceType::File;
  PlaylistMediaType mediaType = PlaylistMediaType::Unknown;
  PlaylistItemColor color = PlaylistItemColor::Default;
  bool separatorBelow = false;
  PlaylistItemSettings settings;
  int playlistNumber = 0;
  std::optional<PlaylistItemConversionState> conversionState = std::nullopt;
};

struct PlaylistItemState {
  quint64 id = 0;
  int itemNumber = 0;
  int playlistNumber = 0;
  QString filePath;
  QString displayName;
  PlaylistSourceType sourceType = PlaylistSourceType::File;
  PlaylistMediaType mediaType = PlaylistMediaType::Unknown;
  PlaylistItemColor color = PlaylistItemColor::Default;
  bool separatorBelow = false;
  PlaylistItemSettings settings;
  // VidDeck 1.24 multi-output: a clip of output column 2/3 belongs to the
  // row of this main-playlist clip (0 = an ordinary clip).
  quint64 rowItemId = 0;

  bool operator==(const PlaylistItemState &) const = default;
};

// A repeated overlap must release the outgoing deck before the following one.
// Durations below the supported fade minimum use a prepared CUT instead.
inline qint64 playlistRepeatCrossfadeDurationMs(const PlaylistItemState &item,
                                               qint64 endPositionMs,
                                               double rate = 1.0) {
  if (item.sourceType != PlaylistSourceType::File ||
      item.mediaType == PlaylistMediaType::Audio ||
      !item.settings.endCrossfadeEnabled ||
      endPositionMs <= item.settings.inPointMs || !std::isfinite(rate) || rate <= 0.0) {
    return 0;
  }
  const double maximumMs = (endPositionMs - item.settings.inPointMs) / rate / 2.0;
  const qint64 duration = static_cast<qint64>((std::min)(
      maximumMs, static_cast<double>(std::clamp(item.settings.endCrossfadeDurationMs,
          kMinimumItemFadeDurationMs, kMaximumItemFadeDurationMs))));
  return duration >= kMinimumItemFadeDurationMs ? duration : 0;
}

struct PlaylistState {
  int number = 0;
  QString name;
  bool manualCrossfadeEnabled = false;
  // VidDeck MAL (Media Asset Library): kept last in the playlist order and
  // never shown as a tab.
  bool library = false;
  // VidDeck 1.24 multi-output: 2 or 3 = the clips of that output column
  // (hidden like the MAL, rows linked by PlaylistItemState::rowItemId).
  int auxOutput = 0;
  bool hidden() const { return library || auxOutput > 0; }

  bool operator==(const PlaylistState &) const = default;
};
