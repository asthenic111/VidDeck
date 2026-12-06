#include "scroll_hint_overlay.h"
#include "media_library_panel.h"

#include "controller_scaling.h"
#include "controller_settings.h"
#include "language_text.h"
#include "playlist_model.h"
#include "playlist_thumbnail_store.h"
#include "playlist_view_roles.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QIcon>
#include <QResizeEvent>
#include <QSettings>
#include <QSignalBlocker>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <QEvent>

#include <algorithm>
#include <functional>

namespace vtrpon {
namespace {

constexpr int kItemIdRole = Qt::UserRole + 1;
constexpr int kOnAirRole = Qt::UserRole + 2;
constexpr int kPendingRole = Qt::UserRole + 3;

QString durationText(qint64 ms) {
  if (ms <= 0) return {};
  const qint64 s = ms / 1000;
  return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
                         .arg(s % 60, 2, 10, QLatin1Char('0'))
                   : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QStringList localFiles(const QMimeData *mime) {
  QStringList paths;
  if (!mime || !mime->hasUrls()) return paths;
  for (const QUrl &url : mime->urls())
    if (url.isLocalFile()) paths << url.toLocalFile();
  return paths;
}

quint64 playlistItemFromMime(const QMimeData *mime) {
  if (!mime || !mime->hasFormat(playlist_view::kPlaylistItemMimeType)) return 0;
  bool ok = false;
  const quint64 id = mime->data(playlist_view::kPlaylistItemMimeType).toULongLong(&ok);
  return ok ? id : 0;
}

constexpr int kDurationRole = Qt::UserRole + 4;
constexpr int kThumbnailModeRole = Qt::UserRole + 5;

// Paints the whole item (the skin's item style would clip the thumbnail):
// thumbnail, name, duration, selection and the ON AIR / CUE frame.
class LibraryDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  // VidDeck: thumbnail tiles are sized to fill the list width (see
  // fitLibraryGrid); 124 x 96 until the first layout.
  QSize tile = scaleSize(124, 96);
  QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override {
    return index.data(kThumbnailModeRole).toBool() ? tile : QSize(scalePx(200), scalePx(34));
  }
  void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    const bool thumbMode = index.data(kThumbnailModeRole).toBool();
    const bool selected = option.state & QStyle::State_Selected;
    const bool hover = option.state & QStyle::State_MouseOver;
    const bool onAir = index.data(kOnAirRole).toBool();
    const bool pending = index.data(kPendingRole).toBool();
    const QRect cell = option.rect.adjusted(scalePx(2), scalePx(2), -scalePx(2), -scalePx(2));
    if (selected) painter->fillRect(cell, QColor(QStringLiteral("#163A40")));
    else if (hover) painter->fillRect(cell, QColor(QStringLiteral("#22272E")));
    const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
    const QString name = index.data(Qt::DisplayRole).toString();
    const QString duration = index.data(kDurationRole).toString();
    const QColor textColor = index.data(Qt::ForegroundRole).canConvert<QBrush>()
            && index.data(Qt::ForegroundRole).value<QBrush>().style() != Qt::NoBrush
        ? index.data(Qt::ForegroundRole).value<QBrush>().color() : QColor(QStringLiteral("#D8DEE4"));
    QFont font = option.font;
    QFont small = font;
    small.setPointSizeF(std::max(6.0, font.pointSizeF() - 1.0));
    QRect thumb;
    QRect textRect;
    if (thumbMode) {
      const int thumbWidth = cell.width() - scalePx(8);
      thumb = QRect(cell.left() + (cell.width() - thumbWidth) / 2, cell.top() + scalePx(2),
                    thumbWidth, thumbWidth * 9 / 16);
      textRect = QRect(cell.left() + scalePx(2), thumb.bottom() + scalePx(3), cell.width() - scalePx(4),
                       cell.bottom() - thumb.bottom() - scalePx(3));
    } else {
      thumb = QRect(cell.left() + scalePx(4), cell.top() + (cell.height() - scalePx(27)) / 2, scalePx(48), scalePx(27));
      textRect = QRect(thumb.right() + scalePx(8), cell.top(), cell.right() - thumb.right() - scalePx(12), cell.height());
    }
    painter->fillRect(thumb, Qt::black);
    if (!icon.isNull()) {
      const QPixmap pixmap = icon.pixmap(thumb.size() * 2);
      const QSize fitted = pixmap.size().scaled(thumb.size(), Qt::KeepAspectRatio);
      const QRect target(thumb.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted);
      painter->drawPixmap(target, pixmap);
    }
    painter->setPen(textColor);
    if (thumbMode) {
      if (!duration.isEmpty()) {
        painter->setFont(small);
        const QRect d = painter->fontMetrics().boundingRect(duration).adjusted(-3, 0, 3, 0);
        const QRect box(thumb.bottomRight() - QPoint(d.width() + 2, d.height() + 2), d.size());
        painter->fillRect(box, QColor(0, 0, 0, 170));
        painter->setPen(Qt::white);
        painter->drawText(box, Qt::AlignCenter, duration);
        painter->setPen(textColor);
      }
      painter->setFont(font);
      painter->drawText(textRect, Qt::AlignHCenter | Qt::AlignTop,
                        painter->fontMetrics().elidedText(name, Qt::ElideMiddle, textRect.width()));
    } else {
      painter->setFont(small);
      const int durationWidth = duration.isEmpty() ? 0 : painter->fontMetrics().horizontalAdvance(duration) + scalePx(8);
      painter->drawText(textRect, Qt::AlignRight | Qt::AlignVCenter, duration);
      painter->setFont(font);
      const QRect nameRect = textRect.adjusted(0, 0, -durationWidth, 0);
      painter->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                        painter->fontMetrics().elidedText(name, Qt::ElideMiddle, nameRect.width()));
    }
    if (selected && !onAir && !pending) {
      painter->setPen(QPen(QColor(QStringLiteral("#2BD1BE")), scalePx(1)));
      painter->setBrush(Qt::NoBrush);
      painter->drawRect(QRectF(cell).adjusted(0.5, 0.5, -0.5, -0.5));
    }
    if (onAir || pending) {
      const QColor color = onAir ? QColor(QStringLiteral("#E5484D")) : QColor(QStringLiteral("#F5A524"));
      painter->setPen(QPen(color, scalePx(2)));
      painter->setBrush(Qt::NoBrush);
      painter->drawRect(QRectF(cell).adjusted(1, 1, -1, -1));
      const QString badge = onAir ? QStringLiteral("ON AIR") : QStringLiteral("CUE");
      QFont bold = small;
      bold.setBold(true);
      painter->setFont(bold);
      const QRect b = painter->fontMetrics().boundingRect(badge).adjusted(-4, -1, 4, 1);
      const QRect box(thumb.topLeft() + QPoint(scalePx(2), scalePx(2)), b.size());
      painter->fillRect(box, color);
      painter->setPen(Qt::white);
      painter->drawText(box, Qt::AlignCenter, badge);
    }
    painter->restore();
  }
};

