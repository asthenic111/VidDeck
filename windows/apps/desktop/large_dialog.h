#pragma once

// VidDeck 1.36.8: operator-facing notices and confirmations at a size that
// reads at a glance.
//
// - showCenterNotice: a message in the middle of the Controller with a red
//   frame (the tooltip it replaces blended into the dark background).
// - makeLargeDialog / largeMessageBox: quit, save, new and open dialogs
//   with larger text and buttons (the skin's buttons are about 20 px tall).

#include "controller_scaling.h"

#include <QAbstractButton>
#include <QLabel>
#include <QMessageBox>
#include <QString>
#include <QTimer>
#include <QWidget>

namespace vtrpon {

inline constexpr char kCenterNoticeName[] = "viddeckCenterNotice";

inline void showCenterNotice(QWidget *window, const QString &text, int milliseconds) {
  if (!window) return;
  auto *label = window->findChild<QLabel *>(QLatin1String(kCenterNoticeName),
                                            Qt::FindDirectChildrenOnly);
  if (!label) {
    label = new QLabel(window);
    label->setObjectName(QLatin1String(kCenterNoticeName));
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setFocusPolicy(Qt::NoFocus);
    label->setAlignment(Qt::AlignCenter);
    label->setStyleSheet(QStringLiteral(
        "QLabel#%1 { color: #FFFFFF; background: #16181C;"
        " border: %2px solid #E53935; border-radius: %3px;"
        " padding: %4px %5px; font-size: %6px; font-weight: bold; }")
        .arg(QLatin1String(kCenterNoticeName))
        .arg(scalePx(3)).arg(scalePx(4)).arg(scalePx(14)).arg(scalePx(28))
        .arg(scaleTextPx(20)));
    auto *timer = new QTimer(label);
    timer->setObjectName(QStringLiteral("viddeckCenterNoticeTimer"));
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, label, &QLabel::hide);
  }
  label->setText(text);
  label->adjustSize();
  label->move(window->rect().center() - label->rect().center());
  label->raise();
  label->show();
  if (auto *timer = label->findChild<QTimer *>(QStringLiteral("viddeckCenterNoticeTimer")))
    timer->start(milliseconds);
}

inline void hideCenterNotice(QWidget *window) {
  if (!window) return;
  if (auto *label = window->findChild<QLabel *>(QLatin1String(kCenterNoticeName),
                                                Qt::FindDirectChildrenOnly))
    label->hide();
}

// The dialog's own style sheet wins over the skin's for its children.
inline void makeLargeDialog(QWidget *dialog) {
  if (!dialog) return;
  const int text = scaleTextPx(16);
  dialog->setStyleSheet(QStringLiteral(
      "QLabel, QCheckBox, QLineEdit, QListWidget { font-size: %1px; }"
      "QLabel[largeDialogHeading=\"true\"] { font-size: %2px; font-weight: bold; }"
      "QLabel[largeDialogNote=\"true\"] { font-size: %3px; }"
      "QLabel#qt_msgbox_label { min-width: %4px; }"
      "QLineEdit { min-height: %5px; }"
      "QPushButton { font-size: %1px; min-width: %6px; min-height: %7px;"
      " padding: 0px %8px 2px %8px; }")
      .arg(text).arg(scaleTextPx(22)).arg(scaleTextPx(14))
      .arg(scalePx(380)).arg(scalePx(32)).arg(scalePx(120)).arg(scalePx(44))
      .arg(scalePx(18)));
}

inline QMessageBox::StandardButton largeMessageBox(
    QWidget *parent, QMessageBox::Icon icon, const QString &title, const QString &text,
    QMessageBox::StandardButtons buttons = QMessageBox::Ok,
    QMessageBox::StandardButton defaultButton = QMessageBox::NoButton,
    const QString &informativeText = {},
    QMessageBox::StandardButton escapeButton = QMessageBox::NoButton) {
  QMessageBox box(icon, title, text, buttons, parent);
  if (!informativeText.isEmpty()) box.setInformativeText(informativeText);
  if (defaultButton != QMessageBox::NoButton) box.setDefaultButton(defaultButton);
  if (escapeButton != QMessageBox::NoButton) box.setEscapeButton(escapeButton);
  makeLargeDialog(&box);
  return static_cast<QMessageBox::StandardButton>(box.exec());
}

} // namespace vtrpon
