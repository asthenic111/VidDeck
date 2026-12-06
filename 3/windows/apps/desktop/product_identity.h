#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace vtrpon {

inline constexpr auto kDistributionMarker = "viddeck-distribution.txt";

inline bool isDistributionDirectory(const QString &directory) {
  QFile marker(QDir(directory).filePath(QString::fromLatin1(kDistributionMarker)));
  return marker.open(QIODevice::ReadOnly) &&
         marker.readAll().trimmed() == QByteArrayLiteral("VidDeck");
}

inline QString productStorageName(const QString &directory) {
  return isDistributionDirectory(directory) ? QStringLiteral("VidDeck")
                                            : QStringLiteral("VidDeck-Dev");
}

inline QString currentProductStorageName() {
  return productStorageName(QCoreApplication::applicationDirPath());
}

inline void initializeProductIdentity() {
  QCoreApplication::setOrganizationName(QString());
  QCoreApplication::setApplicationName(currentProductStorageName());
}

inline QString productLocalDataDirectory() {
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

inline QString productCacheDirectory() {
  return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
}

} // namespace vtrpon
