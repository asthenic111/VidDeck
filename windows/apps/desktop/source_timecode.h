#pragma once

#include <QString>
#include <QtGlobal>

#include <functional>
#include <optional>

class QObject;

namespace vtrpon {

// Frame rate and embedded start timecode of a media file.
struct SourceTimecodeInfo {
  int fpsNumerator = 0;   // 0 = unknown (audio file, still image, probe failed)
  int fpsDenominator = 1;
  // Start timecode embedded in the file (QuickTime/MP4 "tmcd" track), as a
  // frame count at the nominal timecode rate.
  std::optional<qint64> startFrame;
  bool dropFrame = false;
  bool valid() const { return fpsNumerator > 0 && fpsDenominator > 0; }
};

// How a deck shows its time display.
enum class DeckTimeMode { Remaining = 0, Elapsed = 1, SourceTimecode = 2 };

// Blocking probe; call it off the GUI thread. Results are cached by path.
SourceTimecodeInfo probeSourceTimecode(const QString &path);
// Cached result, or nullopt when the path has not been probed yet.
std::optional<SourceTimecodeInfo> cachedSourceTimecode(const QString &path);

// Parses only the QuickTime/MP4 atoms (exposed for tests).
SourceTimecodeInfo parseQuickTimeTimecode(const QString &path);

// HH:MM:SS:FF (drop frame uses ';'). positionMs is the media position.
// includeStart adds the embedded start timecode.
QString formatSourceTimecode(qint64 positionMs, const SourceTimecodeInfo &info,
                             bool includeStart);
// HH:MM:SS.cc, used when no frame rate is known.
QString formatClockTime(qint64 ms);

// Frame-accurate stepping target (same rule as the EDIT player).
qint64 frameStepTargetMs(qint64 positionMs, int frameCount, int fpsNumerator,
                         int fpsDenominator);

DeckTimeMode nextDeckTimeMode(DeckTimeMode mode);

// VidDeck 1.17 ShowTime: what a counter shows for a Start / End range.
// Before Start the count runs up from minus (valueMs = time to Start);
// after End the count goes on (remaining: time past End) and is shown red.
struct ShowTimeCount {
  qint64 valueMs = 0;
  bool beforeStart = false;
  bool pastEnd = false;
};
ShowTimeCount showTimeCount(qint64 positionMs, qint64 startMs, qint64 endMs,
                            bool remaining);

// Probes on a worker thread and calls done on context's thread (skipped if
// context was destroyed). Cached paths call done immediately.
void requestSourceTimecode(const QString &path, QObject *context,
                           std::function<void(const SourceTimecodeInfo &)> done);

} // namespace vtrpon