// Two columns, each tile as wide as the list allows, so the space at the
// right is used.
void fitLibraryGrid(QListWidget *list) {
  auto *delegate = dynamic_cast<LibraryDelegate *>(list->itemDelegate());
  if (!delegate || list->viewMode() != QListView::IconMode) return;
  const int available = list->viewport()->width();
  if (available <= 0) return;
  // Two larger tiles per row (one when the list is very narrow).
  const int columns = available >= 2 * scalePx(110) ? 2 : 1;
  // One pixel spare: tiles exactly as wide as the viewport wrap early.
  const int width = (available - 1) / columns;
  const int thumbHeight = (width - scalePx(4) - scalePx(8)) * 9 / 16;
  const QSize tile(width, scalePx(4) + scalePx(2) + thumbHeight + scalePx(3) + scalePx(20));
  if (tile == delegate->tile && list->gridSize() == tile) return;
  delegate->tile = tile;
  list->setGridSize(tile);
  list->doItemsLayout();
}

class LibraryGridFitter final : public QObject {
public:
  explicit LibraryGridFitter(QListWidget *list) : QObject(list), list_(list) {
    list->viewport()->installEventFilter(this);
  }
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched == list_->viewport() && event->type() == QEvent::Resize)
      fitLibraryGrid(list_);
    return false;
  }
private:
  QListWidget *list_;
};

