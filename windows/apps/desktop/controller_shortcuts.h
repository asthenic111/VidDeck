#pragma once

#include <QAction>
#include <QString>

#include <memory>

class ControllerOperations;
class PlaylistPanel;
class ProgramPanel;
class QWidget;
namespace vtrpon {
class ViewMenuController;

// VidDeck 1.36.7: menu items show their key after a tab ("Off air\tEsc")
// but do not own it (see ControllerShortcuts). Use this for the item's own
// words, e.g. in a tooltip, a combo box or the log.
inline constexpr char kMenuKeyLabelProperty[] = "viddeckMenuKeyLabel";
inline QString menuActionPlainText(const QAction *action) {
  return action ? action->text().section(QLatin1Char('\t'), 0, 0) : QString();
}
}

class ControllerShortcuts final {
public:
  ControllerShortcuts(QWidget *controlWindow, PlaylistPanel *playlistPanel,
                      ProgramPanel *programPanel,
                      ControllerOperations *operations,
                      QAction *addFileAction, QAction *exitAction,
                      vtrpon::ViewMenuController *viewMenuController);
  ~ControllerShortcuts();
  void reloadSavedSettings();
  bool triggerAction(const QString &id, const char *source);

  ControllerShortcuts(const ControllerShortcuts &) = delete;
  ControllerShortcuts &operator=(const ControllerShortcuts &) = delete;

private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
