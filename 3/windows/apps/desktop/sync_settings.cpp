#include "sync_settings.h"

#include "controller_settings.h"
#include "sync_crypto.h"

#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

#include <windows.h>
#include <dpapi.h>

namespace vtrpon::sync {
namespace {
const QString kGroup = QStringLiteral("sync/");

QByteArray protect(const QByteArray &plain) {
  DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()))};
  DATA_BLOB out{};
  if (!CryptProtectData(&in, L"VidDeck sync key", nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out))
    return {};
  QByteArray result(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
  LocalFree(out.pbData);
  return result;
}

QByteArray unprotect(const QByteArray &sealed) {
  DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE *>(const_cast<char *>(sealed.constData()))};
  DATA_BLOB out{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
    return {};
  QByteArray result(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return result;
}
}  // namespace

QString defaultSyncRoot() {
  return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) +
                         QStringLiteral("/VidDeck Sync Media"));
}

SyncSettings loadSyncSettings() {
  const QSettings store = vtrpon::makeControllerSettings();
  SyncSettings settings;
  settings.enabled = store.value(kGroup + QStringLiteral("enabled"), false).toBool();
  settings.role = store.value(kGroup + QStringLiteral("role")).toString() == QStringLiteral("secondary")
                      ? Role::Secondary
                      : Role::Primary;
  settings.peerHost = store.value(kGroup + QStringLiteral("peerHost")).toString().trimmed();
  const int port = store.value(kGroup + QStringLiteral("port"), 47810).toInt();
  settings.port = quint16(port >= 1024 && port <= 65530 ? port : 47810);
  settings.syncRoot = store.value(kGroup + QStringLiteral("syncRoot")).toString().trimmed();
  if (settings.syncRoot.isEmpty()) settings.syncRoot = defaultSyncRoot();
  settings.autoSwitcher = store.value(kGroup + QStringLiteral("autoSwitcher"), false).toBool();
  settings.primarySwitcherInput =
      std::clamp(store.value(kGroup + QStringLiteral("primaryInput"), 1).toInt(), 1, 64);
  settings.secondarySwitcherInput =
      std::clamp(store.value(kGroup + QStringLiteral("secondaryInput"), 2).toInt(), 1, 64);
  settings.transferDuringOnAir =
      store.value(kGroup + QStringLiteral("transferDuringOnAir"), false).toBool();
  settings.transferRateMBps =
      std::clamp(store.value(kGroup + QStringLiteral("transferRateMBps"), 20).toInt(), 1, 500);
  return settings;
}

bool saveSyncSettings(const SyncSettings &settings) {
  QSettings store = vtrpon::makeControllerSettings();
  store.setValue(kGroup + QStringLiteral("enabled"), settings.enabled);
  store.setValue(kGroup + QStringLiteral("role"), roleId(settings.role));
  store.setValue(kGroup + QStringLiteral("peerHost"), settings.peerHost.trimmed());
  store.setValue(kGroup + QStringLiteral("port"), int(settings.port));
  store.setValue(kGroup + QStringLiteral("syncRoot"),
                 settings.syncRoot == defaultSyncRoot() ? QString() : settings.syncRoot);
  store.setValue(kGroup + QStringLiteral("autoSwitcher"), settings.autoSwitcher);
  store.setValue(kGroup + QStringLiteral("primaryInput"), settings.primarySwitcherInput);
  store.setValue(kGroup + QStringLiteral("secondaryInput"), settings.secondarySwitcherInput);
  store.setValue(kGroup + QStringLiteral("transferDuringOnAir"), settings.transferDuringOnAir);
  store.setValue(kGroup + QStringLiteral("transferRateMBps"), settings.transferRateMBps);
  store.sync();
  return store.status() == QSettings::NoError;
}

QByteArray loadSyncKey() {
  const QSettings store = vtrpon::makeControllerSettings();
  const QByteArray sealed =
      QByteArray::fromBase64(store.value(kGroup + QStringLiteral("key")).toByteArray());
  const QByteArray key = sealed.isEmpty() ? QByteArray() : unprotect(sealed);
  return key.size() == kKeyBytes ? key : QByteArray();
}

bool saveSyncPassphrase(const QString &passphrase) {
  QSettings store = vtrpon::makeControllerSettings();
  if (passphrase.isEmpty()) {
    store.remove(kGroup + QStringLiteral("key"));
  } else {
    const QByteArray key = derivePskKey(passphrase);
    const QByteArray sealed = key.isEmpty() ? QByteArray() : protect(key);
    if (sealed.isEmpty()) return false;
    store.setValue(kGroup + QStringLiteral("key"), sealed.toBase64());
  }
  store.sync();
  return store.status() == QSettings::NoError;
}

MediaTransferSettings mediaTransferSettings(const SyncSettings &settings) {
  MediaTransferSettings transfer;
  transfer.rateBytesPerSecond = qint64(settings.transferRateMBps) * 1024 * 1024;
  transfer.allowDuringOnAir = settings.transferDuringOnAir;
  return transfer;
}

}  // namespace vtrpon::sync
