#pragma once

#include <QList>
#include <QPalette>
#include <QString>
#include <QStringList>
#include <QStringView>

class QApplication;

namespace vtrpon {

// VidDeck 1.29.0: VidDeck Flat is the only Controller skin. VtrPonClasic is
// the palette of the Settings dialog and a few message boxes.
enum class ControllerSkinPalette {
  System,
  VtrPonClasic,
  VidDeckFlat,
};

struct ControllerSkinDefinition {
  QString key;
  QString displayName;
  QStringList styleSheetResources;
  ControllerSkinPalette palette = ControllerSkinPalette::System;
};

const QList<ControllerSkinDefinition> &availableControllerSkins();
const ControllerSkinDefinition *controllerSkinDefinition(QStringView key);
QString defaultControllerSkinKey();
QString configuredControllerSkinKey();
QString currentControllerSkinKey();

// Reuse a skin's palette in a local window without changing the Controller.
QPalette controllerSkinPalette(const QApplication &application,
                               ControllerSkinPalette skinPalette);

bool applyControllerSkin(QApplication &application, QStringView key,
                         QString *errorMessage = nullptr);
bool saveControllerSkinPreference(QStringView key,
                                  QString *errorMessage = nullptr);

} // namespace vtrpon
