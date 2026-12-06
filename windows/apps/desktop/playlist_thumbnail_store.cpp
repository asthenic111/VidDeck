#include "playlist_thumbnail_store.h"
#include "media_thumbnailer.h"
#include "playlist_model.h"

PlaylistThumbnailStore::PlaylistThumbnailStore(PlaylistModel *model, bool enabled,
                                               QObject *parent)
    : QObject(parent), model_(model),
      thumbnailer_(enabled ? new MediaThumbnailer(this) : nullptr)
{
    if (thumbnailer_) {
        connect(thumbnailer_, &MediaThumbnailer::thumbnailReady, this,
                [this](quint64 id, const MediaThumbnailResult &result) {
            if (!model_->itemState(id)) return;
            sourceSizesById_.insert(id, result.sourceSize);
            sourceCodecsById_.insert(id, result.sourceCodec);
            sourceAudioChannelsById_.insert(id, result.sourceAudioChannels);
            sourceScansById_.insert(id, result.sourceScan);
            if (result.sourceDurationMs) {
                sourceDurationsById_.insert(id, *result.sourceDurationMs);
            } else {
                sourceDurationsById_.remove(id);
            }
            setThumbnail(id, result.image,
                         result.succeeded ? QString() : result.errorDetail);
        });
    }
    // VidDeck 1.11: the thumbnail frame chosen in EDIT. The old image stays
    // until the new one is ready.
    connect(model_, &PlaylistModel::itemSettingsChanged, this,
            [this](quint64 id, const PlaylistItemSettings &settings) {
        const auto state = model_->itemState(id);
        if (!thumbnailer_ || !state || state->mediaType != PlaylistMediaType::Video ||
            model_->itemMediaOffline(id) || model_->itemConversionInProgress(id) ||
            !framePositionsById_.contains(id) ||
            framePositionsById_.value(id) == settings.thumbnailPositionMs) return;
        startRequest(*state);
    });
    connect(model_, &PlaylistModel::itemRemoved, this,
            [this](quint64 id, int) { invalidate(id); });
    connect(model_, &PlaylistModel::itemReplaced, this, [this](quint64 id) {
        invalidate(id);
        emit thumbnailChanged(id);
    });
    connect(model_, &PlaylistModel::itemMediaAvailabilityChanged, this,
            [this](quint64 id, bool offline) {
        if (offline) {
            // The file may come back changed: do not reuse its cached result.
            if (thumbnailer_) {
                if (const auto state = model_->itemState(id))
                    thumbnailer_->forgetFile(state->filePath);
            }
            invalidate(id);
        } else {
            request(id);
        }
        emit thumbnailChanged(id);
    });
    connect(model_, &PlaylistModel::modelReset, this, [this] {
        if (thumbnailer_) {
            thumbnailer_->cancelAllThumbnails();
        }
        thumbnailsById_.clear();
        pixmapsByImageKey_.clear();
        framePositionsById_.clear();
        errorsById_.clear();
        sourceSizesById_.clear();
        sourceDurationsById_.clear();
        sourceCodecsById_.clear();
        sourceAudioChannelsById_.clear();
        sourceScansById_.clear();
    });
}

bool PlaylistThumbnailStore::contains(quint64 itemId) const
{
    return thumbnailsById_.contains(itemId);
}

QPixmap PlaylistThumbnailStore::thumbnail(quint64 itemId) const
{
    return thumbnailsById_.value(itemId);
}

QString PlaylistThumbnailStore::errorDetail(quint64 itemId) const
{
    return errorsById_.value(itemId);
}

QSize PlaylistThumbnailStore::sourceSize(quint64 itemId) const
{
    return sourceSizesById_.value(itemId);
}

std::optional<qint64> PlaylistThumbnailStore::sourceDurationMs(quint64 itemId) const
{
    const auto it = sourceDurationsById_.constFind(itemId);
    return it == sourceDurationsById_.cend() ? std::nullopt
                                            : std::optional<qint64>(*it);
}

QString PlaylistThumbnailStore::sourceCodec(quint64 itemId) const
{
    return sourceCodecsById_.value(itemId);
}

void PlaylistThumbnailStore::request(quint64 itemId)
{
    if (contains(itemId) || model_->itemMediaOffline(itemId)
        || model_->itemConversionInProgress(itemId)) {
        return;
    }
    const auto state = model_->itemState(itemId);
    if (thumbnailer_ && state) {
        startRequest(*state);
    }
}

void PlaylistThumbnailStore::startRequest(const PlaylistItemState &state)
{
    const bool video = state.mediaType == PlaylistMediaType::Video;
    const auto frame = video ? state.settings.thumbnailPositionMs : std::nullopt;
    framePositionsById_.insert(state.id, frame);
    thumbnailer_->requestThumbnail(state.id, state.filePath, state.mediaType,
                                   state.settings.outPointMs,
                                   preferAudioAlbumArt_ &&
                                       state.mediaType == PlaylistMediaType::Audio,
                                   frame);
}

void PlaylistThumbnailStore::setPreferAudioAlbumArt(bool prefer)
{
    if (preferAudioAlbumArt_ == prefer) return;
    preferAudioAlbumArt_ = prefer;
    for (const PlaylistItemState &item : model_->snapshot().items) {
        if (item.mediaType != PlaylistMediaType::Audio) continue;
        invalidate(item.id);
        emit thumbnailChanged(item.id);
    }
}

void PlaylistThumbnailStore::setThumbnail(quint64 itemId, const QImage &image,
                                          const QString &errorDetail)
{
    if (itemId == 0 || image.isNull() || !model_->itemState(itemId)) {
        return;
    }
    QPixmap pixmap = pixmapsByImageKey_.value(image.cacheKey());
    if (pixmap.isNull()) {
        pixmap = QPixmap::fromImage(image);
        pixmapsByImageKey_.insert(image.cacheKey(), pixmap);
    }
    thumbnailsById_.insert(itemId, pixmap);
    releaseUnusedPixmaps();
    errorsById_.insert(itemId, errorDetail);
    emit thumbnailChanged(itemId);
}

void PlaylistThumbnailStore::invalidate(quint64 itemId)
{
    if (thumbnailer_) {
        thumbnailer_->cancelThumbnail(itemId);
    }
    thumbnailsById_.remove(itemId);
    framePositionsById_.remove(itemId);
    errorsById_.remove(itemId);
    sourceSizesById_.remove(itemId);
    sourceDurationsById_.remove(itemId);
    sourceCodecsById_.remove(itemId);
    sourceAudioChannelsById_.remove(itemId);
    sourceScansById_.remove(itemId);
    releaseUnusedPixmaps();
}

void PlaylistThumbnailStore::releaseUnusedPixmaps()
{
    // A pixmap held only by this table belongs to no clip any more.
    for (auto it = pixmapsByImageKey_.begin(); it != pixmapsByImageKey_.end();) {
        if (it->isDetached()) it = pixmapsByImageKey_.erase(it);
        else ++it;
    }
}

QString PlaylistThumbnailStore::sourceScan(quint64 itemId) const
{
    return sourceScansById_.value(itemId);
}

int PlaylistThumbnailStore::sourceAudioChannels(quint64 itemId) const
{
    return sourceAudioChannelsById_.value(itemId, -1);
}
