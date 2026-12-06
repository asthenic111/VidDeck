#pragma once

#include <algorithm>

// VidDeck sync: copies the media a replicated project needs from the PC that
// has it into the receiving PC's sync folder, over the media TCP channel.
//
// Safety rules (ON AIR comes first)
//  - A PC sends only files referenced by its own current project.
//  - A PC writes only below its sync folder: <root>/.incoming/*.part first,
//    then size + SHA-256 are checked and the file is moved into place.
//  - Nothing is sent or received while that PC is ON AIR, unless "transfer
//    during ON AIR" is enabled, and then only at the low rate.
//  - A file that is on air is never replaced.
//  - The rate is limited and free disk space is checked first.

#include "sync_link.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <memory>

namespace vtrpon::sync {

struct MediaTransferSettings {
  qint64 rateBytesPerSecond = 20LL * 1024 * 1024;
  bool allowDuringOnAir = false;
  qint64 onAirRateBytesPerSecond = 2LL * 1024 * 1024;
  qint64 freeSpaceMarginBytes = 1024LL * 1024 * 1024;
};

class SyncMediaTransfer final : public QObject {
  Q_OBJECT
public:
  struct Callbacks {
    std::function<QString()> syncRoot;
    // Local paths of every file the current project refers to.
    std::function<QStringList()> projectMediaPaths;
    std::function<bool()> onAir;
    std::function<bool(const QString &localPath)> pathOnAir;
  };

  SyncMediaTransfer(SyncLink *link, Callbacks callbacks, QObject *parent = nullptr);
  ~SyncMediaTransfer() override;

  void setRole(Role role) { role_ = role; }
  void setSettings(const MediaTransferSettings &settings) { settings_ = settings; }
  // Look for referenced files that are missing below the sync folder.
  void refresh();
  void stop();

  int pendingFiles() const { return int(queue_.size()) + (receiving_ ? 1 : 0); }
  qint64 pendingBytes() const { return pendingBytes_; }
  QString currentFile() const { return receiving_ ? receiving_->localPath : QString(); }
  // 0..100 for the file being received, -1 when none.
  int currentPercent() const {
    return receiving_ && receiving_->size > 0
               ? int(std::clamp<qint64>(receiving_->received * 100 / receiving_->size, 0, 100))
               : -1;
  }
  bool paused() const { return paused_; }

signals:
  void progressChanged();
  void fileReady(const QString &localPath);
  void transferError(const QString &localPath, const QString &detail);

private:
  struct Incoming {
    QString canonical;
    QString localPath;
    QString partPath;
    qint64 size = -1;
    qint64 received = 0;
    std::unique_ptr<QFile> file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
  };
  struct Outgoing {
    QString canonical;
    std::unique_ptr<QFile> file;
    qint64 size = 0;
    qint64 sent = 0;
    QCryptographicHash hash{QCryptographicHash::Sha256};
  };

  void channelChanged();
  void message(const QJsonObject &message, const QByteArray &payload);
  void requestNext();
  void startIncoming(const QJsonObject &message);
  void receiveChunk(const QJsonObject &message, const QByteArray &payload);
  void finishIncoming(const QJsonObject &message);
  void failIncoming(const QString &detail, bool retryLater);
  void serveRequest(const QJsonObject &message);
  void pump();
  qint64 currentRate() const;
  bool allowedNow() const;

  SyncLink *link_;
  Callbacks callbacks_;
  Role role_ = Role::Primary;
  MediaTransferSettings settings_;
  QPointer<SecureChannel> channel_;
  QStringList queue_;            // canonical paths to fetch
  QSet<QString> queued_;
  std::unique_ptr<Incoming> receiving_;
  std::unique_ptr<Outgoing> sending_;
  qint64 pendingBytes_ = 0;
  bool paused_ = false;
  QTimer pumpTimer_;
  QTimer retryTimer_;
  bool peerHold_ = false;       // the receiving PC went ON AIR
  bool holdSent_ = false;
  qint64 tokens_ = 0;
  qint64 lastPumpMs_ = 0;
};

}  // namespace vtrpon::sync
