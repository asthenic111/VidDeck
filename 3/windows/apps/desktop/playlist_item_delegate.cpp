#include "playlist_item_delegate.h"
#include "playlist_item_display.h"
#include "playlist_model.h"
#include "controller_scaling.h"
#include "language_text.h"
#include <QApplication>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QTime>
#include <algorithm>
#include <array>

namespace {
std::function<QStringList(quint64)> &playlistBadgeProvider()
{
    static std::function<QStringList(quint64)> provider;
    return provider;
}
} // namespace

namespace vtrpon {
void setPlaylistBadgeProvider(std::function<QStringList(quint64)> provider)
{
    playlistBadgeProvider() = std::move(provider);
}

namespace {
std::function<MultiRowCell(quint64, int)> &multiRowCellProvider()
{
    static std::function<MultiRowCell(quint64, int)> provider;
    return provider;
}
} // namespace

void setMultiRowCellProvider(std::function<MultiRowCell(quint64, int)> provider)
{
    multiRowCellProvider() = std::move(provider);
}

MultiRowCell multiRowCell(quint64 rowItemId, int column)
{
    const auto &provider = multiRowCellProvider();
    return provider ? provider(rowItemId, column) : MultiRowCell{};
}

namespace {
bool &mediaLoadingPainted()
{
    static bool painted = false;
    return painted;
}
} // namespace

void drawMediaLoading(QPainter *painter, const QRect &rect, const QFont &baseFont)
{
    painter->save();
    painter->fillRect(rect, QColor(QStringLiteral("#13202C")));
    QFont font = baseFont;
    font.setBold(true);
    font.setPixelSize(scaleTextPx(11));
    painter->setFont(font);
    painter->setPen(QColor(QStringLiteral("#7FD3FF")));
    const int barHeight = std::max(2, scalePx(3));
    painter->drawText(rect.adjusted(4, 4, -4, -4 - barHeight), Qt::AlignCenter, QStringLiteral("LOADING"));
    // Indeterminate bar: a segment sweeping left to right every 1.2 s.
    const QRect track(rect.left() + scalePx(6), rect.bottom() - scalePx(6) - barHeight + 1,
                      std::max(1, rect.width() - scalePx(12)), barHeight);
    painter->fillRect(track, QColor(QStringLiteral("#22384A")));
    const double phase = double(QTime::currentTime().msecsSinceStartOfDay() % 1200) / 1200.0;
    const int segment = std::max(scalePx(10), track.width() / 3);
    const int x = track.left() - segment + int(phase * (track.width() + segment));
    const QRect bar = QRect(x, track.top(), segment, track.height()).intersected(track);
    if (!bar.isEmpty()) painter->fillRect(bar, QColor(QStringLiteral("#3FB5FF")));
    painter->restore();
    mediaLoadingPainted() = true;
}

bool takeMediaLoadingPainted()
{
    const bool painted = mediaLoadingPainted();
    mediaLoadingPainted() = false;
    return painted;
}

QColor multiOutputColumnColor(int column)
{
    switch (column) {
    case 1: return QColor(QStringLiteral("#E8A93A"));
    case 2: return QColor(QStringLiteral("#9B7BFF"));
    default: return QColor(QStringLiteral("#2BD1BE"));
    }
}

// Row: [number] [cell OUT1] [cell OUT2] [cell OUT3] [START / END icons]
MultiRowGeometry multiRowGeometry(const QRect &rowRect)
{
    MultiRowGeometry g;
    const int pad = scalePx(4);
    const int gap = scalePx(6);
    const int numberWidth = scalePx(26);
    const int iconWidth = scalePx(28);
    const int cellsLeft = rowRect.left() + pad + numberWidth + pad;
    const int iconLeft = rowRect.right() - pad - iconWidth + 1;
    const int cellsRight = iconLeft - gap; // exclusive
    const int cellWidth = (std::max)(scalePx(16), (cellsRight - cellsLeft - 2 * gap) / 3);
    const int cellHeight = cellWidth * 9 / 16;
    const int top = rowRect.top() + pad;
    g.number = QRect(rowRect.left() + pad, top, numberWidth, scalePx(22));
    for (int c = 0; c < 3; ++c)
        g.cells[size_t(c)] = QRect(cellsLeft + c * (cellWidth + gap), top, cellWidth, cellHeight);
    const int iconGap = scalePx(8);
    const int iconHeight = (std::min)(scalePx(36), (cellHeight - iconGap) / 2);
    const int iconTop = top + (cellHeight - (2 * iconHeight + iconGap)) / 2;
    g.startIcon = QRect(iconLeft, iconTop, iconWidth, iconHeight);
    g.endIcon = QRect(iconLeft, iconTop + iconHeight + iconGap, iconWidth, iconHeight);
    return g;
}

int multiRowHeight(int rowWidth)
{
    const MultiRowGeometry g = multiRowGeometry(QRect(0, 0, rowWidth, 100));
    return g.cells[0].height() + 2 * scalePx(4);
}
} // namespace vtrpon

