#pragma once

// VidDeck sync transport.
//  - TCP control channel: handshake, operations, project snapshots, handover.
//  - TCP media channel (port + 1): file transfer only, so a large transfer
//    never delays a TAKE or the handover.
//  - UDP (same port number): heartbeat + playout state every 100 ms; the
//    peer is lost after `lossMs` without a valid heartbeat.
//    VidDeck 1.18: the heartbeat is sent, received and timed on its own
//    thread. A busy Controller (window switched to the background, a dialog,
//    a long layout) no longer stops it, which made the secondary take over.
//    A Controller that is really frozen for `stallLossMs` still counts as lost.
// The primary listens, the secondary connects. Only the configured peer
// address is accepted. Every packet is encrypted with a per-session key.

#include "sync_crypto.h"
#include "sync_wire.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <functional>
#include <memory>

class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;

namespace vtrpon::sync {

struct LinkSettings {
  Role role = Role::Primary;
  QString peerHost;          // IPv4/IPv6 literal or host name
  quint16 port = 47810;      // UDP + TCP control; TCP media uses port + 1
  QByteArray pskKey;         // derivePskKey(passphrase)
  int lossMs = 500;
  int heartbeatMs = 100;
  int stallLossMs = 3000;  // peer's Controller frozen this long = lost
};

class HeartbeatPump;

qint64 monotonicMs();

// One authenticated TCP connection (control or media).
class SecureChannel final : public QObject {
  Q_OBJECT
public:
  enum class Purpose { Control, Media };
  SecureChannel(QTcpSocket *socket, bool client, Purpose purpose, Role self,
                const QByteArray &pskKey, QObject *parent = nullptr);
  ~SecureChannel() override;

  bool established() const { return established_; }
  QByteArray sessionKey() const { return sessionKey_; }
  // Control messages are JSON; media frames carry JSON + binary payload.
  bool send(const QJsonObject &message, const QByteArray &payload = {});
  qint64 bytesToWrite() const;
  void close(const QString &reason);

signals:
  void establishedChanged();
  void message(const QJsonObject &message, const QByteArray &payload);
  void closed(const QString &reason);
  void bytesWritten();

private:
  void readFrames();
  void handleFrame(const QByteArray &frame);
  bool writeFrame(const QByteArray &packet);

  QPointer<QTcpSocket> socket_;
  bool client_;
  Purpose purpose_;
  Role self_;
  QByteArray pskKey_;
  Cipher handshake_;
  Cipher session_;
  QByteArray sessionKey_;
  QByteArray buffer_;
  QByteArray clientNonce_;
  bool established_ = false;
  bool authSent_ = false;
  bool closing_ = false;
  QTimer *handshakeTimeout_ = nullptr;
};

class SyncLink final : public QObject {
  Q_OBJECT
public:
  explicit SyncLink(QObject *parent = nullptr);
  ~SyncLink() override;

  // Restarts the link with new settings. Returns false (and stops) when the
  // settings are unusable; `error` explains why.
  bool start(const LinkSettings &settings, QString *error = nullptr);
  void stop();
  bool running() const { return running_; }
  bool connected() const;  // control session up and heartbeats fresh
  const LinkSettings &settings() const { return settings_; }

  // Filled by the coordinator; sent in every heartbeat.
  void setHeartbeatProvider(std::function<QJsonObject()> provider) {
    heartbeatProvider_ = std::move(provider);
  }
  bool sendControl(const QJsonObject &message);
  SecureChannel *mediaChannel() const { return media_; }

  // Peer clock -> local monotonic ms (best estimate from the lowest RTT).
  qint64 peerToLocalMs(qint64 peerMs) const;
  qint64 roundTripMs() const;
  qint64 lastHeartbeatAgeMs() const;
  // Tests: stop sending heartbeats (a frozen PC or a pulled cable) while
  // the TCP connection stays open.
  void setHeartbeatPausedForTest(bool paused);

signals:
  void peerConnected();
  void peerLost(const QString &reason);
  void controlMessage(const QJsonObject &message);
  void heartbeat(const QJsonObject &payload, qint64 peerSentMs);
  void mediaChannelChanged();
  void statusChanged(const QString &detail);

private:
  void acceptPending(QTcpServer *server, SecureChannel::Purpose purpose);
  void connectToPeer();
  void attach(QTcpSocket *socket, bool client, SecureChannel::Purpose purpose);
  void controlEstablished();
  void dropSession(const QString &reason);
  void pushHeartbeatPayload();
  bool peerAddressAllowed(const QHostAddress &address) const;
  void resolvePeer();

  LinkSettings settings_;
  bool running_ = false;
  QList<QHostAddress> peerAddresses_;
  QTcpServer *controlServer_ = nullptr;
  QTcpServer *mediaServer_ = nullptr;
  QPointer<SecureChannel> control_;
  QPointer<SecureChannel> media_;
  QTimer *heartbeatTimer_ = nullptr;   // refreshes the payload the pump sends
  QTimer *reconnectTimer_ = nullptr;
  QThread pumpThread_;
  HeartbeatPump *pump_ = nullptr;      // lives on pumpThread_
  bool sessionUp_ = false;
  quint64 sessionGeneration_ = 0;
  qint64 lastPayloadPushMs_ = 0;
  std::function<QJsonObject()> heartbeatProvider_;
};

}  // namespace vtrpon::sync
