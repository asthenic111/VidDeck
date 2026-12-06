#pragma once

#include "playlist_item.h"
#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include "playlist_view_roles.h"

#include <QColor>
#include <QRect>

#include <array>
#include <functional>

class QObject;
class QAbstractItemDelegate;
enum class PlaylistMapStopReason;

namespace playlist_view {
QAbstractItemDelegate *createPlaylistItemDelegate(QObject *parent);
QString conversionStageText(PlaylistItemConversionStage stage);
QString conversionStatusText(const PlaylistItemConversionState &state);
QString mediaTypeName(PlaylistMediaType mediaType);
QString playlistItemColorName(PlaylistItemColor color);
QIcon playlistItemColorIcon(PlaylistItemColor color);
QPixmap createThumbnailPlaceholder(const PlaylistItemState &state);
QString formatPlaylistPoint(qint64 pointMs);
QString formatItemPoints(const PlaylistItemSettings &settings);
QString formatItemStartMode(const PlaylistItemSettings &settings);
QString formatItemVolume(const PlaylistItemSettings &settings);
QString formatItemModes(const PlaylistItemSettings &settings, int currentPlayCount);
QString playlistMapStopReasonText(PlaylistMapStopReason reason);
const QIcon &statusIcon(StatusIconState state);
QIcon createPlaylistViewModeIcon(bool tileView);
} // namespace playlist_view

namespace vtrpon {
// VidDeck: extra badges per row (multi-output assignments, e.g. "OUT2").
void setPlaylistBadgeProvider(std::function<QStringList(quint64)> provider);

// VidDeck 1.24 multi-output: the playlist shows one row per main clip with
// three cells (OUT1 = the clip itself, OUT2 / OUT3 = its linked clips) and
// START / END icons. The view property "multiRowMode" switches it on.
struct MultiRowCell {
  QPixmap thumbnail;
  bool present = false;   // false = empty cell (black)
  bool offline = false;
  bool loading = false;   // VidDeck 1.35.0: media still being read
  bool solo = false;      // SOLO playing on its output
  bool edit = false;      // loaded in EDIT
  QString soloText;       // e.g. "SOLO 00:41"
};
// column 1 = OUT2, 2 = OUT3 (column 0 uses the row's own data).
void setMultiRowCellProvider(std::function<MultiRowCell(quint64, int)> provider);
MultiRowCell multiRowCell(quint64 rowItemId, int column);
QColor multiOutputColumnColor(int column); // teal / orange / purple
// VidDeck 1.35.0: "LOADING" badge (moving bar) over a thumbnail area.
void drawMediaLoading(QPainter *painter, const QRect &rect, const QFont &baseFont);
// True once after a LOADING badge was painted (drives the animation).
bool takeMediaLoadingPainted();

struct MultiRowGeometry {
  QRect number;
  std::array<QRect, 3> cells;
  QRect startIcon;
  QRect endIcon;
};
MultiRowGeometry multiRowGeometry(const QRect &rowRect);
int multiRowHeight(int rowWidth);
} // namespace vtrpon