namespace playlist_view {

struct StatusLabel { QString text; QColor color; };
StatusLabel statusLabel(int state);
void paintStatusLabel(QPainter *painter, const QRect &area, const QFont &base,
                      const StatusLabel &label);
int statusLabelWidth(const QFont &base, const StatusLabel &label);

QString conversionStageText(PlaylistItemConversionStage stage)
{
    switch (stage) {
    case PlaylistItemConversionStage::AnalysisWaiting:
        return vtrpon::uiText("playlist.analysis.waiting");
    case PlaylistItemConversionStage::Analyzing:
        return vtrpon::uiText("playlist.analysis.analyzing");
    }
    return vtrpon::uiText("playlist.analysis.waiting");
}

QString conversionStatusText(const PlaylistItemConversionState &state)
{
    return conversionStageText(state.stage);
}

QString mediaTypeName(PlaylistMediaType mediaType)
{
    switch (mediaType) {
    case PlaylistMediaType::Video:
        return vtrpon::uiText("media.video");
    case PlaylistMediaType::Audio:
        return vtrpon::uiText("media.audio");
    case PlaylistMediaType::StillImage:
        return vtrpon::uiText("media.image");
    case PlaylistMediaType::Unknown:
        return vtrpon::uiText("media.unknown");
    }
    return vtrpon::uiText("media.unknown");
}

QColor playlistItemTint(PlaylistItemColor color)
{
    switch (color) {
    case PlaylistItemColor::Red:
        return QColor(255, 120, 120, 71);
    case PlaylistItemColor::Yellow:
        return QColor(255, 235, 120, 77);
    case PlaylistItemColor::Blue:
        return QColor(120, 180, 255, 71);
    case PlaylistItemColor::Green:
        return QColor(140, 230, 160, 71);
    case PlaylistItemColor::Default:
        return QColor();
    }
    return QColor();
}

QString playlistItemColorName(PlaylistItemColor color)
{
    switch (color) {
    case PlaylistItemColor::Default:
        return vtrpon::uiText("playlist.context.color.default");
    case PlaylistItemColor::Red:
        return vtrpon::uiText("playlist.context.color.red");
    case PlaylistItemColor::Yellow:
        return vtrpon::uiText("playlist.context.color.yellow");
    case PlaylistItemColor::Blue:
        return vtrpon::uiText("playlist.context.color.blue");
    case PlaylistItemColor::Green:
        return vtrpon::uiText("playlist.context.color.green");
    }
    return vtrpon::uiText("playlist.context.color.default");
}

QIcon playlistItemColorIcon(PlaylistItemColor color)
{
    QPixmap swatch(vtrpon::scaleSize(14, 14));
    swatch.fill(Qt::transparent);
    QPainter painter(&swatch);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect rect = swatch.rect().adjusted(1, 1, -2, -2);
    if (color == PlaylistItemColor::Default) {
        painter.setPen(QPen(QColor(QStringLiteral("#8b9499")), 1));
        painter.setBrush(QColor(QStringLiteral("#2b3033")));
        painter.drawRoundedRect(rect, 2, 2);
        painter.drawLine(rect.topLeft(), rect.bottomRight());
    } else {
        QColor fill = playlistItemTint(color);
        fill.setAlpha(255);
        painter.setPen(QPen(fill.darker(150), 1));
        painter.setBrush(fill);
        painter.drawRoundedRect(rect, 2, 2);
    }
    return QIcon(swatch);
}

QPixmap createThumbnailPlaceholder(const PlaylistItemState &state)
{
    QImage image(vtrpon::scalePx(kThumbnailWidth),
                 vtrpon::scalePx(kThumbnailHeight),
                 QImage::Format_RGBA8888);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setPen(QColor(QStringLiteral("#d4dadd")));
    QFont font = painter.font();
    font.setBold(true);
    font.setPointSizeF(8.0);
    painter.setFont(font);
    painter.drawText(image.rect().adjusted(3, 3, -3, -15),
                     Qt::AlignCenter, mediaTypeName(state.mediaType));
    font.setBold(false);
    font.setPointSizeF(6.5);
    painter.setFont(font);
    painter.setPen(QColor(QStringLiteral("#879095")));
    painter.drawText(image.rect().adjusted(3, 3, -3, -3),
                     Qt::AlignHCenter | Qt::AlignBottom,
                     vtrpon::uiText("media.generating"));
    return QPixmap::fromImage(image);
}

class PlaylistItemDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const auto *view = qobject_cast<const QListView *>(parent());
        const bool tileMode = view
            && view->viewMode() == QListView::IconMode;
        if (!tileMode && view && view->property("multiRowMode").toBool()) {
            paintMultiRow(painter, option, index);
            return;
        }
        const bool tilePressed = tileMode
            && view->property("pressedTileItemId").toULongLong()
                   == index.data(kItemIdRole).toULongLong();
        // Glow size is independent of card geometry and item spacing.
        const int glowMargin = vtrpon::scalePx(6);
        QRect itemRect = option.rect;
        const int separatorGap = !tileMode
                && index.data(kItemSeparatorBelowRole).toBool()
            ? vtrpon::scalePx(12) : 0;
        itemRect.setBottom(itemRect.bottom() - separatorGap);
        if (tileMode) {
            const QRect raisedRect = option.rect.adjusted(
                vtrpon::scalePx(3), vtrpon::scalePx(2),
                -vtrpon::scalePx(3), -vtrpon::scalePx(5));
            itemRect = raisedRect.translated(
                0, tilePressed ? vtrpon::scalePx(3) : 0);
            QColor shadowColor = option.palette.color(QPalette::Shadow);
            shadowColor.setAlpha(tilePressed ? 45 : 120);
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shadowColor);
            painter->drawRoundedRect(
                raisedRect.translated(0, vtrpon::scalePx(3)),
                vtrpon::scalePx(4), vtrpon::scalePx(4));
            painter->restore();
        }
        const int visualState = index.data(kItemVisualStateRole).toInt();
        const qreal onAirHighlightOpacity = std::clamp(
            index.data(kOnAirHighlightOpacityRole).toReal(), 0.0, 1.0);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        // VidDeck: the selected (standby) row is the clip already ON AIR.
        const bool sameOnAirStandby =
            selected && (visualState & ItemVisualOnAir) != 0;
        const bool playoutState =
            (visualState & (ItemVisualOnAir | ItemVisualDsk)) != 0
            || onAirHighlightOpacity > 0.0;
        QStyleOptionViewItem background(option);
        background.rect = itemRect;
        initStyleOption(&background, index);
        const QIcon status = background.icon;
        background.text.clear();
        background.icon = QIcon();
        if (selected) {
            background.state.setFlag(QStyle::State_Selected, false);
        }
        QStyle *style = background.widget
            ? background.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter,
                           background.widget);

        painter->save();
        const QColor itemTint = playlistItemTint(
            static_cast<PlaylistItemColor>(
                index.data(kItemColorRole).toInt()));
        if (itemTint.isValid()) {
            painter->fillRect(itemRect.adjusted(1, 1, -1, -1), itemTint);
        }
        QColor secondaryTint;
        if ((visualState & ItemVisualDsk) != 0) {
            secondaryTint = QColor(QStringLiteral("#357eb5"));
        }
        if (secondaryTint.isValid() && onAirHighlightOpacity < 1.0) {
            secondaryTint.setAlphaF((55.0 / 255.0)
                                    * (1.0 - onAirHighlightOpacity));
            painter->fillRect(itemRect.adjusted(1, 1, -1, -1),
                              secondaryTint);
        }
        const auto drawNeonOutline = [&](int inset, QColor color,
                                         qreal opacity = 1.0) {
            painter->save();
            QPainterPath outerArea;
            // Use the existing inter-item gap; never shrink the card for light
            // or paint over a neighbouring card.
            const int gap = view ? view->spacing() : 0;
            outerArea.addRect(QRectF(option.rect).adjusted(
                -gap, -gap, gap, gap));
            QPainterPath cardSurface;
            cardSurface.addRoundedRect(QRectF(itemRect), 3, 3);
            painter->setClipPath(outerArea.subtracted(cardSurface),
                                Qt::IntersectClip);
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setBrush(Qt::NoBrush);
            const QRectF outline = QRectF(itemRect).adjusted(
                inset, inset, -inset, -inset);
            // Only the light escaping from behind the opaque card is visible.
            for (const auto &[width, alpha] :
                 std::array<std::pair<qreal, qreal>, 7>{{
                     {12.0, 0.025}, {10.0, 0.035}, {8.0, 0.05},
                     {6.0, 0.075}, {4.0, 0.11}, {2.5, 0.18},
                     {1.0, 0.28}}}) {
                color.setAlphaF(alpha * opacity);
                painter->setPen(QPen(color, width * glowMargin / 5.0));
                painter->drawRoundedRect(outline, 3, 3);
            }
            painter->restore();
        };
        const bool editOutline = (visualState & ItemVisualEdit) != 0;
        const bool onAirOutlineActive = (visualState & ItemVisualOnAir) != 0
            || onAirHighlightOpacity > 0.0;
        if (onAirHighlightOpacity > 0.0) {
            // ON AIR owns the outer frame; selection is a secondary inner line.
            drawNeonOutline(0, QColor(QStringLiteral("#ed555c")),
                            onAirHighlightOpacity);
        }

        int stateRailX = itemRect.left() + 2;
        const auto drawStateRail = [&](bool active, QColor color,
                                       qreal opacity = 1.0, int width = 3) {
            if (!active) {
                return;
            }
            color.setAlphaF(color.alphaF() * opacity);
            painter->fillRect(QRect(stateRailX, itemRect.top() + 3, width,
                                    itemRect.height() - 6), color);
            stateRailX += width + 1;
        };
        drawStateRail((visualState & ItemVisualOnAir) != 0
                          || onAirHighlightOpacity > 0.0,
                      QColor(QStringLiteral("#ed555c")),
                      onAirHighlightOpacity * 0.65);
        drawStateRail((visualState & ItemVisualDsk) != 0,
                      QColor(QStringLiteral("#65a7d8")));
        drawStateRail((visualState & ItemVisualEdit) != 0,
                      QColor(QStringLiteral("#65d36b")),
                      onAirOutlineActive ? 0.3 : 0.65,
                      onAirOutlineActive ? 1 : 3);
        if (sameOnAirStandby) {
            // VidDeck: standby and ON AIR on the same clip: only the ON AIR
            // red frame (the STANDBY = ON AIR badge tells the rest).
        } else if (selected) {
            // VidDeck: the selected row gets its own solid accent frame and
            // tint. The green glow alone was hard to see on the flat skin and
            // looked the same as the item loaded in EDIT.
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->fillRect(itemRect.adjusted(1, 1, -1, -1),
                              QColor(43, 209, 190, 38));
            painter->setPen(QPen(QColor(QStringLiteral("#2BD1BE")),
                                 vtrpon::scalePx(2)));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(QRectF(itemRect).adjusted(1, 1, -1, -1),
                                     3, 3);
            painter->restore();
        }
        if (editOutline) {
            if (onAirOutlineActive) {
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);
                QColor selectionColor(QStringLiteral("#5fc36a"));
                selectionColor.setAlphaF(0.3);
                painter->setPen(QPen(selectionColor, 1));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(
                    QRectF(itemRect).adjusted(5, 5, -5, -5), 2, 2);
                painter->restore();
            } else {
                drawNeonOutline(0, QColor(QStringLiteral("#5fc36a")));
            }
        }

        if (tileMode) {
            const int padding = vtrpon::scalePx(6);
            const int footerHeight = vtrpon::scalePx(25);
            const int footerGap = vtrpon::scalePx(4);
            const QRect content = itemRect.adjusted(
                padding, padding, -padding, -padding);
            const int thumbnailHeight = (std::max)(
                0, content.height() - footerHeight - footerGap);
            const QRect thumbnailRect(content.left(), content.top(),
                                      content.width(), thumbnailHeight);
            const QRect footerRect(
                content.left(), thumbnailRect.bottom() + 1 + footerGap,
                content.width(), footerHeight);
            const QPixmap thumbnail =
                index.data(kThumbnailRole).value<QPixmap>();
            const bool mediaOffline =
                index.data(kItemMediaOfflineRole).toBool();
            const bool conversionActive =
                index.data(kItemConversionActiveRole).toBool();
            const int conversionProgress = std::clamp(
                index.data(kItemConversionProgressRole).toInt(), -1, 1000);

            if (mediaOffline && !conversionActive) {
                painter->fillRect(thumbnailRect,
                                  QColor(QStringLiteral("#c62828")));
                painter->setPen(Qt::white);
                QFont offlineFont = background.font;
                offlineFont.setBold(true);
                offlineFont.setPixelSize(vtrpon::scaleTextPx(11));
                painter->setFont(offlineFont);
                painter->drawText(thumbnailRect.adjusted(4, 4, -4, -4),
                                  Qt::AlignCenter,
                                  QStringLiteral("MEDIA OFFLINE"));
            } else if (index.data(kItemMediaLoadingRole).toBool() && !conversionActive) {
                vtrpon::drawMediaLoading(painter, thumbnailRect, background.font);
            } else {
                painter->fillRect(thumbnailRect, Qt::black);
                if (!thumbnail.isNull()) {
                    painter->drawPixmap(thumbnailRect, thumbnail,
                                        thumbnail.rect());
                }
            }
            painter->setPen(QColor(QStringLiteral("#454b4e")));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(thumbnailRect.adjusted(0, 0, -1, -1));

            if (conversionActive) {
                painter->fillRect(thumbnailRect.adjusted(1, 1, -1, -1),
                                  QColor(8, 12, 16, 218));
                QFont conversionFont = background.font;
                conversionFont.setBold(true);
                conversionFont.setPixelSize(vtrpon::scaleTextPx(9));
                painter->setFont(conversionFont);
                painter->setPen(Qt::white);
                painter->drawText(
                    thumbnailRect.adjusted(vtrpon::scalePx(5),
                                           vtrpon::scalePx(5),
                                           -vtrpon::scalePx(5),
                                           -vtrpon::scalePx(12)),
                    Qt::AlignCenter | Qt::TextWordWrap,
                    index.data(kItemConversionStageRole).toString());
                if (conversionProgress >= 0) {
                    const QRect progressTrack(
                        thumbnailRect.left() + vtrpon::scalePx(5),
                        thumbnailRect.bottom() - vtrpon::scalePx(8),
                        thumbnailRect.width() - vtrpon::scalePx(10),
                        vtrpon::scalePx(4));
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(QColor(255, 255, 255, 55));
                    painter->drawRoundedRect(progressTrack, vtrpon::scalePx(2),
                                             vtrpon::scalePx(2));
                    QRect progressFill = progressTrack;
                    progressFill.setWidth(progressTrack.width()
                                          * conversionProgress / 1000);
                    painter->setBrush(
                        background.palette.color(QPalette::Highlight));
                    painter->drawRoundedRect(progressFill, vtrpon::scalePx(2),
                                             vtrpon::scalePx(2));
                }
            }

            QFont numberFont = background.font;
            numberFont.setBold(true);
            numberFont.setPixelSize(vtrpon::scaleTextPx(11));
            painter->setFont(numberFont);
            const QString numberText =
                QString::number(index.data(kItemNumberRole).toInt());
            const int numberWidth = (std::max)(
                vtrpon::scalePx(24),
                painter->fontMetrics().horizontalAdvance(numberText)
                    + vtrpon::scalePx(10));
            const QRect numberRect(
                thumbnailRect.left() + vtrpon::scalePx(3),
                thumbnailRect.top() + vtrpon::scalePx(3), numberWidth,
                vtrpon::scalePx(18));
            painter->setPen(QColor(255, 255, 255, 205));
            painter->setBrush(QColor(10, 14, 16, 205));
            painter->drawRoundedRect(numberRect, vtrpon::scalePx(2),
                                     vtrpon::scalePx(2));
            painter->setPen(Qt::white);
            painter->drawText(numberRect, Qt::AlignCenter, numberText);

            int stateBadgeTop = thumbnailRect.top() + vtrpon::scalePx(3);
            const auto drawStateBadge = [&](bool active,
                                            const QString &label,
                                            const QColor &color,
                                            qreal opacity = 1.0) {
                if (!active) {
                    return;
                }
                QFont badgeFont = background.font;
                badgeFont.setBold(true);
                badgeFont.setPixelSize(vtrpon::scalePx(8));
                painter->setFont(badgeFont);
                const int width =
                    painter->fontMetrics().horizontalAdvance(label)
                    + vtrpon::scalePx(8);
                const QRect badgeRect(
                    thumbnailRect.right() - width - vtrpon::scalePx(3),
                    stateBadgeTop, width, vtrpon::scalePx(15));
                QColor badgeBackground = color;
                badgeBackground.setAlphaF((220.0 / 255.0) * opacity);
                QColor badgeOutline = color.lighter(155);
                badgeOutline.setAlphaF(opacity);
                painter->setPen(badgeOutline);
                painter->setBrush(badgeBackground);
                painter->drawRoundedRect(badgeRect, vtrpon::scalePx(2),
                                         vtrpon::scalePx(2));
                QColor badgeText(Qt::white);
                badgeText.setAlphaF(opacity);
                painter->setPen(badgeText);
                painter->drawText(badgeRect, Qt::AlignCenter, label);
                stateBadgeTop = badgeRect.bottom() + vtrpon::scalePx(3);
            };
            drawStateBadge((visualState & ItemVisualOnAir) != 0
                               || onAirHighlightOpacity > 0.0,
                           vtrpon::uiText("playlist.on_air"),
                           QColor(QStringLiteral("#a92e36")),
                           onAirHighlightOpacity);
            drawStateBadge(sameOnAirStandby,
                           vtrpon::uiText("playlist.badge.same_standby"),
                           QColor(QStringLiteral("#b8741a")));
            drawStateBadge((visualState & ItemVisualDsk) != 0,
                           QStringLiteral("DSK"),
                           QColor(QStringLiteral("#357eb5")));
            drawStateBadge((visualState & ItemVisualEdit) != 0,
                           vtrpon::uiText("info.source.edit"),
                           QColor(QStringLiteral("#377c43")));
            const QColor textColor = background.palette.color(
                selected && !playoutState
                    ? QPalette::HighlightedText : QPalette::Text);
            const StatusLabel stateLabel =
                statusLabel(index.data(kStatusIconStateRole).toInt());
            const int statusWidth = statusLabelWidth(background.font, stateLabel);
            paintStatusLabel(painter, footerRect, background.font, stateLabel);
            const QRect nameRect = statusWidth == 0
                ? footerRect
                : footerRect.adjusted(0, 0,
                                      -statusWidth - vtrpon::scalePx(4), 0);
            QFont titleFont = background.font;
            titleFont.setBold(true);
            titleFont.setPixelSize(vtrpon::scaleTextPx(12));
            painter->setFont(titleFont);
            painter->setPen(textColor);
            painter->drawText(
                nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                painter->fontMetrics().elidedText(
                    index.data(kItemNameRole).toString(), Qt::ElideMiddle,
                    nameRect.width()));

            if (index.data(kItemSeparatorBelowRole).toBool()) {
                QColor separatorColor = textColor;
                separatorColor.setAlpha(190);
                painter->setPen(QPen(separatorColor, vtrpon::scalePx(2),
                                     Qt::SolidLine, Qt::RoundCap));
                painter->drawLine(itemRect.left() + vtrpon::scalePx(6),
                                  itemRect.bottom() - 1,
                                  itemRect.right() - vtrpon::scalePx(6),
                                  itemRect.bottom() - 1);
            }
            painter->restore();
            return;
        }

        // VidDeck: even breathing room so the number, badges and END mode do
        // not touch the card edge.
        const int horizontalPadding = vtrpon::scalePx(8);
        const int verticalPadding = vtrpon::scalePx(8); // same on all sides
        // VidDeck 1.9.4: a little more room at the top and on the right.
        const QRect content = itemRect.adjusted(
            horizontalPadding, verticalPadding + vtrpon::scalePx(3),
            -horizontalPadding - vtrpon::scalePx(4), -verticalPadding);
        const int thumbnailWidth = vtrpon::scalePx(kThumbnailWidth);
        const int thumbnailHeight = vtrpon::scalePx(kThumbnailHeight);
        // VidDeck 1.9: thumbnail top = file name top; state badges below it.
        const QRect thumbnailRect(content.left(), content.top(),
                                  thumbnailWidth, thumbnailHeight);
        const QPixmap thumbnail =
            index.data(kThumbnailRole).value<QPixmap>();
        const bool mediaOffline = index.data(kItemMediaOfflineRole).toBool();
        const bool conversionActive =
            index.data(kItemConversionActiveRole).toBool();
        const int conversionProgress = std::clamp(
            index.data(kItemConversionProgressRole).toInt(), -1, 1000);
        if (mediaOffline && !conversionActive) {
            painter->fillRect(thumbnailRect,
                              QColor(QStringLiteral("#c62828")));
            painter->setPen(Qt::white);
            QFont offlineFont = painter->font();
            offlineFont.setBold(true);
            offlineFont.setPixelSize(vtrpon::scaleTextPx(12));
            painter->setFont(offlineFont);
            painter->drawText(thumbnailRect.adjusted(4, 4, -4, -4),
                              Qt::AlignCenter,
                              QStringLiteral("MEDIA OFFLINE"));
        } else if (index.data(kItemMediaLoadingRole).toBool() && !conversionActive) {
            vtrpon::drawMediaLoading(painter, thumbnailRect, painter->font());
        } else {
            painter->fillRect(thumbnailRect, Qt::black);
            if (!thumbnail.isNull()) {
                painter->drawPixmap(thumbnailRect, thumbnail,
                                    thumbnail.rect());
            }
        }
        painter->setPen(QColor(QStringLiteral("#454b4e")));
        painter->drawRect(thumbnailRect.adjusted(0, 0, -1, -1));

        if (conversionActive) {
            painter->fillRect(thumbnailRect.adjusted(1, 1, -1, -1),
                              QColor(8, 12, 16, 218));
            QFont conversionFont = background.font;
            conversionFont.setBold(true);
            conversionFont.setPixelSize(vtrpon::scaleTextPx(10));
            painter->setFont(conversionFont);
            painter->setPen(Qt::white);
            const QString conversionText =
                index.data(kItemConversionStageRole).toString();
            painter->drawText(
                thumbnailRect.adjusted(vtrpon::scalePx(5),
                                       vtrpon::scalePx(5),
                                       -vtrpon::scalePx(5),
                                       -vtrpon::scalePx(12)),
                Qt::AlignCenter | Qt::TextWordWrap, conversionText);

            if (conversionProgress >= 0) {
                const QRect progressTrack(
                    thumbnailRect.left() + vtrpon::scalePx(5),
                    thumbnailRect.bottom() - vtrpon::scalePx(9),
                    thumbnailRect.width() - vtrpon::scalePx(10),
                    vtrpon::scalePx(5));
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(255, 255, 255, 55));
                painter->drawRoundedRect(progressTrack, vtrpon::scalePx(2),
                                         vtrpon::scalePx(2));
                QRect progressFill = progressTrack;
                progressFill.setWidth(progressTrack.width() * conversionProgress /
                                      1000);
                painter->setBrush(background.palette.color(QPalette::Highlight));
                painter->drawRoundedRect(progressFill, vtrpon::scalePx(2),
                                         vtrpon::scalePx(2));
            }
        }

        const QColor textColor = background.palette.color(
            selected && !playoutState ? QPalette::HighlightedText
                                      : QPalette::Text);
        QColor secondaryTextColor = textColor;
        secondaryTextColor.setAlpha(185);
        QColor subduedTextColor = textColor;
        subduedTextColor.setAlpha(145);

        const int infoLeft = thumbnailRect.right() + vtrpon::scalePx(12);
        const int modeColumnWidth = vtrpon::scalePx(kItemModeColumnWidth);
        const QRect modeColumn(content.right() - modeColumnWidth + 1,
                               content.top(), modeColumnWidth,
                               content.height());
        const QRect infoRect(
            infoLeft, content.top(),
            (std::max)(0, modeColumn.left() - vtrpon::scalePx(14) - infoLeft),
            content.height());

        // VidDeck row layout:
        //   1: number + file name (full width)
        //   2: state badges, left to right (ON AIR, standby, EDIT, ...)
        //   3: IN / OUT / DUR      4: RES / TYPE / VOL
        const int statusState = index.data(kStatusIconStateRole).toInt();
        const StatusLabel stateLabel =
            statusState == static_cast<int>(StatusIconState::OnAir)
                ? StatusLabel{} : statusLabel(statusState);
        const int titleHeight = (std::max)(vtrpon::scalePx(20),
            vtrpon::scaleTextPx(14) + vtrpon::scalePx(6));
        const int badgeRowHeight = vtrpon::scalePx(14);
        // Four rows (name, badges, timing, format) with equal gaps between
        // them, so the badge row sits evenly between the name and IN/OUT.
        // VidDeck 1.8: larger figures (IN / OUT / DUR, RES ...), tight rows.
        const int metadataValuePx = vtrpon::scaleTextPx(14);
        const int metadataRowHeight = metadataValuePx + vtrpon::scalePx(2);
        // Name, timing and format rows span the thumbnail height; the badge
        // row runs under the thumbnail.
        // VidDeck 1.9.4: the three figure lines (IN.., RES.., AUDIO) are
        // packed together and end at the bottom padding, like the badges.
        const int lineGap = vtrpon::scalePx(1);
        // Figures start just under the file name.
        const int timingLineTop = content.top() + titleHeight + vtrpon::scalePx(2);
        const int formatLineTop = timingLineTop + metadataRowHeight + lineGap;
        const int audioLineTop = formatLineTop + metadataRowHeight + lineGap;
        const int badgeRowTop = content.bottom() + 1 - badgeRowHeight;

        // Metadata columns (shared by every line so fields line up):
        // as wide as "LABEL 00:00:00.00" needs, spare width between them.
        const std::array<QString, 3> timingLabels{
            vtrpon::uiText("playlist.item.in_label"),
            vtrpon::uiText("playlist.item.out_label"),
            vtrpon::uiText("playlist.item.duration_label")};
        const std::array<QString, 3> formatLabels{
            vtrpon::uiText("playlist.item.resolution_label"),
            vtrpon::uiText("playlist.item.type_label"),
            vtrpon::uiText("playlist.item.volume_label")};
        const QString audioLabel = vtrpon::uiText("playlist.item.audio_label");
        QFont labelFont = background.font;
        labelFont.setBold(true);
        labelFont.setPixelSize(vtrpon::scaleTextPx(10));
        QFont metadataValueFont = background.font;
        metadataValueFont.setPixelSize(metadataValuePx);
        QFont fixedFont = metadataValueFont;
        fixedFont.setFamily(QStringLiteral("Consolas"));
        fixedFont.setStyleHint(QFont::Monospace);
        fixedFont.setFixedPitch(true);
        const QFontMetrics labelMetrics(labelFont);
        const int timecodeWidth = QFontMetrics(fixedFont).horizontalAdvance(
            QStringLiteral("00:00:00.00"));
        const int labelGap = vtrpon::scalePx(3);
        std::array<int, 3> columnWidths{};
        std::array<int, 3> columnLabelWidths{};
        int usedWidth = 0;
        for (int column = 0; column < 3; ++column) {
            int labelWidth = (std::max)(
                labelMetrics.horizontalAdvance(timingLabels[size_t(column)]),
                labelMetrics.horizontalAdvance(formatLabels[size_t(column)]));
            columnLabelWidths[size_t(column)] = labelWidth;
            // VidDeck 1.14.1: the first column also holds RES with the scan
            // type ("3840x2160 60p"), which is wider than a timecode.
            const int valueWidth = column == 0
                ? (std::max)(timecodeWidth, QFontMetrics(metadataValueFont).horizontalAdvance(
                                                QStringLiteral("3840x2160 60p")))
                : timecodeWidth;
            columnWidths[size_t(column)] = valueWidth + labelGap + labelWidth;
            usedWidth += columnWidths[size_t(column)];
        }
        // About three characters between a timecode and the next label;
        // the columns are left aligned and values line up row to row.
        // VidDeck 1.23.1: a wide playlist (large monitors) spreads the
        // columns a little, up to about six characters; the narrow layout
        // is unchanged.
        const int digitWidth =
            QFontMetrics(metadataValueFont).horizontalAdvance(QStringLiteral("0"));
        const int spareWidth = infoRect.width() - usedWidth;
        int columnGap = (std::min)(
            std::clamp(spareWidth / 4, 3 * digitWidth, 6 * digitWidth),
            spareWidth / 2);
        if (columnGap < vtrpon::scalePx(4)) {
            // Narrow list: equal columns, values are elided.
            columnGap = vtrpon::scalePx(4);
            columnWidths.fill((infoRect.width() - 2 * columnGap) / 3);
        }
        const int secondColumnLeft = infoRect.left() + columnWidths[0] + columnGap;

        // Badges start under the thumbnail; what does not fit there goes to
        // the right of the AUDIO field on the same line.
        int badgeLeft = thumbnailRect.left();
        bool badgeOverflowed = false;
        // "STANDBY = ON AIR" already says ON AIR and standby, so those two
        // badges are left out and everything stays under the thumbnail.
        const bool showOnAirBadge = !sameOnAirStandby
            && ((visualState & ItemVisualOnAir) != 0 || onAirHighlightOpacity > 0.0);
        const bool showStateBadge = !sameOnAirStandby && !stateLabel.text.isEmpty();
        QStringList badgeTexts;
        if (showOnAirBadge) badgeTexts << vtrpon::uiText("playlist.on_air");
        if (sameOnAirStandby) badgeTexts << vtrpon::uiText("playlist.badge.same_standby");
        if (showStateBadge) badgeTexts << stateLabel.text;
        if ((visualState & ItemVisualEdit) != 0) badgeTexts << vtrpon::uiText("info.source.edit");
        if ((visualState & ItemVisualDsk) != 0) badgeTexts << QStringLiteral("DSK");
        const QStringList extraBadges = playlistBadgeProvider()
            ? playlistBadgeProvider()(index.data(kItemIdRole).toULongLong()) : QStringList{};
        badgeTexts << extraBadges;
        // Smaller badges when they would not fit under the thumbnail.
        int badgePx = vtrpon::scalePx(9);
        int badgePad = vtrpon::scalePx(8);
        int badgeSpacing = vtrpon::scalePx(5);
        {
            QFont probe = background.font;
            probe.setBold(true);
            probe.setPixelSize(badgePx);
            const QFontMetrics metrics(probe);
            int total = 0;
            for (const QString &text : badgeTexts)
                total += metrics.horizontalAdvance(text) + badgePad + badgeSpacing;
            if (total - badgeSpacing > thumbnailRect.width()) {
                badgePx = vtrpon::scalePx(8);
                badgePad = vtrpon::scalePx(5);
                badgeSpacing = vtrpon::scalePx(3);
            }
        }
        const auto drawBadge = [&](bool active, const QString &label,
                                   QColor color, qreal opacity = 1.0) {
            if (!active) {
                return;
            }
            QFont badgeFont = background.font;
            badgeFont.setBold(true);
            badgeFont.setPixelSize(badgePx);
            painter->setFont(badgeFont);
            const int width = painter->fontMetrics().horizontalAdvance(label)
                + badgePad;
            if (!badgeOverflowed && badgeLeft + width - 1 > thumbnailRect.right()) {
                badgeOverflowed = true;
                badgeLeft = secondColumnLeft;
            }
            if (badgeLeft + width - 1 > infoRect.right()) return;
            const QRect badgeRect(badgeLeft, badgeRowTop, width, badgeRowHeight);
            QColor badgeBackground = color;
            badgeBackground.setAlphaF((190.0 / 255.0) * opacity);
            QColor badgeOutline = color.lighter(150);
            badgeOutline.setAlphaF(opacity);
            painter->setPen(badgeOutline);
            painter->setBrush(badgeBackground);
            painter->drawRoundedRect(badgeRect, vtrpon::scalePx(2),
                                     vtrpon::scalePx(2));
            QColor badgeText(Qt::white);
            badgeText.setAlphaF(opacity);
            painter->setPen(badgeText);
            painter->drawText(badgeRect, Qt::AlignCenter, label);
            badgeLeft = badgeRect.right() + badgeSpacing;
        };
        drawBadge(showOnAirBadge,
                  vtrpon::uiText("playlist.on_air"),
                  QColor(QStringLiteral("#a92e36")),
                  onAirHighlightOpacity);
        drawBadge(sameOnAirStandby,
                  vtrpon::uiText("playlist.badge.same_standby"),
                  QColor(QStringLiteral("#b8741a")));
        drawBadge(showStateBadge, stateLabel.text,
                  stateLabel.color.darker(160));
        drawBadge((visualState & ItemVisualEdit) != 0,
                  vtrpon::uiText("info.source.edit"),
                  QColor(QStringLiteral("#377c43")));
        drawBadge((visualState & ItemVisualDsk) != 0, QStringLiteral("DSK"),
                  QColor(QStringLiteral("#357eb5")));
        for (const QString &extra : extraBadges)
            drawBadge(true, extra, QColor(QStringLiteral("#1d8378")));

        const QRect numberRect(infoRect.left(), infoRect.top(),
                               vtrpon::scalePx(kItemNumberWidth), titleHeight);
        QColor numberBackground = textColor;
        numberBackground.setAlpha(28);
        QColor numberOutline = textColor;
        numberOutline.setAlpha(95);
        painter->setPen(numberOutline);
        painter->setBrush(numberBackground);
        painter->drawRoundedRect(numberRect, vtrpon::scalePx(2),
                                 vtrpon::scalePx(2));

        QFont numberFont = background.font;
        numberFont.setBold(true);
        numberFont.setPixelSize(vtrpon::scaleTextPx(12));
        painter->setFont(numberFont);
        painter->setPen(textColor);
        painter->drawText(numberRect, Qt::AlignCenter,
                          QString::number(index.data(kItemNumberRole).toInt()));

        const int nameLeft = numberRect.right() + vtrpon::scalePx(7);
        // Badges live on their own row, so the name uses the full width.
        const int nameRight = infoRect.right();
        const QRect nameRect(nameLeft, infoRect.top(),
                             (std::max)(0, nameRight - nameLeft + 1),
                             titleHeight);
        QFont titleFont = background.font;
        titleFont.setBold(true);
        // VidDeck 1.9: same size as the IN / OUT figures; a long name is
        // shortened so it never runs into the START / END column.
        titleFont.setPixelSize(metadataValuePx);
        painter->setFont(titleFont);
        painter->setPen(textColor);
        painter->drawText(
            nameRect, Qt::AlignLeft | Qt::AlignVCenter,
            painter->fontMetrics().elidedText(
                index.data(kItemNameRole).toString(), Qt::ElideMiddle,
                nameRect.width()));

        // VidDeck: two tidy metadata lines under the badge row.
        //   timing: IN / OUT / duration, fixed-pitch so the digits line up
        //   format: resolution / type / nominal volume, slightly muted
        struct MetadataField { QString label; QString value; bool fixedPitch; };
        const auto drawMetadataLine = [&](int lineTop,
                                          const std::array<MetadataField, 3> &fields,
                                          const QColor &valueColor) {
            const QRect line(infoRect.left(), lineTop,
                             infoRect.width(), metadataRowHeight);
            int cellLeft = line.left();
            for (int column = 0; column < 3; ++column) {
                const MetadataField &field = fields[column];
                const int columnWidth = column == 2 ? line.right() - cellLeft + 1
                                                    : columnWidths[size_t(column)];
                const QRect cell(cellLeft, line.top(), columnWidth, line.height());
                cellLeft += columnWidths[size_t(column)] + columnGap;
                if (field.label.isEmpty()) continue;
                painter->setFont(labelFont);
                const int labelWidth = painter->fontMetrics().horizontalAdvance(field.label);
                painter->setPen(subduedTextColor);
                painter->drawText(cell, Qt::AlignLeft | Qt::AlignVCenter, field.label);
                painter->setFont(field.fixedPitch ? fixedFont : metadataValueFont);
                painter->setPen(valueColor);
                const QRect valueRect = cell.adjusted(labelWidth + labelGap, 0, 0, 0);
                painter->drawText(valueRect, Qt::AlignLeft | Qt::AlignVCenter,
                                  painter->fontMetrics().elidedText(
                                      field.value, Qt::ElideRight, valueRect.width()));
            }
        };
        drawMetadataLine(timingLineTop, {{
            {vtrpon::uiText("playlist.item.in_label"),
             index.data(kItemInPointRole).toString(), true},
            {vtrpon::uiText("playlist.item.out_label"),
             index.data(kItemOutPointRole).toString(), true},
            {vtrpon::uiText("playlist.item.duration_label"),
             index.data(kItemDurationRole).toString(), true}}},
            textColor);
        drawMetadataLine(formatLineTop, {{
            {vtrpon::uiText("playlist.item.resolution_label"),
             index.data(kItemResolutionRole).toString(), false},
            {vtrpon::uiText("playlist.item.type_label"),
             index.data(kItemMediaTypeRole).toString(), false},
            {vtrpon::uiText("playlist.item.volume_label"),
             index.data(kItemVolumeRole).toString(), false}}},
            secondaryTextColor);
        // VidDeck 1.9: AUDIO (channels of the media) under RES, on the badge
        // line; overflow badges sit to its right.
        const QString audioChannels = index.data(kItemAudioChannelsRole).toString();
        if (!audioChannels.isEmpty())
            drawMetadataLine(audioLineTop, {{
                {audioLabel, audioChannels, false}, {}, {}}},
                secondaryTextColor);
        const QRect modeContent = modeColumn.adjusted(vtrpon::scalePx(4), 0, 0, 0);
        // VidDeck 1.9: START / END titles sit above their boxes.
        const bool live = index.data(kItemLiveRole).toBool();
        const QString startLabel = vtrpon::uiText("playlist.item.start_label");
        const QString endLabel = vtrpon::uiText("playlist.item.end_label");
        QFont modeLabelFont = background.font;
        modeLabelFont.setBold(true);
        modeLabelFont.setPixelSize(vtrpon::scaleTextPx(9));
        const int modeLabelHeight = QFontMetrics(modeLabelFont).height();
        const int modeBoxHeight = (std::max)(vtrpon::scalePx(22),
            vtrpon::scaleTextPx(10) + vtrpon::scalePx(8));
        const int modeBlockHeight = modeLabelHeight + vtrpon::scalePx(1) + modeBoxHeight;
        // The same visible room above the START letters as below the END
        // box (the font's blank space above capitals is not counted).
        // START / END kept close (small gap), the pair centred on the card.
        const QFontMetrics modeLabelMetrics(modeLabelFont);
        const int capOffset = modeLabelMetrics.ascent() - modeLabelMetrics.capHeight();
        const int modeRowGap = vtrpon::scalePx(4);
        const int visibleHeight = 2 * modeBlockHeight + modeRowGap - capOffset;
        const int modeTop = itemRect.top() + (itemRect.height() - visibleHeight) / 2 - capOffset;
        const QRect startRect(modeContent.left(), modeTop,
                              modeContent.width(), modeBlockHeight);
        const QRect endRect(modeContent.left(), modeTop + modeBlockHeight + modeRowGap,
                            modeContent.width(), modeBlockHeight);
        const auto drawMode = [&](const QRect &rect, const QString &label,
                                  const QString &value) {
            const QRect labelRect(rect.left(), rect.top(), rect.width(), modeLabelHeight);
            painter->setFont(modeLabelFont);
            painter->setPen(subduedTextColor);
            painter->drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, label);

            QFont valueFont = background.font;
            valueFont.setBold(true);
            valueFont.setPixelSize(vtrpon::scaleTextPx(10));
            painter->setFont(valueFont);
            const QColor modeTextColor = live ? subduedTextColor : textColor;
            const QRect valueRect(rect.left(), rect.bottom() - modeBoxHeight + 1,
                                  rect.width(), modeBoxHeight);
            painter->setPen(numberOutline);
            painter->setBrush(numberBackground);
            painter->drawRoundedRect(valueRect, vtrpon::scalePx(2),
                                     vtrpon::scalePx(2));
            painter->setPen(modeTextColor);
            painter->drawText(
                valueRect.adjusted(vtrpon::scalePx(3), 0, -vtrpon::scalePx(3), 0),
                Qt::AlignCenter,
                painter->fontMetrics().elidedText(value, Qt::ElideRight,
                                                  valueRect.width() - vtrpon::scalePx(6)));
        };
        drawMode(startRect, startLabel, index.data(kItemStartModeRole).toString());
        drawMode(endRect, endLabel, index.data(kItemEndModeRole).toString());
        if (separatorGap > 0) {
            const int lineHeight = vtrpon::scalePx(3);
            int nextItemTop = option.rect.bottom() + 1
                + (view ? 2 * view->spacing() : 0);
            if (view && index.row() + 1 < index.model()->rowCount(index.parent())) {
                const QRect nextRect = view->visualRect(
                    index.siblingAtRow(index.row() + 1));
                if (nextRect.isValid()) {
                    nextItemTop = nextRect.top();
                }
            }
            const int clearance = nextItemTop - (itemRect.bottom() + 1);
            const QRectF separatorRect(
                itemRect.left(),
                itemRect.bottom() + 1 + (clearance - lineHeight) / 2.0,
                itemRect.width(), lineHeight);
            painter->fillRect(separatorRect,
                              option.palette.color(QPalette::Text));
        }
        painter->restore();
    }

    // VidDeck 1.24: one row = number, OUT1 / OUT2 / OUT3 thumbnails and the
    // START / END icons (details are in the cell's context menu / tooltip).
    void paintMultiRow(QPainter *painter, const QStyleOptionViewItem &option,
                       const QModelIndex &index) const
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRect rowRect = option.rect.adjusted(0, 0, 0, -1);
        const int visualState = index.data(kItemVisualStateRole).toInt();
        const bool onAir = (visualState & ItemVisualOnAir) != 0;
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const QColor red(QStringLiteral("#E0322F"));
        const QColor teal = vtrpon::multiOutputColumnColor(0);
        QColor background(QStringLiteral("#1B222B"));
        if (onAir) background = QColor(QStringLiteral("#2A1F24"));
        const qreal radius = vtrpon::scalePx(5);
        painter->setPen(Qt::NoPen);
        painter->setBrush(background);
        painter->drawRoundedRect(QRectF(rowRect).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        if (onAir || selected) {
            QPen frame(onAir ? red : teal, vtrpon::scalePx(2));
            painter->setPen(frame);
            painter->setBrush(Qt::NoBrush);
            const qreal inset = frame.widthF() / 2.0;
            painter->drawRoundedRect(QRectF(rowRect).adjusted(inset, inset, -inset, -inset), radius, radius);
        }
        const quint64 rowItem = index.data(kItemIdRole).toULongLong();
        const vtrpon::MultiRowGeometry g = vtrpon::multiRowGeometry(rowRect);

        // Number (red ON AIR, teal standby).
        QFont numberFont = option.font;
        numberFont.setBold(true);
        numberFont.setPixelSize(vtrpon::scaleTextPx(13));
        painter->setFont(numberFont);
        painter->setPen(Qt::NoPen);
        painter->setBrush(onAir ? red : selected ? teal : QColor(QStringLiteral("#2B3641")));
        painter->drawRoundedRect(QRectF(g.number), vtrpon::scalePx(3), vtrpon::scalePx(3));
        painter->setPen(onAir ? Qt::white : selected ? QColor(QStringLiteral("#08201D"))
                                                     : QColor(QStringLiteral("#DFE6EE")));
        painter->drawText(g.number, Qt::AlignCenter, index.data(kItemNumberRole).toString());
        if (onAir || selected) {
            QFont stateFont = option.font;
            stateFont.setBold(true);
            stateFont.setPixelSize(vtrpon::scaleTextPx(8));
            painter->setFont(stateFont);
            painter->setPen(onAir ? red : teal);
            const QRect stateRect(g.number.left() - vtrpon::scalePx(2), g.number.bottom() + vtrpon::scalePx(4),
                                  g.number.width() + vtrpon::scalePx(4), vtrpon::scalePx(24));
            painter->drawText(stateRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                              onAir ? QStringLiteral("ON\nAIR") : QStringLiteral("STBY"));
        }

        // Cells.
        for (int c = 0; c < 3; ++c) {
            const QRect cell = g.cells[size_t(c)];
            vtrpon::MultiRowCell data;
            if (c == 0) {
                data.present = true;
                data.thumbnail = index.data(kThumbnailRole).value<QPixmap>();
                data.offline = index.data(kItemMediaOfflineRole).toBool();
                data.loading = index.data(kItemMediaLoadingRole).toBool();
                data.edit = (visualState & ItemVisualEdit) != 0;
                const vtrpon::MultiRowCell extra = vtrpon::multiRowCell(rowItem, 0);
                data.solo = extra.solo;
                data.soloText = extra.soloText;
            } else {
                data = vtrpon::multiRowCell(rowItem, c);
            }
            const QColor columnColor = vtrpon::multiOutputColumnColor(c);
            if (!data.present) {
                QPen dashed(QColor(QStringLiteral("#2F3A46")), 1, Qt::DashLine);
                painter->setPen(dashed);
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(QRectF(cell).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
                QFont emptyFont = option.font;
                emptyFont.setPixelSize(vtrpon::scaleTextPx(11));
                painter->setFont(emptyFont);
                painter->setPen(QColor(QStringLiteral("#3D4955")));
                painter->drawText(cell, Qt::AlignCenter, vtrpon::uiText("multi_output.cell.empty"));
                continue;
            }
            QPainterPath clip;
            clip.addRoundedRect(QRectF(cell), 3, 3);
            painter->save();
            painter->setClipPath(clip);
            painter->fillRect(cell, Qt::black);
            if (data.offline) {
                painter->fillRect(cell, QColor(QStringLiteral("#C62828")));
                QFont offlineFont = option.font;
                offlineFont.setBold(true);
                offlineFont.setPixelSize(vtrpon::scaleTextPx(11));
                painter->setFont(offlineFont);
                painter->setPen(Qt::white);
                painter->drawText(cell, Qt::AlignCenter, QStringLiteral("MEDIA OFFLINE"));
            } else if (data.loading) {
                vtrpon::drawMediaLoading(painter, cell, option.font);
            } else if (!data.thumbnail.isNull()) {
                const QSize fitted = data.thumbnail.size().scaled(cell.size(), Qt::KeepAspectRatio);
                const QRect target(cell.left() + (cell.width() - fitted.width()) / 2,
                                   cell.top() + (cell.height() - fitted.height()) / 2,
                                   fitted.width(), fitted.height());
                painter->drawPixmap(target, data.thumbnail);
            }
            painter->fillRect(QRect(cell.left(), cell.top(), vtrpon::scalePx(3), cell.height()), columnColor);
            painter->restore();
            QColor border = columnColor;
            border.setAlpha(110);
            QPen cellPen(data.solo ? QColor(QStringLiteral("#E8A93A")) : border,
                         data.solo ? vtrpon::scalePx(2) : 1);
            painter->setPen(cellPen);
            painter->setBrush(Qt::NoBrush);
            const qreal inset = cellPen.widthF() / 2.0;
            painter->drawRoundedRect(QRectF(cell).adjusted(inset, inset, -inset, -inset), 3, 3);
            const auto drawTag = [&](const QString &text, const QColor &fill, const QColor &ink, bool right) {
                QFont tagFont = option.font;
                tagFont.setBold(true);
                tagFont.setPixelSize(vtrpon::scaleTextPx(9));
                painter->setFont(tagFont);
                const QFontMetrics metrics(tagFont);
                const int w = metrics.horizontalAdvance(text) + vtrpon::scalePx(8);
                const int h = metrics.height() + vtrpon::scalePx(1);
                const QRect tag(right ? cell.right() - vtrpon::scalePx(4) - w + 1 : cell.left() + vtrpon::scalePx(7),
                                cell.top() + vtrpon::scalePx(4), w, h);
                painter->setPen(Qt::NoPen);
                painter->setBrush(fill);
                painter->drawRoundedRect(QRectF(tag), 2, 2);
                painter->setPen(ink);
                painter->drawText(tag, Qt::AlignCenter, text);
            };
            if (data.edit) drawTag(QStringLiteral("EDIT"), teal, QColor(QStringLiteral("#08201D")), false);
            if (data.solo)
                drawTag(data.soloText.isEmpty() ? QStringLiteral("SOLO") : data.soloText,
                        QColor(QStringLiteral("#E8A93A")), QColor(QStringLiteral("#2A1D00")), true);
        }

        // START / END icons.
        const auto drawIcon = [&](const QRect &rect, bool start, int kind) {
            const QColor accent = start ? QColor(QStringLiteral("#7FD88A")) : QColor(QStringLiteral("#E8A93A"));
            painter->setPen(QPen(QColor(QStringLiteral("#2C3743")), 1));
            painter->setBrush(QColor(QStringLiteral("#222B36")));
            painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            const int bar = vtrpon::scalePx(3);
            painter->fillRect(start ? QRect(rect.left(), rect.top() + 1, bar, rect.height() - 2)
                                    : QRect(rect.right() - bar + 1, rect.top() + 1, bar, rect.height() - 2),
                              accent);
            const QRectF glyph = QRectF(rect).adjusted(start ? bar : 0, 0, start ? 0 : -bar, 0);
            const QPointF c = glyph.center();
            const qreal s = (std::min)(glyph.width(), glyph.height()) * 0.24;
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent);
            const auto pause = [&] {
                painter->drawRect(QRectF(c.x() - s * 0.9, c.y() - s, s * 0.6, 2 * s));
                painter->drawRect(QRectF(c.x() + s * 0.3, c.y() - s, s * 0.6, 2 * s));
            };
            const auto triangle = [&](qreal x) {
                const QPointF points[3] = {QPointF(x - s * 0.7, c.y() - s), QPointF(x - s * 0.7, c.y() + s),
                                           QPointF(x + s * 0.9, c.y())};
                painter->drawPolygon(points, 3);
            };
            if (start) {
                if (kind == int(PlaylistStartMode::Play)) triangle(c.x());
                else pause();
                return;
            }
            switch (PlaylistEndMode(kind)) {
            case PlaylistEndMode::Stop:
                painter->drawRect(QRectF(c.x() - s * 0.85, c.y() - s * 0.85, s * 1.7, s * 1.7));
                break;
            case PlaylistEndMode::Pause:
                pause();
                break;
            case PlaylistEndMode::Next:
                triangle(c.x() - s * 0.35);
                painter->drawRect(QRectF(c.x() + s * 0.6, c.y() - s, s * 0.4, 2 * s));
                break;
            case PlaylistEndMode::Repeat: {
                QPen arc(accent, (std::max)(1.5, s * 0.35));
                painter->setPen(arc);
                painter->setBrush(Qt::NoBrush);
                const QRectF circle(c.x() - s, c.y() - s, 2 * s, 2 * s);
                painter->drawArc(circle, 60 * 16, 270 * 16);
                painter->setPen(Qt::NoPen);
                painter->setBrush(accent);
                const QPointF tip(c.x() + s * 0.5, c.y() - s * 0.87);
                const QPointF points[3] = {tip + QPointF(-s * 0.55, -s * 0.45), tip + QPointF(-s * 0.4, s * 0.6),
                                           tip + QPointF(s * 0.5, -s * 0.05)};
                painter->drawPolygon(points, 3);
                break;
            }
            case PlaylistEndMode::Goto: {
                QPen line(accent, (std::max)(1.5, s * 0.35));
                painter->setPen(line);
                painter->setBrush(Qt::NoBrush);
                QPainterPath path;
                path.moveTo(c.x() - s, c.y() - s);
                path.lineTo(c.x() - s, c.y() + s * 0.3);
                path.lineTo(c.x() + s * 0.5, c.y() + s * 0.3);
                painter->drawPath(path);
                painter->setPen(Qt::NoPen);
                painter->setBrush(accent);
                const QPointF points[3] = {QPointF(c.x() + s * 0.3, c.y() - s * 0.4), QPointF(c.x() + s * 0.3, c.y() + s),
                                           QPointF(c.x() + s * 1.1, c.y() + s * 0.3)};
                painter->drawPolygon(points, 3);
                break;
            }
            }
        };
        if (!index.data(kItemLiveRole).toBool()) {
            drawIcon(g.startIcon, true, index.data(kItemStartModeKindRole).toInt());
            drawIcon(g.endIcon, false, index.data(kItemEndModeKindRole).toInt());
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        const auto *view = qobject_cast<const QListView *>(parent());
        if (view && view->viewMode() == QListView::IconMode) {
            return vtrpon::scaleSize(kPlaylistTileWidth,
                                     kPlaylistTileHeight);
        }
        if (view && view->property("multiRowMode").toBool()) {
            const int width = view->viewport()->width() - 2 * view->spacing();
            return QSize(width, vtrpon::multiRowHeight(width));
        }
        const QSize base = QStyledItemDelegate::sizeHint(option, index);
        // Title, badge row and two metadata rows (plus the card padding).
        // Thumbnail + badge row, or the three text rows, plus padding.
        const int textHeight = (std::max)(
            vtrpon::scalePx(kThumbnailHeight) + vtrpon::scalePx(2) + vtrpon::scalePx(14),
            vtrpon::scaleTextPx(14) + vtrpon::scalePx(6) + vtrpon::scalePx(4)
                + 3 * (vtrpon::scaleTextPx(14) + vtrpon::scalePx(2)) + 2 * vtrpon::scalePx(1))
            + 2 * vtrpon::scalePx(8) + vtrpon::scalePx(3);
        return QSize(base.width(), (std::max)(vtrpon::scalePx(kPlaylistItemHeight),
                                              textHeight)
            + (index.data(kItemSeparatorBelowRole).toBool()
                   ? vtrpon::scalePx(12) : 0));
    }
};

