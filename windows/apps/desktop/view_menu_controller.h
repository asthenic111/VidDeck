#pragma once

#include <QObject>
#include <QPointer>
#include <functional>
#include <memory>
#include <QStringList>

class QAction;
class QActionGroup;
class QMenu;
class QMenuBar;
class QScreen;
class QWidget;
class ControllerOperations;

namespace vtrpon {

// VidDeck 1.29: outputs 2 / 3 in View > Fullscreen (multi-output). deck is
// 0 for output 2 and 1 for output 3.
struct AuxOutputMenuHooks {
  std::function<bool()> active;               // MULTI with output 2 or 3 on
  std::function<bool(int)> enabled;
  std::function<QString(int)> target;         // e.g. "DISPLAY2", "NDI"
  std::function<bool(int)> monitor;           // shown on a display
  std::function<QString(int)> screen;
  std::function<void(int, const QString &)> setScreen;
  std::function<bool(int)> fitAspect;
  std::function<void(int, bool)> setFitAspect;
  std::function<QWidget *(int)> window;       // fullscreen window (Monitor)
};

class ViewMenuController final : public QObject {
  Q_OBJECT
public:
  ViewMenuController(QMenuBar *menuBar, QWidget *programWindow,
                     QWidget *controllerWindow, QObject *parent = nullptr);
  ~ViewMenuController() override;

  void retranslate();
  void cycleProgramDisplay();
  void bindOperations(ControllerOperations *operations);
  QWidget *createSettingsWidget(QWidget *parent);
  // VidDeck 1.23.0 (Audio Only projects): hides the ON AIR fullscreen window
  // and disables its menu. Nothing is saved; the previous state comes back
  // when the suppression ends.
  void setExternalVideoSuppressed(bool suppressed);
  bool externalVideoSuppressed() const { return externalVideoSuppressed_; }
  // VidDeck 1.30.0: output 1 display "None" (saved). Re-read after the
  // settings are reset or imported.
  void reloadSavedOutputOneDisabled();
  void setAuxOutputMenuHooks(AuxOutputMenuHooks hooks);
  // VidDeck 1.35.6: true refuses Next Output Display (Alt+W); it tells the
  // user why (set by the main window: ON AIR).
  std::function<bool()> refuseDisplayChange;

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void rebuildDisplayTargetMenu();
  void syncActionStates();
  bool canUseProgramAlwaysOnTop() const;
  void restoreControllerAccess();
  void setProgramAlwaysOnTop(bool enabled);
  void minimizeProgramWindow();
  void showProgramWindowOnScreen(QScreen *screen);
  void setControllerFullScreen(bool enabled);
  // VidDeck 1.30.0
  bool programWindowHidden() const { return externalVideoSuppressed_ || outputOneDisabled_; }
  void setOutputOneDisabled(bool disabled);
  void applyProgramWindowHidden(bool hidden);
  void selectProgramDisplay(QScreen *screen);  // nullptr = None
  // VidDeck 1.29: one submenu per output while multi-output runs.
  void rebuildFullscreenMenu();
  void rebuildScalingMenu();
  void fillAuxOutputMenu(QMenu *menu, int deck);

  QPointer<QWidget> programWindow_;
  QPointer<QWidget> controllerWindow_;
  QPointer<QMenu> viewMenu_;
  QPointer<QMenu> programWindowMenu_;
  QPointer<QMenu> displayTargetMenu_;
  QPointer<QMenu> controllerWindowMenu_;
  QPointer<QAction> programAlwaysOnTopAction_;
  QPointer<QAction> programMinimizeAction_;
  QPointer<QAction> controllerFullScreenAction_;
  QPointer<QMenu> scalingMenu_;                 // output 1 aspect ratio
  QPointer<QMenu> outputOneMenu_;               // multi-output: output 1
  QList<QPointer<QMenu>> auxOutputMenus_;       // multi-output: outputs 2 / 3
  QPointer<QAction> programSeparator_;
  AuxOutputMenuHooks auxHooks_;
  bool externalVideoSuppressed_ = false;
  bool outputOneDisabled_ = false;
  int outputOneListener_ = 0;
  bool programWindowWasVisible_ = false;
  bool programWindowWasMinimized_ = false;
  bool programWindowWasTopmost_ = false;
  QActionGroup *displayTargetActionGroup_ = nullptr;
};

} // namespace vtrpon
