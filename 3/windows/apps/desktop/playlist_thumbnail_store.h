#pragma once

#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QSize>
#include <optional>

class QImage;
class PlaylistModel;
class MediaThumbnailer;
struct PlaylistItemState;

// Owns the cache and request lifetime for every playlist, including hidden tabs.
// MediaThumbnailer remains responsible for worker cancellation and request identity.
class PlaylistThumbnailStore final : public QObject
{
    Q_OBJECT
public:
    PlaylistThumbnailStore(PlaylistModel *model, bool enabled,
                           QObject *parent = nullptr);
    bool contains(quint64 itemId) const;
    QPixmap thumbnail(quint64 itemId) const;
    QString errorDetail(quint64 itemId) const;
    QSize sourceSize(quint64 itemId) const;
    std::optional<qint64> sourceDurationMs(quint64 itemId) const;
    QString sourceCodec(quint64 itemId) const;
    int sourceAudioChannels(quint64 itemId) const; // -1 = unknown
    QString sourceScan(quint64 itemId) const; // "60i", "30p" or empty
    void request(quint64 itemId);
    void setPreferAudioAlbumArt(bool prefer);
    void setThumbnail(quint64 itemId, const QImage &image,
                      const QString &errorDetail);

signals:
    void thumbnailChanged(quint64 itemId);

private:
    void invalidate(quint64 itemId);
    void releaseUnusedPixmaps();
    void startRequest(const PlaylistItemState &state);
    QHash<quint64, std::optional<qint64>> framePositionsById_;
    PlaylistModel *model_;
    MediaThumbnailer *thumbnailer_;
    QHash<quint64, QPixmap> thumbnailsById_;
    // VidDeck 1.23.1: clips of the same file get the same image; they share
    // one pixmap (keyed by QImage::cacheKey()) instead of a copy each.
    QHash<qint64, QPixmap> pixmapsByImageKey_;
    QHash<quint64, QString> errorsById_;
    QHash<quint64, QSize> sourceSizesById_;
    QHash<quint64, qint64> sourceDurationsById_;
    QHash<quint64, QString> sourceCodecsById_;
    QHash<quint64, int> sourceAudioChannelsById_;
    QHash<quint64, QString> sourceScansById_;
    bool preferAudioAlbumArt_ = false;
};