QString formatPlaylistPoint(qint64 pointMs)
{
    const qint64 totalCentiseconds = (std::max)(qint64{0}, pointMs) / 10;
    const qint64 centiseconds = totalCentiseconds % 100;
    const qint64 totalSeconds = totalCentiseconds / 100;
    const qint64 seconds = totalSeconds % 60;
    const qint64 totalMinutes = totalSeconds / 60;
    const qint64 minutes = totalMinutes % 60;
    const qint64 hours = totalMinutes / 60;

    return QStringLiteral("%1:%2:%3.%4")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'))
        .arg(centiseconds, 2, 10, QLatin1Char('0'));
}

QString formatItemPoints(const PlaylistItemSettings &settings)
{
    return vtrpon::uiText("playlist.item.points")
        .arg(formatPlaylistPoint(settings.inPointMs),
             formatPlaylistPoint(settings.outPointMs.value_or(0)));
}

QString startModeName(PlaylistStartMode mode)
{
    switch (mode) {
    case PlaylistStartMode::Pause:
        return vtrpon::uiText("common.pause");
    case PlaylistStartMode::Play:
        return vtrpon::uiText("common.play");
    }
    return QString();
}

QString formatItemStartMode(const PlaylistItemSettings &settings)
{
    QString start = startModeName(settings.startMode);
    if (settings.fadeInEnabled) {
        start += vtrpon::uiText("playlist.item.fade_in");
    }
    return start;
}

