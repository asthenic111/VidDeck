#pragma once

// VidDeck 1.18: the Controller is laid out for 1920x1080 at 100 % display
// scale. When the desktop (after the Windows display scale) is too small the
// UI is shrunk to fit; at startup the operator is told which Windows display
// setting is recommended. 1.23.0: only when it is actually shrunk.

#include <QSize>
#include <QString>

class QScreen;
class QWidget;

namespace vtrpon {

struct ControllerDisplayInfo {
  QSize physicalSize;   // desktop resolution in device pixels
  int scalePercent = 100;
  bool recommended = true;
};

ControllerDisplayInfo controllerDisplayInfo(const QScreen *screen);
// Shows the recommendation (modal) when the Controller had to be shrunk to
// fit its screen. Returns true when it was shown.
bool showControllerDisplayRecommendation(QWidget *controller);

}  // namespace vtrpon
