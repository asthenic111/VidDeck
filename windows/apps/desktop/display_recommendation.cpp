#include "display_recommendation.h"

#include "controller_scaling.h"
#include "language_text.h"
#include "settings_style.h"
#include "skins/controller_skin.h"

#include <QApplication>
#include <QDebug>
#include <QMessageBox>
#include <QScreen>
#include <QWidget>

#include <cmath>

namespace vtrpon {

ControllerDisplayInfo controllerDisplayInfo(const QScreen *screen) {
  ControllerDisplayInfo info;
  if (!screen) return info;
  const qreal ratio = screen->devicePixelRatio();
  info.physicalSize = QSize(qRound(screen->geometry().width() * ratio),
                            qRound(screen->geometry().height() * ratio));
  info.scalePercent = qRound(ratio * 100.0);
  // VidDeck 1.23.0: any resolution and display scale is fine as long as the
  // Controller fits without being shrunk (e.g. 2560x1440 at 125 % or
  // 3840x2160 at 150 % and 200 %). Warn only when it has to be shrunk.
  info.recommended = controllerScaleForGeometry(
      screen->geometry().size(), screen->availableGeometry().size()) >= 0.999;
  return info;
}

bool showControllerDisplayRecommendation(QWidget *controller) {
  const QScreen *screen = controller && controller->screen() ? controller->screen()
                                                              : QGuiApplication::primaryScreen();
  const ControllerDisplayInfo info = controllerDisplayInfo(screen);
  qInfo().noquote() << "CONTROLLER_DISPLAY" << info.physicalSize.width() << "x"
                    << info.physicalSize.height() << "scale=" << info.scalePercent
                    << "recommended=" << info.recommended;
  if (info.recommended) return false;
  QMessageBox message(QMessageBox::Warning, uiText("display.recommend.title"),
                      uiText("display.recommend.text")
                          .arg(info.physicalSize.width())
                          .arg(info.physicalSize.height())
                          .arg(info.scalePercent),
                      QMessageBox::Ok, controller);
  message.setObjectName(QStringLiteral("displayRecommendationDialog"));
  message.setInformativeText(uiText("display.recommend.detail"));
  message.setPalette(controllerSkinPalette(*qApp, ControllerSkinPalette::VtrPonClasic));
  message.setStyleSheet(settingsStyleSheet(message.objectName()));
  message.exec();
  return true;
}

}  // namespace vtrpon
