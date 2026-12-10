#pragma once

#include <QWidget>

#include "controller_settings.h"

namespace vtrpon {

// VidDeck 1.36.5: the Controller window can be fullscreen. F11 switches it
// for now; Settings > Appearance makes it start fullscreen every time.
inline bool savedControllerFullscreen() {
  const QSettings settings = makeControllerSettings();
  return settings.value(QStringLiteral("appearance/controllerFullscreen"), false).toBool();
}

inline void saveControllerFullscreen(bool fullscreen) {
  QSettings settings = makeControllerSettings();
  settings.setValue(QStringLiteral("appearance/controllerFullscreen"), fullscreen);
  settings.sync();
}

inline void setControllerFullscreen(QWidget *window, bool fullscreen) {
  if (!window || window->isFullScreen() == fullscreen) return;
  if (fullscreen) window->showFullScreen();
  else window->showMaximized();
}

} // namespace vtrpon
