#pragma once

#include <QObject>
#include <QPoint>

#include <functional>

class QMenu;
class QWidget;
class PlaylistModel;
class PlaylistItemOperations;
class ControllerOperations;

class PlaylistContextMenu final : public QObject
{
public:
    PlaylistContextMenu(PlaylistModel *model, PlaylistItemOperations *itemOperations,
                        ControllerOperations *operations, QWidget *parent);
    void showItemContextMenu(quint64 itemId, const QPoint &globalPosition);
    // VidDeck: extra entries (multi-output assignment) added before showing.
    std::function<void(QMenu *, quint64)> extend;
    // VidDeck 1.24: entries at the top of the menu (multi-output details).
    std::function<void(QMenu *, quint64)> prefix;
private:
    void showPlaylistMap(quint64 itemId);
    void renameItemDisplayName(quint64 itemId);
    PlaylistModel *model_;
    PlaylistItemOperations *itemOperations_;
    ControllerOperations *operations_;
    QWidget *parentWidget_;
};
