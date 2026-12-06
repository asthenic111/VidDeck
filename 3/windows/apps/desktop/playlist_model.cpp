#include "playlist_model.h"
#include "playlist_play_sequence.h"
#include "playlist_media_availability.h"

#include <QFileInfo>
#include <QRandomGenerator>

#include <algorithm>
#include <limits>
#include <utility>

namespace {

void setError(QString *errorDetail, const QString &message) {
  if (errorDetail) {
    *errorDetail = message;
  }
}

bool reserveItemId(quint64 referencedId, quint64 *nextItemId, QString *errorDetail) {
  if (referencedId == (std::numeric_limits<quint64>::max)()) {
    setError(errorDetail, QStringLiteral("The playlist clip ID range is exhausted."));
    return false;
  }
  *nextItemId = (std::max)(*nextItemId, referencedId + 1);
  return true;
}

bool reserveMacroItemIds(const QList<MacroDefinition> &macros,
                         const QString &documentId, quint64 *nextItemId,
                         QString *errorDetail) {
  for (const auto &macro : macros) {
    for (const auto &step : macro.steps) {
      // Disabled and incomplete steps still retain identity. A different
      // document's numbers must never exhaust this document's ID allocator.
      if (step.documentId != documentId) continue;
      if (!reserveItemId(step.itemId, nextItemId, errorDetail) ||
          !reserveItemId(step.settingsPatch.value(QStringLiteral("gotoTargetItemId"))
                             .toString().toULongLong(), nextItemId, errorDetail)) return false;
    }
  }
  return true;
}

bool validItemSettings(const PlaylistItemSettings &settings) {
  const bool validRepeatEndMode = [&settings] {
    switch (settings.repeatEndMode) {
    case PlaylistRepeatEndMode::Stop:
    case PlaylistRepeatEndMode::Pause:
    case PlaylistRepeatEndMode::Next:
    case PlaylistRepeatEndMode::Goto:
      return true;
    }
    return false;
  }();
  return settings.nominalAudioDelayFrames >= 0 && settings.nominalAudioDelayFrames <= 6 &&
         std::all_of(settings.channelTrimTenthsDb.begin(), settings.channelTrimTenthsDb.end(),
                     [](int trim) { return trim >= -600 && trim <= 120; }) &&
         settings.audioChannelMask >= -1 && settings.audioChannelMask <= 0xFFFF &&
         (!settings.thumbnailPositionMs || *settings.thumbnailPositionMs >= 0) &&
         (!settings.showStartMs || *settings.showStartMs >= 0) &&
         (!settings.showEndMs || *settings.showEndMs >= 0) &&
         (settings.aspectMode == PlaylistAspectMode::Fit ||
          settings.aspectMode == PlaylistAspectMode::Stretch ||
          settings.aspectMode == PlaylistAspectMode::Fill) &&
         settings.inPointMs >= 0 &&
         (!settings.outPointMs ||
          *settings.outPointMs > settings.inPointMs) &&
         settings.fadeInDurationMs >= kMinimumItemFadeDurationMs &&
         settings.fadeInDurationMs <= kMaximumItemFadeDurationMs &&
         settings.fadeOutDurationMs >= kMinimumItemFadeDurationMs &&
         settings.fadeOutDurationMs <= kMaximumItemFadeDurationMs &&
         settings.endCrossfadeDurationMs >= kMinimumItemFadeDurationMs &&
         settings.endCrossfadeDurationMs <= kMaximumItemFadeDurationMs &&
         settings.repeatCount >= kInfiniteItemRepeatCount &&
         settings.repeatCount <= kMaximumItemRepeatCount &&
         validRepeatEndMode &&
         settings.nominalVolumeTenthsDb >= kMinimumItemVolumeTenthsDb &&
         settings.nominalVolumeTenthsDb <= kMaximumItemVolumeTenthsDb;
}

bool validItemColor(PlaylistItemColor color) {
  switch (color) {
  case PlaylistItemColor::Default:
  case PlaylistItemColor::Red:
  case PlaylistItemColor::Yellow:
  case PlaylistItemColor::Blue:
  case PlaylistItemColor::Green:
    return true;
  }
  return false;
}

bool validMediaType(PlaylistMediaType mediaType) {
  switch (mediaType) {
  case PlaylistMediaType::Unknown:
  case PlaylistMediaType::Video:
  case PlaylistMediaType::Audio:
  case PlaylistMediaType::StillImage:
    return true;
  }
  return false;
}

bool validRegistrationSource(const PlaylistItemRegistration &item,
                             const QFileInfo &fileInfo) {
  switch (item.sourceType) {
  case PlaylistSourceType::File:
    return fileInfo.exists() && fileInfo.isFile();
  }
  return false;
}

bool mediaFileAvailable(const PlaylistItemState &item) {
  const QFileInfo fileInfo(item.filePath);
  return fileInfo.exists() && fileInfo.isFile();
}

} // namespace

PlaylistModel::PlaylistModel(QObject *parent)
    : PlaylistModel(parent, [](const QString &path) {
        const QFileInfo fileInfo(path);
        return fileInfo.exists() && fileInfo.isFile();
      }) {}

PlaylistModel::PlaylistModel(QObject *parent,
                             MediaAvailabilityProbe availabilityProbe, int availabilityTimeoutMs)
    : QObject(parent), playSequence_(std::make_unique<PlaylistPlaySequence>(this)),
      mediaAvailability_(std::make_unique<PlaylistMediaAvailability>(
          this, std::move(availabilityProbe), availabilityTimeoutMs)) {
  PlaylistState initialPlaylist;
  initialPlaylist.number = 1;
  playlistsByNumber_.insert(initialPlaylist.number, initialPlaylist);
  playlistOrder_.append(initialPlaylist.number);
  itemOrdersByPlaylist_.insert(initialPlaylist.number, {});
}

PlaylistModel::~PlaylistModel() = default;

quint64 PlaylistModel::addPendingMediaItem(const QString &path,
                                         int playlistNumber) {
  if (path.isEmpty() || !playlistsByNumber_.contains(playlistNumber) ||
      nextItemId_ == (std::numeric_limits<quint64>::max)()) return 0;
  const QFileInfo file(path); // Path manipulation only; no stat on the GUI thread.
  PlaylistItemState state;
  state.id = nextItemId_++;
  state.playlistNumber = playlistNumber;
  state.filePath = file.absoluteFilePath();
  state.displayName = file.fileName();
  state.sourceType = PlaylistSourceType::File;
  auto &order = itemOrdersByPlaylist_[playlistNumber];
  state.itemNumber = order.size() + 1;
  itemsById_.insert(state.id, state);
  conversionStatesById_.insert(state.id,
      {PlaylistItemConversionStage::AnalysisWaiting, 0});
  order.append(state.id);
  emit itemAdded(state.id);
  if (playlistNumber == activePlaylistNumber_) emit countChanged(itemCount());
  return state.id;
}

bool PlaylistModel::completePendingMediaItem(
    quint64 itemId, PlaylistMediaType mediaType,
    std::optional<qint64> durationMs) {
  const auto conversion = itemConversionState(itemId);
  auto item = itemsById_.find(itemId);
  if (item == itemsById_.end() || !conversion ||
      (conversion->stage != PlaylistItemConversionStage::AnalysisWaiting &&
       conversion->stage != PlaylistItemConversionStage::Analyzing) ||
      item->sourceType != PlaylistSourceType::File ||
      (mediaType != PlaylistMediaType::Video &&
       mediaType != PlaylistMediaType::Audio &&
       mediaType != PlaylistMediaType::StillImage) ||
      (durationMs && *durationMs <= item->settings.inPointMs)) return false;
  // File existence and discoverer validation belong to the worker. Preserve
  // identity, current position, and any display customization made meanwhile.
  item->mediaType = mediaType;
  item->settings.outPointMs = durationMs;
  setKnownMediaDuration(itemId, durationMs.value_or(-1));
  conversionStatesById_.remove(itemId);
  mediaAvailability_->setOffline(itemId, false);
  emit itemConversionStateChanged(itemId);
  emit itemReplaced(itemId);
  emit itemChanged(itemId);
  return true;
}

QList<quint64>
PlaylistModel::addItems(const QList<PlaylistItemRegistration> &items) {
  int addedCount = 0;
  QList<quint64> addedItemIds;
  for (const PlaylistItemRegistration &item : items) {
    const QFileInfo fileInfo(item.filePath);
    if (nextItemId_ == (std::numeric_limits<quint64>::max)() ||
        !validRegistrationSource(item, fileInfo) ||
        !validItemSettings(item.settings) || !validItemColor(item.color) ||
        !validMediaType(item.mediaType) ||
        (item.settings.gotoTargetItemId != 0 &&
         !itemsById_.contains(item.settings.gotoTargetItemId))) {
      continue;
    }

    PlaylistItemState state;
    state.id = nextItemId_++;
    state.playlistNumber = playlistsByNumber_.contains(item.playlistNumber)
                               ? item.playlistNumber
                               : activePlaylistNumber_;
    QVector<quint64> &itemOrder =
        itemOrdersByPlaylist_[state.playlistNumber];
    state.itemNumber = itemOrder.size() + 1;
    state.filePath = fileInfo.absoluteFilePath();
    state.displayName = item.displayName.isEmpty()
                            ? fileInfo.fileName()
                            : item.displayName;
    state.sourceType = item.sourceType;
    state.mediaType = item.mediaType;
    state.color = item.color;
    state.separatorBelow = item.separatorBelow;
    state.settings = item.settings;
    itemsById_.insert(state.id, state);
    if (item.conversionState) {
      PlaylistItemConversionState conversion = *item.conversionState;
      conversion.progressPermille =
          std::clamp(conversion.progressPermille, 0, 1000);
      conversionStatesById_.insert(state.id, conversion);
    }
    itemOrder.append(state.id);
    addedItemIds.append(state.id);
    if (state.playlistNumber == activePlaylistNumber_) {
      ++addedCount;
    }
    emit itemAdded(state.id);
  }
  if (addedCount > 0) {
    emit countChanged(itemCount());
  }
  return addedItemIds;
}

