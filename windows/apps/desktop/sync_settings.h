#pragma once

// VidDeck primary/secondary redundancy settings (user.ini, group "sync").
// The feature does nothing unless `enabled` is set (user decision: off by
// default). The passphrase itself is never stored: only the derived key,
// encrypted for the current Windows user with DPAPI.

#include "sync_media_transfer.h"
#include "sync_wire.h"

#include <QByteArray>
#include <QString>

namespace vtrpon::sync {

struct SyncSettings {
  bool enabled = false;
  Role role = Role::Primary;
  QString peerHost;
  quint16 port = 47810;
  QString syncRoot;  // default: Documents/VidDeck Sync Media
  bool autoSwitcher = false;
  int primarySwitcherInput = 1;
  int secondarySwitcherInput = 2;
  bool transferDuringOnAir = false;
  int transferRateMBps = 20;

  bool operator==(const SyncSettings &) const = default;
};

QString defaultSyncRoot();
SyncSettings loadSyncSettings();
bool saveSyncSettings(const SyncSettings &settings);

// Key derived from the passphrase; empty when none is set.
QByteArray loadSyncKey();
// Derives (slow) and stores the key. An empty passphrase removes it.
bool saveSyncPassphrase(const QString &passphrase);

MediaTransferSettings mediaTransferSettings(const SyncSettings &settings);

}  // namespace vtrpon::sync
