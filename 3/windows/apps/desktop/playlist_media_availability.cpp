#include "playlist_media_availability.h"

#include <QDebug>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <exception>
#include <thread>
#include <utility>

namespace {
constexpr int kMediaAvailabilityCheckIntervalMs = 5000;
// VidDeck 1.23.1: a probe that times out does not mark a file offline when a
// probe confirmed the same file within this window (busy disk, slow NAS).
// A file that really disappeared answers "missing" and is marked at once; an
// unreachable share is marked once this window has passed.
constexpr qint64 kRecentlyAvailableMs = 20000;
qint64 monotonicMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

// One OS call for one path. Worker-owned values only: no QObject or model
// pointer crosses the thread boundary, so a blocked filesystem call cannot
// delay model destruction. Written by the worker before finished (release).
struct MediaAvailabilityProbeJob {
  QString path;
  qint64 startedMs = 0;
  bool available = false;
  bool failed = false;
  std::atomic_bool finished{false};
};

// GUI-thread bookkeeping of one scan over the playlist.
struct MediaAvailabilityScan {
  enum class Outcome { Available, Missing, TimedOut, Unknown };
  struct Item { quint64 id; QString filePath; };
  quint64 generation = 0;
  QList<Item> items;
  QStringList pendingPaths; // distinct paths not probed yet, in playlist order
  QHash<QString, std::shared_ptr<MediaAvailabilityProbeJob>> running;
  QHash<QString, Outcome> outcomes;
};

PlaylistMediaAvailability::PlaylistMediaAvailability(
    PlaylistModel *model, PlaylistModel::MediaAvailabilityProbe probe, int timeoutMs)
    : model_(model), timeoutMs_(timeoutMs), probe_(std::move(probe)) {
  auto *timer = new QTimer(model);
  timer->setInterval(kMediaAvailabilityCheckIntervalMs);
  timer->setTimerType(Qt::CoarseTimer);
  QObject::connect(timer, &QTimer::timeout, model,
                   [this] { refresh(); });
  timer->start();

  resultTimer_ = new QTimer(model);
  resultTimer_->setInterval(25);
  QObject::connect(resultTimer_, &QTimer::timeout, model,
                   [this] { pump(); });
  // Restore/Undo may reuse IDs. Reject old worker results even when the
  // replacement path happens to be identical.
  const auto invalidate = [this] { invalidateScan(); };
  QObject::connect(model, &PlaylistModel::itemAdded, model, invalidate);
  QObject::connect(model, &PlaylistModel::itemRemoved, model, invalidate);
  QObject::connect(model, &PlaylistModel::itemReplaced, model, invalidate);
  QObject::connect(model, &PlaylistModel::modelReset, model, invalidate);
}

// Detached probes keep only their own job; nothing to join or cancel here.
PlaylistMediaAvailability::~PlaylistMediaAvailability() = default;

bool PlaylistMediaAvailability::isOffline(quint64 itemId) const {
  return offlineItemIds_.contains(itemId);
}

void PlaylistMediaAvailability::setOffline(quint64 itemId, bool offline) {
  if (offline) offlineItemIds_.insert(itemId);
  else offlineItemIds_.remove(itemId);
}

void PlaylistMediaAvailability::replaceOffline(QSet<quint64> offlineItemIds) {
  offlineItemIds_ = std::move(offlineItemIds);
}

void PlaylistMediaAvailability::invalidateScan() {
  ++generation_;
  // The running scan is discarded on its next tick; no new probe starts for it.
  if (scan_) refreshRequested_ = true;
}

void PlaylistMediaAvailability::requestShutdown() {
  shuttingDown_ = true;
  refreshRequested_ = false;
  scan_.reset();
  if (resultTimer_) resultTimer_->stop();
}

bool PlaylistMediaAvailability::shutdownComplete() const {
  // Detached probes retain only value snapshots; shutdown need not wait for a NAS.
  return shuttingDown_ || !scan_;
}

bool PlaylistMediaAvailability::recentlyAvailable(const QString &filePath) const {
  const auto found = lastAvailableMs_.constFind(filePath);
  return found != lastAvailableMs_.cend() &&
         monotonicMs() - found.value() < kRecentlyAvailableMs;
}

bool PlaylistMediaAvailability::pathInUseByOutput(const QString &filePath,
                                                  quint64 exceptItemId) const {
  for (const quint64 id : {model_->onAirItemId_, model_->dskItemId_}) {
    if (id == 0 || id == exceptItemId) continue;
    const auto item = model_->itemsById_.constFind(id);
    if (item != model_->itemsById_.cend() && item->filePath == filePath) return true;
  }
  return false;
}

void PlaylistMediaAvailability::refresh() {
  if (shuttingDown_) return;
  emit model_->mediaAvailabilityCheckRequested();
  startScan();
}

void PlaylistMediaAvailability::requestScan() {
  if (shuttingDown_) return;
  startScan();
}

void PlaylistMediaAvailability::startScan() {
  if (scan_) {
    // At most one pending refresh, irrespective of timer/End Mode requests.
    refreshRequested_ = true;
    return;
  }
  for (auto it = inFlight_.begin(); it != inFlight_.end();) {
    if (it.value()->finished.load(std::memory_order_acquire)) it = inFlight_.erase(it);
    else ++it;
  }
  auto scan = std::make_shared<MediaAvailabilityScan>();
  scan->generation = generation_;
  QSet<QString> seenPaths;
  for (const auto &item : std::as_const(model_->itemsById_)) {
    if (model_->itemConversionInProgress(item.id)) continue;
    scan->items.append({item.id, item.filePath});
    // Clips that share a file need only one probe per scan.
    if (!seenPaths.contains(item.filePath)) {
      seenPaths.insert(item.filePath);
      scan->pendingPaths.append(item.filePath);
    }
  }
  if (scan->items.isEmpty()) return;
  refreshRequested_ = false;
  scan_ = scan;
  pump();
  if (scan_) resultTimer_->start();
}

void PlaylistMediaAvailability::pump() {
  using Outcome = MediaAvailabilityScan::Outcome;
  if (!scan_ || shuttingDown_) {
    scan_.reset();
    resultTimer_->stop();
    return;
  }
  if (scan_->generation != generation_) {
    scan_.reset();
    resultTimer_->stop();
    if (std::exchange(refreshRequested_, false)) startScan();
    return;
  }
  // Keep a reference: startScan() below may replace scan_.
  const auto keep = scan_;
  auto &scan = *keep;
  const qint64 now = monotonicMs();
  for (auto it = scan.running.begin(); it != scan.running.end();) {
    const auto &job = it.value();
    if (job->finished.load(std::memory_order_acquire)) {
      inFlight_.remove(job->path);
      const Outcome outcome = job->failed ? Outcome::Unknown
                              : job->available ? Outcome::Available
                                               : Outcome::Missing;
      if (outcome == Outcome::Available) lastAvailableMs_.insert(job->path, now);
      scan.outcomes.insert(it.key(), outcome);
      it = scan.running.erase(it);
    } else if (now - job->startedMs >= timeoutMs_) {
      // Timed out: free the slot. The job stays in inFlight_ until its OS
      // call returns, so the same path is never probed twice at once.
      scan.outcomes.insert(it.key(), Outcome::TimedOut);
      it = scan.running.erase(it);
    } else {
      ++it;
    }
  }
  for (qsizetype index = 0;
       index < scan.pendingPaths.size() && scan.running.size() < kMaxConcurrentProbes;) {
    const QString path = scan.pendingPaths.at(index);
    if (const auto previous = inFlight_.value(path)) {
      if (!previous->finished.load(std::memory_order_acquire)) {
        if (now - previous->startedMs >= timeoutMs_) {
          // Still blocked since an earlier scan: report it without waiting.
          scan.outcomes.insert(path, Outcome::TimedOut);
          scan.pendingPaths.removeAt(index);
        } else {
          ++index; // Probe again once the earlier call returns.
        }
        continue;
      }
      // An earlier (rejected) probe returned; start a fresh one.
      inFlight_.remove(path);
    }
    auto job = std::make_shared<MediaAvailabilityProbeJob>();
    job->path = path;
    job->startedMs = now;
    try {
      std::thread([job, probe = probe_] {
        try {
          job->available = probe(job->path);
        } catch (...) {
          // Keep the last known state if the probe itself cannot complete.
          job->failed = true;
        }
        job->finished.store(true, std::memory_order_release);
      }).detach();
    } catch (const std::exception &error) {
      qWarning() << "Could not start media availability probe:" << error.what();
      scan.outcomes.insert(path, Outcome::Unknown);
      scan.pendingPaths.removeAt(index);
      continue;
    }
    inFlight_.insert(path, job);
    scan.running.insert(path, job);
    scan.pendingPaths.removeAt(index);
  }
  if (!scan.running.isEmpty() || !scan.pendingPaths.isEmpty()) return;

  scan_.reset();
  resultTimer_->stop();
  const bool refreshRequested = std::exchange(refreshRequested_, false);
  applyScan(scan);
  if (refreshRequested) startScan();
}

void PlaylistMediaAvailability::applyScan(const MediaAvailabilityScan &scan) {
  using Outcome = MediaAvailabilityScan::Outcome;
  QSet<quint64> detectedOfflineItemIds;
  QSet<QString> listedPaths;
  for (const auto &item : scan.items) {
    listedPaths.insert(item.filePath);
    bool offline = offlineItemIds_.contains(item.id); // Unknown keeps the state.
    switch (scan.outcomes.value(item.filePath, Outcome::Unknown)) {
    case Outcome::Available:
      offline = false;
      break;
    case Outcome::Missing:
      offline = true;
      break;
    case Outcome::TimedOut:
      // "Did not answer" is not "missing": a file playing on an output or
      // confirmed a moment ago keeps its state.
      if (!pathInUseByOutput(item.filePath, 0) && !recentlyAvailable(item.filePath))
        offline = true;
      break;
    case Outcome::Unknown:
      break;
    }
    if (offline) detectedOfflineItemIds.insert(item.id);
  }
  for (auto it = lastAvailableMs_.begin(); it != lastAvailableMs_.end();) {
    if (listedPaths.contains(it.key())) ++it;
    else it = lastAvailableMs_.erase(it);
  }

  QList<quint64> changedItemIds;
  changedItemIds.reserve(offlineItemIds_.size() +
                         detectedOfflineItemIds.size());
  for (const quint64 itemId : offlineItemIds_) {
    if (!detectedOfflineItemIds.contains(itemId)) {
      changedItemIds.append(itemId);
    }
  }
  for (const quint64 itemId : detectedOfflineItemIds) {
    if (!offlineItemIds_.contains(itemId)) {
      changedItemIds.append(itemId);
    }
  }

  offlineItemIds_ = std::move(detectedOfflineItemIds);
  for (const quint64 itemId : std::as_const(changedItemIds)) {
    if (scan.generation != generation_) break;
    emit model_->itemMediaAvailabilityChanged(itemId,
                                               offlineItemIds_.contains(itemId));
  }
}