QString formatItemVolume(const PlaylistItemSettings &settings)
{
    return settings.nominalVolumeTenthsDb == kMinimumItemVolumeTenthsDb
        ? QString(QChar(0x2212)) + QChar(0x221e)
        : QStringLiteral("%1 dB").arg(settings.nominalVolumeTenthsDb / 10.0,
                                      0, 'f', 1);
}

QString formatItemModes(const PlaylistItemSettings &settings,
                        int currentPlayCount)
{
    return vtrpon::uiText("playlist.item.modes")
        .arg(formatItemStartMode(settings),
             vtrpon::formatPlaylistItemEndMode(settings, currentPlayCount),
             formatItemVolume(settings));
}

QString playlistMapStopReasonText(PlaylistMapStopReason reason)
{
    switch (reason) {
    case PlaylistMapStopReason::None:
        return QString();
    case PlaylistMapStopReason::StartModePause:
        return vtrpon::uiText("playlist.map.note.start_pause");
    case PlaylistMapStopReason::DestinationStartModePause:
        return vtrpon::uiText("playlist.map.note.destination_pause");
    case PlaylistMapStopReason::LiveOrUnknownDuration:
        return vtrpon::uiText("playlist.map.note.live_or_unknown");
    case PlaylistMapStopReason::InfiniteRepeat:
        return vtrpon::uiText("playlist.map.note.infinite_repeat");
    case PlaylistMapStopReason::Loop:
        return vtrpon::uiText("playlist.map.note.loop");
    case PlaylistMapStopReason::DestinationUnavailable:
        return vtrpon::uiText("playlist.map.note.destination_unavailable");
    }
    return QString();
}

