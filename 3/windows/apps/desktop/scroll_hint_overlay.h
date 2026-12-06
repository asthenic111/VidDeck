#pragma once

#include "controller_scaling.h"

#include <QAbstractScrollArea>
#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWidget>

namespace vtrpon {

// VidDeck: no scroll bar on the playlist / Filler Content; a soft fade with a small chevron
// at the top / bottom shows that more rows are there (wheel, keys and drag
// still scroll).
class ScrollHintOverlay final : public QWidget {
public:
    explicit ScrollHintOverlay(QAbstractScrollArea *area)
        // A child of the scroll area (not the viewport): viewport scrolling
        // moves its children, this hint must stay put.
        : QWidget(area), area_(area) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        area->viewport()->installEventFilter(this);
        QScrollBar *bar = area->verticalScrollBar();
        connect(bar, &QScrollBar::valueChanged, this, [this] { update(); });
        connect(bar, &QScrollBar::rangeChanged, this, [this] { update(); });
        setGeometry(area->viewport()->geometry());
        raise();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == area_->viewport()
            && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            setGeometry(area_->viewport()->geometry());
            raise();
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent *) override {
        const QScrollBar *bar = area_->verticalScrollBar();
        const bool above = bar->value() > bar->minimum();
        const bool below = bar->value() < bar->maximum();
        if (!above && !below) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor base = area_->viewport()->palette().color(QPalette::Base);
        const int fade = vtrpon::scalePx(26);
        const auto drawHint = [&](bool top) {
            const QRect band = top ? QRect(0, 0, width(), fade)
                                   : QRect(0, height() - fade, width(), fade);
            QLinearGradient gradient(band.topLeft(), band.bottomLeft());
            QColor solid = base;
            solid.setAlpha(235);
            QColor clear = base;
            clear.setAlpha(0);
            gradient.setColorAt(top ? 0.0 : 1.0, solid);
            gradient.setColorAt(top ? 1.0 : 0.0, clear);
            painter.fillRect(band, gradient);
            // Chevron in a small pill, centred.
            const int w = vtrpon::scalePx(34);
            const int h = vtrpon::scalePx(14);
            const QRectF pill(width() / 2.0 - w / 2.0,
                              top ? vtrpon::scalePx(3) : height() - vtrpon::scalePx(3) - h,
                              w, h);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(43, 209, 190, 200));
            painter.drawRoundedRect(pill, h / 2.0, h / 2.0);
            const qreal cx = pill.center().x();
            const qreal cy = pill.center().y();
            const qreal dx = vtrpon::scalePx(5);
            const qreal dy = vtrpon::scalePx(2.5);
            QPainterPath chevron;
            chevron.moveTo(cx - dx, top ? cy + dy : cy - dy);
            chevron.lineTo(cx, top ? cy - dy : cy + dy);
            chevron.lineTo(cx + dx, top ? cy + dy : cy - dy);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(14, 26, 28), vtrpon::scalePx(2),
                                Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPath(chevron);
        };
        if (above) drawHint(true);
        if (below) drawHint(false);
    }

private:
    QAbstractScrollArea *area_;
};

// Hides the vertical scroll bar and shows the hints instead.
inline void installScrollHints(QAbstractScrollArea *area) {
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    new ScrollHintOverlay(area);
}

} // namespace vtrpon
