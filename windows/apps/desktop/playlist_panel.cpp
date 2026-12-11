#include "playlist_panel.h"
#include <QTextEdit>
#include <QPlainTextEdit>
#include "controller_button_focus.h"
#include <QMenu>
#include <QAction>
#include <QScopedValueRollback>

#include "playlist_thumbnail_store.h"
#include "playlist_item_delegate.h"
#include "playlist_input_widgets.h"
#include "playlist_item_operations.h"
#include "playlist_context_menu.h"
#include "network_time_clock.h"
#include "time_settings.h"
#include "playlist_item_display.h"
#include "playlist_model.h"
#include "language_text.h"
#include "user_info.h"
#include "controller_scaling.h"

#include "scroll_hint_overlay.h"
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileInfo>
#include <QSet>
#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QModelIndex>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSizePolicy>
#include <QStyle>
#include <QTabBar>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QHelpEvent>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QToolTip>
#include <QPointer>
#include <QPainterPath>
#include <QVariant>
#include <QVBoxLayout>
#include <QPaintEvent>
#include <QPainter>
#include <QTime>


#include <algorithm>
#include <cmath>

using namespace playlist_view;

namespace {


// VidDeck: a bar that fills over the current hour, with the half hour
// marked, so the time to the next :00 or :30 can be read at a glance.
constexpr qreal kClockEnlargement = 2.0;

class HourGaugeWidget final : public QWidget
{
public:
    explicit HourGaugeWidget(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("playlistHourGauge"));
        setFixedHeight(vtrpon::scalePx(24));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setTime(const QTime &time)
    {
        const int seconds = time.isValid()
            ? time.minute() * 60 + time.second() : 0;
        if (seconds == seconds_) return;
        seconds_ = seconds;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const int margin = vtrpon::scalePx(10);
        const int trackHeight = vtrpon::scalePx(10);
        const QRect track(margin, 0, width() - 2 * margin, trackHeight);
        painter.fillRect(track, QColor(QStringLiteral("#252930")));
        const int filled = qRound(track.width() * seconds_ / 3600.0);
        // Second half of the hour turns amber as the next :00 approaches.
        const QColor fill = seconds_ >= 1800 ? QColor(QStringLiteral("#E0A43A"))
                                             : QColor(QStringLiteral("#2BD1BE"));
        painter.fillRect(QRect(track.left(), track.top(), filled, track.height()), fill);
        QFont labelFont = font();
        labelFont.setPixelSize(vtrpon::scalePx(9));
        painter.setFont(labelFont);
        for (int minute = 0; minute <= 60; minute += 15) {
            const int x = track.left() + qRound(track.width() * minute / 60.0);
            const bool half = minute == 30;
            const bool edge = minute == 0 || minute == 60;
            painter.setPen(QPen(QColor(255, 255, 255, half ? 230 : 140),
                                half ? vtrpon::scalePx(2) : 1));
            if (!edge) {
                const int tick = half ? track.height() : track.height() / 2;
                painter.drawLine(x, track.bottom() - tick + 1, x, track.bottom());
            }
            painter.setPen(QColor(half ? QStringLiteral("#FFFFFF")
                                       : QStringLiteral("#8E9099")));
            const QRect labelRect(x - vtrpon::scalePx(12), track.bottom() + vtrpon::scalePx(2),
                                  vtrpon::scalePx(24), vtrpon::scalePx(11));
            painter.drawText(labelRect, Qt::AlignCenter, QString::number(minute));
        }
    }

private:
    int seconds_ = -1;
};

// VidDeck 1.24: "OUT 1 / OUT 2 / OUT 3" above the multi-row playlist,
// aligned with the cells of the rows.
class MultiRowHeader final : public QWidget
{
public:
    std::function<QString(int)> label;
    MultiRowHeader(QListWidget *list, QWidget *parent) : QWidget(parent), list_(list)
    {
        setFixedHeight(vtrpon::scalePx(30));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!list_) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPoint origin = list_->viewport()->mapTo(parentWidget(), QPoint(0, 0)) - pos();
        const int spacing = list_->spacing();
        const QRect row(origin.x() + spacing, 0, list_->viewport()->width() - 2 * spacing, height());
        const vtrpon::MultiRowGeometry g = vtrpon::multiRowGeometry(row);
        for (int c = 0; c < 3; ++c) {
            const QRect cell(g.cells[size_t(c)].left(), 0, g.cells[size_t(c)].width(), height());
            const QColor color = vtrpon::multiOutputColumnColor(c);
            QColor fill = color;
            fill.setAlpha(40);
            QPainterPath path;
            path.addRoundedRect(QRectF(cell), vtrpon::scalePx(4), vtrpon::scalePx(4));
            painter.fillPath(path, fill);
            painter.fillRect(QRect(cell.left(), cell.top(), cell.width(), vtrpon::scalePx(3)), color);
            QFont title = font();
            title.setBold(true);
            title.setPixelSize(vtrpon::scaleTextPx(13));
            painter.setFont(title);
            painter.setPen(color);
            const QRect text = cell.adjusted(vtrpon::scalePx(8), vtrpon::scalePx(3), -vtrpon::scalePx(8), 0);
            painter.drawText(text, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("OUT %1").arg(c + 1));
            const QString target = label ? label(c) : QString();
            if (!target.isEmpty()) {
                QFont small = font();
                small.setPixelSize(vtrpon::scaleTextPx(10));
                painter.setFont(small);
                painter.setPen(QColor(QStringLiteral("#9AA7B4")));
                painter.drawText(text, Qt::AlignRight | Qt::AlignVCenter,
                                 QFontMetrics(small).elidedText(target, Qt::ElideRight, text.width() / 2));
            }
        }
    }

private:
    QPointer<QListWidget> list_;
};

} // namespace

namespace {

struct SpinBoxEditorWidgets {
    QWidget *control = nullptr;
    QToolButton *increaseButton = nullptr;
    QToolButton *decreaseButton = nullptr;
};

SpinBoxEditorWidgets createSpinBoxEditor(QAbstractSpinBox *spinBox,
                                         const QString &objectNamePrefix,
                                         QWidget *parent)
{
    auto *control = new QWidget(parent);
    control->setObjectName(objectNamePrefix + QStringLiteral("Control"));
    auto *layout = new QHBoxLayout(control);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(vtrpon::scalePx(1));

    spinBox->setButtonSymbols(QAbstractSpinBox::NoButtons);
    layout->addWidget(spinBox);

    auto *buttonColumn = new QWidget(control);
    auto *buttonColumnLayout = new QVBoxLayout(buttonColumn);
    buttonColumnLayout->setContentsMargins(0, 0, 0, 0);
    buttonColumnLayout->setSpacing(0);
    const auto createStepButton = [buttonColumn](Qt::ArrowType arrowType,
                                                  const QString &objectName) {
        auto *button = new QToolButton(buttonColumn);
        button->setObjectName(objectName);
        button->setProperty("fadeDurationStepButton", true);
        button->setArrowType(arrowType);
        button->setAutoRepeat(true);
        button->setAutoRepeatDelay(400);
        button->setAutoRepeatInterval(80);
        button->setFixedSize(vtrpon::scaleSize(
            kCrossfadeDurationStepButtonWidth,
            kCrossfadeDurationStepButtonHeight));
        button->setFocusPolicy(Qt::StrongFocus);
        return button;
    };
    auto *increaseButton = createStepButton(
        Qt::UpArrow, objectNamePrefix + QStringLiteral("IncreaseButton"));
    auto *decreaseButton = createStepButton(
        Qt::DownArrow, objectNamePrefix + QStringLiteral("DecreaseButton"));
    buttonColumnLayout->addWidget(increaseButton);
    buttonColumnLayout->addWidget(decreaseButton);
    layout->addWidget(buttonColumn);

    QObject::connect(increaseButton, &QToolButton::clicked, spinBox,
                     &QAbstractSpinBox::stepUp);
    QObject::connect(decreaseButton, &QToolButton::clicked, spinBox,
                     &QAbstractSpinBox::stepDown);
    return {control, increaseButton, decreaseButton};
}

void retranslateDurationButtons(QDoubleSpinBox *spinBox,
                                QToolButton *increaseButton,
                                QToolButton *decreaseButton)
{
    const QString increaseText =
        vtrpon::uiText("edit.duration.increase.accessible")
            .arg(spinBox->accessibleName());
    const QString decreaseText =
        vtrpon::uiText("edit.duration.decrease.accessible")
            .arg(spinBox->accessibleName());
    increaseButton->setAccessibleName(increaseText);
    increaseButton->setToolTip(increaseText);
    decreaseButton->setAccessibleName(decreaseText);
    decreaseButton->setToolTip(decreaseText);
}

void repolish(QWidget *widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

} // namespace

PlaylistPanel::PlaylistPanel(PlaylistModel *model, QWidget *parent,
                             bool thumbnailsEnabled,
                             UserInfoCenter *userInfoCenter,
                             bool synchronizeNetworkTime,
                             ControllerOperations *operations)
    : QWidget(parent)
    , model_(model)
    , playlistNameEdit_(new QLineEdit(this))
    , playlistTabs_(createPlaylistTabBar(this))
    , listViewButton_(new QToolButton(this))
    , tileViewButton_(new QToolButton(this))
    , list_(createPlaylistListWidget(this))
    , itemCountLabel_(new QLabel(this))
    , moveUpButton_(new QPushButton(QStringLiteral("▲"), this))
    , moveDownButton_(new QPushButton(QStringLiteral("▼"), this))
    , removeButton_(new QPushButton(vtrpon::uiText("playlist.delete"), this))
    , bulkMenu_(new QMenu(this))
    , bulkOperationComboBox_(new QComboBox(this))
    , bulkApplyButton_(new QPushButton(this))
    , editButton_(new QPushButton(vtrpon::uiText("info.source.edit"), this))
    , addButton_(new QPushButton(vtrpon::uiText("playlist.add_files"), this))
    , crossfadeCheckBox_(new QCheckBox(vtrpon::uiText("playlist.crossfade"), this))
    , crossfadeDurationSpinBox_(new QDoubleSpinBox(this))
    , onAirButton_(new QPushButton(vtrpon::uiText("playlist.on_air"), this))
    , userInfoCenter_(userInfoCenter)
    , networkTimeClock_(synchronizeNetworkTime
                            ? new vtrpon::NetworkTimeClock(this)
                            : nullptr)
{
    operations_ = operations ? operations : new ControllerOperations(this);
    itemOperations_ = new PlaylistItemOperations(model_, operations_, this);
    thumbnails_ = new PlaylistThumbnailStore(model_, thumbnailsEnabled, this);
    contextMenu_ = new PlaylistContextMenu(model_, itemOperations_, operations_, this);
    createUi();
    bindSelectionOperations();
    connectInputs();
    connectModel();
    connect(itemOperations_, &PlaylistItemOperations::actionBlocked,
            this, &PlaylistPanel::showBlockedAction);
    connect(thumbnails_, &PlaylistThumbnailStore::thumbnailChanged,
            this, &PlaylistPanel::refreshThumbnail);
    rebuildActivePlaylist();
    updateItemCount();
    updateSelectionControls();
    retranslateUi();
    vtrpon::preserveFocusOnButtonClick(this);
    vtrpon::preserveFocusOnComboBoxClick(this);
    qApp->installEventFilter(this);
}

void PlaylistPanel::focusAddFilesButton()
{
    addButton_->setFocus(Qt::OtherFocusReason);
}

bool PlaylistPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (multiRowMode_ && list_ && watched == list_->viewport()
        && handleMultiRowViewportEvent(event))
        return true;
    if (event->type() != QEvent::ShortcutOverride &&
        event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);

