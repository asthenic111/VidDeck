#include "controller_operations.h"
#include "controller_settings.h"
#include "controller_shortcut_settings.h"
#include "controller_shortcuts.h"
#include "playlist_item_operations.h"

#include <QAction>
#include <QApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMetaEnum>
#include <QPushButton>
#include <QScopeGuard>
#include <QSet>
#include <QShortcut>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cstdio>

// QtGui's entry into the shortcut map (QTest uses it the same way).
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject *o, ulong timestamp, int k,
                                               Qt::KeyboardModifiers mods, const QString &text,
                                               bool autorep, ushort count);

namespace {
using Op = ControllerOperations::Action;

struct ExpectedOperation {
  Op action;
  QVariantList arguments;
};

// VidDeck 1.14.4: PDF / PowerPoint page navigation was removed. The rows stay
// (retired, no key) so saved shortcut indices remain stable.
bool removedAction(const QString &id) {
  return id == QStringLiteral("DocumentNext") || id == QStringLiteral("DocumentPrevious")
      // VidDeck 1.28.0: BGM, still capture and the return timer.
      || vtrpon::shortcutSettings::retiredIds().contains(id);
}

ExpectedOperation expectedOperation(const QString &id) {
  const QHash<QString, Op> aliases{
      {QStringLiteral("AddFile"), Op::AddFilesDialog},
      {QStringLiteral("TakeOnAir"), Op::TakeSelectedOnAir},
      {QStringLiteral("ToggleOnAirPlayback"), Op::ProgramTogglePlayback},
      {QStringLiteral("LoadEdit"), Op::EditLoadSelected},
      {QStringLiteral("CopyItemState"), Op::CopySelectedState},
      {QStringLiteral("PasteItemState"), Op::PasteSelectedState}
  };
  if (aliases.contains(id)) return {aliases.value(id), {}};
  const QHash<QString, ExpectedOperation> fixed{
      {QStringLiteral("SelectPreviousItem"), {Op::SelectRelativeItem, {-1}}},
      {QStringLiteral("SelectNextItem"), {Op::SelectRelativeItem, {1}}},
      {QStringLiteral("RemoveSelectedItem"), {Op::RemoveSelectedItem, {}}},
      {QStringLiteral("OpenSettings"), {Op::OpenSettings, {}}},
      {QStringLiteral("IncreaseItemVolume"), {Op::AdjustItemVolume, {10}}},
      {QStringLiteral("DecreaseItemVolume"), {Op::AdjustItemVolume, {-10}}},
      {QStringLiteral("IncreaseMasterVolume"), {Op::AdjustMasterVolume, {10}}},
      {QStringLiteral("DecreaseMasterVolume"), {Op::AdjustMasterVolume, {-10}}},
      {QStringLiteral("ToggleItemMute"), {Op::ToggleItemMute, {}}},
      {QStringLiteral("SelectNextItemTab"), {Op::SelectRelativeItem, {2}}},
      {QStringLiteral("SelectPreviousItemTab"), {Op::SelectRelativeItem, {-2}}},
      {QStringLiteral("EditStep5Back"), {Op::EditStepFrames, {-5}}},
      {QStringLiteral("EditStep5Forward"), {Op::EditStepFrames, {5}}}
  };
  if (fixed.contains(id)) return fixed.value(id);
  for (const auto &prefix : {QStringLiteral("SelectItem"), QStringLiteral("ActivatePlaylist")}) {
    if (id.startsWith(prefix)) {
      return {prefix == QStringLiteral("SelectItem") ? Op::SelectItemNumber : Op::ActivatePlaylist,
              {id.mid(prefix.size()).toInt()}};
    }
  }
  const QHash<QString, PlaylistBulkOperation> bulk{
      {QStringLiteral("PlaylistPlayOnce"), PlaylistBulkOperation::PlayOnce},
      {QStringLiteral("PlaylistRepeatAll"), PlaylistBulkOperation::RepeatAll},
      {QStringLiteral("PlaylistShuffle"), PlaylistBulkOperation::Shuffle},
      {QStringLiteral("PlaylistClear"), PlaylistBulkOperation::Clear},
      {QStringLiteral("PlaylistDelete"), PlaylistBulkOperation::DeletePlaylist},
      {QStringLiteral("PlaylistUndo"), PlaylistBulkOperation::Undo}
  };
  if (bulk.contains(id)) return {Op::PlaylistBulk, {QVariant::fromValue(bulk.value(id))}};
  const QHash<QString, PlaylistEndMode> endModes{
      {QStringLiteral("EditEndStop"), PlaylistEndMode::Stop},
      {QStringLiteral("EditEndPause"), PlaylistEndMode::Pause},
      {QStringLiteral("EditEndRepeat"), PlaylistEndMode::Repeat},
      {QStringLiteral("EditEndNext"), PlaylistEndMode::Next}
  };
  if (endModes.contains(id)) return {Op::EditEndMode, {QVariant::fromValue(endModes.value(id))}};
  const int value = QMetaEnum::fromType<Op>().keyToValue(id.toUtf8().constData());
  return {value < 0 ? Op::Count : static_cast<Op>(value), {}};
}

bool check(bool condition, const char *expression, int line) {
  if (!condition) std::fprintf(stderr, "shortcut regression line %d: %s\n", line, expression);
  return condition;
}
#define SHORTCUT_CHECK(expression) \
  do { if (!check((expression), #expression, __LINE__)) return false; } while (false)
}

bool runControllerShortcutsRegression() {
  namespace shortcuts = vtrpon::shortcutSettings;
  QSettings settings = vtrpon::makeControllerSettings();
  const bool hadBindings = settings.contains(shortcuts::key());
  const QVariant originalBindings = settings.value(shortcuts::key());
  const auto restore = qScopeGuard([&] {
    if (hadBindings) settings.setValue(shortcuts::key(), originalBindings);
    else settings.remove(shortcuts::key());
  });
  settings.remove(shortcuts::key());
  ControllerOperations operations;
  QWidget window;
  auto *layout = new QVBoxLayout(&window);
  auto *focusButton = new QPushButton(QStringLiteral("Keyboard target"), &window);
  auto *textInput = new QLineEdit(&window);
  layout->addWidget(focusButton);
  layout->addWidget(textInput);
  int widgetInvocations = 0;
  // Old adapter targets deliberately exist but cannot execute an operation.
  for (const auto *name : {"editPflButton", "editNominalEqButton",
                           "programItemEqButton", "programMasterEqButton"}) {
    auto *button = new QPushButton(&window);
    button->setObjectName(QString::fromLatin1(name));
    button->setEnabled(false);
    button->hide();
    QObject::connect(button, &QPushButton::clicked, &window, [&] { ++widgetInvocations; });
  }
  for (const auto &definition : shortcuts::definitions()) {
    for (const auto &prefix : {QStringLiteral("editMenu"), QStringLiteral("onAirMenu")}) {
      auto *action = new QAction(&window);
      action->setObjectName(prefix + definition.id);
      action->setEnabled(false);
      QObject::connect(action, &QAction::triggered, &window, [&] { ++widgetInvocations; });
    }
  }
  auto *settingsAction = new QAction(&window);
  settingsAction->setObjectName(QStringLiteral("settingsAction"));
  settingsAction->setEnabled(false);
  QObject::connect(settingsAction, &QAction::triggered, &window, [&] { ++widgetInvocations; });
  int handlerCalls = 0;
  QSet<Op> bound;
  for (const auto &definition : shortcuts::definitions()) {
    if (removedAction(definition.id)) continue;
    const auto expected = expectedOperation(definition.id);
    SHORTCUT_CHECK(expected.action != Op::Count);
    if (bound.contains(expected.action)) continue;
    bound.insert(expected.action);
    if (expected.action == Op::PlaylistBulk)
      operations.bind<PlaylistBulkOperation>(expected.action, &window, [&](PlaylistBulkOperation) { ++handlerCalls; });
    else if (expected.action == Op::EditEndMode)
      operations.bind<PlaylistEndMode>(expected.action, &window, [&](PlaylistEndMode) { ++handlerCalls; });
    else if (expected.action == Op::SelectItemNumber || expected.action == Op::ActivatePlaylist ||
             expected.action == Op::SelectRelativeItem || expected.action == Op::EditStepFrames)
      operations.bind<int>(expected.action, &window, [&](int) { ++handlerCalls; });
    else operations.bind<>(expected.action, &window, [&] { ++handlerCalls; });
  }
  operations.bind<>(Op::OpenSettings, &window, [&] { ++handlerCalls; });
  operations.bind<int>(Op::AdjustItemVolume, &window, [&](int) { ++handlerCalls; });
  operations.bind<int>(Op::AdjustMasterVolume, &window, [&](int) { ++handlerCalls; });
  if (!bound.contains(Op::SelectRelativeItem))
    operations.bind<int>(Op::SelectRelativeItem, &window, [&](int) { ++handlerCalls; });
  operations.bind<>(Op::RemoveSelectedItem, &window, [&] { ++handlerCalls; });
  operations.bind<>(Op::ToggleItemMute, &window, [&] { ++handlerCalls; });
  int notified = 0;
  Op lastAction = Op::Count;
  QVariantList lastArguments;
  QString lastSource;
  QObject::connect(&operations, &ControllerOperations::operationAboutToExecute, &window,
      [&](Op action, const QVariantList &arguments, const QString &source) {
        ++notified; lastAction = action; lastArguments = arguments; lastSource = source;
      });
  // Neither panel nor ViewMenuController is needed to translate keyboard input.
  ControllerShortcuts routes(&window, nullptr, nullptr, &operations, nullptr, nullptr, nullptr);
  const auto installed = window.findChildren<QShortcut *>();
  // + Settings; the two removed PDF / PowerPoint page actions and the
  // operations removed in 1.28.0 install nothing.
  int removedDefinitions = 0;
  for (const auto &definition : shortcuts::definitions())
    if (removedAction(definition.id)) ++removedDefinitions;
  SHORTCUT_CHECK(removedDefinitions == 12);
  SHORTCUT_CHECK(installed.size() == shortcuts::definitions().size() - removedDefinitions + 1);
  const auto findShortcut = [&](const QKeySequence &key) -> QShortcut * {
    QShortcut *found = nullptr;
    for (auto *shortcut : installed) {
      if (!shortcut->keys().contains(key)) continue;
      if (found) return nullptr;
      found = shortcut;
    }
    return found;
  };
  for (const auto &definition : shortcuts::definitions()) {
    if (definition.keys.isEmpty()) continue; // VidDeck: ToggleDsk (DSK retired) has no key
    auto *shortcut = findShortcut(definition.keys.first());
    SHORTCUT_CHECK(shortcut && shortcut->keys() == definition.keys);
    SHORTCUT_CHECK(!shortcut->autoRepeat() && shortcut->context() == Qt::WindowShortcut);
    const auto expected = expectedOperation(definition.id);
    const int before = handlerCalls;
    SHORTCUT_CHECK(QMetaObject::invokeMethod(shortcut, "activated", Qt::DirectConnection));
    SHORTCUT_CHECK(handlerCalls == before + 1 && notified == handlerCalls);
    SHORTCUT_CHECK(lastAction == expected.action && lastArguments == expected.arguments);
    SHORTCUT_CHECK(lastSource == QStringLiteral("Shortcut"));
  }
  const QKeySequence settingsKey(Qt::CTRL | Qt::ALT | Qt::Key_S);
  for (const auto &definition : shortcuts::definitions()) {
    if (removedAction(definition.id)) {
      SHORTCUT_CHECK(!routes.triggerAction(definition.id, "MIDI"));
      continue;
    }
    const auto expected = expectedOperation(definition.id);
    const int before = handlerCalls;
    SHORTCUT_CHECK(routes.triggerAction(definition.id, "MIDI"));
    SHORTCUT_CHECK(handlerCalls == before + 1 && notified == handlerCalls);
    SHORTCUT_CHECK(lastAction == expected.action && lastArguments == expected.arguments && lastSource == "MIDI");
  }
  SHORTCUT_CHECK(!routes.triggerAction(QStringLiteral("InvalidMidiAction"), "MIDI"));
  for (const auto &definition : shortcuts::fixedDefinitions()) {
    const auto expected = expectedOperation(definition.id);
    const int before = handlerCalls;
    SHORTCUT_CHECK(routes.triggerAction(definition.id, "MIDI"));
    SHORTCUT_CHECK(handlerCalls == before + 1 && notified == handlerCalls);
    SHORTCUT_CHECK(lastAction == expected.action && lastArguments == expected.arguments && lastSource == "MIDI");
  }
  auto *settingsShortcut = findShortcut(settingsKey);
  // VidDeck 1.36.7: the menu item shows the key but the QShortcut owns it.
  SHORTCUT_CHECK(settingsShortcut && settingsAction->shortcuts().isEmpty());
  SHORTCUT_CHECK(settingsAction->text() ==
                 QLatin1Char('\t') + settingsKey.toString(QKeySequence::NativeText));
  SHORTCUT_CHECK(QMetaObject::invokeMethod(settingsShortcut, "activated", Qt::DirectConnection));
  SHORTCUT_CHECK(lastAction == Op::OpenSettings && lastSource == QStringLiteral("Shortcut"));
  SHORTCUT_CHECK(widgetInvocations == 0 && notified == handlerCalls);

  bool ftbAllowed = false;
  operations.setGuard<>(Op::ToggleFtb, &window, [&] { return ftbAllowed; });
  auto *ftbShortcut = findShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
  SHORTCUT_CHECK(ftbShortcut);
  const int beforeBlocked = handlerCalls;
  SHORTCUT_CHECK(QMetaObject::invokeMethod(ftbShortcut, "activated", Qt::DirectConnection));
  SHORTCUT_CHECK(handlerCalls == beforeBlocked && notified == beforeBlocked);
  ftbAllowed = true;
  SHORTCUT_CHECK(QMetaObject::invokeMethod(ftbShortcut, "activated", Qt::DirectConnection));
  SHORTCUT_CHECK(handlerCalls == beforeBlocked + 1 && notified == handlerCalls);

  QJsonObject custom;
  custom.insert(QStringLiteral("TogglePfl"), QJsonArray{QStringLiteral("F6")});
  settings.setValue(shortcuts::key(), custom.toVariantMap());
  routes.reloadSavedSettings();
  SHORTCUT_CHECK(!findShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)));
  SHORTCUT_CHECK(!findShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_P)));
  auto *customCapture = findShortcut(QKeySequence(Qt::Key_F6));
  SHORTCUT_CHECK(customCapture);
  SHORTCUT_CHECK(QMetaObject::invokeMethod(customCapture, "activated", Qt::DirectConnection));
  SHORTCUT_CHECK(lastAction == Op::TogglePfl && lastSource == QStringLiteral("Shortcut"));
  SHORTCUT_CHECK(findShortcut(settingsKey) == settingsShortcut);

  window.show();
  window.activateWindow();
  textInput->setFocus();
  QApplication::processEvents();
  SHORTCUT_CHECK(QApplication::focusWidget() == textInput);
  for (auto *shortcut : installed) SHORTCUT_CHECK(!shortcut->isEnabled());
  const int beforeText = handlerCalls;
  QKeyEvent textVolume(QEvent::KeyPress, Qt::Key_Up, Qt::ControlModifier);
  QApplication::sendEvent(textInput, &textVolume);
  SHORTCUT_CHECK(handlerCalls == beforeText);
  focusButton->setFocus();
  QApplication::processEvents();
  for (auto *shortcut : installed) SHORTCUT_CHECK(shortcut->isEnabled());
  for (const auto modifiers : {Qt::ControlModifier, Qt::ShiftModifier}) {
    QKeyEvent volume(QEvent::KeyPress, Qt::Key_Up, modifiers);
    QApplication::sendEvent(focusButton, &volume);
    SHORTCUT_CHECK(lastAction == (modifiers == Qt::ControlModifier ? Op::AdjustItemVolume : Op::AdjustMasterVolume));
    SHORTCUT_CHECK(lastArguments == QVariantList{10} && lastSource == QStringLiteral("Shortcut"));
    QWheelEvent wheel(QPointF(1, 1), QPointF(1, 1), QPoint(), QPoint(0, -120),
                      Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
    // VidDeck 1.35.6: the mouse wheel no longer changes the volume.
    const int beforeWheel = handlerCalls;
    QApplication::sendEvent(focusButton, &wheel);
    SHORTCUT_CHECK(handlerCalls == beforeWheel && lastArguments == QVariantList{10});
  }
  SHORTCUT_CHECK(handlerCalls == beforeText + 2 && notified == handlerCalls && widgetInvocations == 0);

  // VidDeck 1.36.7: Esc takes the programme off air while the menu bar has
  // focus. The ON AIR > OFF AIR item used to hold Esc too; with the menu bar
  // focused both matched, Qt called the key ambiguous and ran neither.
  auto *menuBar = new QMenuBar(&window);
  layout->setMenuBar(menuBar);
  auto *onAirMenu = menuBar->addMenu(QStringLiteral("ON AIR"));
  auto *offAirItem = window.findChild<QAction *>(QStringLiteral("onAirMenuOffAir"));
  SHORTCUT_CHECK(offAirItem && offAirItem->shortcuts().isEmpty());
  offAirItem->setText(QStringLiteral("OFF AIR"));  // a language change sets the text again
  SHORTCUT_CHECK(offAirItem->text() == QStringLiteral("OFF AIR\tEsc"));
  SHORTCUT_CHECK(vtrpon::menuActionPlainText(offAirItem) == QStringLiteral("OFF AIR"));
  offAirItem->setEnabled(true);
  onAirMenu->addAction(offAirItem);
  menuBar->show();
  menuBar->setFocus();
  QApplication::processEvents();
  SHORTCUT_CHECK(QApplication::focusWidget() == menuBar);
  const int beforeEsc = handlerCalls;
  SHORTCUT_CHECK(qt_sendShortcutOverrideEvent(menuBar, 0, Qt::Key_Escape, Qt::NoModifier,
                                              QString(), false, 1));
  SHORTCUT_CHECK(handlerCalls == beforeEsc + 1 && lastAction == Op::OffAir);
  SHORTCUT_CHECK(lastSource == QStringLiteral("Shortcut") && widgetInvocations == 0);
  return true;
}