// VidDeck: the playlist card names its playout state in text instead of a
// small coloured dot whose meaning was not obvious.
StatusLabel statusLabel(int state)
{
    switch (static_cast<StatusIconState>(state)) {
    case StatusIconState::OnAir:
        return {vtrpon::uiText("playlist.status.on_air"), QColor(QStringLiteral("#ff6b6b"))};
    case StatusIconState::CueReady:
        return {vtrpon::uiText("playlist.status.cue_ready"), QColor(QStringLiteral("#f0b55b"))};
    case StatusIconState::CuePending:
        return {vtrpon::uiText("playlist.status.cue_pending"), QColor(QStringLiteral("#65a7d8"))};
    case StatusIconState::CueError:
        return {vtrpon::uiText("playlist.status.cue_failed"), QColor(QStringLiteral("#ef7d6d"))};
    case StatusIconState::None:
        break;
    }
    return {};
}

void paintStatusLabel(QPainter *painter, const QRect &area, const QFont &base,
                      const StatusLabel &label)
{
    if (label.text.isEmpty()) return;
    painter->save();
    QFont font = base;
    font.setBold(true);
    font.setPixelSize(vtrpon::scalePx(10));
    painter->setFont(font);
    painter->setPen(label.color);
    painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter, label.text);
    painter->restore();
}