QList<quint64> PlaylistModel::addItemsAtomically(
    const QList<PlaylistItemRegistration> &items) {
  if (items.isEmpty()) {
    return {};
  }
  const quint64 availableIds =
      (std::numeric_limits<quint64>::max)() - nextItemId_;
  if (static_cast<quint64>(items.size()) > availableIds) {
    return {};
  }
  QList<PlaylistItemState> states;
  states.reserve(items.size());
  QHash<quint64, PlaylistItemConversionState> conversionStates;
  QHash<int, int> appendedCounts;
  quint64 candidateId = nextItemId_;
  for (const PlaylistItemRegistration &item : items) {
    const QFileInfo fileInfo(item.filePath);
    if (!validRegistrationSource(item, fileInfo) ||
        !validItemSettings(item.settings) || !validItemColor(item.color) ||
        !validMediaType(item.mediaType) ||
        (item.settings.gotoTargetItemId != 0 &&
         !itemsById_.contains(item.settings.gotoTargetItemId))) {
      return {};
    }

    PlaylistItemState state;
    state.id = candidateId++;
    state.playlistNumber = playlistsByNumber_.contains(item.playlistNumber)
                               ? item.playlistNumber
                               : activePlaylistNumber_;
    state.itemNumber = itemOrdersByPlaylist_[state.playlistNumber].size() +
                       appendedCounts.value(state.playlistNumber) + 1;
    state.filePath = fileInfo.absoluteFilePath();
    state.displayName = item.displayName.isEmpty()
                            ? fileInfo.fileName()
                            : item.displayName;
    state.sourceType = item.sourceType;
    state.mediaType = item.mediaType;
    state.color = item.color;
    state.separatorBelow = item.separatorBelow;
    state.settings = item.settings;
    states.append(state);
    if (item.conversionState) {
      PlaylistItemConversionState conversion = *item.conversionState;
      conversion.progressPermille =
          std::clamp(conversion.progressPermille, 0, 1000);
      conversionStates.insert(state.id, conversion);
    }
    ++appendedCounts[state.playlistNumber];
  }

  QList<quint64> added;
  added.reserve(states.size());
  int activeAddedCount = 0;
  nextItemId_ = candidateId;
  for (const PlaylistItemState &state : states) {
    itemsById_.insert(state.id, state);
    if (conversionStates.contains(state.id)) {
      conversionStatesById_.insert(state.id,
                                   conversionStates.value(state.id));
    }
    itemOrdersByPlaylist_[state.playlistNumber].append(state.id);
    added.append(state.id);
    activeAddedCount += state.playlistNumber == activePlaylistNumber_ ? 1 : 0;
  }
  for (quint64 itemId : added) {
    emit itemAdded(itemId);
  }
  if (activeAddedCount > 0) {
    emit countChanged(itemCount());
  }
  return added;
}

QList<quint64> PlaylistModel::replaceItemAtomically(
    quint64 itemId, const QList<PlaylistItemRegistration> &items) {
  const auto replaced = itemState(itemId);
  const int replacedRow = indexOf(itemId);
  if (!replaced || replacedRow < 0 || items.isEmpty() ||
      itemId == onAirItemId_ || itemId == cueItemId_ || itemId == dskItemId_ ||
      itemId == editItemId_) {
    return {};
  }

  const quint64 additionalItemCount =
      static_cast<quint64>(items.size() - 1);
  const quint64 availableIds =
      (std::numeric_limits<quint64>::max)() - nextItemId_;
  if (additionalItemCount > availableIds) {
    return {};
  }

  QList<PlaylistItemState> replacementStates;
  replacementStates.reserve(items.size());
  const bool replacingConversion = itemConversionInProgress(itemId);
  const QFileInfo originalFileInfo(replaced->filePath);
  const QString defaultPendingName = originalFileInfo.fileName();
  const bool renamedDuringConversion =
      replacingConversion && replaced->displayName != defaultPendingName;
  quint64 candidateId = nextItemId_;
  for (qsizetype index = 0; index < items.size(); ++index) {
    const PlaylistItemRegistration &registration = items.at(index);
    const QFileInfo fileInfo(registration.filePath);
    if (registration.conversionState ||
        !validRegistrationSource(registration, fileInfo) ||
        !validItemSettings(registration.settings) ||
        !validItemColor(registration.color) ||
        !validMediaType(registration.mediaType) ||
        (registration.settings.gotoTargetItemId != 0 &&
         !itemsById_.contains(registration.settings.gotoTargetItemId))) {
      return {};
    }

    PlaylistItemState state;
    state.id = index == 0 ? itemId : candidateId++;
    state.itemNumber = replacedRow + static_cast<int>(index) + 1;
    state.playlistNumber = replaced->playlistNumber;
    state.filePath = fileInfo.absoluteFilePath();
    state.displayName = registration.displayName.isEmpty()
                            ? fileInfo.fileName()
                            : registration.displayName;
    state.sourceType = registration.sourceType;
    state.mediaType = registration.mediaType;
    state.color = registration.color;
    state.separatorBelow = registration.separatorBelow;
    state.settings = registration.settings;
    if (replacingConversion) {
      // A pending item may be replaced by several items. Keep an edited
      // name on the first result, color on every result, and the separator
      // after the final result.
      if (index == 0 && renamedDuringConversion) {
        state.displayName = replaced->displayName;
      }
      state.color = replaced->color;
      state.separatorBelow =
          index == items.size() - 1 && replaced->separatorBelow;
    }
    replacementStates.append(state);
  }

  QVector<quint64> &itemOrder =
      itemOrdersByPlaylist_[replaced->playlistNumber];
  itemOrder.removeAt(replacedRow);
  itemsById_.remove(itemId);
  knownMediaDurationsById_.remove(itemId);
  mediaAvailability_->setOffline(itemId, false);
  conversionStatesById_.remove(itemId);
  currentPlayCountsById_.remove(itemId);

  QList<quint64> replacementIds;
  replacementIds.reserve(replacementStates.size());
  for (qsizetype index = 0; index < replacementStates.size(); ++index) {
    const PlaylistItemState &state = replacementStates.at(index);
    itemsById_.insert(state.id, state);
    if (replacingConversion && state.sourceType == PlaylistSourceType::File &&
        (state.mediaType == PlaylistMediaType::Video ||
         state.mediaType == PlaylistMediaType::Audio) &&
        state.settings.outPointMs) {
      setKnownMediaDuration(state.id, *state.settings.outPointMs);
    }
    itemOrder.insert(replacedRow + static_cast<int>(index), state.id);
    replacementIds.append(state.id);
  }
  nextItemId_ = candidateId;
  updateItemNumbers(replaced->playlistNumber, replacedRow);

  if (bulkUndo_) {
    for (const auto &change : bulkUndo_->settings) {
      if (change.itemId == itemId) bulkUndo_->replacedItemIds.insert(itemId);
    }
    for (const auto &change : bulkUndo_->playlists) {
      if (change.beforeOrder != change.afterOrder &&
          change.beforeOrder.contains(itemId)) {
        bulkUndo_->replacedItemIds.insert(itemId);
      }
    }
  }
  emit itemConversionStateChanged(itemId);
  emit itemReplaced(itemId);
  emit itemChanged(itemId);
  for (qsizetype index = 1; index < replacementIds.size(); ++index) {
    emit itemAdded(replacementIds.at(index));
  }
  if (replaced->playlistNumber == activePlaylistNumber_ &&
      replacementIds.size() != 1) {
    emit countChanged(itemCount());
  }
  return replacementIds;
}

bool PlaylistModel::moveItem(quint64 itemId, int offset) {
  if (offset != -1 && offset != 1) {
    return false;
  }
  const int previousRow = indexOf(itemId);
  if (previousRow < 0) {
    return false;
  }
  return moveItemTo(itemId, previousRow + offset);
}

bool PlaylistModel::moveItemTo(quint64 itemId, int targetRow) {
  const int previousRow = indexOf(itemId);
  const auto state = itemState(itemId);
  if (!state) {
    return false;
  }
  QVector<quint64> &itemOrder =
      itemOrdersByPlaylist_[state->playlistNumber];
  if (previousRow < 0 || targetRow < 0 || targetRow >= itemOrder.size() ||
      previousRow == targetRow) {
    return false;
  }
  itemOrder.move(previousRow, targetRow);
  updateItemNumbers(state->playlistNumber,
                    (std::min)(previousRow, targetRow),
                    (std::max)(previousRow, targetRow));
  emit itemMoved(itemId, previousRow, targetRow);
  return true;
}

bool PlaylistModel::moveItemToPlaylist(quint64 itemId,
                                       int targetPlaylistNumber,
                                       int targetInsertionRow) {
  const auto state = itemState(itemId);
  if (!state || !playlistsByNumber_.contains(targetPlaylistNumber)) {
    return false;
  }

  const int previousPlaylistNumber = state->playlistNumber;
  const int previousRow = indexOf(itemId);
  const int targetItemCount = itemCount(targetPlaylistNumber);
  if (previousRow < 0 || targetInsertionRow < 0 ||
      targetInsertionRow > targetItemCount) {
    return false;
  }

  if (previousPlaylistNumber == targetPlaylistNumber) {
    int targetRow = targetInsertionRow;
    if (targetRow > previousRow) {
      --targetRow;
    }
    return moveItemTo(itemId, targetRow);
  }

  QVector<quint64> &previousOrder =
      itemOrdersByPlaylist_[previousPlaylistNumber];
  QVector<quint64> &currentOrder =
      itemOrdersByPlaylist_[targetPlaylistNumber];
  previousOrder.removeAt(previousRow);
  currentOrder.insert(targetInsertionRow, itemId);

  auto item = itemsById_.find(itemId);
  item->playlistNumber = targetPlaylistNumber;
  updateItemNumbers(previousPlaylistNumber, previousRow);
  updateItemNumbers(targetPlaylistNumber, targetInsertionRow);

  emit itemMovedToPlaylist(itemId, previousPlaylistNumber, previousRow,
                           targetPlaylistNumber, targetInsertionRow);
  if (activePlaylistNumber_ == previousPlaylistNumber ||
      activePlaylistNumber_ == targetPlaylistNumber) {
    emit countChanged(itemCount());
  }
  return true;
}

