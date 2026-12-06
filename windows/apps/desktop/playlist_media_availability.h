#pragma once

#include "playlist_model.h"

#include <QHash>

#include <memory>

class QTimer;
struct MediaAvailabilityScan;
struct MediaAvailabilityProbeJob;

// Owns the offline cache and worker lifecycle. Only snapshots cross into the
// worker; all model updates and notifications stay on the model's thread.
//
// VidDeck 1.23.1: each distinct path is probed by its own short-lived worker
// (at most kMaxConcurrentProbes at a time). A probe that does not answer in
// time no longer stops the whole check: it is reported as "timed out"
// (unknown), its slot is freed for the next path and the blocked OS call is
// left to finish on its own. A path never has more than one probe in flight.
// A timeout only marks clips offline when the file is not playing on ON AIR,
// DSK and was not confirmed available recently; "missing" (the probe
// answered false) always marks them offline.
class PlaylistMediaAvailability final {
public:
  PlaylistMediaAvailability(PlaylistModel *model,
                            PlaylistModel::MediaAvailabilityProbe probe, int timeoutMs);
  ~PlaylistMediaAvailability();

  bool isOffline(quint64 itemId) const;
  void setOffline(quint64 itemId, bool offline);
  void replaceOffline(QSet<quint64> offlineItemIds);
  void refresh();
  // Starts (or queues) a scan without the device-check notification that
  // refresh() emits. Used to confirm a playback failure with the probe.
  void requestScan();
  void invalidateScan();
  void requestShutdown();
  bool shutdownComplete() const;
  // True when a probe confirmed the path within the last few seconds.
  bool recentlyAvailable(const QString &filePath) const;
  // Paths currently in use by ON AIR or DSK, except exceptItemId.
  bool pathInUseByOutput(const QString &filePath, quint64 exceptItemId) const;

  static constexpr int kMaxConcurrentProbes = 4;

private:
  void startScan();
  void pump();
  void applyScan(const MediaAvailabilityScan &scan);

  PlaylistModel *model_;
  int timeoutMs_;
  PlaylistModel::MediaAvailabilityProbe probe_;
  QSet<quint64> offlineItemIds_;
  std::shared_ptr<MediaAvailabilityScan> scan_;
  // Probes whose OS call has not returned yet (including timed-out ones).
  QHash<QString, std::shared_ptr<MediaAvailabilityProbeJob>> inFlight_;
  // Monotonic time of the last probe that confirmed the path.
  QHash<QString, qint64> lastAvailableMs_;
  QTimer *resultTimer_ = nullptr;
  quint64 generation_ = 0;
  bool refreshRequested_ = false;
  bool shuttingDown_ = false;
};
