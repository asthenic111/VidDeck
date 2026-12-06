#pragma once

// VidDeck 1.25: timeline of one MULTI row (OUT 1 / OUT 2 / OUT 3 clips).
// The row lasts as long as its longest clip. The longest clip plays from its
// IN; a shorter clip either loops for the whole row (Repeat) or plays once
// from its start position in the row, with black before and after (Once).

#include "playlist_item.h"

#include <QtGlobal>

#include <algorithm>
#include <array>

namespace vtrpon {

struct RowClipTiming {
  bool present = false;   // a clip on an enabled output
  bool still = false;     // still image (never seeked)
  qint64 durationMs = -1; // IN -> OUT, -1 = not known yet
  PlaylistRowTiming mode = PlaylistRowTiming::Once;
  qint64 startMs = 0;     // Once: start in the row
  // VidDeck 1.29: a Once clip shorter than the row shows its first frame
  // before its start (START MODE Pause; Play = black) and its last frame
  // after its end (END MODE Pause; other modes = black).
  bool holdFirst = false;
  bool holdLast = false;
};

struct RowTimeline {
  bool active = false; // MULTI and the row has at least one aux clip
  std::array<RowClipTiming, 3> clips{};
  qint64 lengthMs = -1; // longest known clip
  int longest = 0;      // its column (OUT 1 wins a tie)
  // VidDeck 1.26: the row ends with OUT 1 (PlaylistRowLength::Out1); longer
  // OUT 2 / OUT 3 clips are cut there.
  bool out1Length = false;

  // Fills lengthMs / longest from the clips.
  void finish() {
    lengthMs = -1;
    longest = 0;
    if (out1Length && clips[0].present && clips[0].durationMs > 0) {
      lengthMs = clips[0].durationMs;
      return;
    }
    for (int c = 0; c < 3; ++c) {
      const RowClipTiming &clip = clips[size_t(c)];
      if (clip.present && clip.durationMs > lengthMs) {
        lengthMs = clip.durationMs;
        longest = c;
      }
    }
  }
  bool isLongest(int column) const {
    return column == longest || lengthMs <= 0 || clips[size_t(column)].durationMs <= 0;
  }
};

struct RowClipPlacement {
  bool visible = true;   // false = not running (black unless showFrame)
  bool showFrame = false; // VidDeck 1.29: not running, the first / last frame stays
  qint64 offsetMs = 0;   // from the clip's IN
  bool beforeStart = false;
  bool afterEnd = false;
  bool loops = false;
  // For the counters ("ShowTime" of the clip inside the row): position in
  // the clip's own playing span (negative before it starts) and its length.
  qint64 spanPositionMs = 0;
  qint64 spanDurationMs = -1;
};

inline qint64 rowClipStartMs(const RowTimeline &timeline, int column) {
  const RowClipTiming &clip = timeline.clips[size_t(column)];
  if (timeline.isLongest(column) || clip.mode == PlaylistRowTiming::Repeat) return 0;
  return std::clamp<qint64>(clip.startMs, 0, (std::max)(qint64{0}, timeline.lengthMs - clip.durationMs));
}

inline RowClipPlacement placeRowClip(const RowTimeline &timeline, int column, qint64 rowTimeMs) {
  RowClipPlacement placement;
  const RowClipTiming &clip = timeline.clips[size_t(column)];
  if (!clip.present) {
    placement.visible = false;
    return placement;
  }
  const qint64 t = (std::max)(qint64{0}, rowTimeMs);
  const qint64 duration = clip.durationMs;
  if (timeline.isLongest(column)) {
    placement.offsetMs = clip.still ? 0 : t;
    placement.spanPositionMs = t;
    placement.spanDurationMs = duration;
    return placement;
  }
  if (clip.mode == PlaylistRowTiming::Repeat) {
    placement.loops = true;
    placement.offsetMs = clip.still ? 0 : t % duration;
    // The counter runs to the end of the row.
    placement.spanPositionMs = t;
    placement.spanDurationMs = timeline.lengthMs;
    return placement;
  }
  const qint64 start = rowClipStartMs(timeline, column);
  placement.spanPositionMs = t - start;
  placement.spanDurationMs = duration;
  // Cut at the end of the row (row length = OUT 1): the counter ends there.
  if (timeline.lengthMs > 0 && start + duration > timeline.lengthMs)
    placement.spanDurationMs = (std::max)(qint64{0}, timeline.lengthMs - start);
  if (t < start) {
    placement.visible = false;
    placement.beforeStart = true;
    placement.showFrame = clip.holdFirst;
  } else if (t >= start + duration && start + duration < timeline.lengthMs - 40) {
    placement.visible = false;
    placement.afterEnd = true;
    placement.showFrame = clip.holdLast;
    // The last frame (a frame before OUT) when it stays.
    placement.offsetMs = clip.still ? 0 : clip.holdLast ? (std::max)(qint64{0}, duration - 40) : duration;
  } else {
    // A clip that ends with the row holds its last frame there (END MODE).
    placement.offsetMs = clip.still ? 0 : (std::min)(t - start, duration);
  }
  return placement;
}

} // namespace vtrpon
