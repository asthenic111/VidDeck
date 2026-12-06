#include "../controller_settings.h"
#include "controller_skin.h"

#include "../controller_scaling.h"

#include <QApplication>
#include <QFile>
#include <QDebug>
#include <QIODevice>
#include <QPalette>
#include <QSettings>
#include <QWidget>

#include <algorithm>
#include <optional>

namespace {

const QList<vtrpon::ControllerSkinDefinition> &skinDefinitions() {
  // VidDeck 1.29.0: the upstream skins (Studio Hardware, Material Dark,
  // Classic) were removed; VidDeck Flat is the only skin.
  static const QList<vtrpon::ControllerSkinDefinition> definitions = {
      {QStringLiteral("viddeck-flat"), QStringLiteral("VidDeck Flat"),
       {QStringLiteral(
           ":/vtrpon/apps/desktop/skins/viddeck-flat/controller.qss")},
       vtrpon::ControllerSkinPalette::VidDeckFlat},
  };
  return definitions;
}

std::optional<QPalette> &systemPaletteStorage() {
  static std::optional<QPalette> palette;
  return palette;
}

QPalette skinPaletteFor(const QApplication &application,
                        vtrpon::ControllerSkinPalette skinPalette) {
  std::optional<QPalette> &systemPalette = systemPaletteStorage();
  if (!systemPalette) {
    systemPalette = application.palette();
  }

  QPalette palette = *systemPalette;
  if (skinPalette == vtrpon::ControllerSkinPalette::VidDeckFlat) {
    const auto set = [&palette](QPalette::ColorRole role, const char *color) {
      palette.setColor(role, QColor(QString::fromLatin1(color)));
    };
    set(QPalette::Window, "#121417");
    set(QPalette::WindowText, "#E3E2E8");
    set(QPalette::Base, "#1C1F24");
    set(QPalette::AlternateBase, "#252930");
    set(QPalette::ToolTipBase, "#2C3038");
    set(QPalette::ToolTipText, "#E3E2E8");
    set(QPalette::Text, "#E3E2E8");
    set(QPalette::Button, "#2C3038");
    set(QPalette::ButtonText, "#E3E2E8");
    set(QPalette::BrightText, "#FFFFFF");
    // Flat: bevel roles collapse onto the surface tones.
    set(QPalette::Light, "#2C3038");
    set(QPalette::Midlight, "#2C3038");
    set(QPalette::Mid, "#1C1F24");  // panel outlines vanish into the surface
    set(QPalette::Dark, "#121417");
    set(QPalette::Shadow, "#121417");
    set(QPalette::Highlight, "#14857A");
    set(QPalette::HighlightedText, "#FFFFFF");
    set(QPalette::Link, "#2BD1BE");
    set(QPalette::LinkVisited, "#7FE3D6");
    set(QPalette::PlaceholderText, "#8E9099");
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QStringLiteral("#73757E")));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(QStringLiteral("#73757E")));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QStringLiteral("#73757E")));
    palette.setColor(QPalette::Disabled, QPalette::Button, QColor(QStringLiteral("#202328")));
    palette.setColor(QPalette::Disabled, QPalette::Base, QColor(QStringLiteral("#16191D")));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#30343C")));
  } else if (skinPalette ==
             vtrpon::ControllerSkinPalette::VtrPonClasic) {
    palette.setColor(QPalette::Window, QColor(QStringLiteral("#292828")));
    palette.setColor(QPalette::WindowText,
                     QColor(QStringLiteral("#FFFFFF")));
    palette.setColor(QPalette::Base, QColor(QStringLiteral("#2E2E2E")));
    palette.setColor(QPalette::AlternateBase,
                     QColor(QStringLiteral("#383838")));
    palette.setColor(QPalette::ToolTipBase,
                     QColor(QStringLiteral("#444444")));
    palette.setColor(QPalette::ToolTipText,
                     QColor(QStringLiteral("#FFFFFF")));
    palette.setColor(QPalette::Text, QColor(QStringLiteral("#FFFFFF")));
    palette.setColor(QPalette::Button, QColor(QStringLiteral("#D9D9D9")));
    palette.setColor(QPalette::ButtonText,
                     QColor(QStringLiteral("#141414")));
    palette.setColor(QPalette::BrightText,
                     QColor(QStringLiteral("#FFFFFF")));
    palette.setColor(QPalette::Light, QColor(QStringLiteral("#A6A6A6")));
    palette.setColor(QPalette::Midlight,
                     QColor(QStringLiteral("#4F4F4F")));
    palette.setColor(QPalette::Mid, QColor(QStringLiteral("#555555")));
    palette.setColor(QPalette::Dark, QColor(QStringLiteral("#181818")));
    palette.setColor(QPalette::Shadow, QColor(QStringLiteral("#000000")));
    palette.setColor(QPalette::Highlight,
                     QColor(QStringLiteral("#2964A3")));
    palette.setColor(QPalette::HighlightedText,
                     QColor(QStringLiteral("#FFFFFF")));
    palette.setColor(QPalette::Link, QColor(QStringLiteral("#66CD66")));
    palette.setColor(QPalette::LinkVisited,
                     QColor(QStringLiteral("#D2724B")));
    palette.setColor(QPalette::PlaceholderText,
                     QColor(QStringLiteral("#BBBBBB")));

    palette.setColor(QPalette::Disabled, QPalette::WindowText,
                     QColor(QStringLiteral("#8A8A8A")));
    palette.setColor(QPalette::Disabled, QPalette::Text,
                     QColor(QStringLiteral("#8A8A8A")));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                     QColor(QStringLiteral("#B0B0B0")));
    palette.setColor(QPalette::Disabled, QPalette::Button,
                     QColor(QStringLiteral("#555555")));
    palette.setColor(QPalette::Disabled, QPalette::Base,
                     QColor(QStringLiteral("#2E2E2E")));
    palette.setColor(QPalette::Disabled, QPalette::Highlight,
                     QColor(QStringLiteral("#444444")));
  }
  return palette;
}

