#pragma once

#include "controller_scaling.h"

#include <QPalette>
#include <QPaintEvent>
#include <QPainter>
#include <QWidget>

class HardwarePanelWidget final : public QWidget {
public:
  enum class Layout { SinglePlate, DualPlate };

  explicit HardwarePanelWidget(Layout layout, QWidget *parent = nullptr)
      : QWidget(parent), layout_(layout) {}

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const qreal halfStroke = 0.5 * vtrpon::uiScale();
    const QRectF chassis =
        QRectF(rect()).adjusted(halfStroke, halfStroke, -halfStroke, -halfStroke);
    const qreal outerRadius = vtrpon::scalePx(5);
    painter.setPen(QPen(palette().color(QPalette::Mid), vtrpon::uiScale()));
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(chassis, outerRadius, outerRadius);
  }

private:
  Layout layout_;
};