quint64 PlaylistModel::copyItemToPlaylist(quint64 itemId,
                                          int targetPlaylistNumber,
                                          int targetInsertionRow) {
  const auto source = itemState(itemId);
  const int targetItemCount = itemCount(targetPlaylistNumber);
  if (!source || itemConversionInProgress(itemId) ||
      !playlistsByNumber_.contains(targetPlaylistNumber) ||
      targetInsertionRow < 0 || targetInsertionRow > targetItemCount ||
      nextItemId_ == (std::numeric_limits<quint64>::max)()) {
    return 0;
  }

  PlaylistItemState copied = *source;
  copied.id = nextItemId_++;
  copied.playlistNumber = targetPlaylistNumber;
  copied.itemNumber = targetInsertionRow + 1;
  itemsById_.insert(copied.id, copied);
  if (knownMediaDurationsById_.contains(itemId)) {
    knownMediaDurationsById_.insert(
        copied.id, knownMediaDurationsById_.value(itemId));
  }
  if (itemMediaOffline(itemId)) {
    mediaAvailability_->setOffline(copied.id, true);
  }
  itemOrdersByPlaylist_[targetPlaylistNumber].insert(targetInsertionRow,
                                                      copied.id);
  updateItemNumbers(targetPlaylistNumber, targetInsertionRow);

  emit itemAdded(copied.id);
  emit itemCopiedToPlaylist(itemId, copied.id, targetPlaylistNumber,
                            targetInsertionRow);
  if (activePlaylistNumber_ == targetPlaylistNumber) {
    emit countChanged(itemCount());
  }
  return copied.id;
}

bool PlaylistModel::applyBulkPlaybackOperation(
    int playlistNumber, PlaylistBulkPlaybackOperation operation) {
  if (!playlistsByNumber_.contains(playlistNumber)) {
    return false;
  }
  switch (operation) {
  case PlaylistBulkPlaybackOperation::PlayOnce:
  case PlaylistBulkPlaybackOperation::RepeatAll:
  case PlaylistBulkPlaybackOperation::Shuffle:
  case PlaylistBulkPlaybackOperation::StartPlayAll:
    break;
  default:
    return false;
  }

  const QVector<quint64> originalOrder =
      itemOrdersByPlaylist_.value(playlistNumber);
  for (const quint64 itemId : originalOrder) {
    if (!itemsById_.contains(itemId) ||
        settingsLockedItemIds_.contains(itemId) ||
        itemConversionInProgress(itemId)) {
      return false;
    }
  }

  QVector<quint64> desiredOrder = originalOrder;
  if (operation == PlaylistBulkPlaybackOperation::Shuffle) {
    for (int index = desiredOrder.size() - 1; index > 0; --index) {
      const int randomIndex = QRandomGenerator::global()->bounded(index + 1);
      desiredOrder.swapItemsAt(index, randomIndex);
    }
    if (desiredOrder.size() > 1 && desiredOrder == originalOrder) {
      std::rotate(desiredOrder.begin(), desiredOrder.begin() + 1,
                  desiredOrder.end());
    }
  }

  const bool pauseLast =
      operation == PlaylistBulkPlaybackOperation::PlayOnce;
  for (int row = 0; row < desiredOrder.size(); ++row) {
    const quint64 itemId = desiredOrder.at(row);
    auto item = itemsById_.find(itemId);
    PlaylistItemSettings settings = item->settings;
    settings.startMode = PlaylistStartMode::Play;
    if (operation != PlaylistBulkPlaybackOperation::StartPlayAll)
      settings.endMode = pauseLast && row + 1 == desiredOrder.size()
                           ? PlaylistEndMode::Pause
                           : PlaylistEndMode::Next;
    if (item->settings == settings) {
      continue;
    }
    item->settings = settings;
    emit itemChanged(itemId);
    emit itemSettingsChanged(itemId, settings);
  }

  for (int targetRow = 0; targetRow < desiredOrder.size(); ++targetRow) {
    const quint64 itemId = desiredOrder.at(targetRow);
    const int currentRow = indexOf(itemId);
    if (currentRow != targetRow && !moveItemTo(itemId, targetRow)) {
      return false;
    }
  }
  return true;
}

void PlaylistModel::rememberBulkOperation(const PlaylistModelSnapshot &before,
                                          int playlistNumber) {
  BulkUndo undo;
  QHash<int, QVector<quint64>> beforeOrders;
  QSet<quint64> removedIds;
  for (const auto &item : before.items) {
    beforeOrders[item.playlistNumber].append(item.id);
    if (item.playlistNumber == playlistNumber && !itemsById_.contains(item.id)) {
      undo.removedItems.append(item);
      removedIds.insert(item.id);
    }
  }
  for (const auto &item : before.items) {
    const auto current = itemState(item.id);
    if (!current) continue;
    auto previous = current->settings;
    if (item.playlistNumber == playlistNumber) {
      previous.startMode = item.settings.startMode;
      previous.endMode = item.settings.endMode;
    }
    if (removedIds.contains(item.settings.gotoTargetItemId) &&
        current->settings.gotoTargetItemId == 0) {
      previous.gotoTargetItemId = item.settings.gotoTargetItemId;
    }
    if (previous != current->settings) {
      undo.settings.append({item.id, previous, current->settings});
    }
  }
  for (const auto &playlist : before.playlists) {
    if (playlist.number != playlistNumber) continue;
    if (!playlistsByNumber_.contains(playlist.number)) {
      undo.removedPlaylist = playlist;
      undo.removedPlaylistIndex = before.playlists.indexOf(playlist);
    }
    const auto beforeOrder = beforeOrders.value(playlist.number);
    const auto afterOrder = itemOrdersByPlaylist_.value(playlist.number);
    if (beforeOrder != afterOrder) {
      undo.playlists.append({playlist.number, beforeOrder, afterOrder});
    }
  }
  // A no-op must not replace the last operation that can actually be undone.
  if (undo.settings.isEmpty() && undo.playlists.isEmpty() &&
      undo.removedItems.isEmpty() && !undo.removedPlaylist) {
    return;
  }
  bulkUndo_ = std::move(undo);
  emit bulkUndoAvailableChanged(true);
}

bool PlaylistModel::hasBulkUndo() const { return bulkUndo_.has_value(); }