QString &currentSkinKeyStorage() {
  static QString key = QStringLiteral("viddeck-flat");
  return key;
}

QSettings controllerSettings() {
  return vtrpon::makeControllerSettings();
}

constexpr auto kControllerSkinSetting = "appearance/controllerSkin";

} // namespace

namespace vtrpon {

QPalette controllerSkinPalette(const QApplication &application,
                               ControllerSkinPalette skinPalette) {
  return skinPaletteFor(application, skinPalette);
}

const QList<ControllerSkinDefinition> &availableControllerSkins() {
  return skinDefinitions();
}

const ControllerSkinDefinition *controllerSkinDefinition(QStringView key) {
  const auto &definitions = skinDefinitions();
  const auto found =
      std::find_if(definitions.cbegin(), definitions.cend(),
                   [key](const ControllerSkinDefinition &definition) {
                     return QStringView(definition.key) == key;
                   });
  return found == definitions.cend() ? nullptr : &*found;
}

QString defaultControllerSkinKey() {
  return skinDefinitions().constFirst().key;
}

QString configuredControllerSkinKey() {
  // VidDeck always starts with its flat skin; a key saved by an older
  // version or by VTR-PON (hardware, material-dark, vtr-pon-clasic) is ignored.
  return defaultControllerSkinKey();
}

QString currentControllerSkinKey() { return currentSkinKeyStorage(); }

bool applyControllerSkin(QApplication &application, QStringView key,
                         QString *errorMessage) {
  const ControllerSkinDefinition *definition = controllerSkinDefinition(key);
  if (!definition) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("Unknown Controller skin: %1").arg(key.toString());
    }
    return false;
  }

  QString combinedStyleSheet;
  for (const QString &styleSheetResource : definition->styleSheetResources) {
    QFile styleSheetFile(styleSheetResource);
    const bool opened = styleSheetFile.open(QIODevice::ReadOnly | QIODevice::Text);
    qInfo().noquote() << "READ_SOURCE skin" << styleSheetResource
                      << "opened=" << opened;
    if (!opened) {
      if (errorMessage) {
        *errorMessage =
            QStringLiteral("Could not load Controller skin: %1 (%2)")
                .arg(definition->key, styleSheetResource);
      }
      return false;
    }
    if (!combinedStyleSheet.isEmpty()) {
      combinedStyleSheet.append(QLatin1Char('\n'));
    }
    combinedStyleSheet.append(QString::fromUtf8(styleSheetFile.readAll()));
  }

  currentSkinKeyStorage() = definition->key;
  application.setProperty("controllerSkinKey", definition->key);
  application.setPalette(controllerSkinPalette(application, definition->palette));
  application.setProperty("controllerUnscaledStyleSheet", combinedStyleSheet);
  application.setStyleSheet(
      vtrpon::scaledStyleSheet(combinedStyleSheet));

  for (QWidget *widget : QApplication::allWidgets()) {
    widget->update();
  }
  if (errorMessage) {
    errorMessage->clear();
  }
  return true;
}

bool saveControllerSkinPreference(QStringView key, QString *errorMessage) {
  if (!controllerSkinDefinition(key)) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("Unknown Controller skin: %1").arg(key.toString());
    }
    return false;
  }

  QSettings settings = controllerSettings();
  settings.setValue(QString::fromLatin1(kControllerSkinSetting),
                    key.toString());
  settings.sync();
  if (settings.status() != QSettings::NoError) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("Could not save the Controller skin setting.");
    }
    return false;
  }
  if (errorMessage) {
    errorMessage->clear();
  }
  return true;
}

} // namespace vtrpon
