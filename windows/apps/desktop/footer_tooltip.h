#pragma once

// VidDeck 1.39.5: one look for every pop-up of the controller footer (WC,
// PRI/SEC, CPU ... Drop, settings): a bold title, the current values, then
// the description in grey, all in the same width. The pop-up shows at once
// above the item while the mouse is over it and follows value changes.

#include "controller_scaling.h"

#include <QCoreApplication>
#include <QCursor>
#include <QEvent>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QToolTip>
#include <QWidget>

namespace vtrpon {

inline QString footerTooltipHtml(const QString &text) {
  return text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
}

// values: one line each (plain text); description: plain text, may be empty.
inline QString footerTooltip(const QString &title, const QStringList &values,
                             const QString &description = QString()) {
  QString html = QStringLiteral("<table width=\"%1\" cellspacing=\"0\" cellpadding=\"0\"><tr><td>")
                     .arg(vtrpon::scalePx(400));
  html += QStringLiteral("<div style=\"font-weight:700; color:#E3E2E8;\">%1</div>")
              .arg(footerTooltipHtml(title));
  for (const QString &value : values) {
    if (value.isEmpty()) continue;
    html += QStringLiteral("<div style=\"color:#E3E2E8; margin-top:2px;\">%1</div>")
                .arg(footerTooltipHtml(value));
  }
  if (!description.isEmpty())
    html += QStringLiteral("<div style=\"color:#9EA3AD; margin-top:6px;\">%1</div>")
                .arg(footerTooltipHtml(description));
  html += QStringLiteral("</td></tr></table>");
  return html;
}

class FooterTooltipFilter final : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget) return false;
    switch (event->type()) {
    case QEvent::Enter:
    case QEvent::ToolTip:
      show(widget);
      return event->type() == QEvent::ToolTip;
    case QEvent::ToolTipChange:
      if (shown_ == widget && widget->underMouse()) show(widget);
      break;
    case QEvent::Leave:
    case QEvent::Hide:
      if (shown_ == widget) {
        QToolTip::hideText();
        shown_.clear();
      }
      break;
    default:
      break;
    }
    return false;
  }

private:
  void show(QWidget *widget) {
    const QString tip = widget->toolTip();
    if (tip.isEmpty()) {
      if (shown_ == widget) QToolTip::hideText();
      shown_.clear();
      return;
    }
    // Above the footer item; Qt keeps it on screen.
    QPoint at = widget->mapToGlobal(QPoint(0, 0));
    at.setX(QCursor::pos().x());
    QToolTip::showText(at, tip, widget, QRect(), 60000);
    shown_ = widget;
  }

  QPointer<QWidget> shown_;
};

inline void installFooterTooltip(QWidget *widget) {
  static FooterTooltipFilter *filter = nullptr;
  if (!filter) filter = new FooterTooltipFilter(QCoreApplication::instance());
  widget->installEventFilter(filter);
}

} // namespace vtrpon