bool PlaylistModel::undoBulkOperation(QString *errorDetail,
                                       bool *keptLaterChanges) {
  if (keptLaterChanges) *keptLaterChanges = false;
  if (!bulkUndo_) {
    setError(errorDetail, QStringLiteral("There is no playlist bulk operation to undo."));
    return false;
  }
  if (onAirItemId_ != 0 || dskItemId_ != 0 ||
      !conversionStatesById_.isEmpty()) {
    setError(errorDetail, QStringLiteral("Stop playout and wait for media imports before undoing."));
    return false;
  }
  // Build and validate the entire result before mutating anything. This is a
  // three-way comparison of only the fields owned by the bulk operation; the
  // current model supplies all other fields, playlists and runtime state.
  const BulkUndo undo = *bulkUndo_;
  auto desiredItems = itemsById_;
  auto desiredOrders = itemOrdersByPlaylist_;
  auto desiredPlaylists = playlistsByNumber_;
  auto desiredPlaylistOrder = playlistOrder_;
  if (undo.removedPlaylist) {
    const auto &playlist = *undo.removedPlaylist;
    if (desiredPlaylists.contains(playlist.number)) {
      setError(errorDetail, QStringLiteral("The deleted playlist number is already in use."));
      return false;
    }
    desiredPlaylists.insert(playlist.number, playlist);
    desiredOrders.insert(playlist.number, {});
    desiredPlaylistOrder.insert(
        std::min(undo.removedPlaylistIndex, int(desiredPlaylistOrder.size())),
        playlist.number);
  }
  bool keptChanges = false;
  QList<PlaylistItemState> restoredItems;
  QList<quint64> changedSettings;
  for (const auto &item : undo.removedItems) {
    if (desiredItems.contains(item.id) ||
        !desiredPlaylists.contains(item.playlistNumber)) {
      keptChanges = true;
      continue;
    }
    desiredItems.insert(item.id, item);
    restoredItems.append(item);
  }
  for (const auto &item : restoredItems) {
    auto &settings = desiredItems[item.id].settings;
    if (settings.gotoTargetItemId != 0 &&
        !desiredItems.contains(settings.gotoTargetItemId)) {
      // Keep later deletion of a GOTO destination when restoring a cleared row.
      settings.gotoTargetItemId = 0;
      keptChanges = true;
    }
  }
  for (const auto &change : undo.settings) {
    auto current = desiredItems.find(change.itemId);
    // Native sources restrict individual editing, but participate in bulk
    // playback operations. Match their explicit lock guard when undoing.
    if (current == desiredItems.end() ||
        settingsLockedItemIds_.contains(change.itemId) ||
        undo.replacedItemIds.contains(change.itemId)) {
      keptChanges = true;
      continue;
    }
    auto &settings = current->settings;
    const auto previousSettings = settings;
    const auto restoreField = [&keptChanges](auto &value, const auto &before,
                                             const auto &after) {
      if (before == after) return;
      if (value == after) {
        value = before;
      } else {
        keptChanges = true;
      }
    };
    restoreField(settings.startMode, change.before.startMode,
                   change.after.startMode);
    restoreField(settings.endMode, change.before.endMode, change.after.endMode);
    if (change.before.gotoTargetItemId == 0 ||
        desiredItems.contains(change.before.gotoTargetItemId)) {
      restoreField(settings.gotoTargetItemId, change.before.gotoTargetItemId,
                     change.after.gotoTargetItemId);
    } else if (change.before.gotoTargetItemId != change.after.gotoTargetItemId) {
      keptChanges = true;
    }
    if (settings != previousSettings) changedSettings.append(change.itemId);
  }
  for (const auto &change : undo.playlists) {
    bool locked = false;
    for (const auto id : itemOrdersByPlaylist_.value(change.number)) {
      locked |= settingsLockedItemIds_.contains(id);
    }
    auto playlist = desiredPlaylists.find(change.number);
    if (playlist == desiredPlaylists.end()) {
      keptChanges = true;
      continue;
    }
    if (change.beforeOrder == change.afterOrder) continue;
    auto &order = desiredOrders[change.number];
    if (change.afterOrder.isEmpty()) {
      // Clear: put the removed items back before items added afterwards.
      QVector<quint64> restoredOrder;
      for (const auto &item : restoredItems) {
        if (item.playlistNumber == change.number) restoredOrder.append(item.id);
      }
      order = restoredOrder + order;
      continue;
    }
    const QSet<quint64> originalIds(change.beforeOrder.cbegin(),
                                   change.beforeOrder.cend());
    QVector<quint64> survivingOrder;
    bool replaced = false;
    for (const quint64 id : std::as_const(order)) {
      if (originalIds.contains(id)) survivingOrder.append(id);
      replaced |= originalIds.contains(id) && undo.replacedItemIds.contains(id);
    }
    if (locked || replaced || survivingOrder != change.afterOrder) {
      // Ordering is one change: retain the later order, but still undo settings.
      keptChanges = true;
      continue;
    }
    int originalIndex = 0;
    for (auto &id : order) {
      if (originalIds.contains(id)) {
        id = change.beforeOrder.at(originalIndex++);
      }
    }
  }
  PlaylistModelSnapshot desired;
  desired.activePlaylistNumber = activePlaylistNumber_;
  for (const int number : desiredPlaylistOrder) {
    desired.playlists.append(desiredPlaylists.value(number));
    const auto order = desiredOrders.value(number);
    for (int row = 0; row < order.size(); ++row) {
      auto &item = desiredItems[order.at(row)];
      item.itemNumber = row + 1;
      desired.items.append(item);
    }
  }
  if (!canRestoreSnapshot(desired, errorDetail)) return false;

  struct ItemMove { quint64 id; int from; int to; };
  QList<ItemMove> moves;
  for (const auto &change : undo.playlists) {
    auto order = itemOrdersByPlaylist_.value(change.number);
    int restoredRow = 0;
    for (const auto &item : restoredItems) {
      if (item.playlistNumber == change.number) {
        order.insert(restoredRow++, item.id);
      }
    }
    const auto desiredOrder = desiredOrders.value(change.number);
    for (int row = 0; row < desiredOrder.size(); ++row) {
      const quint64 id = desiredOrder.at(row);
      const int from = order.indexOf(id);
      if (from != row) {
        order.move(from, row);
        moves.append({id, from, row});
      }
    }
  }

  // Commit before notifying observers. Do not reset the model: selection,
  // CUE/EDIT references, thumbnails and play counts belong to later operations.
  for (auto it = knownMediaDurationsById_.begin();
       it != knownMediaDurationsById_.end();) {
    const auto current = itemsById_.constFind(it.key());
    const auto desired = desiredItems.constFind(it.key());
    if (current == itemsById_.cend() || desired == desiredItems.cend() ||
        current->filePath != desired->filePath) {
      it = knownMediaDurationsById_.erase(it);
    } else {
      ++it;
    }
  }
  itemsById_ = std::move(desiredItems);
  itemOrdersByPlaylist_ = std::move(desiredOrders);
  playlistsByNumber_ = std::move(desiredPlaylists);
  playlistOrder_ = std::move(desiredPlaylistOrder);
  bulkUndo_.reset();
  for (const auto &item : restoredItems) {
    // Removed rows have no current availability result. Keep them unavailable
    // until the background file probe or live-source registration validates
    // them; a synchronous stat here can block Undo on an unresponsive share.
    mediaAvailability_->setOffline(item.id, true);
  }
  // Emit existing per-row notifications in their usual order so widgets can
  // update incrementally. All validation above is complete at this point.
  if (undo.removedPlaylist) emit playlistAdded(undo.removedPlaylist->number);
  for (const auto &item : restoredItems) emit itemAdded(item.id);
  for (const auto &move : moves) {
    emit itemMoved(move.id, move.from, move.to);
  }
  for (const auto id : changedSettings) {
    emit itemChanged(id);
    emit itemSettingsChanged(id, itemsById_.value(id).settings);
  }
  if (!restoredItems.isEmpty()) emit countChanged(itemCount());
  emit bulkUndoAvailableChanged(false);
  // itemAdded invalidates any older scan first, including reused IDs/paths.
  if (!restoredItems.isEmpty()) refreshMediaAvailability();
  if (keptLaterChanges) *keptLaterChanges = keptChanges;
  if (errorDetail) errorDetail->clear();
  return true;
}

bool PlaylistModel::removeItem(quint64 itemId) {
  const int previousRow = indexOf(itemId);
  const auto state = itemState(itemId);
  if (previousRow < 0 || !state || itemId == onAirItemId_) {
    return false;
  }
  QVector<quint64> &itemOrder =
      itemOrdersByPlaylist_[state->playlistNumber];
  itemOrder.removeAt(previousRow);
  itemsById_.remove(itemId);
  knownMediaDurationsById_.remove(itemId);
  mediaAvailability_->setOffline(itemId, false);
  conversionStatesById_.remove(itemId);
  currentPlayCountsById_.remove(itemId);
  updateItemNumbers(state->playlistNumber, previousRow);
  for (auto item = itemsById_.begin(); item != itemsById_.end(); ++item) {
    if (item->settings.gotoTargetItemId != itemId) {
      continue;
    }
    item->settings.gotoTargetItemId = 0;
    emit itemChanged(item->id);
    emit itemSettingsChanged(item->id, item->settings);
  }
  if (cueItemId_ == itemId) {
    clearCueItem();
  }
  if (dskItemId_ == itemId) {
    clearDskItem();
  }
  if (editItemId_ == itemId) {
    clearEditItem();
  }
  emit itemRemoved(itemId, previousRow);
  if (state->playlistNumber == activePlaylistNumber_) {
    emit countChanged(itemCount());
  }
  return true;
}

int PlaylistModel::itemCount() const {
  return itemCount(activePlaylistNumber_);
}

int PlaylistModel::itemCount(int playlistNumber) const {
  return itemOrdersByPlaylist_.value(playlistNumber).size();
}

quint64 PlaylistModel::itemIdAt(int row) const {
  return itemIdAt(activePlaylistNumber_, row);
}

quint64 PlaylistModel::itemIdAt(int playlistNumber, int row) const {
  const QVector<quint64> itemOrder =
      itemOrdersByPlaylist_.value(playlistNumber);
  return row >= 0 && row < itemOrder.size() ? itemOrder.at(row) : 0;
}

quint64 PlaylistModel::nextItemIdForPlayout(quint64 currentItemId,
                                            quint64 excludedItemId) const {
  return playSequence_->nextItemId(currentItemId, excludedItemId);
}

quint64 PlaylistModel::automaticEndTargetItemIdForPlayout(
    quint64 currentItemId, quint64 excludedItemId) const {
  return playSequence_->automaticEndTargetItemId(currentItemId, excludedItemId);
}

quint64 PlaylistModel::endTargetItemIdForPlayout(
    quint64 currentItemId, PlaylistEndMode endMode, quint64 excludedItemId) const {
  return playSequence_->endTargetItemId(currentItemId, endMode, excludedItemId);
}

PlaylistMapAnalysis PlaylistModel::analyzePlaySequence(
    quint64 startItemId,
    std::optional<PlaylistMapPlaybackProgress> playbackProgress,
    bool currentItemOnly) const {
  return playSequence_->analyze(startItemId, playbackProgress, currentItemOnly);
}

PlaylistTotalRemaining PlaylistModel::totalRemainingForPlayout(
    quint64 onAirItemId, PlaylistMapPlaybackProgress progress) const {
  return playSequence_->totalRemaining(onAirItemId, progress);
}

int PlaylistModel::indexOf(quint64 itemId) const {
  const auto state = itemState(itemId);
  return state ? itemOrdersByPlaylist_.value(state->playlistNumber)
                     .indexOf(itemId)
               : -1;
}

std::optional<PlaylistItemState>
PlaylistModel::itemState(quint64 itemId) const {
  const auto iterator = itemsById_.constFind(itemId);
  if (iterator == itemsById_.cend()) {
    return std::nullopt;
  }
  return iterator.value();
}

bool PlaylistModel::itemMediaOffline(quint64 itemId) const {
  return mediaAvailability_->isOffline(itemId);
}

