#pragma once

#include <QList>
#include <QString>

namespace vtrpon {

// VidDeck 1.36.12: counters shown at the bottom of the ON AIR preview
// (View > Preview Guides). Each kind can be turned on separately.
enum PreviewCounterKind : int {
  PreviewCounterTimecode = 1 << 0,   // source timecode
  PreviewCounterRemaining = 1 << 1,  // remaining time of the clip on air
  PreviewCounterTotal = 1 << 2,      // remaining time to the end of the playlist
  PreviewCounterTimer = 1 << 3,      // whatever REMAIN TIMER shows
};

struct PreviewCounterItem {
  QString caption;
  QString text;
  bool alert = false;  // ending soon / past the ShowTime End (red, like REMAIN TIMER)
  bool operator==(const PreviewCounterItem &) const = default;
};

} // namespace vtrpon
