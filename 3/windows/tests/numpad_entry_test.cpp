// VidDeck 1.20.0: keypad row number entry (controller_numpad_entry.h).
#include "controller_numpad_entry.h"
#include "controller_operations.h"
#include "user_info.h"

#include <QApplication>
#include <QLineEdit>
#include <QShortcut>
#include <QTest>
#include <QTranslator>
#include <QVBoxLayout>

#include <cstdio>

namespace {
int failures = 0;
void check(bool condition, const char *what) {
  if (!condition) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}
void keypad(QWidget *target, Qt::Key key) { QTest::keyClick(target, key, Qt::KeypadModifier); }
} // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTranslator translator; // the Japanese catalog (argument 1)
  if (argc < 2 || !translator.load(QString::fromLocal8Bit(argv[1])) || !app.installTranslator(&translator)) {
    std::fprintf(stderr, "FAIL: could not load the catalog\n");
    return 1;
  }
  using A = ControllerOperations::Action;
  QWidget window;
  auto *layout = new QVBoxLayout(&window);
  auto *list = new QWidget(&window);
  list->setFocusPolicy(Qt::StrongFocus);
  auto *text = new QLineEdit(&window);
  layout->addWidget(list);
  layout->addWidget(text);

  ControllerOperations operations;
  UserInfoCenter messages;
  QList<int> selected;
  int onAir = 0, rowOneShortcut = 0, enterShortcut = 0;
  operations.setGuard<int>(A::SelectItemNumber, &window, [](int number) { return number >= 1 && number <= 20; });
  operations.bind<int>(A::SelectItemNumber, &window, [&](int number) { selected.append(number); });
  operations.bind<>(A::TakeSelectedOnAir, &window, [&] { ++onAir; });
  // The existing shortcuts: top-row 1 = row 1, Enter / keypad Enter = ON AIR.
  auto *one = new QShortcut(QKeySequence(Qt::Key_1), &window);
  QObject::connect(one, &QShortcut::activated, [&] { ++rowOneShortcut; });
  auto *enter = new QShortcut(&window);
  enter->setKeys({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
  QObject::connect(enter, &QShortcut::activated, [&] { ++enterShortcut; });
  new ControllerNumpadEntry(&operations, &window, &messages, &window);

  window.show();
  window.activateWindow();
  check(QTest::qWaitForWindowActive(&window), "window active");
  list->setFocus();

  // 1, 1, Enter -> row 11 on standby; keypad digits do not trigger "row 1".
  keypad(list, Qt::Key_1);
  check(messages.source() == QStringLiteral("NUMPAD") && messages.text() == QStringLiteral("クリップ番号 1（テンキーの Enter でスタンバイ）"),
        "number shown in the message bar");
  keypad(list, Qt::Key_1);
  check(messages.text().startsWith(QStringLiteral("クリップ番号 11")), "11 shown");
  keypad(list, Qt::Key_Enter);
  check(selected == QList<int>{11}, "row 11 selected");
  check(rowOneShortcut == 0, "keypad digits do not use the row-1 shortcut");
  check(onAir == 0 && enterShortcut == 0, "keypad Enter with a number does not go ON AIR");

  // Keypad Enter without a number -> ON AIR, once.
  keypad(list, Qt::Key_Enter);
  check(onAir == 1, "keypad Enter alone takes ON AIR");
  check(enterShortcut == 0, "no second ON AIR through the shortcut");

  // Unknown row -> nothing selected, warning shown.
  keypad(list, Qt::Key_9);
  keypad(list, Qt::Key_9);
  keypad(list, Qt::Key_Enter);
  check(selected == QList<int>{11}, "row 99 not selected");
  check(messages.severity() == UserInfoSeverity::Warning, "warning for a missing row");

  // "." clears the number; Enter afterwards is ON AIR.
  keypad(list, Qt::Key_5);
  keypad(list, Qt::Key_Period);
  keypad(list, Qt::Key_Enter);
  check(selected == QList<int>{11} && onAir == 2, "cleared number, then ON AIR");

  // Top-row digit keeps its shortcut; main Enter keeps its shortcut.
  QTest::keyClick(list, Qt::Key_1);
  check(rowOneShortcut == 1, "top-row 1 keeps the row-1 shortcut");
  QTest::keyClick(list, Qt::Key_Return);
  check(enterShortcut == 1 && onAir == 2, "main Enter keeps its shortcut");

  // Text input keeps the keypad keys.
  text->setFocus();
  keypad(text, Qt::Key_7);
  check(text->text() == QStringLiteral("7") && selected == QList<int>{11}, "text input gets the digit");

  // The number expires after a few seconds.
  list->setFocus();
  keypad(list, Qt::Key_3);
  QTest::qWait(ControllerNumpadEntry::kTimeoutMs + 300);
  keypad(list, Qt::Key_Enter);
  check(selected == QList<int>{11} && onAir == 3, "expired number, Enter is ON AIR");

  std::printf(failures ? "numpad entry: %d failure(s)\n" : "numpad entry: ok\n", failures);
  return failures ? 1 : 0;
}