void PlaylistModel::setFileMediaOffline(quint64 itemId) {
  const auto source = itemState(itemId);
  if (!source) return;
  // VidDeck 1.23.1: a playback/preview failure reported as "offline" may
  // only be a preparation timeout (busy disk, slow NAS). The failing clip is
  // always marked; clips sharing its file are left alone while that file is
  // playing on another output (for example the ON AIR clip loaded again in
  // EDIT) or a probe confirmed it a moment ago; a scan then asks the probe,
  // which marks every clip of a file that is really missing.
  const bool keepSharedClips =
      mediaAvailability_->pathInUseByOutput(source->filePath, itemId) ||
      mediaAvailability_->recentlyAvailable(source->filePath);
  QList<quint64> changed;
  for (const auto &item : std::as_const(itemsById_)) {
    if (item.filePath != source->filePath ||
        itemMediaOffline(item.id)) continue;
    if (item.id != itemId && keepSharedClips) continue;
    mediaAvailability_->setOffline(item.id, true);
    changed.append(item.id);
  }
  if (changed.isEmpty()) return;
  mediaAvailability_->invalidateScan();
  for (const auto id : changed) emit itemMediaAvailabilityChanged(id, true);
  if (keepSharedClips) mediaAvailability_->requestScan();
}

void PlaylistModel::refreshMediaAvailability() { mediaAvailability_->refresh(); }

std::optional<PlaylistItemConversionState>
PlaylistModel::itemConversionState(quint64 itemId) const {
  const auto conversion = conversionStatesById_.constFind(itemId);
  return conversion == conversionStatesById_.cend()
             ? std::nullopt
             : std::optional<PlaylistItemConversionState>{conversion.value()};
}

bool PlaylistModel::itemConversionInProgress(quint64 itemId) const {
  return conversionStatesById_.contains(itemId);
}

bool PlaylistModel::setItemConversionProgress(
    quint64 itemId, PlaylistItemConversionStage stage, int progressPermille) {
  auto conversion = conversionStatesById_.find(itemId);
  if (conversion == conversionStatesById_.end()) {
    return false;
  }
  const PlaylistItemConversionState updated{
      stage, std::clamp(progressPermille, 0, 1000)};
  if (conversion.value() == updated) {
    return true;
  }
  conversion.value() = updated;
  emit itemConversionStateChanged(itemId);
  return true;
}

int PlaylistModel::itemCurrentPlayCount(quint64 itemId) const {
  return currentPlayCountsById_.value(itemId, 0);
}

void PlaylistModel::setItemCurrentPlayCount(quint64 itemId,
                                            int currentPlayCount) {
  if (!itemsById_.contains(itemId) || currentPlayCount < 0 ||
      currentPlayCount > kMaximumItemRepeatCount ||
      itemCurrentPlayCount(itemId) == currentPlayCount) {
    return;
  }
  if (currentPlayCount == 0) {
    currentPlayCountsById_.remove(itemId);
  } else {
    currentPlayCountsById_.insert(itemId, currentPlayCount);
  }
  emit itemChanged(itemId);
}

bool PlaylistModel::setItemDisplayName(quint64 itemId,
                                       const QString &displayName) {
  auto item = itemsById_.find(itemId);
  const QString trimmedName = displayName.trimmed();
  if (item == itemsById_.end() || trimmedName.isEmpty()) {
    return false;
  }
  if (item->displayName == trimmedName) {
    return true;
  }
  item->displayName = trimmedName;
  emit itemChanged(itemId);
  return true;
}

bool PlaylistModel::setItemColor(quint64 itemId, PlaylistItemColor color) {
  auto item = itemsById_.find(itemId);
  if (item == itemsById_.end() || !validItemColor(color)) {
    return false;
  }
  if (item->color == color) {
    return true;
  }
  item->color = color;
  emit itemChanged(itemId);
  return true;
}

bool PlaylistModel::setItemSeparatorBelow(quint64 itemId,
                                          bool separatorBelow) {
  auto item = itemsById_.find(itemId);
  if (item == itemsById_.end()) {
    return false;
  }
  if (item->separatorBelow == separatorBelow) {
    return true;
  }
  item->separatorBelow = separatorBelow;
  emit itemChanged(itemId);
  return true;
}

void PlaylistModel::updateItemNumbers(int playlistNumber, int firstRow,
                                      int lastRow) {
  const QVector<quint64> &itemOrder =
      itemOrdersByPlaylist_[playlistNumber];
  if (itemOrder.isEmpty()) {
    return;
  }
  const int itemCount = static_cast<int>(itemOrder.size());
  firstRow = std::clamp(firstRow, 0, itemCount - 1);
  if (lastRow < 0) {
    lastRow = itemCount - 1;
  } else {
    lastRow = std::clamp(lastRow, firstRow, itemCount - 1);
  }

  for (int row = firstRow; row <= lastRow; ++row) {
    auto item = itemsById_.find(itemOrder.at(row));
    if (item != itemsById_.end()) {
      item->itemNumber = row + 1;
    }
  }
}

bool PlaylistModel::updateItemSettings(quint64 itemId,
                                       const PlaylistItemSettings &settings) {
  if (!validItemSettings(settings) ||
      (settings.gotoTargetItemId != 0 &&
       !itemsById_.contains(settings.gotoTargetItemId))) {
    return false;
  }
  auto iterator = itemsById_.find(itemId);
  if (iterator == itemsById_.end() || itemConversionInProgress(itemId) ||
      itemSettingsLocked(itemId) ||
      !itemSettingsWithinKnownDuration(itemId, settings)) {
    return false;
  }
  if (iterator->sourceType != PlaylistSourceType::File) {
    return false;
  }
  if (itemEditPointsLocked(itemId) &&
      (iterator->settings.inPointMs != settings.inPointMs ||
       iterator->settings.outPointMs != settings.outPointMs)) {
    return false;
  }
  if (iterator->settings == settings) {
    return true;
  }
  iterator->settings = settings;
  emit itemChanged(itemId);
  emit itemSettingsChanged(itemId, settings);
  return true;
}

void PlaylistModel::setKnownMediaDuration(quint64 itemId, qint64 durationMs) {
  const auto item = itemsById_.constFind(itemId);
  if (item == itemsById_.cend()) return;
  if (item->sourceType != PlaylistSourceType::File ||
      item->mediaType == PlaylistMediaType::StillImage) {
    knownMediaDurationsById_.remove(itemId);
    return;
  }
  if (durationMs > 0) {
    if (knownMediaDurationsById_.value(itemId) != durationMs)
      knownMediaDurationsById_.insert(itemId, durationMs);
  } else {
    knownMediaDurationsById_.remove(itemId);
  }
}

bool PlaylistModel::itemSettingsWithinKnownDuration(
    quint64 itemId, const PlaylistItemSettings &settings) const {
  if (!itemsById_.contains(itemId)) return false;
  const auto known = knownMediaDurationsById_.constFind(itemId);
  return known == knownMediaDurationsById_.cend() ||
         (settings.inPointMs < *known &&
          (!settings.outPointMs || *settings.outPointMs <= *known));
}

bool PlaylistModel::itemEditPointsLocked(quint64 itemId) const {
  const auto state = itemState(itemId);
  return itemId != 0 &&
         (itemId == onAirItemId_ ||
          itemSettingsLocked(itemId) ||
          (state && state->sourceType != PlaylistSourceType::File));
}

bool PlaylistModel::itemSettingsLocked(quint64 itemId) const {
  const auto state = itemState(itemId);
  return itemId != 0 &&
         (settingsLockedItemIds_.contains(itemId) ||
          (state && state->sourceType != PlaylistSourceType::File));
}

void PlaylistModel::setItemSettingsLocked(quint64 itemId, bool locked) {
  if (itemId == 0 || !itemsById_.contains(itemId) ||
      settingsLockedItemIds_.contains(itemId) == locked) {
    return;
  }
  if (locked) {
    settingsLockedItemIds_.insert(itemId);
  } else {
    settingsLockedItemIds_.remove(itemId);
  }
  emit itemSettingsLockChanged(itemId, locked);
}

quint64 PlaylistModel::onAirItemId() const { return onAirItemId_; }

QString PlaylistModel::onAirErrorDetail() const { return onAirErrorDetail_; }

void PlaylistModel::setOnAirItemId(quint64 itemId) {
  if ((itemId != 0 &&
       (!itemsById_.contains(itemId) || itemConversionInProgress(itemId))) ||
      (onAirItemId_ == itemId && onAirErrorDetail_.isEmpty())) {
    return;
  }
  const quint64 previousItemId = onAirItemId_;
  if (previousItemId != 0 && previousItemId != itemId) {
    setItemCurrentPlayCount(previousItemId, 0);
  }
  onAirItemId_ = itemId;
  onAirErrorDetail_.clear();
  emit onAirStateChanged(previousItemId, onAirItemId_);
}

void PlaylistModel::clearOnAirItem() { setOnAirItemId(0); }

void PlaylistModel::setOnAirError(const QString &detail) {
  if (onAirErrorDetail_ == detail) {
    return;
  }
  const quint64 itemId = onAirItemId_;
  onAirErrorDetail_ = detail;
  emit onAirStateChanged(itemId, itemId);
}

quint64 PlaylistModel::cueItemId() const { return cueItemId_; }

PlaylistCueState PlaylistModel::cueState() const { return cueState_; }

QString PlaylistModel::cueDetail() const { return cueDetail_; }

void PlaylistModel::setCueItemState(quint64 itemId, PlaylistCueState state,
                                    const QString &detail) {
  if ((itemId != 0 &&
       (!itemsById_.contains(itemId) || itemConversionInProgress(itemId))) ||
      (cueItemId_ == itemId && cueState_ == state && cueDetail_ == detail)) {
    return;
  }
  const quint64 previousItemId = cueItemId_;
  cueItemId_ = itemId;
  cueState_ = state;
  cueDetail_ = detail;
  emit cueStateChanged(previousItemId, cueItemId_);
}

void PlaylistModel::clearCueItem() {
  setCueItemState(0, PlaylistCueState::None);
}