QIcon viewIcon(bool grid) {
  QPixmap pixmap(32, 32);
  pixmap.fill(Qt::transparent);
  QPainter p(&pixmap);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(QColor(QStringLiteral("#D8DEE4")));
  if (grid) {
    for (int r = 0; r < 2; ++r)
      for (int c = 0; c < 2; ++c) p.drawRoundedRect(QRectF(4 + c * 13, 4 + r * 13, 11, 11), 2, 2);
  } else {
    for (int r = 0; r < 3; ++r) {
      p.drawRect(QRectF(4, 5 + r * 9, 5, 5));
      p.drawRect(QRectF(12, 6 + r * 9, 16, 3));
    }
  }
  return QIcon(pixmap);
}

// Drag a clip out (to a playlist); accepts playlist rows and files.
class LibraryList final : public QListWidget {
public:
  std::function<void(quint64)> itemDropped;
  std::function<void(const QStringList &)> filesDropped;
  std::function<void(const QPoint &)> contextMenu;
  explicit LibraryList(QWidget *parent) : QListWidget(parent) {
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::CopyAction);
    setDropIndicatorShown(false);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    // Keys (Enter = ON AIR, Tab, arrows = frame step) stay with the
    // controller shortcuts: the MAL is used with the mouse.
    setFocusPolicy(Qt::NoFocus);
  }

protected:
  void startDrag(Qt::DropActions) override {
    QListWidgetItem *item = currentItem();
    if (!item) return;
    auto *mime = new QMimeData;
    mime->setData(playlist_view::kPlaylistItemMimeType, QByteArray::number(item->data(kItemIdRole).toULongLong()));
    QDrag drag(this);
    drag.setMimeData(mime);
    const QRect rect = visualItemRect(item);
    if (rect.isValid()) {
      QPixmap pixmap = viewport()->grab(rect);
      drag.setPixmap(pixmap);
      drag.setHotSpot(viewport()->mapFromGlobal(QCursor::pos()) - rect.topLeft());
    }
    // Offer Move too: the playlist list accepts item drags as Move unless
    // Ctrl is held; TransferItem always copies across the Filler Content.
    (void)drag.exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
  }
  bool acceptable(const QMimeData *mime, QObject *source) const {
    if (source == this) return false; // no reordering inside the MAL
    return playlistItemFromMime(mime) != 0 || !localFiles(mime).isEmpty();
  }
  void dragEnterEvent(QDragEnterEvent *event) override {
    if (!acceptable(event->mimeData(), event->source())) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
  }
  void dragMoveEvent(QDragMoveEvent *event) override {
    if (!acceptable(event->mimeData(), event->source())) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
  }
  void dropEvent(QDropEvent *event) override {
    if (!acceptable(event->mimeData(), event->source())) { event->ignore(); return; }
    if (const quint64 id = playlistItemFromMime(event->mimeData())) {
      if (itemDropped) itemDropped(id);
    } else if (filesDropped) {
      filesDropped(localFiles(event->mimeData()));
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
  }
  void contextMenuEvent(QContextMenuEvent *event) override {
    if (QListWidgetItem *item = itemAt(event->pos())) setCurrentItem(item);
    if (contextMenu) contextMenu(event->globalPos());
  }
};

} // namespace

