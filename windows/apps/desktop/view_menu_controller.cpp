#include "settings_style.h"
#include "view_menu_controller.h"
#include "controller_operations.h"

#include "language_text.h"
#include "controller_scaling.h"
#include "controller_settings.h"
#include "video_output_settings.h"
#include "multi_output_settings.h"
#include "screen_display_name.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMenuBar>
#include <QScreen>
#include <QSignalBlocker>
#include <QWidget>
#include <QWindow>
#include <QDir>

#include <windows.h>

namespace {

QScreen *screenForWindow(QWidget *window) {
  if (!window) {
    return nullptr;
  }
  if (QWindow *windowHandle = window->windowHandle()) {
    if (QScreen *screen = windowHandle->screen()) {
      return screen;
    }
  }
  return window->screen();
}

void placeWindow(QWidget *window, QScreen *screen, const QRect &geometry) {
  if (!window || !screen) {
    return;
  }

  window->winId();
  if (QWindow *windowHandle = window->windowHandle()) {
    windowHandle->setScreen(screen);
    windowHandle->setGeometry(geometry);
  }
  window->setGeometry(geometry);
}

bool isWindowAlwaysOnTop(QWidget *window) {
  if (!window) {
    return false;
  }
  const auto nativeWindow = reinterpret_cast<HWND>(window->winId());
  if (!IsWindow(nativeWindow)) {
    return false;
  }
  return (GetWindowLongPtrW(nativeWindow, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

bool setWindowAlwaysOnTop(QWidget *window, bool enabled) {
  if (!window) {
    return false;
  }
  const auto nativeWindow = reinterpret_cast<HWND>(window->winId());
  if (!IsWindow(nativeWindow)) {
    return false;
  }
  return SetWindowPos(nativeWindow, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0,
                      0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                          SWP_NOOWNERZORDER) != FALSE;
}

} // namespace

namespace vtrpon {

ViewMenuController::ViewMenuController(QMenuBar *menuBar,
                                       QWidget *programWindow,
                                       QWidget *controllerWindow,
                                       QObject *parent)
    : QObject(parent), programWindow_(programWindow),
      controllerWindow_(controllerWindow),
      displayTargetActionGroup_(new QActionGroup(this)) {
  displayTargetActionGroup_->setExclusive(true);

  if (!menuBar) {
    return;
  }

  viewMenu_ = menuBar->addMenu(QString());
  viewMenu_->setObjectName(QStringLiteral("viewMenu"));

  programWindowMenu_ = viewMenu_->addMenu(QString());
  programWindowMenu_->setObjectName(QStringLiteral("programWindowMenu"));
  programAlwaysOnTopAction_ = programWindowMenu_->addAction(QString());
  programAlwaysOnTopAction_->setObjectName(
      QStringLiteral("programAlwaysOnTopAction"));
  programAlwaysOnTopAction_->setCheckable(true);
  programMinimizeAction_ = programWindowMenu_->addAction(QString());
  programMinimizeAction_->setObjectName(
      QStringLiteral("programMinimizeAction"));
  programSeparator_ = programWindowMenu_->addSeparator();
  displayTargetMenu_ = programWindowMenu_->addMenu(QString());
  displayTargetMenu_->setObjectName(QStringLiteral("displayTargetMenu"));
  // VidDeck 1.29: the fullscreen aspect ratio of output 1 (also in
  // Settings > Video Output).
  scalingMenu_ = programWindowMenu_->addMenu(QString());
  scalingMenu_->setObjectName(QStringLiteral("programScalingMenu"));

  controllerWindowMenu_ = viewMenu_->addMenu(QString());
  controllerWindowMenu_->setObjectName(QStringLiteral("controllerWindowMenu"));
  controllerFullScreenAction_ = controllerWindowMenu_->addAction(QString());
  controllerFullScreenAction_->setObjectName(
      QStringLiteral("controllerFullScreenAction"));
  controllerFullScreenAction_->setCheckable(true);

  connect(programAlwaysOnTopAction_, &QAction::toggled, this,
          &ViewMenuController::setProgramAlwaysOnTop);
  connect(programMinimizeAction_, &QAction::triggered, this,
          &ViewMenuController::minimizeProgramWindow);
  connect(controllerFullScreenAction_, &QAction::toggled, this,
          &ViewMenuController::setControllerFullScreen);
  connect(programWindowMenu_, &QMenu::aboutToShow, this,
          &ViewMenuController::rebuildFullscreenMenu);
  connect(programWindowMenu_, &QMenu::aboutToShow, this,
          &ViewMenuController::syncActionStates);
  connect(scalingMenu_, &QMenu::aboutToShow, this,
          &ViewMenuController::rebuildScalingMenu);
  connect(controllerWindowMenu_, &QMenu::aboutToShow, this,
          &ViewMenuController::syncActionStates);
  connect(displayTargetMenu_, &QMenu::aboutToShow, this,
          &ViewMenuController::rebuildDisplayTargetMenu);

  if (auto *application =
          qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
    connect(application, &QGuiApplication::screenAdded, this,
            [this](QScreen *) { rebuildDisplayTargetMenu(); syncActionStates(); });
    connect(application, &QGuiApplication::screenRemoved, this,
            [this](QScreen *) { rebuildDisplayTargetMenu(); syncActionStates(); });
  }

  if (programWindow_) {
    programWindow_->installEventFilter(this);
  }
  if (controllerWindow_) {
    controllerWindow_->installEventFilter(this);
  }
  for (QWidget *window : {programWindow_.data(), controllerWindow_.data()}) {
    if (!window) continue;
    window->winId();
    connect(window->windowHandle(), &QWindow::screenChanged, this,
            [this](QScreen *) { syncActionStates(); });
  }

  // VidDeck 1.30.0: output 1 display "None" — only the Controller is shown.
  outputOneListener_ = addExternalVideoOutputDisabledListener(
      [this](bool disabled) { setOutputOneDisabled(disabled); });
  setOutputOneDisabled(currentExternalVideoOutputDisabled());

  retranslate();
  rebuildDisplayTargetMenu();
  syncActionStates();
}

ViewMenuController::~ViewMenuController() {
  removeExternalVideoOutputDisabledListener(outputOneListener_);
}

void ViewMenuController::reloadSavedOutputOneDisabled() {
  setOutputOneDisabled(currentExternalVideoOutputDisabled());
}

void ViewMenuController::setOutputOneDisabled(bool disabled) {
  if (outputOneDisabled_ == disabled) return;
  const bool wasHidden = programWindowHidden();
  outputOneDisabled_ = disabled;
  qInfo() << "VIDEO OUTPUT output1 display=" << (disabled ? "none" : "screen");
  if (programWindowHidden() != wasHidden) applyProgramWindowHidden(programWindowHidden());
  rebuildDisplayTargetMenu();
  syncActionStates();
}

void ViewMenuController::selectProgramDisplay(QScreen *screen) {
  auto settings = makeControllerSettings();
  if (!saveExternalVideoOutputDisabled(settings, screen == nullptr)) {
    qWarning() << "Could not save the output 1 display.";
    return;
  }
  // The listener has shown the window again on its previous display.
  if (screen) showProgramWindowOnScreen(screen);
}

void ViewMenuController::bindOperations(ControllerOperations *operations) {
  using A = ControllerOperations::Action;
  operations->setGuard<>(A::NextOutputDisplay, this, [this] {
    if (refuseDisplayChange && refuseDisplayChange()) return false;
    return programWindow_ && !programWindowHidden() &&
           QGuiApplication::screens().size() > 1;
  });
  operations->bindMember(A::NextOutputDisplay, this, &ViewMenuController::cycleProgramDisplay);
}

QWidget *ViewMenuController::createSettingsWidget(QWidget *parent) {
  auto *widget = new QWidget(parent);
  widget->setObjectName(QStringLiteral("videoOutputControls"));
  auto *layout = new QVBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(scalePx(16));
  auto *programGroup = new QGroupBox(widget);
  // VidDeck 1.23.0: disabled by the Settings dialog for Audio Only projects.
  programGroup->setObjectName(QStringLiteral("videoOutputProgramGroup"));
  auto *programLayout = new QVBoxLayout(programGroup);
  programLayout->setSpacing(scalePx(10));
  auto *topmost = new QCheckBox(programGroup);
  topmost->setObjectName(QStringLiteral("videoOutputAlwaysOnTopCheckBox"));
  auto *minimize = new QPushButton(programGroup);
  minimize->setObjectName(QStringLiteral("videoOutputMinimizeButton"));
  auto *displayLabel = new QLabel(programGroup);
  setSettingsRole(displayLabel, "fieldLabel");
  auto *displays = new QComboBox(programGroup);
  displays->setObjectName(QStringLiteral("videoOutputDisplayComboBox"));
  displayLabel->setBuddy(displays);
  programLayout->addWidget(topmost);
  programLayout->addWidget(minimize, 0, Qt::AlignLeft);
  programLayout->addWidget(displayLabel);
  programLayout->addWidget(displays);
  auto *resolutionLabel = new QLabel(programGroup);
  setSettingsRole(resolutionLabel, "fieldLabel");
  auto *resolution = new QComboBox(programGroup);
  resolution->setObjectName(QStringLiteral("videoOutputResolutionComboBox"));
  resolution->addItem(QStringLiteral("1080p (1920 x 1080)"), false);
  resolution->addItem(QStringLiteral("4K (3840 x 2160)"), true);
  resolutionLabel->setBuddy(resolution);
  auto *resolutionNote = new QLabel(programGroup);
  setSettingsRole(resolutionNote, "description");
  resolutionNote->setObjectName(QStringLiteral("videoOutputResolutionNote"));
  resolutionNote->setWordWrap(true);
  auto *resolutionStatus = new QLabel(programGroup);
  setSettingsRole(resolutionStatus, "status");
  resolutionStatus->setObjectName(QStringLiteral("videoOutputResolutionStatus"));
  resolutionStatus->setWordWrap(true);
  programLayout->addWidget(resolutionLabel);
  programLayout->addWidget(resolution);
  programLayout->addWidget(resolutionNote);
  programLayout->addWidget(resolutionStatus);
  const bool active4k = initializeProgramOutputResolution();
  const auto saveFailed = std::make_shared<bool>(false);
  const auto refreshResolution = [resolution, resolutionStatus, active4k, saveFailed] {
    const auto settings = makeControllerSettings();
    const bool saved4k = load4kProgramOutput(settings);
    const QSignalBlocker blocker(resolution);
    resolution->setCurrentIndex(saved4k ? 1 : 0);
    const QString active = resolution->itemText(active4k ? 1 : 0);
    resolutionStatus->setText(*saveFailed
        ? uiText("settings.video_output.resolution_save_failed")
        : uiText(saved4k == active4k
            ? "settings.video_output.resolution_current"
            : "settings.video_output.resolution_pending").arg(active));
  };
  connect(resolution, &QComboBox::currentIndexChanged, widget,
          [resolution, refreshResolution, saveFailed] {
    auto settings = makeControllerSettings();
    *saveFailed = !save4kProgramOutput(settings, resolution->currentData().toBool());
    refreshResolution();
  });
  // Fullscreen aspect ratio on non-16:9 displays; applied without restart.
  auto *scalingLabel = new QLabel(programGroup);
  setSettingsRole(scalingLabel, "fieldLabel");
  auto *scaling = new QComboBox(programGroup);
  scaling->setObjectName(QStringLiteral("videoOutputFullscreenScalingComboBox"));
  scaling->addItem(QString(), static_cast<int>(ProgramFullscreenScaling::Stretch));
  scaling->addItem(QString(), static_cast<int>(ProgramFullscreenScaling::Fit));
  scalingLabel->setBuddy(scaling);
  auto *scalingNote = new QLabel(programGroup);
  setSettingsRole(scalingNote, "description");
  scalingNote->setObjectName(QStringLiteral("videoOutputFullscreenScalingNote"));
  scalingNote->setWordWrap(true);
  auto *scalingStatus = new QLabel(programGroup);
  setSettingsRole(scalingStatus, "error");
  scalingStatus->setObjectName(QStringLiteral("videoOutputFullscreenScalingStatus"));
  scalingStatus->setWordWrap(true);
  scalingStatus->hide();
  programLayout->addWidget(scalingLabel);
  programLayout->addWidget(scaling);
  programLayout->addWidget(scalingNote);
  programLayout->addWidget(scalingStatus);
  const auto refreshScaling = [scaling] {
    const QSignalBlocker blocker(scaling);
    scaling->setCurrentIndex(
        currentProgramFullscreenScaling() == ProgramFullscreenScaling::Fit ? 1 : 0);
  };
  connect(scaling, &QComboBox::currentIndexChanged, widget,
          [scaling, scalingStatus, refreshScaling] {
    auto settings = makeControllerSettings();
    const bool saved = saveProgramFullscreenScaling(settings,
        static_cast<ProgramFullscreenScaling>(scaling->currentData().toInt()));
    scalingStatus->setText(saved ? QString()
        : uiText("settings.video_output.scaling_save_failed"));
    scalingStatus->setVisible(!saved);
    refreshScaling();
  });
  layout->addWidget(programGroup);
  auto *controllerGroup = new QGroupBox(widget);
  auto *controllerLayout = new QVBoxLayout(controllerGroup);
  auto *fullscreen = new QCheckBox(controllerGroup);
  fullscreen->setObjectName(QStringLiteral("videoOutputControllerFullScreenCheckBox"));
  controllerLayout->addWidget(fullscreen);
  layout->addWidget(controllerGroup);
  const auto translate = [this, programGroup, controllerGroup, topmost,
                          minimize, displayLabel, displays, fullscreen,
                          resolutionLabel, resolution, resolutionNote, refreshResolution,
                          scalingLabel, scaling, scalingNote, refreshScaling] {
    programGroup->setTitle(programWindowMenu_->title());
    controllerGroup->setTitle(controllerWindowMenu_->title());
    topmost->setText(programAlwaysOnTopAction_->text());
    minimize->setText(programMinimizeAction_->text());
    displayLabel->setText(displayTargetMenu_->title());
    displays->setAccessibleName(displayLabel->text());
    fullscreen->setText(controllerFullScreenAction_->text());
    resolutionLabel->setText(uiText("settings.video_output.maximum_resolution"));
    resolution->setAccessibleName(resolutionLabel->text());
    resolutionNote->setText(uiText("settings.video_output.resolution_note"));
    refreshResolution();
    scalingLabel->setText(uiText("settings.video_output.scaling"));
    scaling->setItemText(0, uiText("settings.video_output.scaling_stretch"));
    scaling->setItemText(1, uiText("settings.video_output.scaling_fit"));
    scaling->setAccessibleName(scalingLabel->text());
    scalingNote->setText(uiText("settings.video_output.scaling_note"));
    refreshScaling();
  };
  for (auto *action : {programWindowMenu_->menuAction(), controllerWindowMenu_->menuAction(),
                      programAlwaysOnTopAction_.data(), programMinimizeAction_.data(),
                      displayTargetMenu_->menuAction(), controllerFullScreenAction_.data()})
    connect(action, &QAction::changed, widget, translate);
  translate();
  // Read actual window state, including changes made outside this page.
  const auto screens = std::make_shared<QList<QPointer<QScreen>>>();
  const auto refresh = [this, topmost, fullscreen, displays, screens, refreshResolution,
                        refreshScaling] {
    refreshResolution();
    refreshScaling();
    const QSignalBlocker topmostBlocker(topmost);
    const QSignalBlocker fullscreenBlocker(fullscreen);
    topmost->setChecked(isWindowAlwaysOnTop(programWindow_));
    topmost->setEnabled(canUseProgramAlwaysOnTop());
    fullscreen->setChecked(controllerWindow_ && controllerWindow_->isFullScreen());
    const auto available = QGuiApplication::screens();
    // VidDeck 1.30.0: item 0 is "None" (only the Controller is shown).
    const QString noneText = uiText("settings.video_output.display_none");
    bool changed = screens->size() != available.size() || displays->itemText(0) != noneText;
    for (int i = 0; !changed && i < available.size(); ++i)
      changed = screens->at(i) != available.at(i) || displays->itemText(i + 1) != screenDisplayLabel(available.at(i));
    if (changed) {
      const QSignalBlocker blocker(displays);
      displays->clear();
      screens->clear();
      displays->addItem(noneText);
      for (auto *screen : available) {
        screens->append(QPointer<QScreen>(screen));
        displays->addItem(screenDisplayLabel(screen));
      }
    }
    const QSignalBlocker blocker(displays);
    displays->setCurrentIndex(outputOneDisabled_
        ? 0 : available.indexOf(screenForWindow(programWindow_)) + 1);
  };
  connect(topmost, &QCheckBox::toggled, this, [this, refresh](bool enabled) {
    setProgramAlwaysOnTop(enabled);
    syncActionStates();
    refresh();
  });
  connect(minimize, &QPushButton::clicked, this, &ViewMenuController::minimizeProgramWindow);
  connect(fullscreen, &QCheckBox::toggled, this, [this, refresh](bool enabled) {
    setControllerFullScreen(enabled);
    syncActionStates();
    refresh();
  });
  connect(displays, &QComboBox::activated, this, [this, screens, refresh](int index) {
    if (index == 0) selectProgramDisplay(nullptr);
    else if (index > 0 && index <= screens->size() && screens->at(index - 1))
      selectProgramDisplay(screens->at(index - 1));
    refresh();
  });
  auto *timer = new QTimer(widget);
  timer->setInterval(250);
  connect(timer, &QTimer::timeout, widget, [widget, refresh] {
    if (widget->isVisible()) refresh();
  });
  timer->start();
  refresh();
  return widget;
}

void ViewMenuController::retranslate() {
  if (!viewMenu_) {
    return;
  }
  viewMenu_->setTitle(uiText("menu.view"));
  programWindowMenu_->setTitle(uiText("menu.view.fullscreen"));
  programAlwaysOnTopAction_->setText(
      uiText("menu.view.fullscreen.always_on_top"));
  programMinimizeAction_->setText(uiText("menu.view.fullscreen.minimize"));
  displayTargetMenu_->setTitle(
      uiText("menu.view.fullscreen.display_target_window"));
  scalingMenu_->setTitle(uiText("settings.video_output.scaling"));
  if (outputOneMenu_)
    outputOneMenu_->setTitle(uiText("multi_output.output_title").arg(1));
  controllerWindowMenu_->setTitle(uiText("menu.view.controller"));
  controllerFullScreenAction_->setText(
      uiText("menu.view.controller.fullscreen"));
}

bool ViewMenuController::eventFilter(QObject *watched, QEvent *event) {
  if ((watched == programWindow_ || watched == controllerWindow_) &&
      event->type() == QEvent::WindowStateChange) {
    syncActionStates();
  }
  return QObject::eventFilter(watched, event);
}

void ViewMenuController::rebuildDisplayTargetMenu() {
  if (!displayTargetMenu_) {
    return;
  }

  displayTargetMenu_->clear();
  const QList<QScreen *> screens = QGuiApplication::screens();
  displayTargetMenu_->setEnabled(!screens.isEmpty());
  QScreen *currentScreen = outputOneDisabled_ ? nullptr : screenForWindow(programWindow_);
  // VidDeck 1.30.0: "None" — no fullscreen ON AIR window.
  QAction *none = displayTargetMenu_->addAction(uiText("settings.video_output.display_none"));
  none->setObjectName(QStringLiteral("displayTargetNoneAction"));
  none->setCheckable(true);
  none->setChecked(outputOneDisabled_);
  displayTargetActionGroup_->addAction(none);
  connect(none, &QAction::triggered, this, [this] { selectProgramDisplay(nullptr); });
  for (QScreen *screen : screens) {
    QAction *action = displayTargetMenu_->addAction(screenDisplayLabel(screen));
    action->setObjectName(QStringLiteral("displayTargetAction"));
    action->setCheckable(true);
    action->setChecked(screen == currentScreen);
    displayTargetActionGroup_->addAction(action);
    const QPointer<QScreen> guardedScreen(screen);
    connect(action, &QAction::triggered, this, [this, guardedScreen] {
      if (guardedScreen) {
        selectProgramDisplay(guardedScreen);
      }
    });
  }
}

void ViewMenuController::syncActionStates() {
  if (!canUseProgramAlwaysOnTop() && isWindowAlwaysOnTop(programWindow_)) {
    if (setWindowAlwaysOnTop(programWindow_, false)) restoreControllerAccess();
  }
  if (programAlwaysOnTopAction_) {
    const QSignalBlocker blocker(programAlwaysOnTopAction_);
    programAlwaysOnTopAction_->setChecked(isWindowAlwaysOnTop(programWindow_));
    programAlwaysOnTopAction_->setEnabled(canUseProgramAlwaysOnTop());
  }
  if (controllerFullScreenAction_) {
    const QSignalBlocker blocker(controllerFullScreenAction_);
    controllerFullScreenAction_->setChecked(controllerWindow_ &&
                                            controllerWindow_->isFullScreen());
  }
}

bool ViewMenuController::canUseProgramAlwaysOnTop() const {
  return QGuiApplication::screens().size() > 1 && programWindow_ &&
         !programWindowHidden() && controllerWindow_ && screenForWindow(programWindow_) &&
         screenForWindow(controllerWindow_) &&
         screenForWindow(programWindow_) != screenForWindow(controllerWindow_);
}

void ViewMenuController::restoreControllerAccess() {
  if (!controllerWindow_ || !controllerWindow_->isVisible()) return;
  controllerWindow_->raise();
  QWidget *target = QApplication::activeModalWidget();
  if (!target) target = controllerWindow_;
  target->raise();
  target->activateWindow();
}

void ViewMenuController::setProgramAlwaysOnTop(bool enabled) {
  enabled = enabled && canUseProgramAlwaysOnTop();
  if (setWindowAlwaysOnTop(programWindow_, enabled)) {
    syncActionStates();
    return;
  }
  qWarning() << "Could not change the ON AIR window always-on-top state.";
  syncActionStates();
}

void ViewMenuController::minimizeProgramWindow() {
  if (programWindow_ && !programWindowHidden()) {
    programWindow_->showMinimized();
  }
}

void ViewMenuController::cycleProgramDisplay() {
  const auto screens = QGuiApplication::screens();
  if (!programWindow_ || programWindowHidden() || screens.size() < 2) {
    return;
  }
  const auto current = screens.indexOf(screenForWindow(programWindow_));
  showProgramWindowOnScreen(screens.at((current + 1) % screens.size()));
}

void ViewMenuController::showProgramWindowOnScreen(QScreen *screen) {
  if (!programWindow_ || !screen || programWindowHidden()) {
    return;
  }
  // Clear topmost before moving onto the operator's display.
  if (screen == screenForWindow(controllerWindow_) &&
      !setWindowAlwaysOnTop(programWindow_, false)) {
    qWarning() << "Could not safely move the ON AIR window onto the Controller display.";
    return;
  }

  if (programWindow_->isMinimized()) {
    programWindow_->showNormal();
  }
  const QRect geometry = screen->geometry();
  placeWindow(programWindow_, screen, geometry);
  programWindow_->show();
  placeWindow(programWindow_, screen, geometry);
  programWindow_->raise();
  syncActionStates();
  if (screen == screenForWindow(controllerWindow_)) restoreControllerAccess();
}

void ViewMenuController::setExternalVideoSuppressed(bool suppressed) {
  if (externalVideoSuppressed_ == suppressed) return;
  const bool wasHidden = programWindowHidden();
  externalVideoSuppressed_ = suppressed;
  if (programWindowMenu_) programWindowMenu_->menuAction()->setEnabled(!suppressed);
  if (programWindowHidden() != wasHidden) applyProgramWindowHidden(programWindowHidden());
  syncActionStates();
}

void ViewMenuController::applyProgramWindowHidden(bool hidden) {
  if (hidden) {
    // The compositor keeps running (it also feeds the ON AIR monitor in the
    // Controller); only the fullscreen window leaves the screen.
    if (programWindow_) {
      // VidDeck 1.30.0: started with display "None", so never shown yet.
      programWindowWasVisible_ = programWindow_->isVisible()
          || programWindow_->property("viddeckShowWhenOutputEnabled").toBool();
      programWindow_->setProperty("viddeckShowWhenOutputEnabled", QVariant());
      programWindowWasMinimized_ = programWindow_->isMinimized();
      programWindowWasTopmost_ = isWindowAlwaysOnTop(programWindow_);
      if (programWindowWasTopmost_) setWindowAlwaysOnTop(programWindow_, false);
      programWindow_->hide();
    }
    return;
  }
  if (programWindow_ && programWindowWasVisible_) {
    if (programWindowWasMinimized_) programWindow_->showMinimized();
    else {
      programWindow_->show();
      programWindow_->raise();
      if (programWindowWasTopmost_) setProgramAlwaysOnTop(true);
      // Keep the operator in control of the Controller.
      if (screenForWindow(programWindow_) == screenForWindow(controllerWindow_))
        restoreControllerAccess();
    }
  }
  syncActionStates();
}

void ViewMenuController::setAuxOutputMenuHooks(AuxOutputMenuHooks hooks) {
  auxHooks_ = std::move(hooks);
}

void ViewMenuController::rebuildFullscreenMenu() {
  if (!programWindowMenu_ || !displayTargetMenu_ || !scalingMenu_) return;
  const bool multi = auxHooks_.active && auxHooks_.active();
  const QList<QAction *> outputOne{programAlwaysOnTopAction_.data(), programMinimizeAction_.data(),
                                   programSeparator_.data(), displayTargetMenu_->menuAction(),
                                   scalingMenu_->menuAction()};
  for (QAction *action : outputOne) {
    if (!action) continue;
    programWindowMenu_->removeAction(action);
    if (outputOneMenu_) outputOneMenu_->removeAction(action);
  }
  for (const QPointer<QMenu> &menu : std::as_const(auxOutputMenus_)) {
    if (!menu) continue;
    programWindowMenu_->removeAction(menu->menuAction());
    menu->deleteLater();
  }
  auxOutputMenus_.clear();
  if (outputOneMenu_) programWindowMenu_->removeAction(outputOneMenu_->menuAction());

  QMenu *outputOneTarget = programWindowMenu_;
  if (multi) {
    // Multi-output: each output has its own submenu.
    if (!outputOneMenu_) {
      outputOneMenu_ = new QMenu(programWindowMenu_);
      outputOneMenu_->setObjectName(QStringLiteral("fullscreenOutput1Menu"));
    }
    outputOneMenu_->setTitle(uiText("multi_output.output_title").arg(1));
    programWindowMenu_->addMenu(outputOneMenu_);
    outputOneTarget = outputOneMenu_;
  }
  for (QAction *action : outputOne)
    if (action) outputOneTarget->addAction(action);
  if (multi) {
    for (int deck = 0; deck < 2; ++deck) {
      QString title = uiText("multi_output.output_title").arg(deck + 2);
      const QString target = auxHooks_.target ? auxHooks_.target(deck) : QString();
      if (!target.isEmpty()) title += QStringLiteral(" (%1)").arg(target);
      auto *menu = programWindowMenu_->addMenu(title);
      menu->setObjectName(QStringLiteral("fullscreenOutput%1Menu").arg(deck + 2));
      fillAuxOutputMenu(menu, deck);
      auxOutputMenus_ << menu;
    }
  }
  rebuildScalingMenu();
}

void ViewMenuController::rebuildScalingMenu() {
  if (!scalingMenu_) return;
  scalingMenu_->clear();
  const bool fit = currentProgramFullscreenScaling() == ProgramFullscreenScaling::Fit;
  auto *group = new QActionGroup(scalingMenu_);
  for (const bool option : {false, true}) {
    QAction *action = scalingMenu_->addAction(uiText(option ? "settings.video_output.scaling_fit"
                                                            : "settings.video_output.scaling_stretch"));
    action->setObjectName(option ? QStringLiteral("programScalingFitAction")
                                 : QStringLiteral("programScalingStretchAction"));
    action->setCheckable(true);
    action->setChecked(option == fit);
    group->addAction(action);
    connect(action, &QAction::triggered, this, [option] {
      auto settings = makeControllerSettings();
      if (!saveProgramFullscreenScaling(settings, option ? ProgramFullscreenScaling::Fit
                                                         : ProgramFullscreenScaling::Stretch))
        qWarning() << "Could not save the fullscreen aspect ratio.";
    });
  }
}

void ViewMenuController::fillAuxOutputMenu(QMenu *menu, int deck) {
  const auto disabledItem = [menu](const QString &text) {
    menu->addAction(text)->setEnabled(false);
  };
  if (auxHooks_.enabled && !auxHooks_.enabled(deck)) {
    disabledItem(uiText("menu.view.fullscreen.output_off"));
    return;
  }
  if (!auxHooks_.monitor || !auxHooks_.monitor(deck)) {
    // NDI: no window on this computer.
    disabledItem(uiText("menu.view.fullscreen.not_display"));
    return;
  }
  QWidget *window = auxHooks_.window ? auxHooks_.window(deck) : nullptr;
  QScreen *controllerScreen = screenForWindow(controllerWindow_);
  QScreen *outputScreen = window && window->isVisible() ? screenForWindow(window) : nullptr;
  auto *topmost = menu->addAction(uiText("menu.view.fullscreen.always_on_top"));
  topmost->setCheckable(true);
  topmost->setChecked(isWindowAlwaysOnTop(window));
  topmost->setEnabled(window && outputScreen && outputScreen != controllerScreen);
  const QPointer<QWidget> guarded(window);
  connect(topmost, &QAction::toggled, this, [this, guarded](bool on) {
    if (guarded && !setWindowAlwaysOnTop(guarded, on))
      qWarning() << "Could not change the output window always-on-top state.";
    if (!on) restoreControllerAccess();
  });
  auto *minimize = menu->addAction(uiText("menu.view.fullscreen.minimize"));
  minimize->setEnabled(window && window->isVisible() && !window->isMinimized());
  connect(minimize, &QAction::triggered, this, [guarded] {
    if (guarded) guarded->showMinimized();
  });
  menu->addSeparator();
  auto *displays = menu->addMenu(uiText("menu.view.fullscreen.display_target_window"));
  const QString current = auxHooks_.screen ? auxHooks_.screen(deck) : QString();
  auto *displayGroup = new QActionGroup(displays);
  // VidDeck 1.30.0: "None" — no window for this output.
  QAction *none = displays->addAction(uiText("settings.video_output.display_none"));
  none->setCheckable(true);
  none->setChecked(current == auxScreenNone());
  displayGroup->addAction(none);
  connect(none, &QAction::triggered, this, [this, deck] {
    if (auxHooks_.setScreen) auxHooks_.setScreen(deck, auxScreenNone());
  });
  for (QScreen *screen : QGuiApplication::screens()) {
    const QString name = screen->name();
    QAction *action = displays->addAction(screenDisplayLabel(screen));
    action->setCheckable(true);
    action->setChecked(name == current);
    displayGroup->addAction(action);
    // Choosing a display also brings a minimized output back.
    connect(action, &QAction::triggered, this, [this, deck, name, guarded, controllerScreen, screen] {
      if (guarded && screen == controllerScreen && isWindowAlwaysOnTop(guarded))
        setWindowAlwaysOnTop(guarded, false);
      if (auxHooks_.setScreen) auxHooks_.setScreen(deck, name);
      if (screen == controllerScreen) restoreControllerAccess();
    });
  }
  auto *scaling = menu->addMenu(uiText("settings.video_output.scaling"));
  const bool fit = auxHooks_.fitAspect && auxHooks_.fitAspect(deck);
  auto *scalingGroup = new QActionGroup(scaling);
  for (const bool option : {false, true}) {
    QAction *action = scaling->addAction(uiText(option ? "settings.video_output.scaling_fit"
                                                       : "settings.video_output.scaling_stretch"));
    action->setCheckable(true);
    action->setChecked(option == fit);
    scalingGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, deck, option] {
      if (auxHooks_.setFitAspect) auxHooks_.setFitAspect(deck, option);
    });
  }
}

void ViewMenuController::setControllerFullScreen(bool enabled) {
  if (!controllerWindow_) {
    return;
  }
  if (enabled) {
    controllerWindow_->showFullScreen();
  } else {
    controllerWindow_->showNormal();
  }
}

} // namespace vtrpon
