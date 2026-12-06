#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include "product_identity.h"

namespace vtrpon {

// %APPDATA%\VidDeck (VidDeck-Dev for a development build).
inline QString defaultControllerConfigDirectory() {
  return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

// VidDeck 1.29.0: settings are always in user.ini of the folder above (the
// portable mode and the first-start import of VTR-PON3 settings were removed).
inline QString resolveControllerSettingsFile(const QString &directory) {
  return directory.isEmpty() ? QString()
                            : QDir(directory).absoluteFilePath(QStringLiteral("user.ini"));
}

inline void initializeControllerSettingsLocation() {
  QCoreApplication::instance()->setProperty("vtrpon.settingsFile",
      resolveControllerSettingsFile(defaultControllerConfigDirectory()));
}

inline QString controllerSettingsFilePath() {
  if (auto *app = QCoreApplication::instance()) {
    const QVariant configured = app->property("vtrpon.settingsFile");
    if (configured.isValid()) return configured.toString();
  }
  // Existing tests explicitly select an isolated INI scope with setPath().
  // The desktop entry point always freezes its explicit path above instead.
  if (QSettings::defaultFormat() == QSettings::IniFormat) {
    return QSettings(QSettings::IniFormat, QSettings::UserScope,
                     currentProductStorageName(),
                     QStringLiteral("VTR-PON Controller")).fileName();
  }
  return resolveControllerSettingsFile(defaultControllerConfigDirectory());
}

inline QSettings makeControllerSettings() {
  // An explicit INI file has no registry or organization/system fallback.
  return QSettings(controllerSettingsFilePath(), QSettings::IniFormat);
}

} // namespace vtrpon