MediaLibraryPanel::MediaLibraryPanel(PlaylistModel *model, PlaylistThumbnailStore *thumbnails, QWidget *parent)
    : QWidget(parent), model_(model), thumbnails_(thumbnails) {
  setObjectName(QStringLiteral("mediaLibraryPanel"));
  setAttribute(Qt::WA_StyledBackground, true);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(scalePx(8), scalePx(6), scalePx(8), scalePx(6));
  layout->setSpacing(scalePx(4));

  auto *header = new QHBoxLayout;
  header->setSpacing(scalePx(4));
  title_ = new QLabel(QStringLiteral("Filler Content"), this);
  // Font and colour from the section-heading style (like END MODE).
  title_->setObjectName(QStringLiteral("mediaLibraryTitle"));
  header->addWidget(title_);
  header->addStretch(1);
  const auto toolButton = [this, header](const QString &text, const char *name) {
    auto *button = new QToolButton(this);
    button->setText(text);
    button->setObjectName(QString::fromLatin1(name));
    button->setFocusPolicy(Qt::NoFocus);
    button->setAutoRaise(true);
    header->addWidget(button);
    return button;
  };
  thumbnailsButton_ = toolButton(QString(), "mediaLibraryThumbnails");
  listButton_ = toolButton(QString(), "mediaLibraryList");
  thumbnailsButton_->setIcon(viewIcon(true));
  listButton_->setIcon(viewIcon(false));
  thumbnailsButton_->setIconSize(scaleSize(14, 14));
  listButton_->setIconSize(scaleSize(14, 14));
  addButton_ = toolButton(QStringLiteral("+"), "mediaLibraryAdd");
  thumbnailsButton_->setCheckable(true);
  listButton_->setCheckable(true);
  layout->addLayout(header);

  auto *list = new LibraryList(this);
  list_ = list;
  list_->setObjectName(QStringLiteral("mediaLibraryList"));
  list_->setItemDelegate(new LibraryDelegate(list_));
  new LibraryGridFitter(list_);
  list_->setMouseTracking(true);
  list_->setStyleSheet(QStringLiteral("QListWidget { background: #15191E; border: 1px solid #2A3038; }"
                                      " QListWidget::item { padding: 0px; margin: 0px; border: none; background: transparent; }"));
  list_->setMinimumHeight(scalePx(120));
  // VidDeck: no scroll bar; fade + chevron hints like the playlist.
  installScrollHints(list_);
  layout->addWidget(list_, 1);
  emptyHint_ = new QLabel(list_->viewport());
  emptyHint_->setAlignment(Qt::AlignCenter);
  emptyHint_->setWordWrap(true);
  emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
  emptyHint_->setStyleSheet(QStringLiteral("color: #7D8590;"));

  takeButton_ = new QPushButton(QStringLiteral("TAKE"), this);
  takeButton_->setObjectName(QStringLiteral("mediaLibraryTakeButton"));
  takeButton_->setFocusPolicy(Qt::NoFocus); // never fired from the keyboard
  takeButton_->setMinimumHeight(scalePx(30));
  layout->addWidget(takeButton_);

  list->itemDropped = [this](quint64 id) { emit playlistItemDropped(id); };
  list->filesDropped = [this](const QStringList &paths) { emit filesDropped(paths); };
  list->contextMenu = [this](const QPoint &pos) { showContextMenu(pos); };
  connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
    if (item) emit editRequested(item->data(kItemIdRole).toULongLong());
  });
  connect(list_, &QListWidget::currentItemChanged, this, [this] { updateButton(); });
  connect(list_, &QListWidget::itemSelectionChanged, this, [this] { updateButton(); });
  connect(thumbnailsButton_, &QToolButton::clicked, this, [this] { setViewMode(ViewMode::Thumbnails); });
  connect(listButton_, &QToolButton::clicked, this, [this] { setViewMode(ViewMode::List); });
  connect(addButton_, &QToolButton::clicked, this, &MediaLibraryPanel::addFilesRequested);
  connect(takeButton_, &QPushButton::clicked, this, [this] {
    const quint64 selected = selectedItemId();
    if (libraryOnAir_ && (selected == 0 || selected == onAirItemId_)) {
      emit returnRequested();
    } else if (selected != 0) {
      emit takeRequested(selected);
    }
  });

  const auto queueRebuild = [this] {
    if (rebuildQueued_) return;
    rebuildQueued_ = true;
    QTimer::singleShot(0, this, [this] {
      rebuildQueued_ = false;
      rebuild();
    });
  };
  connect(model_, &PlaylistModel::itemAdded, this, queueRebuild);
  connect(model_, &PlaylistModel::itemRemoved, this, queueRebuild);
  connect(model_, &PlaylistModel::itemMoved, this, queueRebuild);
  connect(model_, &PlaylistModel::itemMovedToPlaylist, this, queueRebuild);
  connect(model_, &PlaylistModel::itemCopiedToPlaylist, this, queueRebuild);
  connect(model_, &PlaylistModel::itemReplaced, this, queueRebuild);
  connect(model_, &PlaylistModel::modelReset, this, queueRebuild);
  connect(model_, &PlaylistModel::playlistAdded, this, queueRebuild);
  connect(model_, &PlaylistModel::itemChanged, this, queueRebuild);
  connect(model_, &PlaylistModel::itemSettingsChanged, this, queueRebuild);
  connect(model_, &PlaylistModel::itemConversionStateChanged, this, queueRebuild);
  if (thumbnails_) {
    connect(thumbnails_, &PlaylistThumbnailStore::thumbnailChanged, this, [this](quint64 id) {
      for (int row = 0; row < list_->count(); ++row) {
        QListWidgetItem *item = list_->item(row);
        if (item->data(kItemIdRole).toULongLong() == id) updateItem(item);
      }
    });
  }

  const QString saved = makeControllerSettings().value(QStringLiteral("mal/viewMode")).toString();
  setViewMode(saved == QStringLiteral("list") ? ViewMode::List : ViewMode::Thumbnails);
  retranslateUi();
  rebuild();
}