    // VidDeck: in the Controller, Tab / Shift+Tab only select playlist rows
    // (the shortcuts). A Tab key press that reaches a widget never moves the
    // keyboard focus; multi-line text fields keep their own Tab.
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        auto *target = qobject_cast<QWidget *>(watched);
        if ((key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)
            && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier))
            && target && target->window() == window() && isVisible()
            && !QApplication::activeModalWidget() && !QApplication::activePopupWidget()
            && !qobject_cast<QTextEdit *>(target) && !qobject_cast<QPlainTextEdit *>(target)) {
            // A focused field (playlist name, spin box) can keep the key from
            // the shortcut: select the row here and give the list the focus.
            event->accept();
            (void)operations_->executeFrom("Shortcut", ControllerOperations::Action::SelectRelativeItem,
                                           key->key() == Qt::Key_Backtab ? -2 : 2);
            list_->setFocus(Qt::TabFocusReason);
            if (auto *selected = itemsById_.value(selectedItemId(), nullptr))
                list_->scrollToItem(selected);
            return true;
        }
    }

    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget || widget->window() != window() || !isVisible() ||
        !isEnabled() || QApplication::activeModalWidget() ||
        QApplication::activePopupWidget())
        return QWidget::eventFilter(watched, event);

    auto *key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() != Qt::NoModifier ||
        (key->key() != Qt::Key_Up && key->key() != Qt::Key_Down))
        return QWidget::eventFilter(watched, event);

    // Plain arrows belong to playlist selection throughout the Controller.
    // Consume them even at a boundary or with no items, before Qt moves focus.
    event->accept();
    if (event->type() == QEvent::ShortcutOverride)
        return true;

    (void)operations_->executeFrom("Shortcut", ControllerOperations::Action::SelectRelativeItem,
                                   key->key() == Qt::Key_Down ? 1 : -1);
    list_->setFocus(Qt::OtherFocusReason);
    if (auto *selected = itemsById_.value(selectedItemId(), nullptr))
        list_->scrollToItem(selected);
    return true;
}

