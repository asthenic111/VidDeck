#pragma once

#include <QStringList>
#include <QWidget>

class PlaylistModel;
class PlaylistThumbnailStore;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QResizeEvent;
class QToolButton;

namespace vtrpon {

// VidDeck MAL (Media Asset Library): emergency clips under the ON AIR
// status. Selecting a clip never plays it; only TAKE puts it ON AIR (with the
// ON AIR crossfade setting) and RETURN puts the interrupted playlist row back.
// The TAKE / RETURN button deliberately has no keyboard shortcut.
class MediaLibraryPanel final : public QWidget {
  Q_OBJECT
public:
  MediaLibraryPanel(PlaylistModel *model, PlaylistThumbnailStore *thumbnails,
                    QWidget *parent = nullptr);
  quint64 selectedItemId() const;
  // libraryOnAir: a MAL clip is ON AIR. pendingItemId: TAKE waiting for the
  // clip to be prepared.
  void setTakeState(bool libraryOnAir, quint64 onAirItemId, quint64 pendingItemId);
  void retranslateUi();

signals:
  void takeRequested(quint64 itemId);
  void returnRequested();
  void editRequested(quint64 itemId);
  void filesDropped(const QStringList &paths);
  void addFilesRequested();
  void playlistItemDropped(quint64 itemId); // copy a playlist row into the MAL
  void removeRequested(quint64 itemId);

protected:
  void resizeEvent(QResizeEvent *event) override;

private:
  enum class ViewMode { Thumbnails, List };
  void rebuild();
  void updateItem(QListWidgetItem *item);
  void setViewMode(ViewMode mode);
  void updateButton();
  void showContextMenu(const QPoint &globalPosition);
  int libraryNumber() const;

  PlaylistModel *model_ = nullptr;
  PlaylistThumbnailStore *thumbnails_ = nullptr;
  QLabel *title_ = nullptr;
  QToolButton *thumbnailsButton_ = nullptr;
  QToolButton *listButton_ = nullptr;
  QToolButton *addButton_ = nullptr;
  QListWidget *list_ = nullptr;
  QLabel *emptyHint_ = nullptr;
  QPushButton *takeButton_ = nullptr;
  ViewMode viewMode_ = ViewMode::Thumbnails;
  bool libraryOnAir_ = false;
  quint64 onAirItemId_ = 0;
  quint64 pendingItemId_ = 0;
  bool rebuildQueued_ = false;
};

} // namespace vtrpon