void MediaLibraryPanel::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  emptyHint_->setGeometry(list_->viewport()->rect().adjusted(scalePx(8), 0, -scalePx(8), 0));
}

int MediaLibraryPanel::libraryNumber() const { return model_ ? model_->libraryPlaylistNumber() : 0; }

quint64 MediaLibraryPanel::selectedItemId() const {
  QListWidgetItem *item = list_->currentItem();
  return item && item->isSelected() ? item->data(kItemIdRole).toULongLong() : 0;
}

void MediaLibraryPanel::setViewMode(ViewMode mode) {
  viewMode_ = mode;
  thumbnailsButton_->setChecked(mode == ViewMode::Thumbnails);
  listButton_->setChecked(mode == ViewMode::List);
  if (mode == ViewMode::Thumbnails) {
    list_->setViewMode(QListView::IconMode);
    list_->setFlow(QListView::LeftToRight);
    list_->setWrapping(true);
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setSpacing(0);
    list_->setUniformItemSizes(true);
    list_->setGridSize(scaleSize(124, 96));
    fitLibraryGrid(list_);
  } else {
    list_->setViewMode(QListView::ListMode);
    list_->setFlow(QListView::TopToBottom);
    list_->setWrapping(false);
    list_->setMovement(QListView::Static);
    list_->setGridSize(QSize());
    list_->setUniformItemSizes(true);
    list_->setSpacing(0);
  }
  // QListView::setMovement(Static) switches dragging and viewport drops
  // off: turn them back on for drags to / from the playlists.
  list_->setDragEnabled(true);
  list_->setAcceptDrops(true);
  list_->viewport()->setAcceptDrops(true);
  list_->setDragDropMode(QAbstractItemView::DragDrop);
  QSettings settings = makeControllerSettings();
  settings.setValue(QStringLiteral("mal/viewMode"), mode == ViewMode::List ? QStringLiteral("list") : QStringLiteral("thumbnails"));
  for (int row = 0; row < list_->count(); ++row) updateItem(list_->item(row));
}

void MediaLibraryPanel::rebuild() {
  const quint64 previous = list_->currentItem() ? list_->currentItem()->data(kItemIdRole).toULongLong() : 0;
  const QSignalBlocker blocker(list_);
  list_->clear();
  const int library = libraryNumber();
  QListWidgetItem *restore = nullptr;
  if (library) {
    for (int row = 0; row < model_->itemCount(library); ++row) {
      const quint64 id = model_->itemIdAt(library, row);
      auto *item = new QListWidgetItem(list_);
      item->setData(kItemIdRole, id);
      updateItem(item);
      if (id == previous) restore = item;
    }
  }
  if (restore) {
    list_->setCurrentItem(restore);
    restore->setSelected(true);
  }
  emptyHint_->setVisible(list_->count() == 0);
  emptyHint_->setGeometry(list_->viewport()->rect().adjusted(scalePx(8), 0, -scalePx(8), 0));
  updateButton();
}

