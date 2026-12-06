#pragma once

#include "playlist_item.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QThreadPool>
#include <QtGlobal>

#include <atomic>
#include <memory>
#include <optional>

struct MediaThumbnailResult {
  QImage image;
  PlaylistMediaType mediaType = PlaylistMediaType::Unknown;
  bool succeeded = false;
  QString errorDetail;
  QSize sourceSize;
  std::optional<qint64> sourceDurationMs;
  QString sourceCodec;
  // VidDeck 1.9: audio channels of the media (0 = no audio, -1 = unknown).
  int sourceAudioChannels = -1;
  // VidDeck 1.14.1: scan type and rate, for example "60i" or "30p"
  // (interlaced media shows the field rate). Empty when unknown.
  QString sourceScan;
};

MediaThumbnailResult generateMediaThumbnail(
    const QString &filePath, PlaylistMediaType mediaType,
    std::optional<qint64> durationMs = std::nullopt,
    const QSize &targetSize = QSize(120, 68),
    bool preferAudioAlbumArt = false,
    std::optional<qint64> framePositionMs = std::nullopt);

class MediaThumbnailer final : public QObject {
  Q_OBJECT

public:
  explicit MediaThumbnailer(QObject *parent = nullptr);
  ~MediaThumbnailer() override;

  MediaThumbnailer(const MediaThumbnailer &) = delete;
  MediaThumbnailer &operator=(const MediaThumbnailer &) = delete;

  void requestThumbnail(quint64 itemId, const QString &filePath,
                        PlaylistMediaType mediaType,
                        std::optional<qint64> durationMs = std::nullopt,
                        bool preferAudioAlbumArt = false,
                        std::optional<qint64> framePositionMs = std::nullopt);
  void cancelThumbnail(quint64 itemId);
  void cancelAllThumbnails();
  // Drops cached results of a file (for example when it went offline).
  void forgetFile(const QString &filePath);
  void requestShutdown();
  bool shutdownComplete();

  // VidDeck 1.23.1: clips that share a file share one thumbnail job and a
  // cached result. Bounded LRU of finished results, in KiB of image data.
  static constexpr int kResultCacheMaxKiB = 16 * 1024;
  static constexpr qint64 kResultCacheRecheckMs = 500;

signals:
  void thumbnailReady(quint64 itemId, const MediaThumbnailResult &result);

private:
  friend class MediaThumbnailerLifecycleTest;
  // One job per request key (file, media type and the options that change
  // the image); every clip waiting for it maps to the same job.
  struct PendingThumbnail {
    QString key;
    QString filePath;
    PlaylistMediaType mediaType = PlaylistMediaType::Unknown;
    std::optional<qint64> durationMs;
    bool preferAudioAlbumArt = false;
    std::optional<qint64> framePositionMs;
    std::atomic_bool canceled = false;
    // GUI thread only.
    int waitingItems = 0;
    // Written by the worker before the queued completion.
    qint64 fileSize = -1;
    qint64 fileModifiedMs = -1;
  };
  struct CachedThumbnail {
    MediaThumbnailResult result;
    qint64 fileSize = -1;
    qint64 fileModifiedMs = -1;
    qint64 checkedAtMs = 0;
  };

  void finishJob(const std::shared_ptr<PendingThumbnail> &job,
                 const MediaThumbnailResult &result);
  std::optional<MediaThumbnailResult> cachedResult(const QString &key,
                                                   const QString &filePath);

  // File requests are managed on this QObject's thread. Workers only read
  // their immutable request and its atomic cancellation flag.
  QHash<quint64, std::shared_ptr<PendingThumbnail>> pendingThumbnails_;
  QHash<QString, std::shared_ptr<PendingThumbnail>> jobsByKey_;
  QCache<QString, CachedThumbnail> resultCache_{kResultCacheMaxKiB};
  int jobsStarted_ = 0; // For tests: worker jobs started.
  QThreadPool workerPool_;
  std::atomic_bool shuttingDown_ = false;
};