quint64 PlaylistModel::dskItemId() const { return dskItemId_; }

void PlaylistModel::setDskItemId(quint64 itemId) {
  if ((itemId != 0 &&
       (!itemsById_.contains(itemId) || itemConversionInProgress(itemId))) ||
      dskItemId_ == itemId) {
    return;
  }
  const quint64 previousItemId = dskItemId_;
  dskItemId_ = itemId;
  emit dskStateChanged(previousItemId, dskItemId_);
}

void PlaylistModel::clearDskItem() { setDskItemId(0); }

quint64 PlaylistModel::editItemId() const { return editItemId_; }

void PlaylistModel::setEditItemId(quint64 itemId) {
  if ((itemId != 0 &&
       (!itemsById_.contains(itemId) || itemConversionInProgress(itemId))) ||
      editItemId_ == itemId) {
    return;
  }
  const quint64 previousItemId = editItemId_;
  editItemId_ = itemId;
  emit editStateChanged(previousItemId, editItemId_);
}

void PlaylistModel::clearEditItem() { setEditItemId(0); }

QList<PlaylistState> PlaylistModel::playlists() const {
  QList<PlaylistState> result;
  result.reserve(playlistOrder_.size());
  for (const int playlistNumber : playlistOrder_) {
    result.append(playlistsByNumber_.value(playlistNumber));
  }
  return result;
}

bool PlaylistModel::movePlaylist(int playlistNumber, int destinationIndex) {
  const int sourceIndex = playlistOrder_.indexOf(playlistNumber);
  if (sourceIndex < 0 || destinationIndex < 0 || destinationIndex >= userPlaylistCount()
      || isHiddenPlaylist(playlistNumber)) {
    return false;
  }
  if (sourceIndex != destinationIndex) {
    playlistOrder_.move(sourceIndex, destinationIndex);
    emit playlistOrderChanged();
  }
  return true;
}

void PlaylistModel::enableLibraryPlaylist() {
  libraryEnabled_ = true;
  ensureLibraryPlaylist(true);
}

int PlaylistModel::libraryPlaylistNumber() const {
  for (const int number : playlistOrder_)
    if (playlistsByNumber_.value(number).library) return number;
  return 0;
}

bool PlaylistModel::isLibraryPlaylist(int playlistNumber) const {
  return playlistNumber > 0 && playlistsByNumber_.value(playlistNumber).library;
}

bool PlaylistModel::isHiddenPlaylist(int playlistNumber) const {
  return playlistNumber > 0 && playlistsByNumber_.contains(playlistNumber)
      && playlistsByNumber_.value(playlistNumber).hidden();
}

int PlaylistModel::auxPlaylistNumber(int output) const {
  if (output <= 0) return 0;
  for (const int number : playlistOrder_)
    if (playlistsByNumber_.value(number).auxOutput == output) return number;
  return 0;
}

int PlaylistModel::auxOutputOfPlaylist(int playlistNumber) const {
  return playlistsByNumber_.value(playlistNumber).auxOutput;
}

int PlaylistModel::ensureAuxPlaylist(int output) {
  if (output < 2 || output > 3 || playlistOrder_.isEmpty()) return 0;
  if (const int existing = auxPlaylistNumber(output)) return existing;
  int largest = *std::max_element(playlistOrder_.cbegin(), playlistOrder_.cend());
  if (bulkUndo_ && bulkUndo_->removedPlaylist)
    largest = std::max(largest, bulkUndo_->removedPlaylist->number);
  if (largest == (std::numeric_limits<int>::max)()) return 0;
  PlaylistState state;
  state.number = largest + 1;
  state.name = QStringLiteral("OUT%1").arg(output);
  state.auxOutput = output;
  playlistsByNumber_.insert(state.number, state);
  playlistOrder_.append(state.number);
  itemOrdersByPlaylist_.insert(state.number, {});
  emit playlistAdded(state.number);
  if (normalizeHiddenPlaylistOrder()) emit playlistOrderChanged();
  return state.number;
}

quint64 PlaylistModel::auxItemForRow(int output, quint64 rowItemId) const {
  const int playlist = auxPlaylistNumber(output);
  if (!playlist || !rowItemId) return 0;
  for (const quint64 id : itemOrdersByPlaylist_.value(playlist)) {
    const auto it = itemsById_.constFind(id);
    if (it != itemsById_.cend() && it->rowItemId == rowItemId) return id;
  }
  return 0;
}

bool PlaylistModel::setItemRowItemId(quint64 itemId, quint64 rowItemId) {
  auto it = itemsById_.find(itemId);
  if (it == itemsById_.end()) return false;
  if (it->rowItemId == rowItemId) return true;
  it->rowItemId = rowItemId;
  emit itemChanged(itemId);
  return true;
}

bool PlaylistModel::normalizeHiddenPlaylistOrder() {
  QVector<int> order;
  QVector<int> aux;
  int library = 0;
  for (const int number : playlistOrder_) {
    const PlaylistState &state = playlistsByNumber_[number];
    if (state.library) library = number;
    else if (state.auxOutput > 0) aux.append(number);
    else order.append(number);
  }
  std::stable_sort(aux.begin(), aux.end(), [this](int a, int b) {
    return playlistsByNumber_.value(a).auxOutput < playlistsByNumber_.value(b).auxOutput;
  });
  order += aux;
  if (library) order.append(library);
  if (order == playlistOrder_) return false;
  playlistOrder_ = order;
  return true;
}

int PlaylistModel::userPlaylistCount() const {
  int count = 0;
  for (const int number : playlistOrder_)
    if (!playlistsByNumber_.value(number).hidden()) ++count;
  return count;
}

void PlaylistModel::ensureLibraryPlaylist(bool notify) {
  if (playlistOrder_.isEmpty()) return;
  if (libraryEnabled_ && !libraryPlaylistNumber()) {
    const int largest = *std::max_element(playlistOrder_.cbegin(), playlistOrder_.cend());
    if (largest == (std::numeric_limits<int>::max)()) return;
    const int library = largest + 1;
    PlaylistState state;
    state.number = library;
    state.name = QStringLiteral("MAL");
    state.library = true;
    playlistsByNumber_.insert(library, state);
    playlistOrder_.append(library);
    itemOrdersByPlaylist_.insert(library, {});
    if (notify) emit playlistAdded(library);
  }
  if (normalizeHiddenPlaylistOrder() && notify) emit playlistOrderChanged();
  if (isHiddenPlaylist(activePlaylistNumber_)) {
    for (const int number : playlistOrder_) {
      if (!playlistsByNumber_.value(number).hidden()) { activePlaylistNumber_ = number; break; }
    }
  }
}

int PlaylistModel::createPlaylist() {
  if (playlistOrder_.isEmpty()) {
    return 0;
  }
  int largestNumber =
      *std::max_element(playlistOrder_.cbegin(), playlistOrder_.cend());
  // Keep the deleted number free until the operation can no longer be undone.
  if (bulkUndo_ && bulkUndo_->removedPlaylist) {
    largestNumber = std::max(largestNumber, bulkUndo_->removedPlaylist->number);
  }
  if (largestNumber == (std::numeric_limits<int>::max)()) {
    return 0;
  }
  const int playlistNumber = largestNumber + 1;
  PlaylistState state;
  state.number = playlistNumber;
  playlistsByNumber_.insert(playlistNumber, state);
  // The hidden playlists (aux columns, MAL) stay last: new tabs go in front.
  int insertAt = int(playlistOrder_.size());
  for (int i = 0; i < playlistOrder_.size(); ++i)
    if (playlistsByNumber_.value(playlistOrder_.at(i)).hidden()) { insertAt = i; break; }
  playlistOrder_.insert(insertAt, playlistNumber);
  itemOrdersByPlaylist_.insert(playlistNumber, {});
  emit playlistAdded(playlistNumber);
  return playlistNumber;
}

bool PlaylistModel::removeEmptyPlaylist(int playlistNumber) {
  if (userPlaylistCount() <= 1 || !playlistsByNumber_.contains(playlistNumber)
      || itemCount(playlistNumber) != 0 || isHiddenPlaylist(playlistNumber)) {
    return false;
  }
  const int removedIndex = playlistOrder_.indexOf(playlistNumber);
  playlistOrder_.removeAt(removedIndex);
  playlistsByNumber_.remove(playlistNumber);
  itemOrdersByPlaylist_.remove(playlistNumber);
  if (activePlaylistNumber_ == playlistNumber) {
    setActivePlaylistNumber(playlistOrder_.at(
        std::min(removedIndex, userPlaylistCount() - 1)));
  }
  emit playlistRemoved(playlistNumber);
  return true;
}

int PlaylistModel::playlistDisplayNumber(int playlistNumber) const {
  const int index = playlistOrder_.indexOf(playlistNumber);
  return index < 0 ? playlistNumber : index + 1;
}

int PlaylistModel::playlistNumberAtPosition(int position) const {
  return position >= 1 && position <= playlistOrder_.size()
             ? playlistOrder_.at(position - 1) : 0;
}

int PlaylistModel::activePlaylistNumber() const {
  return activePlaylistNumber_;
}

bool PlaylistModel::setActivePlaylistNumber(int playlistNumber) {
  if (!playlistsByNumber_.contains(playlistNumber) || isHiddenPlaylist(playlistNumber)) {
    return false;
  }
  if (activePlaylistNumber_ == playlistNumber) {
    return true;
  }
  const int previousPlaylistNumber = activePlaylistNumber_;
  activePlaylistNumber_ = playlistNumber;
  emit activePlaylistChanged(previousPlaylistNumber, activePlaylistNumber_);
  emit countChanged(itemCount());
  return true;
}

QString PlaylistModel::playlistName(int playlistNumber) const {
  return playlistsByNumber_.value(playlistNumber).name;
}