void PlaylistPanel::createUi()
{
    setObjectName(QStringLiteral("playlistPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    // VidDeck 1.23.1: EDIT and ON AIR keep their size; the playlist takes
    // the spare width of a wide window (no black margins on 3440 px). It is
    // never narrower than before, so the Controller's minimum size and the
    // shrink-to-fit logic are unchanged.
    setMinimumWidth(vtrpon::scalePx(kPlaylistPanelWidth));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    auto *title = new QLabel(vtrpon::uiText("playlist.title"), this);
    title->setObjectName(QStringLiteral("playlistTitle"));
    itemCountLabel_->setObjectName(QStringLiteral("playlistItemCount"));
    itemCountLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    titleRow->addWidget(title);
    titleRow->addStretch();
    titleRow->addWidget(itemCountLabel_);

    auto *playlistNameLabel = new QLabel(vtrpon::uiText("playlist.name.label"), this);
    playlistNameLabel->setObjectName(QStringLiteral("playlistNameLabel"));
    playlistNameEdit_->setObjectName(QStringLiteral("playlistNameEdit"));
    playlistNameEdit_->setAccessibleName(vtrpon::uiText("playlist.name.accessible"));
    playlistNameEdit_->setPlaceholderText(vtrpon::uiText("playlist.name.placeholder"));
    playlistNameEdit_->setClearButtonEnabled(true);
    auto *playlistNameRow = new QHBoxLayout;
    playlistNameRow->setContentsMargins(0, 0, 0, 0);
    playlistNameRow->setSpacing(vtrpon::scalePx(6));
    playlistNameRow->addWidget(playlistNameLabel);
    playlistNameRow->addWidget(playlistNameEdit_, 1);

    playlistTabs_->setObjectName(QStringLiteral("playlistTabs"));
    playlistTabs_->setAccessibleName(vtrpon::uiText("playlist.tabs.accessible"));
    playlistTabs_->setDocumentMode(true);
    playlistTabs_->setDrawBase(false);
    playlistTabs_->setExpanding(false);
    playlistTabs_->setUsesScrollButtons(true);
    playlistTabs_->setElideMode(Qt::ElideNone);
    playlistTabs_->setAcceptDrops(true);
    playlistTabs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // Resolve the scaled style before QTabBar caches its first tab sizes.
    playlistTabs_->ensurePolished();
    rebuildPlaylistTabs();

    listViewButton_->setObjectName(QStringLiteral("playlistListViewButton"));
    listViewButton_->setIcon(createPlaylistViewModeIcon(false));
    tileViewButton_->setObjectName(QStringLiteral("playlistTileViewButton"));
    tileViewButton_->setIcon(createPlaylistViewModeIcon(true));
    for (QToolButton *button : {listViewButton_, tileViewButton_}) {
        button->setProperty("playlistViewModeButton", true);
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setAutoRaise(false);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setFixedSize(vtrpon::scaleSize(30, 23));
        button->setIconSize(vtrpon::scaleSize(16, 16));
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    listViewButton_->setChecked(true);

    auto *playlistTabsRow = new QHBoxLayout;
    playlistTabsRow->setContentsMargins(0, 0, 0, 0);
    playlistTabsRow->setSpacing(vtrpon::scalePx(4));
    playlistTabsRow->addWidget(playlistTabs_, 1);
    playlistTabsRow->addWidget(listViewButton_);
    playlistTabsRow->addWidget(tileViewButton_);

    list_->setObjectName(QStringLiteral("playlistList"));
    list_->setAccessibleName(vtrpon::uiText("playlist.items.accessible"));
    list_->setAccessibleDescription(vtrpon::uiText("playlist.list.description"));
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setDragEnabled(true);
    list_->setAcceptDrops(true);
    list_->viewport()->setAcceptDrops(true);
    list_->setDropIndicatorShown(false);
    list_->setDragDropMode(QAbstractItemView::DragDrop);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // VidDeck: no vertical bar; fade + chevron hints instead.
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    vtrpon::installScrollHints(list_);
    list_->setIconSize(QSize(12, 12));
    list_->setSpacing(3);
    list_->setItemDelegate(createPlaylistItemDelegate(list_));
    setTileViewEnabled(false);
    moveUpButton_->setObjectName(QStringLiteral("playlistMoveUpButton"));
    moveUpButton_->setAccessibleName(
        vtrpon::uiText("playlist.move_up.accessible"));
    moveUpButton_->setToolTip(vtrpon::uiText("playlist.move_up.tooltip"));
    moveDownButton_->setObjectName(QStringLiteral("playlistMoveDownButton"));
    moveDownButton_->setAccessibleName(
        vtrpon::uiText("playlist.move_down.accessible"));
    moveDownButton_->setToolTip(vtrpon::uiText("playlist.move_down.tooltip"));
    removeButton_->setObjectName(QStringLiteral("playlistDeleteButton"));
    removeButton_->setAccessibleName(
        vtrpon::uiText("playlist.delete.accessible"));
    removeButton_->setToolTip(vtrpon::uiText("playlist.delete.tooltip"));
    for (QPushButton *button
         : {moveUpButton_, moveDownButton_, removeButton_}) {
        button->setFixedSize(vtrpon::scaleSize(30, 22));
        button->setAutoDefault(false);
        button->setDefault(false);
        // VidDeck: rows are reordered by drag and removed with the
        // right-click menu (1.35.4: no Delete key), so the ▲ ▼ DEL buttons are not shown.
        button->hide();
    }
    bulkMenu_->setObjectName(QStringLiteral("playlistMenu"));
    bulkOperationComboBox_->setObjectName(QStringLiteral("playlistBulkOperationComboBox"));
    bulkOperationComboBox_->setFixedSize(vtrpon::scaleSize(kBulkOperationComboBoxWidth, 24));
    bulkOperationComboBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    bulkApplyButton_->setObjectName(QStringLiteral("playlistBulkApplyButton"));
    bulkApplyButton_->setFixedSize(vtrpon::scaleSize(kBulkApplyButtonWidth, 20));
    bulkApplyButton_->setAutoDefault(false);
    bulkApplyButton_->setDefault(false);
    // VidDeck: bulk operations are only in the Playlist menu bar menu; the
    // combo and Apply under the list are not shown (kept for tests/state).
    bulkOperationComboBox_->hide();
    bulkApplyButton_->hide();
    connect(bulkOperationComboBox_, &QComboBox::currentIndexChanged,
            this, &PlaylistPanel::updateBulkControls);
    connect(bulkApplyButton_, &QPushButton::clicked, this, [this] {
        const auto operation = bulkOperationComboBox_->currentData();
        if (!operation.isValid()) return;
        for (auto *action : bulkMenu_->actions()) {
            if (action->data() == operation && action->isEnabled()) {
                action->trigger();
                break;
            }
        }
        bulkOperationComboBox_->setCurrentIndex(0);
    });
    auto *copyStateAction = bulkMenu_->addAction(QString());
    copyStateAction->setObjectName(QStringLiteral("playlistMenuCopyStateAction"));
    connect(copyStateAction, &QAction::triggered, this, [this] {
        (void)operations_->executeFrom("Menu", ControllerOperations::Action::CopySelectedState);
    });
    auto *pasteStateAction = bulkMenu_->addAction(QString());
    pasteStateAction->setObjectName(QStringLiteral("playlistMenuPasteStateAction"));
    connect(pasteStateAction, &QAction::triggered, this, [this] {
        (void)operations_->executeFrom("Menu", ControllerOperations::Action::PasteSelectedState);
    });
    connect(bulkMenu_, &QMenu::aboutToShow, this, &PlaylistPanel::updateBulkControls);
    bulkMenu_->addSeparator();

    // VidDeck groups: START (START -> PLAY) / END and order /
    // destructive / Undo. Bulk operations are used from the Playlist menu
    // only (the hidden combo also leaves out Clear, Delete Playlist, Undo).
    for (auto operation : {PlaylistBulkOperation::StartPlayAll, PlaylistBulkOperation::PlayOnce,
                           PlaylistBulkOperation::RepeatAll, PlaylistBulkOperation::Shuffle,
                           PlaylistBulkOperation::Clear, PlaylistBulkOperation::DeletePlaylist,
                           PlaylistBulkOperation::Undo}) {
        if (operation == PlaylistBulkOperation::PlayOnce ||
            operation == PlaylistBulkOperation::Clear || operation == PlaylistBulkOperation::Undo)
            bulkMenu_->addSeparator();
        auto *action = bulkMenu_->addAction(QString());
        action->setData(static_cast<int>(operation));
        connect(action, &QAction::triggered, this, [this, operation] {
            ControllerOperations::InputScope inputScope("Menu");
            emit bulkOperationRequested(operation);
        });
    }


    editButton_->setObjectName(QStringLiteral("playlistEditButton"));
    editButton_->setAccessibleName(
        vtrpon::uiText("playlist.edit.accessible"));
    editButton_->setToolTip(vtrpon::uiText("playlist.edit.tooltip"));
    addButton_->setObjectName(QStringLiteral("playlistAddButton"));
    addButton_->setAccessibleName(vtrpon::uiText("playlist.add.accessible"));
    addButton_->setToolTip(
        vtrpon::uiText("playlist.add.tooltip"));
    onAirButton_->setObjectName(QStringLiteral("playlistOnAirButton"));
    onAirButton_->setAccessibleName(vtrpon::uiText("playlist.on_air.accessible"));
    onAirButton_->setToolTip(vtrpon::uiText("playlist.on_air.tooltip"));
    crossfadeCheckBox_->setObjectName(QStringLiteral("playlistCrossfadeCheckBox"));
    crossfadeCheckBox_->setAccessibleName(vtrpon::uiText("playlist.crossfade.accessible"));
    crossfadeCheckBox_->setToolTip(vtrpon::uiText("playlist.crossfade.tooltip"));
    crossfadeDurationSpinBox_->setObjectName(
        QStringLiteral("playlistCrossfadeDurationSpinBox"));
    crossfadeDurationSpinBox_->setAccessibleName(
        vtrpon::uiText("playlist.crossfade_duration.accessible"));
    crossfadeDurationSpinBox_->setDecimals(1);
    crossfadeDurationSpinBox_->setRange(
        kMinimumItemFadeDurationMs / 1000.0,
        kMaximumItemFadeDurationMs / 1000.0);
    crossfadeDurationSpinBox_->setSingleStep(0.1);
    crossfadeDurationSpinBox_->setValue(
        model_->manualCrossfadeDurationMs() / 1000.0);
    crossfadeDurationSpinBox_->setSuffix(QStringLiteral(" s"));
    crossfadeDurationSpinBox_->setFixedSize(
        vtrpon::scaleSize(kCrossfadeDurationWidth, 24));
    crossfadeDurationSpinBox_->setKeyboardTracking(false);
    const SpinBoxEditorWidgets crossfadeDurationEditor = createSpinBoxEditor(
        crossfadeDurationSpinBox_, QStringLiteral("playlistCrossfadeDuration"),
        this);
    crossfadeDurationControl_ = crossfadeDurationEditor.control;
    crossfadeDurationIncreaseButton_ =
        crossfadeDurationEditor.increaseButton;
    crossfadeDurationDecreaseButton_ =
        crossfadeDurationEditor.decreaseButton;
    crossfadeDurationControl_->setEnabled(false);
    for (QPushButton *button : {editButton_, addButton_}) {
        button->setFixedSize(vtrpon::scaleSize(100, 24));
    }
    // VidDeck: EDIT loads by double-clicking a row and files are added from
    // the File menu or by drag and drop, so these two buttons are hidden.
    editButton_->hide();
    addButton_->hide();
    // A large ON AIR button sits at the top, under the current time.
    onAirButton_->setFixedHeight(vtrpon::scalePx(46));
    onAirButton_->setMinimumWidth(vtrpon::scalePx(220));
    onAirButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto *actionPanel = new QWidget(this);
    actionPanel->setObjectName(QStringLiteral("playlistActionPanel"));
    actionPanel->setAccessibleName(vtrpon::uiText("playlist.actions.accessible"));
    actionPanel->setAttribute(Qt::WA_StyledBackground, true);
    actionPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *buttonRow = new QHBoxLayout(actionPanel);
    buttonRow->setContentsMargins(vtrpon::scalePx(10),
                                  vtrpon::scalePx(8),
                                  vtrpon::scalePx(10),
                                  vtrpon::scalePx(8));
    buttonRow->setSpacing(vtrpon::scalePx(8));
    // VidDeck: CROSSFADE on the first line, NEXT STANDBY (select and
    // prepare the next row after ON AIR) right below it.
    auto *optionColumn = new QVBoxLayout;
    optionColumn->setContentsMargins(0, 0, 0, 0);
    optionColumn->setSpacing(vtrpon::scalePx(2));
    auto *crossfadeRow = new QHBoxLayout;
    crossfadeRow->setContentsMargins(0, 0, 0, 0);
    crossfadeRow->setSpacing(vtrpon::scalePx(8));
    crossfadeRow->addWidget(crossfadeCheckBox_);
    crossfadeRow->addWidget(crossfadeDurationControl_);
    optionColumn->addLayout(crossfadeRow);
    autoNextCheckBox_ = new QCheckBox(vtrpon::uiText("playlist.auto_next"), actionPanel);
    autoNextCheckBox_->setObjectName(QStringLiteral("playlistAutoNextCheckBox"));
    autoNextCheckBox_->setToolTip(vtrpon::uiText("playlist.auto_next.tooltip"));
    autoNextCheckBox_->setFocusPolicy(Qt::NoFocus);
    QObject::connect(autoNextCheckBox_, &QCheckBox::toggled, this,
                     &PlaylistPanel::autoNextToggled);
    optionColumn->addWidget(autoNextCheckBox_);
    buttonRow->addLayout(optionColumn);
    buttonRow->addWidget(onAirButton_, 1);

    setTabOrder(editButton_, addButton_);
    setTabOrder(addButton_, crossfadeCheckBox_);
    setTabOrder(crossfadeCheckBox_, crossfadeDurationSpinBox_);
    setTabOrder(crossfadeDurationSpinBox_, crossfadeDurationIncreaseButton_);
    setTabOrder(crossfadeDurationIncreaseButton_,
                crossfadeDurationDecreaseButton_);
    setTabOrder(crossfadeDurationDecreaseButton_, onAirButton_);

    auto *itemControlRow = new QHBoxLayout;
    itemControlRow->setContentsMargins(0, 0, 0, 0);
    itemControlRow->setSpacing(vtrpon::scalePx(3));
    itemControlRow->addWidget(moveUpButton_);
    itemControlRow->addWidget(moveDownButton_);
    itemControlRow->addWidget(removeButton_);
    itemControlRow->addStretch();
    itemControlRow->addWidget(bulkOperationComboBox_);
    itemControlRow->addWidget(bulkApplyButton_);

    setTabOrder(moveUpButton_, moveDownButton_);
    setTabOrder(moveDownButton_, removeButton_);
    setTabOrder(removeButton_, bulkOperationComboBox_);
    setTabOrder(bulkOperationComboBox_, bulkApplyButton_);
    setTabOrder(bulkApplyButton_, editButton_);

    clockRow_ = new QWidget(this);
    clockRow_->setObjectName(QStringLiteral("playlistClockRow"));
    clockRow_->setAttribute(Qt::WA_StyledBackground, true);
    clockRow_->setFixedHeight(vtrpon::scalePx(22));
    clockRow_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *clockLayout = new QHBoxLayout(clockRow_);
    clockLayout->setContentsMargins(vtrpon::scalePx(8), 0,
                                    vtrpon::scalePx(8), 0);
    clockLayout->setSpacing(vtrpon::scalePx(7));
    clockLayout->addStretch(1);

    clockTitleLabel_ = new QLabel(clockRow_);
    clockTitleLabel_->setObjectName(QStringLiteral("playlistClockTitle"));
    clockTitleLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // VidDeck 1.23.1: at least 96 px, wider when a large UI text size
    // needs it ("CURRENT TIME" was cut to "RRENT TIME").
    clockTitleLabel_->setMinimumWidth(vtrpon::scalePx(96));
    clockTitleLabel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    clockLayout->addWidget(clockTitleLabel_);

    clockValueLabel_ = new QLabel(clockRow_);
    clockValueLabel_->setObjectName(QStringLiteral("playlistCurrentTime"));
    clockValueLabel_->setAlignment(Qt::AlignCenter);
    clockValueLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont clockFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    clockFont.setPointSizeF(12.0 * vtrpon::uiScale());
    clockFont.setWeight(QFont::DemiBold);
    clockValueLabel_->setFont(clockFont);
    clockValueLabel_->setMinimumWidth(
        clockValueLabel_->fontMetrics().horizontalAdvance(
            QStringLiteral("88:88:88")));
    clockValueLabel_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    clockLayout->addWidget(clockValueLabel_);
    clockLayout->addSpacing(vtrpon::scalePx(96 + 7));
    clockLayout->addStretch(1);

    applyTimeSettings();
    clockTimer_ = new QTimer(this);
    clockTimer_->setInterval(250);
    QObject::connect(clockTimer_, &QTimer::timeout, this,
                     &PlaylistPanel::updateCurrentTime);
    clockTimer_->start();
    // VidDeck 1.35.0: moves the LOADING bars while any is on screen.
    auto *loadingTimer = new QTimer(this);
    loadingTimer->setInterval(80);
    QObject::connect(loadingTimer, &QTimer::timeout, this, [this] {
        if (vtrpon::takeMediaLoadingPainted() && list_) list_->viewport()->update();
    });
    loadingTimer->start();
    updateCurrentTime();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(vtrpon::scalePx(12), vtrpon::scalePx(12),
                               vtrpon::scalePx(12), vtrpon::scalePx(12));
    layout->setSpacing(vtrpon::scalePx(6));
    // VidDeck: current time and the ON AIR action row lead the panel.
    layout->addLayout(titleRow);
    layout->addWidget(clockRow_);
    hourGauge_ = new HourGaugeWidget(this);
    layout->addWidget(hourGauge_);
    layout->addWidget(actionPanel);
    layout->addLayout(playlistNameRow);
    layout->addLayout(playlistTabsRow);
    multiRowHeader_ = new MultiRowHeader(list_, this);
    multiRowHeader_->setObjectName(QStringLiteral("playlistMultiRowHeader"));
    multiRowHeader_->hide();
    layout->addWidget(multiRowHeader_);
    layout->addWidget(list_, 1);
    layout->addLayout(itemControlRow);
    if (userInfoCenter_) {
        userInfoBar_ = new UserInfoBar(userInfoCenter_, this);
        layout->addWidget(userInfoBar_);
    }

    setTabOrder(playlistNameEdit_, playlistTabs_);
    setTabOrder(playlistTabs_, listViewButton_);
    setTabOrder(listViewButton_, tileViewButton_);
    setTabOrder(tileViewButton_, list_);
    setTabOrder(list_, moveUpButton_);
}

QWidget *PlaylistPanel::takeUserInfoBar()
{
    QWidget *bar = userInfoBar_;
    if (!bar) return nullptr;
    if (layout()) layout()->removeWidget(bar);
    userInfoBar_ = nullptr;
    return bar;
}

void PlaylistPanel::bindSelectionOperations()
{
    using A = ControllerOperations::Action;
    operations_->setGuard<quint64>(A::SelectItem, this, [this](quint64 id) {
        const auto state = model_->itemState(id);
        return state && state->playlistNumber == model_->activePlaylistNumber();
    });
    operations_->bind<quint64>(A::SelectItem, this, [this](quint64 id) {
        auto *item = itemsById_.value(id, nullptr);
        if (!item) return false;
        QScopedValueRollback<bool> selecting(selectingThroughOperation_, true);
        list_->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
        return selectedItemId() == id;
    });
    operations_->setGuard<int>(A::SelectItemNumber, this, [this](int number) {
        return number > 0 && number <= model_->itemCount();
    });
    operations_->bind<int>(A::SelectItemNumber, this, [this](int number) {
        return operations_->execute(A::SelectItem,
                                    model_->itemIdAt(model_->activePlaylistNumber(), number - 1));
    });
    operations_->setGuard<int>(A::SelectRelativeItem, this, [this](int offset) {
        const quint64 targetId = relativeSelectionTarget(offset);
        return targetId != 0 && targetId != selectedItemId();
    });
    operations_->bind<int>(A::SelectRelativeItem, this, [this](int offset) {
        return operations_->execute(A::SelectItem, relativeSelectionTarget(offset));
    });
    operations_->setGuard<>(A::RemoveSelectedItem, this, [this] {
        return canRemoveSelectedItem();
    });
    operations_->bind<>(A::RemoveSelectedItem, this, [this] {
        return operations_->execute(A::RemoveItem, selectedItemId());
    });
    operations_->setGuard<PlaylistBulkOperation>(A::PlaylistBulk, this,
        [this](PlaylistBulkOperation operation) { return canApplyBulkOperation(operation); });
    operations_->bindMember(A::CopySelectedState, this, &PlaylistPanel::copySelectedItemState);
    operations_->bindMember(A::PasteSelectedState, this, &PlaylistPanel::pasteSelectedItemState);
}

void PlaylistPanel::connectInputs()
{
    connectPlaylistInputWidgets(list_, playlistTabs_, {
        [this](quint64 itemId, int targetInsertionRow, bool copy) {
            emit itemDropRequested(itemId, model_->activePlaylistNumber(),
                                   targetInsertionRow, copy);
        },
        [this](const QStringList &paths) { emit filesDropped(paths); },
        [this](quint64 itemId, const QPoint &globalPosition) {
            contextMenu_->showItemContextMenu(itemId, globalPosition);
        },
        [this](quint64 itemId) {
            QListWidgetItem *item = itemsById_.value(itemId, nullptr);
            if (!item) {
                return;
            }
            list_->setCurrentItem(item);
            if (selectedItemId() == itemId) {
                emit onAirRequested();
            }
        },
        [this](quint64 itemId, int targetPlaylistNumber, bool copy) {
            emit itemDropRequested(
                itemId, targetPlaylistNumber,
                model_->itemCount(targetPlaylistNumber), copy);
        }
    });
    // VidDeck 1.21.0: while ON AIR (playing, paused or stopped), a mouse click
    // does not change the standby row and a double-click only loads EDIT.
    // Keyboard, keypad, Stream Deck and MIDI selection are unchanged.
    setPlaylistMouseStandbyLock(
        list_, [this] { return model_ && model_->onAirItemId() != 0; },
        [this](quint64 itemId) { emit editItemRequested(itemId); });
    QObject::connect(list_, &QListWidget::itemSelectionChanged, this,
                     [this] {
        if (!selectingThroughOperation_ && selectedItemId() != 0) {
            (void)operations_->execute(ControllerOperations::Action::SelectItem, selectedItemId());
        }
        selectedItemByPlaylist_[model_->activePlaylistNumber()] =
            selectedItemId();
        updateUserInfo();
        updateSelectionControls();
        emit selectionChanged();
        const auto selectedState = selectedItemState();
        if (!list_->property("tileSelectOnlyGesture").toBool()
            && editActivationMode_ == PlaylistEditActivationMode::Selection &&
            selectedState &&
            selectedState->sourceType == PlaylistSourceType::File) {
            selectionEditRequestedId_ = selectedState->id;
            if (!model_->itemConversionInProgress(selectedState->id))
                emit editRequested();
        }
    });
    QObject::connect(list_, &QListWidget::itemClicked, this, [this] {
        const auto selected = selectedItemState();
        // Tab restoration can already select this row without loading EDIT.
        // Clicking that row must still activate it in selection mode.
        if (!list_->property("tileSelectOnlyGesture").toBool() &&
            editActivationMode_ == PlaylistEditActivationMode::Selection &&
            selected && selected->sourceType == PlaylistSourceType::File &&
            selected->id != selectionEditRequestedId_) {
            selectionEditRequestedId_ = selected->id;
            if (!model_->itemConversionInProgress(selected->id))
                emit editRequested();
        }
    });
    QObject::connect(editButton_, &QPushButton::clicked, this,
                     &PlaylistPanel::editRequested);
    // VidDeck: double-clicking a row loads it into EDIT.
    QObject::connect(list_, &QListWidget::itemDoubleClicked, this,
                     [this](QListWidgetItem *item) {
        if (item && item == list_->currentItem()) emit editRequested();
    });
    QObject::connect(listViewButton_, &QToolButton::clicked, this,
                     [this] { setTileViewEnabled(false); });
    QObject::connect(tileViewButton_, &QToolButton::clicked, this,
                     [this] { setTileViewEnabled(true); });
    QObject::connect(moveUpButton_, &QPushButton::clicked, this,
                     [this] {
        const quint64 itemId = selectedItemId();
        if (itemId != 0) {
            emit moveUpRequested(itemId);
        }
    });
    QObject::connect(moveDownButton_, &QPushButton::clicked, this,
                     [this] {
        const quint64 itemId = selectedItemId();
        if (itemId != 0) {
            emit moveDownRequested(itemId);
        }
    });
    QObject::connect(removeButton_, &QPushButton::clicked, this,
                     [this] {
        const quint64 itemId = selectedItemId();
        if (itemId != 0) {
            emit removeRequested(itemId);
        }
    });
    // VidDeck 1.35.4: no Delete key for clips (user request: a stray key
    // press must not remove a clip). Clips are removed from the right-click menu;
    // RemoveSelectedItem stays assignable to MIDI and Stream Deck.
    QObject::connect(addButton_, &QPushButton::clicked, this,
                     &PlaylistPanel::addRequested);
    QObject::connect(onAirButton_, &QPushButton::clicked, this,
                     [this] {
                         if (onAirToggleMode_ && model_->onAirItemId() != 0)
                             emit offAirRequested();
                         else
                             emit onAirRequested();
                     });
    QObject::connect(crossfadeCheckBox_, &QCheckBox::toggled,
                     crossfadeDurationControl_, &QWidget::setEnabled);
    QObject::connect(crossfadeCheckBox_, &QCheckBox::toggled, this,
                     [this](bool enabled) {
        model_->setManualCrossfadeEnabled(model_->activePlaylistNumber(), enabled);
    });
    QObject::connect(crossfadeDurationSpinBox_, &QDoubleSpinBox::valueChanged,
                     this, [this](double seconds) {
        model_->setManualCrossfadeDurationMs(qRound64(seconds * 1000.0));
    });
    QObject::connect(playlistNameEdit_, &QLineEdit::textEdited, this,
                     [this](const QString &name) {
        (void)operations_->execute(ControllerOperations::Action::RenamePlaylist,
                                   model_->activePlaylistNumber(), name);
    });
    QObject::connect(playlistTabs_, &QTabBar::tabMoved, this,
                     [this](int, int destinationIndex) {
        model_->movePlaylist(playlistTabs_->tabData(destinationIndex).toInt(),
                             destinationIndex);
    });
    QObject::connect(playlistTabs_, &QTabBar::currentChanged, this,
                     [this](int tabIndex) {
        if (tabIndex < 0) {
            return;
        }
        const int playlistNumber =
            playlistTabs_->tabData(tabIndex).toInt();
        if (playlistNumber == 0) {
            (void)operations_->execute(ControllerOperations::Action::CreatePlaylist);
            return;
        }
        (void)operations_->execute(ControllerOperations::Action::ActivatePlaylist,
                                   model_->playlistDisplayNumber(playlistNumber));
    });
}

void PlaylistPanel::connectModel()
{
    QObject::connect(model_, &PlaylistModel::playlistOrderChanged, this, [this] {
        const QSignalBlocker blocker(playlistTabs_);
        const auto playlists = model_->playlists();
        int index = 0;
        for (const PlaylistState &playlist : playlists) {
            if (playlist.hidden()) continue; // the MAL and aux columns have no tab
            const int previousIndex = tabIndexForPlaylist(playlist.number);
            if (previousIndex >= 0 && previousIndex != index) {
                playlistTabs_->moveTab(previousIndex, index);
            }
            ++index;
        }
    });
    QObject::connect(model_, &PlaylistModel::itemAdded, this,
                     [this](quint64 itemId) {
        const auto state = itemState(itemId);
        if (!state || state->playlistNumber !=
                          model_->activePlaylistNumber()) {
            return;
        }
        addVisibleItem(itemId);
        updateItemOrder(state->itemNumber - 1);
        updateSelectionControls();
    });
    QObject::connect(model_, &PlaylistModel::itemRemoved, this,
                     [this](quint64 itemId, int previousRow) {
        const quint64 previousSelectedId = selectedItemId();
        QListWidgetItem *item = itemsById_.take(itemId);
        if (!item) {
            return;
        }
        const int row = list_->row(item);
        {
            const QSignalBlocker blocker(list_);
            delete list_->takeItem(row);
            if (previousSelectedId == itemId) {
                if (list_->count() > 0) {
                    list_->setCurrentItem(list_->item((std::min)(
                        previousRow, list_->count() - 1)));
                } else {
                    list_->clearSelection();
                }
            }
        }
        updateItemOrder(previousRow);
        updateUserInfo();
        updateSelectionControls();
        if (selectedItemId() != previousSelectedId) {
            emit selectionChanged();
        }
    });
    QObject::connect(model_, &PlaylistModel::itemMoved, this,
                     [this](quint64 itemId, int previousRow, int currentRow) {
        QListWidgetItem *item = itemsById_.value(itemId, nullptr);
        if (!item) {
            return;
        }
        const quint64 selectedId = selectedItemId();
        {
            const QSignalBlocker blocker(list_);
            const int displayedRow = list_->row(item);
            if (displayedRow != currentRow) {
                QListWidgetItem *movedItem = list_->takeItem(displayedRow);
                list_->insertItem(currentRow, movedItem);
            }
            if (QListWidgetItem *selectedItem =
                    itemsById_.value(selectedId, nullptr)) {
                list_->setCurrentItem(selectedItem);
            }
        }
        updateItemOrder((std::min)(previousRow, currentRow),
                        (std::max)(previousRow, currentRow));
        updateSelectionControls();
        list_->scrollToItem(item);
    });
    QObject::connect(
        model_, &PlaylistModel::itemMovedToPlaylist, this,
        [this](quint64 itemId, int previousPlaylistNumber, int,
               int currentPlaylistNumber, int) {
            if (itemId == model_->onAirItemId()) {
                updateOnAirPlaylistTab();
            }
            const int activePlaylistNumber = model_->activePlaylistNumber();
            if (activePlaylistNumber != previousPlaylistNumber &&
                activePlaylistNumber != currentPlaylistNumber) {
                return;
            }
            rebuildActivePlaylist();
            if (activePlaylistNumber == currentPlaylistNumber) {
                if (QListWidgetItem *item = itemsById_.value(itemId, nullptr)) {
                    list_->setCurrentItem(item);
                    list_->scrollToItem(item);
                }
            }
        });
    QObject::connect(
        model_, &PlaylistModel::itemCopiedToPlaylist, this,
        [this](quint64, quint64 copiedItemId, int playlistNumber, int) {
            if (model_->activePlaylistNumber() != playlistNumber) {
                return;
            }
            if (QListWidgetItem *item =
                    itemsById_.value(copiedItemId, nullptr)) {
                list_->setCurrentItem(item);
                list_->scrollToItem(item);
            }
        });
    QObject::connect(model_, &PlaylistModel::itemChanged, this,
                     [this](quint64 itemId) {
        updateItemDisplay(itemId);
        updateItemVisual(itemId);
    });
    QObject::connect(model_, &PlaylistModel::itemConversionStateChanged, this,
                     [this](quint64 itemId) {
        updateItemDisplay(itemId);
        updateItemVisual(itemId);
        updateSelectionControls();
        if (QListWidgetItem *item = itemsById_.value(itemId, nullptr)) {
            list_->viewport()->update(list_->visualItemRect(item));
        }
        if (!model_->itemConversionInProgress(itemId) &&
            editActivationMode_ == PlaylistEditActivationMode::Selection &&
            selectionEditRequestedId_ == itemId && selectedItemId() == itemId) {
            // Selection may have requested EDIT while media analysis was still
            // pending. Retry after the replacement signals finish propagating.
            QTimer::singleShot(0, this, [this, itemId] {
                const auto selected = selectedItemState();
                if (editActivationMode_ == PlaylistEditActivationMode::Selection &&
                    selectionEditRequestedId_ == itemId && selected &&
                    selected->id == itemId &&
                    selected->sourceType == PlaylistSourceType::File &&
                    !model_->itemConversionInProgress(itemId))
                    emit editRequested();
            });
        }
    });
    QObject::connect(model_, &PlaylistModel::countChanged, this,
                     [this] { updateItemCount(); });
    QObject::connect(model_, &PlaylistModel::onAirStateChanged, this,
                     [this](quint64 previousItemId,
                            quint64 currentItemId) {
         if (previousItemId != currentItemId) {
             setOnAirHighlightOpacity(previousItemId, 0.0);
             setOnAirHighlightOpacity(currentItemId, 1.0);
         }
         updateItemVisual(previousItemId);
         updateItemVisual(currentItemId);
         updateOnAirPlaylistTab();
         updateUserInfo();
         updateSelectionControls();
         followOnAirItem();
     });
    QObject::connect(model_, &PlaylistModel::cueStateChanged, this,
                     [this](quint64 previousItemId,
                            quint64 currentItemId) {
        updateItemVisual(previousItemId);
        updateItemVisual(currentItemId);
        updateUserInfo();
        updateSelectionControls();
    });
    QObject::connect(model_, &PlaylistModel::dskStateChanged, this,
                     [this](quint64 previousItemId,
                            quint64 currentItemId) {
        updateItemVisual(previousItemId);
        updateItemVisual(currentItemId);
    });
    QObject::connect(model_, &PlaylistModel::editStateChanged, this,
                     [this](quint64 previousItemId,
                            quint64 currentItemId) {
        updateItemVisual(previousItemId);
        updateItemVisual(currentItemId);
        // EDIT is empty again (Apply, or the clip left EDIT): follow the
        // ON AIR clip again at once.
        if (currentItemId == 0) followOnAirItem();
    });
    QObject::connect(model_, &PlaylistModel::playlistAdded, this,
                     [this] {
        rebuildPlaylistTabs();
        updateBulkControls();
    });
    QObject::connect(model_, &PlaylistModel::playlistRemoved, this,
                     [this](int playlistNumber) {
        selectedItemByPlaylist_.remove(playlistNumber);
        rebuildPlaylistTabs();
        updateBulkControls();
    });
    QObject::connect(model_, &PlaylistModel::playlistNameChanged, this,
                     [this](int playlistNumber, const QString &name) {
        const int tabIndex = tabIndexForPlaylist(playlistNumber);
        if (tabIndex >= 0) {
            playlistTabs_->setTabToolTip(
                tabIndex, name.isEmpty()
                              ? vtrpon::uiText("playlist.default_name")
                                    .arg(model_->playlistDisplayNumber(playlistNumber))
                              : name);
        }
        if (playlistNumber == model_->activePlaylistNumber() &&
            playlistNameEdit_->text() != name) {
            playlistNameEdit_->setText(name);
        }
    });
    QObject::connect(model_, &PlaylistModel::activePlaylistChanged, this,
                     [this](int previousPlaylistNumber,
                            int currentPlaylistNumber) {
        selectedItemByPlaylist_[previousPlaylistNumber] = selectedItemId();
        const int tabIndex = tabIndexForPlaylist(currentPlaylistNumber);
        if (tabIndex >= 0 && playlistTabs_->currentIndex() != tabIndex) {
            const QSignalBlocker blocker(playlistTabs_);
            playlistTabs_->setCurrentIndex(tabIndex);
        }
        rebuildActivePlaylist();
    });
    QObject::connect(model_, &PlaylistModel::modelReset, this, [this] {
        selectedItemByPlaylist_.clear();
        rebuildPlaylistTabs();
        rebuildActivePlaylist();
    });
}

void PlaylistPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslateUi();
    }
}

void PlaylistPanel::retranslateUi()
{
    findChild<QLabel *>(QStringLiteral("playlistTitle"))
        ->setText(vtrpon::uiText("playlist.title"));
    findChild<QLabel *>(QStringLiteral("playlistNameLabel"))
        ->setText(vtrpon::uiText("playlist.name.label"));
    playlistNameEdit_->setAccessibleName(
        vtrpon::uiText("playlist.name.accessible"));
    playlistNameEdit_->setPlaceholderText(
        vtrpon::uiText("playlist.name.placeholder"));
    playlistTabs_->setAccessibleName(
        vtrpon::uiText("playlist.tabs.accessible"));
    listViewButton_->setAccessibleName(
        vtrpon::uiText("playlist.view.list"));
    listViewButton_->setToolTip(vtrpon::uiText("playlist.view.list"));
    tileViewButton_->setAccessibleName(
        vtrpon::uiText("playlist.view.tiles"));
    tileViewButton_->setToolTip(
        vtrpon::uiText("playlist.view.tiles.tooltip"));
    list_->setAccessibleName(vtrpon::uiText("playlist.items.accessible"));
    list_->setAccessibleDescription(vtrpon::uiText(
        list_->viewMode() == QListView::IconMode
            ? "playlist.tiles.description"
            : "playlist.list.description"));
    moveUpButton_->setAccessibleName(
        vtrpon::uiText("playlist.move_up.accessible"));
    moveUpButton_->setToolTip(vtrpon::uiText("playlist.move_up.tooltip"));
    moveDownButton_->setAccessibleName(
        vtrpon::uiText("playlist.move_down.accessible"));
    moveDownButton_->setToolTip(vtrpon::uiText("playlist.move_down.tooltip"));
    removeButton_->setText(vtrpon::uiText("playlist.delete"));
    removeButton_->setAccessibleName(
        vtrpon::uiText("playlist.delete.accessible"));
    removeButton_->setToolTip(vtrpon::uiText("playlist.delete.tooltip"));
    bulkMenu_->setTitle(vtrpon::uiText("menu.playlist"));
    bulkMenu_->findChild<QAction *>(QStringLiteral("playlistMenuCopyStateAction"))->setText(
        vtrpon::uiText("playlist.context.copy_state"));
    bulkMenu_->findChild<QAction *>(QStringLiteral("playlistMenuPasteStateAction"))->setText(
        vtrpon::uiText("playlist.context.paste_state"));
    const char *textIds[] = {"playlist.bulk.start_play_all", "playlist.bulk.play_once",
        "playlist.bulk.repeat_all", "playlist.bulk.shuffle",
        "playlist.bulk.clear", "playlist.bulk.delete",
        "playlist.bulk.undo"};
    int index = 0;
    for (auto *action : bulkMenu_->actions()) {
        if (action->data().isValid()) action->setText(vtrpon::uiText(textIds[index++]));
    }
    {
        const auto selected = bulkOperationComboBox_->currentData();
        const QSignalBlocker blocker(bulkOperationComboBox_);
        bulkOperationComboBox_->clear();
        bulkOperationComboBox_->addItem(vtrpon::uiText("playlist.bulk.title"));
        bulkOperationComboBox_->insertSeparator(1);
        // Same groups as the menu, separated the same way.
        bool separatorPending = false;
        for (auto *action : bulkMenu_->actions()) {
            if (action->isSeparator()) {
                separatorPending = bulkOperationComboBox_->count() > 1;
                continue;
            }
            if (!action->data().isValid() ||
                !isComboBulkOperation(static_cast<PlaylistBulkOperation>(action->data().toInt())))
                continue;
            if (separatorPending)
                bulkOperationComboBox_->insertSeparator(bulkOperationComboBox_->count());
            separatorPending = false;
            // VidDeck 1.36.7: the menu text ends with "\t<key>" (shown, not owned).
            bulkOperationComboBox_->addItem(action->text().section(QLatin1Char('\t'), 0, 0), action->data());
        }
        const int selectedIndex = selected.isValid() ? bulkOperationComboBox_->findData(selected) : 0;
        bulkOperationComboBox_->setCurrentIndex(selectedIndex >= 0 ? selectedIndex : 0);
    }
    bulkOperationComboBox_->setAccessibleName(vtrpon::uiText("playlist.bulk.accessible"));
    bulkOperationComboBox_->setToolTip(vtrpon::uiText("playlist.bulk.tooltip"));
    bulkApplyButton_->setText(vtrpon::uiText("common.apply"));
    bulkApplyButton_->setAccessibleName(vtrpon::uiText("playlist.bulk.apply.accessible"));
    bulkApplyButton_->setToolTip(vtrpon::uiText("playlist.bulk.apply.tooltip"));
    updateBulkControls();

    editButton_->setText(vtrpon::uiText("info.source.edit"));
    editButton_->setAccessibleName(
        vtrpon::uiText("playlist.edit.accessible"));
    addButton_->setText(vtrpon::uiText("playlist.add_files"));
    addButton_->setAccessibleName(vtrpon::uiText("playlist.add.accessible"));
    addButton_->setToolTip(vtrpon::uiText("playlist.add.tooltip"));
    onAirButton_->setText(vtrpon::uiText("playlist.on_air"));
    onAirButton_->setAccessibleName(
        vtrpon::uiText("playlist.on_air.accessible"));
    crossfadeCheckBox_->setText(vtrpon::uiText("playlist.crossfade"));
    if (autoNextCheckBox_) {
        autoNextCheckBox_->setText(vtrpon::uiText("playlist.auto_next"));
        autoNextCheckBox_->setToolTip(vtrpon::uiText("playlist.auto_next.tooltip"));
    }
    crossfadeCheckBox_->setAccessibleName(
        vtrpon::uiText("playlist.crossfade.accessible"));
    crossfadeCheckBox_->setToolTip(
        vtrpon::uiText("playlist.crossfade.tooltip"));
    crossfadeDurationSpinBox_->setAccessibleName(
        vtrpon::uiText("playlist.crossfade_duration.accessible"));
    retranslateDurationButtons(crossfadeDurationSpinBox_,
                               crossfadeDurationIncreaseButton_,
                               crossfadeDurationDecreaseButton_);
    findChild<QWidget *>(QStringLiteral("playlistActionPanel"))
        ->setAccessibleName(vtrpon::uiText("playlist.actions.accessible"));
    clockTitleLabel_->setText(vtrpon::uiText("playlist.current_time"));
    updateCurrentTime();
    if (!editShortcut_.isEmpty() || !onAirShortcut_.isEmpty()) {
        setShortcutLabels(editShortcut_, onAirShortcut_);
    } else {
        editButton_->setToolTip(vtrpon::uiText("playlist.edit.tooltip"));
        onAirButton_->setToolTip(vtrpon::uiText("playlist.on_air.tooltip"));
    }
    rebuildPlaylistTabs();
    updateItemCount();
    updateSelectionControls();
    for (auto item = itemsById_.cbegin(); item != itemsById_.cend(); ++item) {
        const auto state = itemState(item.key());
        if (state && !thumbnails_->contains(item.key())) {
            item.value()->setData(kThumbnailRole,
                                  createThumbnailPlaceholder(*state));
        }
        updateItemDisplay(item.key());
        updateItemVisual(item.key());
    }
    list_->viewport()->update();
}

vtrpon::NetworkTimeClock *PlaylistPanel::networkTimeClock() const
{
    return networkTimeClock_;
}

void PlaylistPanel::applyTimeSettings()
{
    if (networkTimeClock_) networkTimeClock_->setTimeZone(vtrpon::savedClockTimeZone());
    QFont font = vtrpon::savedClockFont();
    // VidDeck: the playlist clock is twice the chosen clock font size.
    font.setPointSizeF(font.pointSizeF() * vtrpon::uiScale() * kClockEnlargement);
    clockValueLabel_->setFont(font);
    clockValueLabel_->setMinimumWidth(clockValueLabel_->fontMetrics().horizontalAdvance(QStringLiteral("88:88:88")) + vtrpon::scalePx(12));
    clockRow_->setFixedHeight(std::max(vtrpon::scalePx(22), clockValueLabel_->fontMetrics().height() + vtrpon::scalePx(2)));
    updateCurrentTime();
}

void PlaylistPanel::updateCurrentTime()
{
    const QDateTime currentDateTime = networkTimeClock_
        ? networkTimeClock_->currentLocalDateTime()
        : QDateTime::currentDateTimeUtc().toTimeZone(vtrpon::savedClockTimeZone());
    const QString timeText = QLocale().toString(
        currentDateTime.time(), QStringLiteral("HH:mm:ss"));
    if (hourGauge_)
        static_cast<HourGaugeWidget *>(hourGauge_)->setTime(currentDateTime.time());
    if (clockValueLabel_->text() != timeText) {
        clockValueLabel_->setText(timeText);
    }

    const QString accessibleName =
        vtrpon::uiText("playlist.current_time.accessible").arg(timeText);
    if (clockRow_->accessibleName() != accessibleName) {
        clockRow_->setAccessibleName(accessibleName);
    }
    const QString toolTip = networkTimeClock_
        && networkTimeClock_->isNetworkSynchronized()
        ? vtrpon::uiText("playlist.current_time.ntp_tooltip")
        : vtrpon::uiText("playlist.current_time.local_tooltip");
    if (clockRow_->toolTip() != toolTip) {
        clockRow_->setToolTip(toolTip);
        clockRow_->setAccessibleDescription(toolTip);
        clockTitleLabel_->setToolTip(toolTip);
        clockValueLabel_->setToolTip(toolTip);
    }
}

void PlaylistPanel::addVisibleItem(quint64 itemId)
{
    const auto state = itemState(itemId);
    if (!state || state->playlistNumber != model_->activePlaylistNumber()
        || itemsById_.contains(itemId)) {
        return;
    }
    auto *item = new QListWidgetItem(
        statusIcon(StatusIconState::None), QString());
    list_->insertItem(std::clamp(state->itemNumber - 1, 0, list_->count()),
                      item);
    item->setData(kItemIdRole, QVariant::fromValue<qulonglong>(itemId));
    item->setData(kStatusIconStateRole,
                  static_cast<int>(StatusIconState::None));
    item->setData(kOnAirHighlightOpacityRole,
                  itemId == model_->onAirItemId() ? 1.0 : 0.0);
    itemsById_.insert(itemId, item);
    refreshThumbnail(itemId);
    updateItemVisual(itemId);
}

void PlaylistPanel::rebuildActivePlaylist()
{
    selectionEditRequestedId_ = 0;
    const int playlistNumber = model_->activePlaylistNumber();
    crossfadeCheckBox_->setChecked(
        model_->manualCrossfadeEnabled(playlistNumber));
    crossfadeDurationSpinBox_->setValue(model_->manualCrossfadeDurationMs() / 1000.0);
    crossfadeDurationControl_->setEnabled(crossfadeCheckBox_->isChecked());
    const quint64 selectedId =
        selectedItemByPlaylist_.value(playlistNumber, 0);
    {
        const QSignalBlocker blocker(list_);
        list_->clear();
        itemsById_.clear();
        for (int row = 0; row < model_->itemCount(); ++row) {
            addVisibleItem(model_->itemIdAt(row));
        }
        if (QListWidgetItem *selectedItem =
                itemsById_.value(selectedId, nullptr)) {
            list_->setCurrentItem(selectedItem);
        } else {
            list_->clearSelection();
        }
    }
    updatePlaylistNameEditor();
    updateItemCount();
    updateUserInfo();
    updateSelectionControls();
    emit selectionChanged();
    followOnAirItem();
}

void PlaylistPanel::rebuildPlaylistTabs()
{
    const QSignalBlocker blocker(playlistTabs_);
    while (playlistTabs_->count() > 0) {
        playlistTabs_->removeTab(playlistTabs_->count() - 1);
    }
    for (const PlaylistState &playlist : model_->playlists()) {
        addPlaylistTab(playlist.number);
    }
    const int addTabIndex = playlistTabs_->addTab(QStringLiteral("+"));
    playlistTabs_->setTabData(addTabIndex, 0);
    playlistTabs_->setTabToolTip(addTabIndex,
                                 vtrpon::uiText("playlist.add_tab.tooltip"));
    playlistTabs_->setCurrentIndex(
        tabIndexForPlaylist(model_->activePlaylistNumber()));
    updateOnAirPlaylistTab();
}

void PlaylistPanel::addPlaylistTab(int playlistNumber)
{
    if (playlistNumber <= 0 || tabIndexForPlaylist(playlistNumber) >= 0
        || model_->isHiddenPlaylist(playlistNumber)) {
        return;
    }
    int insertIndex = playlistTabs_->count();
    if (insertIndex > 0
        && playlistTabs_->tabData(insertIndex - 1).toInt() == 0) {
        --insertIndex;
    }
    const QString tabText =
        QString::number(model_->playlistDisplayNumber(playlistNumber));
    playlistTabs_->insertTab(insertIndex, tabText);
    playlistTabs_->setTabData(insertIndex, playlistNumber);
    const QString name = model_->playlistName(playlistNumber);
    playlistTabs_->setTabToolTip(
        insertIndex, name.isEmpty()
                         ? vtrpon::uiText("playlist.default_name").arg(
                               model_->playlistDisplayNumber(playlistNumber))
                         : name);
}

int PlaylistPanel::tabIndexForPlaylist(int playlistNumber) const
{
    for (int tabIndex = 0; tabIndex < playlistTabs_->count(); ++tabIndex) {
        if (playlistTabs_->tabData(tabIndex).toInt() == playlistNumber) {
            return tabIndex;
        }
    }
    return -1;
}

void PlaylistPanel::setTileViewEnabled(bool enabled)
{
    const quint64 selectedId = selectedItemId();
    {
        const QSignalBlocker listViewBlocker(listViewButton_);
        const QSignalBlocker tileViewBlocker(tileViewButton_);
        listViewButton_->setChecked(!enabled);
        tileViewButton_->setChecked(enabled);
    }

    list_->setUpdatesEnabled(false);
    list_->setViewMode(enabled ? QListView::IconMode : QListView::ListMode);
    list_->setFlow(enabled ? QListView::LeftToRight : QListView::TopToBottom);
    list_->setWrapping(enabled);
    list_->setResizeMode(QListView::Adjust);
    list_->setDragEnabled(true);
    list_->setAcceptDrops(true);
    list_->setDragDropMode(QAbstractItemView::DragDrop);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setDropIndicatorShown(false);
    list_->setGridSize(enabled
                           ? vtrpon::scaleSize(kPlaylistTileWidth,
                                              kPlaylistTileHeight)
                           : QSize());
    list_->setSpacing(vtrpon::scalePx(enabled ? 4 : 3));
    list_->setUniformItemSizes(enabled);
    list_->setProperty("tileView", enabled);
    list_->viewport()->setCursor(enabled ? Qt::PointingHandCursor
                                        : Qt::ArrowCursor);
    list_->setAccessibleDescription(vtrpon::uiText(
        enabled ? "playlist.tiles.description"
                : "playlist.list.description"));
    list_->setUpdatesEnabled(true);
    list_->doItemsLayout();
    list_->viewport()->update();

    if (selectedId != 0) {
        QTimer::singleShot(0, this, [this, selectedId] {
            if (QListWidgetItem *selected =
                    itemsById_.value(selectedId, nullptr)) {
                list_->scrollToItem(selected,
                                    QAbstractItemView::EnsureVisible);
            }
        });
    }
}

bool PlaylistPanel::onAirFollowActive() const
{
    if (!model_ || model_->onAirItemId() == 0 || model_->editItemId() != 0) return false;
    // Filler Content ON AIR: the list stays at the clip it left; following
    // starts again when a playlist clip is back ON AIR (return or TAKE).
    const auto onAir = model_->itemState(model_->onAirItemId());
    return onAir && !model_->isLibraryPlaylist(onAir->playlistNumber);
}

void PlaylistPanel::followOnAirItem()
{
    if (!onAirFollowActive()) return;
    // After the other updates of this change (selection, layout) settle.
    QTimer::singleShot(0, this, [this] {
        if (!onAirFollowActive()) return;
        if (QListWidgetItem *item = itemsById_.value(model_->onAirItemId(), nullptr)) {
            list_->doItemsLayout();
            list_->scrollToItem(item, QAbstractItemView::PositionAtTop);
        }
    });
}

void PlaylistPanel::updateOnAirPlaylistTab()
{
    int playlistNumber = 0;
    const auto onAirItem = model_->itemState(model_->onAirItemId());
    if (onAirItem) {
        playlistNumber = onAirItem->playlistNumber;
    }
    setPlaylistOnAirTab(playlistTabs_, playlistNumber);
}

void PlaylistPanel::updatePlaylistNameEditor()
{
    const QString name =
        model_->playlistName(model_->activePlaylistNumber());
    if (playlistNameEdit_->text() != name) {
        playlistNameEdit_->setText(name);
    }
}

void PlaylistPanel::setShortcutLabels(const QString &editShortcut,
                                      const QString &onAirShortcut)
{
    editShortcut_ = editShortcut;
    onAirShortcut_ = onAirShortcut;
    editButton_->setToolTip(
        vtrpon::uiText("playlist.edit.shortcut_tooltip")
            .arg(editShortcut));
    onAirButton_->setToolTip(
        vtrpon::uiText("playlist.on_air.shortcut_tooltip")
            .arg(onAirShortcut));
    updateSelectionControls();
}

void PlaylistPanel::setEditActivationMode(PlaylistEditActivationMode mode)
{
    editActivationMode_ = mode;
    // VidDeck: the EDIT button stays hidden; in EditButton mode a double
    // click on a row loads it into EDIT instead.
}

void PlaylistPanel::setPreferAudioAlbumArt(bool prefer)
{
    thumbnails_->setPreferAudioAlbumArt(prefer);
}

PlaylistEditActivationMode PlaylistPanel::editActivationMode() const
{
    return editActivationMode_;
}

bool PlaylistPanel::selectNextItemAfter(quint64 itemId)
{
    if (!model_ || itemId == 0) {
        return false;
    }
    const quint64 nextItemId = model_->nextItemIdForPlayout(itemId);
    const auto nextItem = model_->itemState(nextItemId);
    if (!nextItem || nextItemId == itemId) {
        return false;
    }

    selectedItemByPlaylist_[nextItem->playlistNumber] = nextItemId;
    if (model_->activePlaylistNumber() != nextItem->playlistNumber) {
        return model_->setActivePlaylistNumber(nextItem->playlistNumber);
    }
    QListWidgetItem *visibleItem = itemsById_.value(nextItemId, nullptr);
    if (!visibleItem) {
        return false;
    }
    // VidDeck 1.36.10: while a clip is in EDIT the view stays put (selecting
    // scrolls the view by itself, so the position is put back); otherwise
    // the ON AIR clip is kept at the top (the next clip shows below it).
    const bool holdView = model_->onAirItemId() != 0 && !onAirFollowActive();
    const int heldScroll = list_->verticalScrollBar()->value();
    list_->setCurrentItem(visibleItem);
    if (holdView) list_->verticalScrollBar()->setValue(heldScroll);
    else if (model_->onAirItemId() == 0) list_->scrollToItem(visibleItem);
    else followOnAirItem();
    return selectedItemId() == nextItemId;
}

void PlaylistPanel::updateItemOrder(int firstRow, int lastRow)
{
    if (list_->count() == 0) {
        return;
    }
    firstRow = std::clamp(firstRow, 0, list_->count() - 1);
    if (lastRow < 0) {
        lastRow = list_->count() - 1;
    } else {
        lastRow = std::clamp(lastRow, firstRow, list_->count() - 1);
    }

    for (int rowIndex = firstRow; rowIndex <= lastRow; ++rowIndex) {
        QListWidgetItem *item = list_->item(rowIndex);
        updateItemDisplay(item->data(kItemIdRole).toULongLong());
    }
}

void PlaylistPanel::updateSelectionControls()
{
    const quint64 selectedId = selectedItemId();
    const int selectedRow = selectedId == 0
        ? -1 : list_->row(itemsById_.value(selectedId, nullptr));
    moveUpButton_->setEnabled(selectedRow > 0);
    moveDownButton_->setEnabled(
        selectedRow >= 0 && selectedRow + 1 < list_->count());
    removeButton_->setEnabled(canRemoveSelectedItem());
    const auto selectedState = itemState(selectedId);
    const bool conversionInProgress =
        model_->itemConversionInProgress(selectedId);
    editButton_->setEnabled(
        selectedRow >= 0 && selectedState &&
        selectedState->sourceType == PlaylistSourceType::File &&
        !conversionInProgress);
    const bool onAirActive = model_->onAirItemId() != 0;
    onAirButton_->setEnabled(selectedRow >= 0 || (onAirToggleMode_ && onAirActive));
    onAirButton_->setText(vtrpon::uiText("playlist.on_air"));
    onAirButton_->setAccessibleName(vtrpon::uiText(
        onAirToggleMode_ && onAirActive ? "program.off_air.accessible"
                                       : "playlist.on_air.accessible"));
    onAirButton_->setToolTip(onAirToggleMode_
        ? vtrpon::uiText(onAirActive ? "program.off_air.accessible"
                                    : "playlist.on_air.tooltip")
        : (onAirShortcut_.isEmpty() ? vtrpon::uiText("playlist.on_air.tooltip")
            : vtrpon::uiText("playlist.on_air.shortcut_tooltip").arg(onAirShortcut_)));
    if (onAirButton_->property("onAirActive").toBool() != onAirActive) {
        onAirButton_->setProperty("onAirActive", onAirActive);
        repolish(onAirButton_);
    }
    onAirButton_->setAccessibleDescription(
        onAirActive ? vtrpon::uiText("playlist.program.on_air")
                    : vtrpon::uiText("playlist.program.off_air"));
    updateBulkControls();
}

void PlaylistPanel::updateBulkControls()
{
    bulkApplyButton_->setEnabled(false);
    const auto selectedId = selectedItemId();
    const bool selected = model_->itemState(selectedId).has_value();
    bulkMenu_->findChild<QAction *>(QStringLiteral("playlistMenuCopyStateAction"))->setEnabled(selected);
    bulkMenu_->findChild<QAction *>(QStringLiteral("playlistMenuPasteStateAction"))->setEnabled(
        selected && itemOperations_->hasCopiedState() && !model_->itemSettingsLocked(selectedId) &&
        model_->itemState(selectedId)->sourceType == PlaylistSourceType::File);
    for (auto *action : bulkMenu_->actions()) {
        if (!action->data().isValid()) continue;
        const auto operation = static_cast<PlaylistBulkOperation>(action->data().toInt());
        const bool available = canApplyBulkOperation(operation);
        action->setEnabled(available);
        if (action->data() == bulkOperationComboBox_->currentData())
            bulkApplyButton_->setEnabled(available);
    }
}

bool PlaylistPanel::canRemoveSelectedItem() const
{
    const quint64 id = selectedItemId();
    return model_->itemState(id).has_value() && id != model_->onAirItemId();
}

quint64 PlaylistPanel::relativeSelectionTarget(int offset) const
{
    const int playlistNumber = model_->activePlaylistNumber();
    const int count = model_->itemCount(playlistNumber);
    // +-1: arrows, stop at the ends. +-2 (VidDeck Tab / Shift+Tab): one row,
    // wrapping from the last row to the first and back.
    if (count == 0 || (offset != -1 && offset != 1 && offset != -2 && offset != 2)) return 0;
    const bool wrap = offset == -2 || offset == 2;
    const int step = offset > 0 ? 1 : -1;
    const quint64 selectedId = selectedItemId();
    const auto selected = model_->itemState(selectedId);
    int row = 0;
    if (selected && selected->playlistNumber == playlistNumber) {
        row = model_->indexOf(selectedId) + step;
        row = wrap ? (row + count) % count : std::clamp(row, 0, count - 1);
    } else if (wrap && step < 0) {
        row = count - 1;
    }
    return model_->itemIdAt(playlistNumber, row);
}

bool PlaylistPanel::isComboBulkOperation(PlaylistBulkOperation operation)
{
    return operation != PlaylistBulkOperation::Clear &&
           operation != PlaylistBulkOperation::DeletePlaylist &&
           operation != PlaylistBulkOperation::Undo;
}

bool PlaylistPanel::canApplyBulkOperation(PlaylistBulkOperation operation) const
{
    switch (operation) {
    case PlaylistBulkOperation::Undo: return bulkUndoAvailable_;
    case PlaylistBulkOperation::DeletePlaylist: return model_->userPlaylistCount() > 1;
    case PlaylistBulkOperation::PlayOnce:
    case PlaylistBulkOperation::RepeatAll:
    case PlaylistBulkOperation::Shuffle:
    case PlaylistBulkOperation::StartPlayAll:
    case PlaylistBulkOperation::Clear: return model_->itemCount() > 0;
    }
    return false;
}

int PlaylistPanel::itemCount() const
{
    return model_->itemCount();
}

void PlaylistPanel::setBulkUndoAvailable(bool available)
{
    if (bulkUndoAvailable_ == available) {
        return;
    }
    bulkUndoAvailable_ = available;
    updateBulkControls();
}

quint64 PlaylistPanel::selectedItemId() const
{
    const QList<QListWidgetItem *> selectedItems = list_->selectedItems();
    const QListWidgetItem *item = selectedItems.isEmpty() ? nullptr
                                                          : selectedItems.first();
    return item ? item->data(kItemIdRole).toULongLong() : 0;
}

QString PlaylistPanel::selectedFilePath() const
{
    const auto state = selectedItemState();
    return state ? state->filePath : QString();
}

std::optional<PlaylistItemState> PlaylistPanel::selectedItemState() const
{
    return itemState(selectedItemId());
}

std::optional<PlaylistItemState> PlaylistPanel::itemState(quint64 itemId) const
{
    return model_->itemState(itemId);
}

bool PlaylistPanel::allowItemAction(quint64 itemId, PlaylistItemAction action)
{
    return itemOperations_->allowItemAction(itemId, action);
}

void PlaylistPanel::showBlockedAction(PlaylistItemAction action)
{
    QString actionName;
    switch (action) {
    case PlaylistItemAction::OnAir:
        actionName = vtrpon::uiText("playlist.on_air");
        break;
    case PlaylistItemAction::Edit:
        actionName = vtrpon::uiText("info.source.edit");
        break;
    case PlaylistItemAction::Dsk:
        actionName = QStringLiteral("DSK");
        break;
    case PlaylistItemAction::CopyItem:
        actionName = vtrpon::uiText("playlist.conversion.copy_item_action");
        break;
    case PlaylistItemAction::CopyState:
        actionName = vtrpon::uiText("playlist.context.copy_state");
        break;
    case PlaylistItemAction::PasteState:
        actionName = vtrpon::uiText("playlist.context.paste_state");
        break;
    }
    if (userInfoCenter_) {
        userInfoCenter_->showWarning(
            QStringLiteral("PLAYLIST"),
            vtrpon::LocalizedText("playlist.conversion.action_unavailable")
                .arg(actionName));
    }
}

bool PlaylistPanel::copySelectedItemState()
{
    return itemOperations_->copyItemState(selectedItemId());
}

bool PlaylistPanel::pasteSelectedItemState()
{
    return itemOperations_->pasteItemState(selectedItemId());
}

quint64 PlaylistPanel::onAirItemId() const
{
    return model_->onAirItemId();
}

void PlaylistPanel::setOnAirToggleMode(bool enabled)
{
    onAirToggleMode_ = enabled;
    updateSelectionControls();
}

bool PlaylistPanel::crossfadeEnabled() const
{
    return crossfadeCheckBox_ && crossfadeCheckBox_->isChecked();
}

qint64 PlaylistPanel::crossfadeDurationMs() const
{
    return crossfadeDurationSpinBox_
        ? qRound64(crossfadeDurationSpinBox_->value() * 1000.0)
        : kDefaultItemFadeDurationMs;
}

void PlaylistPanel::setOnAirHighlightOpacity(quint64 itemId, qreal opacity)
{
    QListWidgetItem *item = itemsById_.value(itemId, nullptr);
    if (!item) {
        return;
    }
    const qreal boundedOpacity = std::clamp(opacity, 0.0, 1.0);
    if (!qFuzzyCompare(item->data(kOnAirHighlightOpacityRole).toReal(),
                       boundedOpacity)) {
        item->setData(kOnAirHighlightOpacityRole, boundedOpacity);
    }
}

void PlaylistPanel::setItemThumbnail(quint64 itemId, const QImage &image,
                                     const QString &errorDetail)
{
    thumbnails_->setThumbnail(itemId, image, errorDetail);
}

void PlaylistPanel::refreshThumbnail(quint64 itemId)
{
    QListWidgetItem *item = itemsById_.value(itemId, nullptr);
    const auto state = itemState(itemId);
    if (!item || !state) {
        return;
    }
    item->setData(kThumbnailRole, thumbnails_->contains(itemId)
                      ? thumbnails_->thumbnail(itemId)
                      : createThumbnailPlaceholder(*state));
    item->setData(kThumbnailErrorRole, thumbnails_->errorDetail(itemId));
    thumbnails_->request(itemId);
    updateItemDisplay(itemId);
    list_->viewport()->update(list_->visualItemRect(item));
    // VidDeck 1.36.2: interlaced media is decoded without the GPU (more CPU
    // load, and before 1.36.2 slow motion or crackling sound): say so once
    // per file when it is loaded.
    const QString scan = thumbnails_->sourceScan(itemId);
    if (userInfoCenter_ && scan.endsWith(QLatin1Char('i')) && !state->filePath.isEmpty()) {
        static QSet<QString> warnedFiles;
        const QString key = QFileInfo(state->filePath).absoluteFilePath().toLower();
        if (!warnedFiles.contains(key)) {
            warnedFiles.insert(key);
            userInfoCenter_->showWarning(
                QStringLiteral("PLAYLIST"),
                vtrpon::LocalizedText("playlist.interlaced_warning")
                    .arg(QFileInfo(state->filePath).fileName())
                    .arg(scan));
        }
    }
}

void PlaylistPanel::updateItemCount()
{
    itemCountLabel_->setText(
        vtrpon::uiText("playlist.item_count").arg(model_->itemCount()));
}

void PlaylistPanel::updateItemDisplay(quint64 itemId)
{
    QListWidgetItem *item = itemsById_.value(itemId, nullptr);
    const auto state = itemState(itemId);
    if (!item || !state) {
        return;
    }

    const QString fileName = state->displayName.isEmpty()
        ? QFileInfo(state->filePath).fileName() : state->displayName;
    const auto conversion = model_->itemConversionState(itemId);
    const bool controlsUnavailable = conversion.has_value();
    const bool mediaOffline = model_->itemMediaOffline(itemId);
    const int currentPlayCount = model_->itemCurrentPlayCount(itemId);
    const QString unavailable(QChar(0x2014));
    const QString points = conversion
        ? unavailable
        : formatItemPoints(state->settings);
    const QString modes = conversion
        ? conversionStatusText(*conversion)
        : formatItemModes(state->settings, currentPlayCount);
    const QString displayText = QStringLiteral("%1  %2\n%3\n%4")
        .arg(state->itemNumber)
        .arg(fileName, points, modes);
    item->setText(displayText);
    item->setData(kItemNumberRole, state->itemNumber);
    item->setData(kItemNameRole, fileName);
    item->setData(kItemInPointRole,
                  conversion
                      ? unavailable
                      : formatPlaylistPoint(state->settings.inPointMs));
    item->setData(kItemOutPointRole,
                  controlsUnavailable
                      ? unavailable
                      : formatPlaylistPoint(
                            state->settings.outPointMs.value_or(0)));
    const QString extension = QFileInfo(state->filePath).suffix().toUpper();
    const QString codec = controlsUnavailable ? QString() : thumbnails_->sourceCodec(itemId);
    const QString fileType = extension.isEmpty() ? unavailable : extension;
    item->setData(kItemMediaTypeRole,
                  codec.isEmpty() ? fileType
                                        : QStringLiteral("%1 (%2)").arg(fileType, codec));
    // File attributes describe the source, independently of the editable OUT.
    const QSize sourceSize = thumbnails_->sourceSize(itemId);
    const auto sourceDuration = thumbnails_->sourceDurationMs(itemId);
    const auto outPoint = state->settings.outPointMs.has_value()
        ? state->settings.outPointMs : sourceDuration;
    // VidDeck: without an explicit OUT point the item plays to the end of the
    // media, so show that end (as DUR does) instead of 00:00:00.00.
    if (!controlsUnavailable)
        item->setData(kItemOutPointRole,
                      outPoint ? formatPlaylistPoint(*outPoint) : unavailable);
    // VidDeck 1.14.1: scan type next to the size, for example "1920x1080 60i".
    const QString scan = controlsUnavailable ? QString() : thumbnails_->sourceScan(itemId);
    item->setData(kItemResolutionRole,
                  !controlsUnavailable && !sourceSize.isEmpty()
                      ? (scan.isEmpty()
                             ? QStringLiteral("%1x%2").arg(sourceSize.width()).arg(sourceSize.height())
                             : QStringLiteral("%1x%2 %3%4").arg(sourceSize.width())
                                   .arg(sourceSize.height()).arg(scan)
                                   // VidDeck 1.36.2: interlaced media is marked.
                                   .arg(scan.endsWith(QLatin1Char('i'))
                                            ? QStringLiteral(" ⚠") : QString()))
                      : unavailable);
    // VidDeck 1.9: audio channels of the media file.
    {
      const int channels = state->sourceType == PlaylistSourceType::File && !controlsUnavailable
          ? thumbnails_->sourceAudioChannels(itemId) : -1;
      item->setData(kItemAudioChannelsRole,
                    state->sourceType != PlaylistSourceType::File ? QString()
                    : channels > 0 ? QStringLiteral("%1 ch").arg(channels)
                    : channels == 0 ? vtrpon::uiText("playlist.item.audio_none")
                                    : unavailable);
    }
    // VidDeck 1.17: with ShowTime, DUR is the counted length (Start -> End).
    {
      std::optional<qint64> duration;
      if (outPoint) {
        const PlaylistShowTimeRange range = playlistShowTimeRange(state->settings, *outPoint);
        duration = playlistShowTimeActive(state->settings)
            ? range.endMs - range.startMs
            : (std::max)(qint64{0}, *outPoint - state->settings.inPointMs);
      }
      item->setData(kItemDurationRole, !controlsUnavailable && duration
                                           ? formatPlaylistPoint(*duration) : unavailable);
    }
    item->setData(kItemVolumeRole,
                  controlsUnavailable ? unavailable
                      // VidDeck: show the nominal volume in dB like the EDIT
                      // fader value, not as a linear percentage.
                      : state->settings.nominalVolumeTenthsDb == kMinimumItemVolumeTenthsDb
                          ? QString(QChar(0x2212)) + QChar(0x221e) + QStringLiteral(" dB")
                          : QStringLiteral("%1%2 dB")
                                .arg(state->settings.nominalVolumeTenthsDb >= 0
                                         ? QStringLiteral("+") : QString())
                                .arg(state->settings.nominalVolumeTenthsDb / 10.0, 0, 'f', 2));
    item->setData(kItemStartModeRole,
                  controlsUnavailable
                      ? unavailable
                      : formatItemStartMode(state->settings).toUpper());
    item->setData(kItemEndModeRole,
                  controlsUnavailable
                      ? unavailable
                      : vtrpon::formatPlaylistItemEndMode(
                            state->settings, currentPlayCount).toUpper());
    item->setData(kItemStartModeKindRole, static_cast<int>(state->settings.startMode));
    item->setData(kItemEndModeKindRole, static_cast<int>(state->settings.endMode));
    item->setData(kItemLiveRole, controlsUnavailable);
    item->setData(kItemColorRole, static_cast<int>(state->color));
    item->setData(kItemSeparatorBelowRole, state->separatorBelow);
    item->setData(kItemMediaOfflineRole, mediaOffline);
    // VidDeck 1.35.0: LOADING until the media has been read (thumbnail and
    // file details); a file that cannot be read gets its error image.
    item->setData(kItemMediaLoadingRole,
                  !mediaOffline && !conversion && !thumbnails_->contains(itemId));
    item->setData(kItemConversionActiveRole, conversion.has_value());
    // Media analysis has no measurable progress (indeterminate bar).
    item->setData(kItemConversionProgressRole, conversion ? -1 : 0);
    item->setData(kItemConversionStageRole,
                  conversion ? conversionStageText(conversion->stage)
                             : QString());
    QString accessibleText = displayText;
    accessibleText += QStringLiteral("\nRES %1  DUR %2  VOL %3  TYPE %4")
        .arg(item->data(kItemResolutionRole).toString(),
             item->data(kItemDurationRole).toString(),
             item->data(kItemVolumeRole).toString(),
             item->data(kItemMediaTypeRole).toString());
    if (mediaOffline) {
        accessibleText += QStringLiteral("\nMEDIA OFFLINE");
    }
    item->setData(Qt::AccessibleTextRole, accessibleText);
}

void PlaylistPanel::updateItemVisual(quint64 itemId)
{
    QListWidgetItem *item = itemsById_.value(itemId, nullptr);
    if (!item) {
        return;
    }
    const bool onAir = itemId == model_->onAirItemId();
    const bool dsk = itemId == model_->dskItemId();
    const bool edit = itemId == model_->editItemId();
    int visualState = ItemVisualNone;
    if (onAir) {
        visualState |= ItemVisualOnAir;
    }
    if (dsk) {
        visualState |= ItemVisualDsk;
    }
    if (edit) {
      visualState |= ItemVisualEdit;
    }
    if (item->data(kItemVisualStateRole).toInt() != visualState) {
        item->setData(kItemVisualStateRole, visualState);
    }
    StatusIconState iconState = StatusIconState::None;
    if (onAir) {
        iconState = StatusIconState::OnAir;
    } else if (itemId == model_->cueItemId()) {
        if (model_->cueState() == PlaylistCueState::Ready) {
            iconState = StatusIconState::CueReady;
        } else if (model_->cueState() == PlaylistCueState::Error) {
            iconState = StatusIconState::CueError;
        } else if (model_->cueState() == PlaylistCueState::Pending
                   || model_->cueState() == PlaylistCueState::Loading) {
            iconState = StatusIconState::CuePending;
        }
    }
    if (item->data(kStatusIconStateRole).toInt()
        != static_cast<int>(iconState)) {
        item->setData(kStatusIconStateRole, static_cast<int>(iconState));
        item->setIcon(statusIcon(iconState));
    }
    QFont font = item->font();
    font.setBold(onAir || dsk || edit
                 || iconState == StatusIconState::CueReady);
    item->setFont(font);
    const auto state = itemState(itemId);
    const auto conversion = model_->itemConversionState(itemId);
    QString description = conversion
        ? conversionStatusText(*conversion)
        : vtrpon::uiText("playlist.item.description");
    if (onAir) {
        description = vtrpon::uiText("playlist.state.on_air");
    } else if (iconState == StatusIconState::CueReady) {
        description = vtrpon::uiText("playlist.state.cue_ready");
    } else if (iconState == StatusIconState::CuePending) {
        description = vtrpon::uiText("playlist.state.cue_pending");
    } else if (iconState == StatusIconState::CueError) {
        description = vtrpon::uiText("playlist.state.cue_failed");
    }
    QStringList activeStates;
    if (onAir) {
        activeStates.append(vtrpon::uiText("playlist.on_air"));
    }
    if (dsk) {
        activeStates.append(QStringLiteral("DSK"));
    }
    if (edit) {
        activeStates.append(QStringLiteral("EDIT"));
    }
    if (!activeStates.isEmpty()) {
        description += vtrpon::uiText("playlist.item.state_suffix").arg(
            activeStates.join(QStringLiteral(", ")));
    }
    if (state) {
        description += conversion
            ? QString()
            : QLatin1Char(' ') + formatItemPoints(state->settings)
                  + QLatin1Char(' ') + formatItemModes(
                        state->settings,
                        model_->itemCurrentPlayCount(itemId));
        if (state->color != PlaylistItemColor::Default) {
            description += vtrpon::uiText("playlist.item.color_suffix")
                               .arg(playlistItemColorName(state->color));
        }
        if (state->separatorBelow) {
            description +=
                vtrpon::uiText("playlist.item.separator_below_suffix");
        }
    }
    item->setData(Qt::AccessibleDescriptionRole, description);
}

void PlaylistPanel::updateUserInfo()
{
    if (!userInfoCenter_) {
        return;
    }

    const quint64 selectedId = selectedItemId();
    const char *statusTextId = nullptr;
    QString detail;
    if (selectedId != 0 && selectedId == model_->onAirItemId()) {
        detail = model_->onAirErrorDetail();
        if (!detail.isEmpty()) {
            statusTextId = "playlist.error.on_air";
        }
    } else if (model_->cueItemId() != 0
               && model_->cueItemId() == selectedId) {
        detail = model_->cueDetail();
        if (model_->cueState() == PlaylistCueState::Error) {
            statusTextId = "playlist.error.cue";
        }
    }

    if (!statusTextId) {
        publishedUserInfoKey_.clear();
        return;
    }
    const QString publishedKey =
        QStringLiteral("%1\n%2\n%3")
            .arg(selectedId)
            .arg(QString::fromLatin1(statusTextId), detail);
    if (publishedUserInfoKey_ == publishedKey) {
        return;
    }
    publishedUserInfoKey_ = publishedKey;
    userInfoCenter_->showError(QStringLiteral("PLAYLIST"),
                               vtrpon::LocalizedText(statusTextId),
                               detail);
}

void PlaylistPanel::setAutoNextChecked(bool checked)
{
    if (!autoNextCheckBox_) return;
    const QSignalBlocker blocker(autoNextCheckBox_);
    autoNextCheckBox_->setChecked(checked);
}

void PlaylistPanel::insertBelowList(QWidget *widget)
{
    auto *box = qobject_cast<QVBoxLayout *>(layout());
    if (!box || !widget) return;
    const int index = box->indexOf(list_);
    box->insertWidget(index >= 0 ? index + 1 : box->count(), widget);
}

void PlaylistPanel::setContextMenuExtension(std::function<void(QMenu *, quint64)> extension)
{
    if (contextMenu_) contextMenu_->extend = std::move(extension);
}

void PlaylistPanel::setContextMenuPrefix(std::function<void(QMenu *, quint64)> prefix)
{
    if (contextMenu_) contextMenu_->prefix = std::move(prefix);
}

void PlaylistPanel::setMultiRowMode(bool enabled, std::function<QString(int)> columnLabel)
{
    multiColumnLabel_ = std::move(columnLabel);
    if (auto *header = static_cast<MultiRowHeader *>(multiRowHeader_))
        header->label = multiColumnLabel_;
    if (multiRowMode_ == enabled) {
        if (multiRowHeader_) multiRowHeader_->update();
        repaintItems();
        return;
    }
    multiRowMode_ = enabled;
    if (enabled) {
        tileViewBeforeMultiRow_ = list_->viewMode() == QListView::IconMode;
        if (tileViewBeforeMultiRow_) setTileViewEnabled(false);
    }
    listViewButton_->setVisible(!enabled);
    tileViewButton_->setVisible(!enabled);
    list_->setProperty("multiRowMode", enabled);
    multiRowHeader_->setVisible(enabled);
    list_->setSpacing(vtrpon::scalePx(enabled ? 4 : 3));
    list_->doItemsLayout();
    list_->viewport()->update();
    if (!enabled && tileViewBeforeMultiRow_) setTileViewEnabled(true);
    if (itemsById_.value(selectedItemId(), nullptr))
        QTimer::singleShot(0, this, [this, id = selectedItemId()] {
            if (QListWidgetItem *item = itemsById_.value(id, nullptr)) list_->scrollToItem(item);
        });
}

PlaylistPanel::MultiRowHit PlaylistPanel::multiRowHitAt(const QPoint &position) const
{
    MultiRowHit hit;
    QListWidgetItem *item = list_->itemAt(position);
    if (!item) return hit;
    hit.rowItemId = item->data(kItemIdRole).toULongLong();
    const vtrpon::MultiRowGeometry g = vtrpon::multiRowGeometry(list_->visualItemRect(item).adjusted(0, 0, 0, -1));
    for (int c = 0; c < 3; ++c) {
        if (g.cells[size_t(c)].contains(position)) {
            hit.column = c;
            hit.part = 1;
            return hit;
        }
    }
    if (!item->data(kItemLiveRole).toBool()) {
        if (g.startIcon.contains(position)) hit.part = 2;
        else if (g.endIcon.contains(position)) hit.part = 3;
    }
    return hit;
}

QString PlaylistPanel::multiRowToolTip(const MultiRowHit &hit) const
{
    const auto state = model_ ? model_->itemState(hit.rowItemId) : std::nullopt;
    if (!state) return {};
    if (hit.part == 2) {
        const bool play = state->settings.startMode == PlaylistStartMode::Play;
        return vtrpon::uiText("multi_output.tip.start")
            .arg(vtrpon::uiText(play ? "common.play" : "common.pause").toUpper(),
                 vtrpon::uiText(play ? "multi_output.tip.start_play" : "multi_output.tip.start_pause"));
    }
    if (hit.part == 3) {
        const char *description = "multi_output.tip.end_pause";
        switch (state->settings.endMode) {
        case PlaylistEndMode::Stop: description = "multi_output.tip.end_stop"; break;
        case PlaylistEndMode::Pause: description = "multi_output.tip.end_pause"; break;
        case PlaylistEndMode::Repeat: description = "multi_output.tip.end_repeat"; break;
        case PlaylistEndMode::Next: description = "multi_output.tip.end_next"; break;
        case PlaylistEndMode::Goto: description = "multi_output.tip.end_goto"; break;
        }
        return vtrpon::uiText("multi_output.tip.end")
            .arg(vtrpon::playlistEndModeName(state->settings.endMode).toUpper(), vtrpon::uiText(description));
    }
    if (hit.part == 1) {
        if (hit.column == 0)
            return QStringLiteral("OUT 1 \u00b7 %1\n%2").arg(state->itemNumber).arg(state->displayName);
        const vtrpon::MultiRowCell cell = vtrpon::multiRowCell(hit.rowItemId, hit.column);
        return cell.present ? QStringLiteral("OUT %1 \u00b7 %2\n%3").arg(hit.column + 1).arg(state->itemNumber)
                                  .arg(cell.soloText.isEmpty() ? vtrpon::uiText("multi_output.tip.cell") : cell.soloText)
                            : vtrpon::uiText("multi_output.tip.empty_cell").arg(hit.column + 1);
    }
    return {};
}

bool PlaylistPanel::handleMultiRowViewportEvent(QEvent *event)
{
    switch (event->type()) {
    case QEvent::ToolTip: {
        auto *help = static_cast<QHelpEvent *>(event);
        const MultiRowHit hit = multiRowHitAt(help->pos());
        const QString text = hit.part ? multiRowToolTip(hit) : QString();
        if (text.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), text, list_->viewport());
        return true;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        const MultiRowHit hit = multiRowHitAt(mouse->position().toPoint());
        if (hit.part == 2 || hit.part == 3) {
            const auto state = model_->itemState(hit.rowItemId);
            if (!state) return true;
            if (hit.part == 2) {
                const PlaylistStartMode next = state->settings.startMode == PlaylistStartMode::Play
                    ? PlaylistStartMode::Pause : PlaylistStartMode::Play;
                (void)operations_->execute(ControllerOperations::Action::SetItemStartMode, hit.rowItemId, next);
            } else if (event->type() == QEvent::MouseButtonPress) {
                QMenu menu(this);
                menu.setObjectName(QStringLiteral("playlistMultiRowEndModeMenu"));
                const bool editable = !model_->itemSettingsLocked(hit.rowItemId)
                    && !model_->itemConversionInProgress(hit.rowItemId);
                for (const auto mode : {PlaylistEndMode::Stop, PlaylistEndMode::Pause,
                                        PlaylistEndMode::Repeat, PlaylistEndMode::Next}) {
                    QAction *action = menu.addAction(vtrpon::playlistEndModeName(mode));
                    action->setCheckable(true);
                    action->setChecked(state->settings.endMode == mode);
                    action->setEnabled(editable);
                    const quint64 id = hit.rowItemId;
                    QObject::connect(action, &QAction::triggered, this, [this, id, mode] {
                        (void)operations_->execute(ControllerOperations::Action::SetItemEndMode, id, mode);
                    });
                }
                if (state->settings.endMode == PlaylistEndMode::Goto) {
                    menu.addSeparator();
                    QAction *goTo = menu.addAction(vtrpon::playlistEndModeName(PlaylistEndMode::Goto));
                    goTo->setCheckable(true);
                    goTo->setChecked(true);
                    goTo->setEnabled(false);
                }
                const vtrpon::MultiRowGeometry g = vtrpon::multiRowGeometry(
                    list_->visualItemRect(itemsById_.value(hit.rowItemId)).adjusted(0, 0, 0, -1));
                menu.exec(list_->viewport()->mapToGlobal(g.endIcon.bottomLeft()));
            }
            return true;
        }
        if (event->type() == QEvent::MouseButtonDblClick && hit.part == 1 && hit.column > 0) {
            emit cellEditRequested(hit.rowItemId, hit.column);
            return true;
        }
        return false;
    }
    case QEvent::ContextMenu: {
        auto *menuEvent = static_cast<QContextMenuEvent *>(event);
        if (menuEvent->reason() == QContextMenuEvent::Keyboard) return false;
        const MultiRowHit hit = multiRowHitAt(menuEvent->pos());
        if (hit.part == 1 && hit.column > 0) {
            emit cellContextMenuRequested(hit.rowItemId, hit.column, menuEvent->globalPos());
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

void PlaylistPanel::repaintItems()
{
    if (list_) list_->viewport()->update();
}