void MediaLibraryPanel::updateItem(QListWidgetItem *item) {
  const quint64 id = item->data(kItemIdRole).toULongLong();
  const auto state = model_->itemState(id);
  if (!state) return;
  QString name = state->displayName.isEmpty() ? QFileInfo(state->filePath).fileName() : state->displayName;
  std::optional<qint64> end = state->settings.outPointMs;
  if (!end && thumbnails_) end = thumbnails_->sourceDurationMs(id);
  const QString duration = end ? durationText(*end - state->settings.inPointMs) : QString();
  const bool offline = model_->itemMediaOffline(id);
  item->setText(name);
  item->setData(kDurationRole, duration);
  item->setData(kThumbnailModeRole, viewMode_ == ViewMode::Thumbnails);
  item->setSizeHint(viewMode_ == ViewMode::Thumbnails ? scaleSize(124, 96) : QSize(scalePx(200), scalePx(34)));
  item->setToolTip(QStringLiteral("%1%2\n%3").arg(name, duration.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(duration),
                                                   QDir::toNativeSeparators(state->filePath)));
  if (thumbnails_) {
    thumbnails_->request(id);
    const QPixmap pixmap = thumbnails_->thumbnail(id);
    if (!pixmap.isNull()) item->setIcon(QIcon(pixmap));
  }
  item->setForeground(offline ? QColor(QStringLiteral("#E5484D")) : QBrush());
  item->setData(kOnAirRole, id != 0 && id == onAirItemId_);
  item->setData(kPendingRole, id != 0 && id == pendingItemId_);
}

void MediaLibraryPanel::setTakeState(bool libraryOnAir, quint64 onAirItemId, quint64 pendingItemId) {
  libraryOnAir_ = libraryOnAir;
  onAirItemId_ = onAirItemId;
  pendingItemId_ = pendingItemId;
  for (int row = 0; row < list_->count(); ++row) {
    QListWidgetItem *item = list_->item(row);
    const quint64 id = item->data(kItemIdRole).toULongLong();
    item->setData(kOnAirRole, id == onAirItemId_);
    item->setData(kPendingRole, id != 0 && id == pendingItemId_);
  }
  updateButton();
}

void MediaLibraryPanel::updateButton() {
  const quint64 selected = selectedItemId();
  const bool returning = libraryOnAir_ && (selected == 0 || selected == onAirItemId_);
  takeButton_->setText(returning ? QStringLiteral("RETURN") : QStringLiteral("TAKE"));
  takeButton_->setToolTip(uiText(returning ? "mal.return.tooltip" : "mal.take.tooltip"));
  takeButton_->setEnabled(returning || (selected != 0 && selected != onAirItemId_ && pendingItemId_ == 0));
  takeButton_->setProperty("malState", returning ? QStringLiteral("return") : QStringLiteral("take"));
  takeButton_->setStyleSheet(returning
      ? QStringLiteral("QPushButton { background: #8E1F24; color: white; font-weight: bold; }")
      : QStringLiteral("QPushButton:enabled { background: #1F6F4A; color: white; font-weight: bold; }"));
}

void MediaLibraryPanel::showContextMenu(const QPoint &globalPosition) {
  QMenu menu(this);
  const quint64 selected = selectedItemId();
  QAction *take = menu.addAction(QStringLiteral("TAKE"));
  take->setEnabled(selected != 0 && selected != onAirItemId_);
  QAction *edit = menu.addAction(uiText("mal.context.edit"));
  edit->setEnabled(selected != 0);
  menu.addSeparator();
  QAction *add = menu.addAction(uiText("mal.context.add"));
  QAction *remove = menu.addAction(uiText("mal.context.remove"));
  // VidDeck 1.35.4: no removing while ON AIR (any clip).
  remove->setEnabled(selected != 0 && onAirItemId_ == 0);
  QAction *chosen = menu.exec(globalPosition);
  if (!chosen) return;
  if (chosen == take) emit takeRequested(selected);
  else if (chosen == edit) emit editRequested(selected);
  else if (chosen == add) emit addFilesRequested();
  else if (chosen == remove) emit removeRequested(selected);
}

void MediaLibraryPanel::retranslateUi() {
  title_->setText(QStringLiteral("Filler Content"));
  title_->setToolTip(uiText("mal.title.tooltip"));
  thumbnailsButton_->setToolTip(uiText("mal.view.thumbnails"));
  listButton_->setToolTip(uiText("mal.view.list"));
  addButton_->setToolTip(uiText("mal.context.add"));
  emptyHint_->setText(uiText("mal.empty"));
  updateButton();
}

} // namespace vtrpon