bool PlaylistModel::setPlaylistName(int playlistNumber, const QString &name) {
  auto playlist = playlistsByNumber_.find(playlistNumber);
  if (playlist == playlistsByNumber_.end()) {
    return false;
  }
  if (playlist->name == name) {
    return true;
  }
  playlist->name = name;
  emit playlistNameChanged(playlistNumber, name);
  return true;
}

bool PlaylistModel::manualCrossfadeEnabled(int playlistNumber) const {
  return playlistsByNumber_.value(playlistNumber).manualCrossfadeEnabled;
}

void PlaylistModel::setManualCrossfadeEnabled(int playlistNumber, bool enabled) {
  auto it = playlistsByNumber_.find(playlistNumber);
  if (it != playlistsByNumber_.end()) it->manualCrossfadeEnabled = enabled;
}

qint64 PlaylistModel::manualCrossfadeDurationMs() const {
  return manualCrossfadeDurationMs_;
}

void PlaylistModel::setManualCrossfadeDurationMs(qint64 durationMs) {
  manualCrossfadeDurationMs_ = std::clamp(durationMs,
      kMinimumItemFadeDurationMs, kMaximumItemFadeDurationMs);
}

PlaylistModelSnapshot PlaylistModel::snapshot() const {
  PlaylistModelSnapshot result;
  result.documentId = documentId_;
  result.macros = macros_;
  result.nextItemId = nextItemId_;
  result.playlists = playlists();
  result.activePlaylistNumber = activePlaylistNumber_;
  result.manualCrossfadeDurationMs = manualCrossfadeDurationMs_;
  for (const int playlistNumber : playlistOrder_) {
    const QVector<quint64> &itemOrder =
        itemOrdersByPlaylist_[playlistNumber];
    for (const quint64 itemId : itemOrder) {
      const auto item = itemState(itemId);
      if (item) {
        result.items.append(*item);
      }
    }
  }
  return result;
}

QString PlaylistModel::documentId() const { return documentId_; }

QList<MacroDefinition> PlaylistModel::macros() const { return macros_; }

bool PlaylistModel::setMacros(const QList<MacroDefinition> &macros,
                              QString *errorDetail) {
  if (!MacroDocumentIo::validateDefinitions(macros, errorDetail)) return false;
  quint64 reservedNextId = nextItemId_;
  if (!reserveMacroItemIds(macros, documentId_, &reservedNextId, errorDetail)) return false;
  if (macros_ == macros) return true;
  nextItemId_ = reservedNextId;
  macros_ = macros;
  emit macrosChanged();
  return true;
}

QStringList PlaylistModel::macroReferenceErrors() const {
  QSet<quint64> itemIds;
  for (auto item = itemsById_.constBegin(); item != itemsById_.constEnd(); ++item)
    itemIds.insert(item.key());
  return MacroDocumentIo::referenceErrors(macros_, documentId_, itemIds);
}

std::optional<quint64> PlaylistModel::nextItemIdForSnapshot(
    const PlaylistModelSnapshot &snapshot, QString *errorDetail) {
  if (snapshot.nextItemId == 0) {
    setError(errorDetail, QStringLiteral("The next playlist clip ID must be positive."));
    return std::nullopt;
  }
  quint64 nextId = snapshot.nextItemId;
  for (const auto &item : snapshot.items)
    if (!reserveItemId(item.id, &nextId, errorDetail)) return std::nullopt;
  if (!reserveMacroItemIds(snapshot.macros, snapshot.documentId, &nextId, errorDetail))
    return std::nullopt;
  if (errorDetail) errorDetail->clear();
  return nextId;
}

bool PlaylistModel::canRestoreSnapshot(
    const PlaylistModelSnapshot &snapshot, QString *errorDetail) {
  if (QUuid(snapshot.documentId).isNull()) {
    setError(errorDetail, QStringLiteral("Invalid playlist document ID."));
    return false;
  }
  if (!MacroDocumentIo::validateDefinitions(snapshot.macros, errorDetail)) return false;
  if (!nextItemIdForSnapshot(snapshot, errorDetail)) return false;
  if (snapshot.manualCrossfadeDurationMs < kMinimumItemFadeDurationMs ||
      snapshot.manualCrossfadeDurationMs > kMaximumItemFadeDurationMs) {
    setError(errorDetail, QStringLiteral("Invalid manual crossfade duration."));
    return false;
  }
  if (snapshot.playlists.isEmpty()) {
    setError(errorDetail,
             QStringLiteral("The playlist document contains no playlists."));
    return false;
  }

  QSet<int> playlistNumbers;
  for (const PlaylistState &playlist : snapshot.playlists) {
    if (playlist.number <= 0) {
      setError(errorDetail,
               QStringLiteral("Playlist numbers must be positive."));
      return false;
    }
    if (playlistNumbers.contains(playlist.number)) {
      setError(errorDetail,
               QStringLiteral("Playlist number %1 is duplicated.")
                   .arg(playlist.number));
      return false;
    }
    playlistNumbers.insert(playlist.number);
  }
  if (!playlistNumbers.contains(snapshot.activePlaylistNumber)) {
    setError(errorDetail,
             QStringLiteral("The active playlist number does not exist."));
    return false;
  }

  QHash<int, int> itemCounts;
  QSet<quint64> itemIds;
  quint64 largestItemId = 0;
  for (const PlaylistItemState &item : snapshot.items) {
    if (item.id == 0 || itemIds.contains(item.id)) {
      setError(errorDetail,
               item.id == 0
                   ? QStringLiteral("Playlist clip ID 0 is invalid.")
                   : QStringLiteral("Playlist clip ID %1 is duplicated.")
                         .arg(item.id));
      return false;
    }
    if (!playlistNumbers.contains(item.playlistNumber)) {
      setError(errorDetail,
               QStringLiteral("Clip ID %1 refers to missing playlist %2.")
                   .arg(item.id)
                   .arg(item.playlistNumber));
      return false;
    }
    const int expectedItemNumber = itemCounts.value(item.playlistNumber) + 1;
    if (item.itemNumber != expectedItemNumber) {
      setError(errorDetail,
               QStringLiteral("Playlist %1 has an invalid clip order at ID %2.")
                   .arg(item.playlistNumber)
                   .arg(item.id));
      return false;
    }
    if (!validItemSettings(item.settings)) {
      setError(errorDetail,
               QStringLiteral("Clip ID %1 contains invalid settings.")
                   .arg(item.id));
      return false;
    }
    if (!validItemColor(item.color)) {
      setError(errorDetail,
               QStringLiteral("Clip ID %1 has an invalid display color.")
                   .arg(item.id));
      return false;
    }
    switch (item.mediaType) {
    case PlaylistMediaType::Unknown:
    case PlaylistMediaType::Video:
    case PlaylistMediaType::Audio:
    case PlaylistMediaType::StillImage:
      break;
    default:
      setError(errorDetail,
               QStringLiteral("Clip ID %1 has an invalid media type.")
                   .arg(item.id));
      return false;
    }

    if (item.sourceType == PlaylistSourceType::File) {
      if (item.filePath.trimmed().isEmpty()) {
        setError(errorDetail,
                 QStringLiteral("Clip ID %1 has no media file path.")
                     .arg(item.id));
        return false;
      }
    } else {
      setError(errorDetail,
               QStringLiteral("Clip ID %1 has an invalid source type.")
                   .arg(item.id));
      return false;
    }

    itemCounts[item.playlistNumber] = expectedItemNumber;
    itemIds.insert(item.id);
    largestItemId = (std::max)(largestItemId, item.id);
  }
  if (largestItemId == (std::numeric_limits<quint64>::max)()) {
    setError(errorDetail,
             QStringLiteral("The playlist clip ID range is exhausted."));
    return false;
  }
  for (const PlaylistItemState &item : snapshot.items) {
    if (item.settings.gotoTargetItemId != 0 &&
        !itemIds.contains(item.settings.gotoTargetItemId)) {
      setError(errorDetail,
               QStringLiteral("Clip ID %1 refers to missing GOTO target %2.")
                   .arg(item.id)
                   .arg(item.settings.gotoTargetItemId));
      return false;
    }
  }
  if (errorDetail) {
    errorDetail->clear();
  }
  return true;
}