int statusLabelWidth(const QFont &base, const StatusLabel &label)
{
    if (label.text.isEmpty()) return 0;
    QFont font = base;
    font.setBold(true);
    font.setPixelSize(vtrpon::scalePx(10));
    return QFontMetrics(font).horizontalAdvance(label.text);
}

QIcon createStatusIcon(StatusIconState state)
{
    QPixmap pixmap(12, 12);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (state == StatusIconState::OnAir) {
        painter.setPen(QColor(QStringLiteral("#ff6b6b")));
        painter.setBrush(QColor(QStringLiteral("#d62f3a")));
        painter.drawEllipse(QRectF(2.0, 2.0, 8.0, 8.0));
    } else if (state == StatusIconState::CueReady) {
        painter.setPen(QPen(QColor(QStringLiteral("#f0b55b")), 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QRectF(2.0, 2.0, 8.0, 8.0));
    } else if (state == StatusIconState::CuePending) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#65a7d8")));
        painter.drawEllipse(QRectF(3.0, 3.0, 6.0, 6.0));
    } else if (state == StatusIconState::CueError) {
        painter.setPen(QPen(QColor(QStringLiteral("#ef7d6d")), 2.0));
        painter.drawLine(QPointF(3.0, 3.0), QPointF(9.0, 9.0));
        painter.drawLine(QPointF(9.0, 3.0), QPointF(3.0, 9.0));
    }
    return QIcon(pixmap);
}

