#pragma once
// VidDeck 1.20.0: numeric keypad row entry. Keypad digits collect a row
// number, shown in the message bar under the playlist; keypad Enter puts that
// row on standby (SelectItemNumber, any row number, e.g. 11). With no number
// typed, keypad Enter always takes the standby row ON AIR. Keypad "." / Del
// clears the number; it also clears itself after a few seconds. The top-row
// digits keep their own shortcuts (rows 1-9).
#include "controller_operations.h"
#include "language_text.h"
#include "user_info.h"

#include <QApplication>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class ControllerNumpadEntry final : public QObject {
public:
  static constexpr int kMaxDigits = 4;
  static constexpr int kTimeoutMs = 3000;

  explicit ControllerNumpadEntry(ControllerOperations *operations, QWidget *window,
                                 UserInfoCenter *messages, QObject *parent = nullptr)
      : QObject(parent), operations_(operations), window_(window), messages_(messages) {
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, [this] { clear(); });
    qApp->installEventFilter(this);
  }

  QString pendingNumber() const { return digits_; }

private:
  enum class Key { None, Digit, Enter, Clear };
  static QString source() { return QStringLiteral("NUMPAD"); }

  static Key classify(const QKeyEvent *event) {
    if (event->modifiers() != Qt::KeypadModifier) return Key::None;
    const int key = event->key();
    if (key >= Qt::Key_0 && key <= Qt::Key_9) return Key::Digit;
    if (key == Qt::Key_Enter) return Key::Enter;
    if (key == Qt::Key_Period || key == Qt::Key_Comma || key == Qt::Key_Delete) return Key::Clear;
    return Key::None;
  }

  bool eventFilter(QObject *watched, QEvent *event) override {
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return false;
    auto *widget = qobject_cast<QWidget *>(watched);
    if (!operations_ || !widget || !window_ || widget->window() != window_ ||
        QApplication::activeModalWidget()) return false;
    for (auto *focus = QApplication::focusWidget(); focus; focus = focus->parentWidget()) {
      if (focus->testAttribute(Qt::WA_InputMethodEnabled) ||
          focus->inputMethodQuery(Qt::ImEnabled).toBool() ||
          qobject_cast<QKeySequenceEdit *>(focus)) return false;
    }
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    const Key key = classify(keyEvent);
    if (key == Key::None) return false;
    if (key == Key::Clear && digits_.isEmpty()) return false;
    if (event->type() == QEvent::ShortcutOverride) {
      // Keep the keypad digits away from the "row 1-9" shortcuts.
      event->accept();
      return true;
    }
    if (keyEvent->isAutoRepeat()) { event->accept(); return true; }
    switch (key) {
    case Key::Digit:
      if (digits_.size() < kMaxDigits && !(digits_.isEmpty() && keyEvent->key() == Qt::Key_0))
        digits_.append(QChar(u'0' + (keyEvent->key() - Qt::Key_0)));
      if (!digits_.isEmpty())
        show(UserInfoSeverity::Success,
             vtrpon::LocalizedText("numpad_entry.number").arg(digits_), kTimeoutMs);
      timer_.start(kTimeoutMs);
      break;
    case Key::Enter: {
      using Op = ControllerOperations::Action;
      if (digits_.isEmpty()) {
        // No number typed: keypad Enter is ON AIR (whatever the shortcut table says).
        (void)operations_->executeFrom("Shortcut", Op::TakeSelectedOnAir);
        break;
      }
      const QString number = digits_;
      digits_.clear();
      timer_.stop();
      if (operations_->executeFrom("Shortcut", Op::SelectItemNumber, number.toInt()).invoked())
        show(UserInfoSeverity::Success,
             vtrpon::LocalizedText("numpad_entry.selected").arg(number), 1500);
      else
        show(UserInfoSeverity::Warning,
             vtrpon::LocalizedText("numpad_entry.not_found").arg(number), 2500);
      break;
    }
    case Key::Clear:
      clear();
      break;
    case Key::None:
      break;
    }
    event->accept();
    return true;
  }

  void clear() {
    digits_.clear();
    timer_.stop();
    if (messages_) messages_->clearImmediate(source());
  }

  void show(UserInfoSeverity severity, const vtrpon::LocalizedText &text, int durationMs) {
    if (messages_) messages_->showImmediate(severity, source(), text, durationMs);
  }

  QPointer<ControllerOperations> operations_;
  QPointer<QWidget> window_;
  QPointer<UserInfoCenter> messages_;
  QTimer timer_;
  QString digits_;
};