bool PlaylistModel::restoreSnapshot(const PlaylistModelSnapshot &snapshot,
                                    QString *errorDetail, const QSet<quint64> *knownOfflineItems) {
  if (onAirItemId_ != 0 || cueItemId_ != 0 || dskItemId_ != 0 ||
      editItemId_ != 0 ||
      !settingsLockedItemIds_.isEmpty() ||
      !conversionStatesById_.isEmpty()) {
    setError(errorDetail,
             QStringLiteral("Playback references must be released before importing a playlist."));
    return false;
  }
  if (!canRestoreSnapshot(snapshot, errorDetail)) {
    return false;
  }

  QHash<quint64, PlaylistItemState> restoredItems;
  QSet<quint64> restoredOfflineItemIds;
  QHash<int, QVector<quint64>> restoredOrders;
  QHash<int, PlaylistState> restoredPlaylists;
  QVector<int> restoredPlaylistOrder;

  for (const PlaylistState &playlist : snapshot.playlists) {
    restoredPlaylists.insert(playlist.number, playlist);
    restoredPlaylistOrder.append(playlist.number);
    restoredOrders.insert(playlist.number, {});
  }
  for (PlaylistItemState item : snapshot.items) {
    if (item.sourceType == PlaylistSourceType::File) {
      const QFileInfo fileInfo(item.filePath);
      item.filePath = fileInfo.absoluteFilePath();
      if (item.displayName.isEmpty()) {
        item.displayName = fileInfo.fileName();
      }
      if (knownOfflineItems ? knownOfflineItems->contains(item.id) : !mediaFileAvailable(item)) {
        restoredOfflineItemIds.insert(item.id);
      }
    }
    restoredItems.insert(item.id, item);
    restoredOrders[item.playlistNumber].append(item.id);
  }

  itemsById_ = std::move(restoredItems);
  knownMediaDurationsById_.clear();
  documentId_ = snapshot.documentId;
  macros_ = snapshot.macros;
  mediaAvailability_->replaceOffline(std::move(restoredOfflineItemIds));
  conversionStatesById_.clear();
  currentPlayCountsById_.clear();
  itemOrdersByPlaylist_ = std::move(restoredOrders);
  playlistsByNumber_ = std::move(restoredPlaylists);
  playlistOrder_ = std::move(restoredPlaylistOrder);
  nextItemId_ = *nextItemIdForSnapshot(snapshot);
  activePlaylistNumber_ = snapshot.activePlaylistNumber;
  manualCrossfadeDurationMs_ = snapshot.manualCrossfadeDurationMs;
  ensureLibraryPlaylist(false);
  onAirItemId_ = 0;
  onAirErrorDetail_.clear();
  cueItemId_ = 0;
  cueState_ = PlaylistCueState::None;
  cueDetail_.clear();
  dskItemId_ = 0;
  editItemId_ = 0;
  settingsLockedItemIds_.clear();
  bulkUndo_.reset();
  emit bulkUndoAvailableChanged(false);
  emit modelReset();
  emit macrosChanged();
  if (errorDetail) {
    errorDetail->clear();
  }
  return true;
}

bool PlaylistModel::mergeSnapshot(const PlaylistModelSnapshot &target,
                                  QString *errorDetail) {
  if (!canRestoreSnapshot(target, errorDetail)) return false;
  const auto inUse = [this](quint64 id) {
    return id == onAirItemId_ || id == cueItemId_ || id == dskItemId_ ||
           id == editItemId_ || settingsLockedItemIds_.contains(id) ||
           conversionStatesById_.contains(id);
  };
  QHash<int, PlaylistState> targetPlaylists;
  QVector<int> targetOrder;
  int targetLibrary = 0;
  for (const PlaylistState &playlist : target.playlists) {
    targetPlaylists.insert(playlist.number, playlist);
    targetOrder.append(playlist.number);
    if (playlist.library) targetLibrary = playlist.number;
  }

  // 1. The library playlist may have another number here: give it the
  //    target's number (moving a clashing local playlist out of the way).
  const auto renumber = [this](int from, int to) {
    PlaylistState state = playlistsByNumber_.take(from);
    state.number = to;
    playlistsByNumber_.insert(to, state);
    itemOrdersByPlaylist_.insert(to, itemOrdersByPlaylist_.take(from));
    for (const quint64 id : itemOrdersByPlaylist_.value(to)) {
      auto item = itemsById_.find(id);
      if (item != itemsById_.end()) item->playlistNumber = to;
    }
    playlistOrder_[playlistOrder_.indexOf(from)] = to;
    if (activePlaylistNumber_ == from) activePlaylistNumber_ = to;
    emit playlistRemoved(from);
    emit playlistAdded(to);
  };
  const int localLibrary = libraryPlaylistNumber();
  if (targetLibrary && localLibrary && localLibrary != targetLibrary) {
    if (playlistsByNumber_.contains(targetLibrary)) {
      int spare = 1;
      for (const int number : playlistOrder_) spare = std::max(spare, number + 1);
      for (const int number : targetOrder) spare = std::max(spare, number + 1);
      renumber(targetLibrary, spare);
    }
    renumber(localLibrary, targetLibrary);
  }

  // 2. Playlists that are new here, and names / modes / crossfade.
  for (const int number : targetOrder) {
    const PlaylistState &wanted = targetPlaylists.value(number);
    if (!playlistsByNumber_.contains(number)) {
      playlistsByNumber_.insert(number, wanted);
      playlistOrder_.append(number);
      itemOrdersByPlaylist_.insert(number, {});
      emit playlistAdded(number);
      continue;
    }
    PlaylistState &current = playlistsByNumber_[number];
    if (current.name != wanted.name) {
      current.name = wanted.name;
      emit playlistNameChanged(number, wanted.name);
    }
    current.manualCrossfadeEnabled = wanted.manualCrossfadeEnabled;
    current.library = wanted.library;
    current.auxOutput = wanted.auxOutput;
  }

  // 3. Items gone in the target (unless this PC still uses them).
  QHash<quint64, PlaylistItemState> targetItems;
  for (const PlaylistItemState &item : target.items) targetItems.insert(item.id, item);
  for (const quint64 id : itemsById_.keys()) {
    if (targetItems.contains(id) || inUse(id)) continue;
    const PlaylistItemState state = itemsById_.value(id);
    QVector<quint64> &order = itemOrdersByPlaylist_[state.playlistNumber];
    const int row = int(order.indexOf(id));
    order.removeAt(row);
    itemsById_.remove(id);
    knownMediaDurationsById_.remove(id);
    mediaAvailability_->setOffline(id, false);
    currentPlayCountsById_.remove(id);
    emit itemRemoved(id, row);
  }

  // 4. New items, changed items, items in another playlist.
  for (const PlaylistItemState &wanted : target.items) {
    auto current = itemsById_.find(wanted.id);
    if (current == itemsById_.end()) {
      PlaylistItemState state = wanted;
      if (state.sourceType == PlaylistSourceType::File)
        state.filePath = QFileInfo(state.filePath).absoluteFilePath();
      itemsById_.insert(state.id, state);
      itemOrdersByPlaylist_[state.playlistNumber].append(state.id);
      if (!mediaFileAvailable(state)) mediaAvailability_->setOffline(state.id, true);
      emit itemAdded(state.id);
      continue;
    }
    if (current->playlistNumber != wanted.playlistNumber) {
      const int fromPlaylist = current->playlistNumber;
      QVector<quint64> &from = itemOrdersByPlaylist_[fromPlaylist];
      const int fromRow = int(from.indexOf(wanted.id));
      from.removeAt(fromRow);
      QVector<quint64> &to = itemOrdersByPlaylist_[wanted.playlistNumber];
      to.append(wanted.id);
      current->playlistNumber = wanted.playlistNumber;
      emit itemMovedToPlaylist(wanted.id, fromPlaylist, fromRow, wanted.playlistNumber,
                               int(to.size()) - 1);
    }
    PlaylistItemState comparable = wanted;
    comparable.itemNumber = current->itemNumber;
    comparable.filePath = QFileInfo(wanted.filePath).absoluteFilePath();
    if (*current == comparable) continue;
    const bool settingsChanged = current->settings != comparable.settings;
    const bool pathChanged = current->filePath != comparable.filePath;
    if (pathChanged && inUse(wanted.id)) comparable.filePath = current->filePath;
    *current = comparable;
    if (pathChanged) mediaAvailability_->setOffline(wanted.id, !mediaFileAvailable(*current));
    emit itemChanged(wanted.id);
    if (settingsChanged) emit itemSettingsChanged(wanted.id, current->settings);
  }

  // 5. Row order inside each playlist (items kept only here go last).
  for (const int number : targetOrder) {
    QVector<quint64> wantedOrder;
    for (const PlaylistItemState &item : target.items)
      if (item.playlistNumber == number) wantedOrder.append(item.id);
    std::stable_sort(wantedOrder.begin(), wantedOrder.end(), [&](quint64 a, quint64 b) {
      return targetItems.value(a).itemNumber < targetItems.value(b).itemNumber;
    });
    QVector<quint64> &order = itemOrdersByPlaylist_[number];
    for (int row = 0; row < wantedOrder.size(); ++row) {
      const int currentRow = int(order.indexOf(wantedOrder.at(row)));
      if (currentRow < 0 || currentRow == row) continue;
      order.move(currentRow, row);
      emit itemMoved(wantedOrder.at(row), currentRow, row);
    }
    updateItemNumbers(number, 0);
  }

  // 6. Playlists not in the target, once empty here; tab order; the rest.
  for (const int number : QVector<int>(playlistOrder_)) {
    if (targetPlaylists.contains(number) || !itemOrdersByPlaylist_.value(number).isEmpty() ||
        playlistsByNumber_.value(number).hidden())
      continue;
    playlistOrder_.removeAll(number);
    playlistsByNumber_.remove(number);
    itemOrdersByPlaylist_.remove(number);
    emit playlistRemoved(number);
  }
  QVector<int> order;
  for (const int number : targetOrder)
    if (playlistsByNumber_.contains(number)) order.append(number);
  for (const int number : playlistOrder_)
    if (!order.contains(number)) order.append(number);
  const QVector<int> previousOrder = playlistOrder_;
  playlistOrder_ = order;
  normalizeHiddenPlaylistOrder();
  if (playlistOrder_ != previousOrder) emit playlistOrderChanged();
  nextItemId_ = std::max(nextItemId_, *nextItemIdForSnapshot(target));
  if (manualCrossfadeDurationMs_ != target.manualCrossfadeDurationMs)
    setManualCrossfadeDurationMs(target.manualCrossfadeDurationMs);
  documentId_ = target.documentId;
  if (macros_ != target.macros) {
    macros_ = target.macros;
    emit macrosChanged();
  }
  if (playlistsByNumber_.contains(target.activePlaylistNumber) &&
      activePlaylistNumber_ != target.activePlaylistNumber)
    setActivePlaylistNumber(target.activePlaylistNumber);
  emit countChanged(itemCount());
  if (errorDetail) errorDetail->clear();
  return true;
}

void PlaylistModel::requestShutdown() { mediaAvailability_->requestShutdown(); }
bool PlaylistModel::shutdownComplete() const {
  return mediaAvailability_->shutdownComplete();
}