const QIcon &statusIcon(StatusIconState state)
{
    static const std::array<QIcon, 5> icons = {
        createStatusIcon(StatusIconState::None),
        createStatusIcon(StatusIconState::CuePending),
        createStatusIcon(StatusIconState::CueReady),
        createStatusIcon(StatusIconState::CueError),
        createStatusIcon(StatusIconState::OnAir),
    };
    return icons[static_cast<std::size_t>(state)];
}

QIcon createPlaylistViewModeIcon(bool tileView)
{
    QPixmap pixmap(vtrpon::scaleSize(16, 16));
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(QColor(QStringLiteral("#d7dcde")),
             (std::max)(1, vtrpon::scalePx(2)), Qt::SolidLine,
             Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    const qreal scale = vtrpon::uiScale();
    if (tileView) {
        const QRectF gridRect(3.0 * scale, 3.0 * scale,
                              10.0 * scale, 10.0 * scale);
        painter.drawRect(gridRect);
        painter.drawLine(QPointF(8.0 * scale, 3.0 * scale),
                         QPointF(8.0 * scale, 13.0 * scale));
        painter.drawLine(QPointF(3.0 * scale, 8.0 * scale),
                         QPointF(13.0 * scale, 8.0 * scale));
    } else {
        for (qreal y : {4.0, 8.0, 12.0}) {
            painter.drawLine(QPointF(3.0 * scale, y * scale),
                             QPointF(13.0 * scale, y * scale));
        }
    }
    return QIcon(pixmap);
}

QAbstractItemDelegate *createPlaylistItemDelegate(QObject *parent)
{
    return new PlaylistItemDelegate(parent);
}

} // namespace playlist_view
