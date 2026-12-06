#include "sync_link.h"

#include <QDebug>
#include <QCryptographicHash>
#include <QHostInfo>
#include <QMessageAuthenticationCode>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <QMutex>
#include <QMutexLocker>

#include <algorithm>
#include <atomic>

namespace vtrpon::sync {
namespace {
constexpr int kMaxFrameBytes = 16 * 1024 * 1024;
constexpr int kHandshakeTimeoutMs = 3000;
constexpr int kReconnectMs = 1000;
constexpr int kLossCheckMs = 50;
constexpr int kRttSamples = 32;

// UDP: the primary receives on `port`, the secondary on `port + 2`, so both
// roles can also run on one PC (127.0.0.1) for testing.
quint16 udpPortFor(Role role, quint16 port) {
  return role == Role::Primary ? port : quint16(port + 2);
}

QByteArray packPlain(const QJsonObject &message, const QByteArray &payload) {
  const QByteArray json = QJsonDocument(message).toJson(QJsonDocument::Compact);
  QByteArray plain(4, Qt::Uninitialized);
  qToBigEndian(quint32(json.size()), plain.data());
  return plain + json + payload;
}

bool unpackPlain(const QByteArray &plain, QJsonObject *message, QByteArray *payload) {
  if (plain.size() < 4) return false;
  const quint32 jsonBytes = qFromBigEndian<quint32>(plain.constData());
  if (jsonBytes > quint32(plain.size() - 4)) return false;
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(plain.mid(4, int(jsonBytes)), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
  *message = document.object();
  *payload = plain.mid(4 + int(jsonBytes));
  return true;
}

QString purposeId(SecureChannel::Purpose purpose) {
  return purpose == SecureChannel::Purpose::Control ? QStringLiteral("control")
                                                    : QStringLiteral("media");
}

Channel channelFor(SecureChannel::Purpose purpose) {
  return purpose == SecureChannel::Purpose::Control ? Channel::Control : Channel::Media;
}
}  // namespace

qint64 monotonicMs() {
  static QElapsedTimer timer = [] {
    QElapsedTimer started;
    started.start();
    return started;
  }();
  return timer.elapsed() + 1;  // never 0 (0 means "none" in heartbeats)
}

// --------------------------------------------------------------------------
SecureChannel::SecureChannel(QTcpSocket *socket, bool client, Purpose purpose, Role self,
                             const QByteArray &pskKey, QObject *parent)
    : QObject(parent), socket_(socket), client_(client), purpose_(purpose), self_(self),
      pskKey_(pskKey) {
  socket->setParent(this);
  socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
  socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
  handshake_.setKey(pskKey);
  connect(socket, &QTcpSocket::readyRead, this, &SecureChannel::readFrames);
  connect(socket, &QTcpSocket::disconnected, this,
          [this] { close(QStringLiteral("disconnected")); });
  connect(socket, &QTcpSocket::errorOccurred, this,
          [this](QAbstractSocket::SocketError) { close(socket_ ? socket_->errorString() : QString()); });
  connect(socket, &QTcpSocket::bytesWritten, this, &SecureChannel::bytesWritten);
  handshakeTimeout_ = new QTimer(this);
  handshakeTimeout_->setSingleShot(true);
  connect(handshakeTimeout_, &QTimer::timeout, this,
          [this] { close(QStringLiteral("handshake timeout")); });
  handshakeTimeout_->start(kHandshakeTimeoutMs);
  const auto sendHello = [this] {
    clientNonce_ = randomBytes(kNonceBytes);
    const QJsonObject hello{{QStringLiteral("type"), QStringLiteral("hello")},
                            {QStringLiteral("role"), roleId(self_)},
                            {QStringLiteral("purpose"), purposeId(purpose_)},
                            {QStringLiteral("nonce"), QString::fromLatin1(clientNonce_.toBase64())}};
    writeFrame(handshake_.seal(Channel::Handshake, packPlain(hello, {})));
  };
  if (client_) {
    if (socket->state() == QAbstractSocket::ConnectedState)
      sendHello();
    else
      connect(socket, &QTcpSocket::connected, this, sendHello);
  }
}

SecureChannel::~SecureChannel() {
  sessionKey_.fill('\0');
  pskKey_.fill('\0');
}

qint64 SecureChannel::bytesToWrite() const { return socket_ ? socket_->bytesToWrite() : 0; }

void SecureChannel::close(const QString &reason) {
  if (closing_) return;
  closing_ = true;
  if (!established_ && reason != QStringLiteral("stopped"))
    qWarning().noquote() << "SYNC connection refused:" << reason;
  established_ = false;
  if (socket_) {
    socket_->disconnect(this);
    socket_->abort();
  }
  emit closed(reason);
  deleteLater();
}

bool SecureChannel::writeFrame(const QByteArray &packet) {
  if (!socket_ || packet.isEmpty() || packet.size() > kMaxFrameBytes) return false;
  QByteArray frame(4, Qt::Uninitialized);
  qToBigEndian(quint32(packet.size()), frame.data());
  frame += packet;
  return socket_->write(frame) == frame.size();
}

bool SecureChannel::send(const QJsonObject &message, const QByteArray &payload) {
  if (!established_) return false;
  return writeFrame(session_.seal(channelFor(purpose_), packPlain(message, payload)));
}

void SecureChannel::readFrames() {
  if (!socket_) return;
  buffer_ += socket_->readAll();
  while (!closing_ && buffer_.size() >= 4) {
    const quint32 size = qFromBigEndian<quint32>(buffer_.constData());
    if (size == 0 || size > quint32(kMaxFrameBytes)) {
      close(QStringLiteral("invalid frame"));
      return;
    }
    if (quint32(buffer_.size() - 4) < size) return;
    const QByteArray frame = buffer_.mid(4, int(size));
    buffer_.remove(0, int(size) + 4);
    handleFrame(frame);
  }
}

void SecureChannel::handleFrame(const QByteArray &frame) {
  QJsonObject received;
  QByteArray payload;
  if (!established_ && !sessionKey_.isEmpty()) {
    // Waiting for the session "auth" message.
    const auto plain = session_.open(channelFor(purpose_), frame);
    if (!plain || !unpackPlain(*plain, &received, &payload) ||
        received.value(QStringLiteral("type")).toString() != QStringLiteral("auth")) {
      close(QStringLiteral("authentication failed"));
      return;
    }
    if (!client_ && !authSent_) {
      authSent_ = true;
      writeFrame(session_.seal(channelFor(purpose_),
                               packPlain({{QStringLiteral("type"), QStringLiteral("auth")}}, {})));
    }
    established_ = true;
    handshakeTimeout_->stop();
    emit establishedChanged();
    return;
  }
  if (!established_) {
    const auto plain = handshake_.open(Channel::Handshake, frame);
    if (!plain || !unpackPlain(*plain, &received, &payload)) {
      close(QStringLiteral("wrong passphrase or not a VidDeck peer"));
      return;
    }
    const QString type = received.value(QStringLiteral("type")).toString();
    const QString peerRole = received.value(QStringLiteral("role")).toString();
    const QByteArray nonce =
        QByteArray::fromBase64(received.value(QStringLiteral("nonce")).toString().toLatin1());
    if (peerRole != roleId(otherRole(self_)) || nonce.size() != kNonceBytes) {
      close(QStringLiteral("peer has the same role or a bad handshake"));
      return;
    }
    if (!client_ && type == QStringLiteral("hello") &&
        received.value(QStringLiteral("purpose")).toString() == purposeId(purpose_)) {
      const QByteArray serverNonce = randomBytes(kNonceBytes);
      const QJsonObject welcome{{QStringLiteral("type"), QStringLiteral("welcome")},
                                {QStringLiteral("role"), roleId(self_)},
                                {QStringLiteral("nonce"),
                                 QString::fromLatin1(serverNonce.toBase64())}};
      writeFrame(handshake_.seal(Channel::Handshake, packPlain(welcome, {})));
      sessionKey_ = deriveSessionKey(pskKey_, nonce, serverNonce);
    } else if (client_ && type == QStringLiteral("welcome") && !clientNonce_.isEmpty()) {
      sessionKey_ = deriveSessionKey(pskKey_, clientNonce_, nonce);
      if (session_.setKey(sessionKey_)) {
        authSent_ = true;
        writeFrame(session_.seal(channelFor(purpose_),
                                 packPlain({{QStringLiteral("type"), QStringLiteral("auth")}}, {})));
      }
      return;
    } else {
      close(QStringLiteral("unexpected handshake message"));
      return;
    }
    if (sessionKey_.isEmpty() || !session_.setKey(sessionKey_)) close(QStringLiteral("key error"));
    return;
  }
  const auto plain = session_.open(channelFor(purpose_), frame);
  if (!plain || !unpackPlain(*plain, &received, &payload)) {
    close(QStringLiteral("corrupt or replayed frame"));
    return;
  }
  emit message(received, payload);
}

// --------------------------------------------------------------------------
// VidDeck 1.18: the UDP heartbeat on its own thread. Everything in this
// class runs on that thread except the members marked "any thread".
class HeartbeatPump final : public QObject {
public:
  struct Session {
    QByteArray key;
    quint16 peerPort = 0;
    int intervalMs = 100;
    int lossMs = 500;
    int stallLossMs = 3000;
  };
  // Called on the pump thread; SyncLink posts them to its own thread.
  std::function<void(quint64 generation, const QJsonObject &payload, qint64 peerStateMs)> onHeartbeat;
  std::function<void(quint64 generation, const QString &reason)> onLost;

  bool open(quint16 bindPort, QString *error) {
    close();
    udp_ = new QUdpSocket(this);
    if (!udp_->bind(QHostAddress::Any, bindPort)) {
      if (error)
        *error = QStringLiteral("UDP port %1 is in use: %2").arg(bindPort).arg(udp_->errorString());
      close();
      return false;
    }
    connect(udp_, &QUdpSocket::readyRead, this, [this] { readDatagrams(); });
    sendTimer_ = new QTimer(this);
    sendTimer_->setTimerType(Qt::PreciseTimer);
    connect(sendTimer_, &QTimer::timeout, this, [this] { send(); });
    lossTimer_ = new QTimer(this);
    lossTimer_->setTimerType(Qt::PreciseTimer);
    lossTimer_->setInterval(kLossCheckMs);
    connect(lossTimer_, &QTimer::timeout, this, [this] { checkLoss(); });
    return true;
  }

  void close() {
    endSession();
    delete sendTimer_;
    delete lossTimer_;
    delete udp_;
    sendTimer_ = lossTimer_ = nullptr;
    udp_ = nullptr;
  }

  void startSession(quint64 generation, const Session &session) {
    generation_ = generation;
    session_ = session;
    cipher_.setKey(session.key);
    cipher_.resetReplay();
    active_ = true;
    lastHeartbeatMs_.store(monotonicMs());
    lastPeerSentMs_ = lastPeerReceivedMs_ = 0;
    rttSamples_.clear();
    bestRttMs_.store(-1);
    if (sendTimer_) sendTimer_->start(session.intervalMs);
    if (lossTimer_) lossTimer_->start();
    send();
  }

  void endSession() {
    active_ = false;
    if (sendTimer_) sendTimer_->stop();
    if (lossTimer_) lossTimer_->stop();
    cipher_.clear();
    rttSamples_.clear();
    bestRttMs_.store(-1);
  }

  // any thread
  void setPayload(const QJsonObject &payload) {
    QMutexLocker lock(&mutex_);
    payload_ = payload;
    payloadStampMs_ = monotonicMs();
  }
  void setPeerAddresses(const QList<QHostAddress> &addresses) {
    QMutexLocker lock(&mutex_);
    peerAddresses_ = addresses;
  }
  void setPaused(bool paused) { paused_.store(paused); }
  qint64 lastHeartbeatMs() const { return lastHeartbeatMs_.load(); }
  qint64 clockOffsetMs() const { return clockOffsetMs_.load(); }
  qint64 bestRttMs() const { return bestRttMs_.load(); }

private:
  QList<QHostAddress> peers() const {
    QMutexLocker lock(&mutex_);
    return peerAddresses_;
  }

  bool allowed(const QHostAddress &address) const {
    for (const auto &peer : peers()) {
      if (address.isEqual(peer, QHostAddress::TolerantConversion)) return true;
      if (address.isLoopback() && peer.isLoopback()) return true;
    }
    return false;
  }

  void send() {
    if (!active_ || !udp_ || paused_.load()) return;
    const QList<QHostAddress> addresses = peers();
    if (addresses.isEmpty()) return;
    QJsonObject payload;
    qint64 stamp = 0;
    {
      QMutexLocker lock(&mutex_);
      payload = payload_;
      stamp = payloadStampMs_;
    }
    const qint64 now = monotonicMs();
    QJsonObject packet{{QStringLiteral("s"), QString::number(++sequence_)},
                       {QStringLiteral("t"), double(now)},
                       {QStringLiteral("e"), double(lastPeerSentMs_)},
                       {QStringLiteral("h"), double(lastPeerSentMs_ ? now - lastPeerReceivedMs_ : 0)},
                       // how old the Controller's state is (its thread may be busy)
                       {QStringLiteral("g"), double(stamp ? now - stamp : 0)}};
    if (!payload.isEmpty()) packet.insert(QStringLiteral("p"), payload);
    const QByteArray sealed =
        cipher_.seal(Channel::Heartbeat, QJsonDocument(packet).toJson(QJsonDocument::Compact));
    udp_->writeDatagram(sealed, addresses.first(), session_.peerPort);
  }

  void readDatagrams() {
    while (udp_ && udp_->hasPendingDatagrams()) {
      const QNetworkDatagram datagram = udp_->receiveDatagram(64 * 1024);
      if (!active_ || !allowed(datagram.senderAddress())) continue;
      const auto plain = cipher_.open(Channel::Heartbeat, datagram.data());
      if (!plain) continue;
      const auto document = QJsonDocument::fromJson(*plain);
      if (!document.isObject()) continue;
      const QJsonObject packet = document.object();
      const qint64 now = monotonicMs();
      const qint64 peerSent = qint64(packet.value(QStringLiteral("t")).toDouble());
      const qint64 stale = qint64(packet.value(QStringLiteral("g")).toDouble());
      lastPeerSentMs_ = peerSent;
      lastPeerReceivedMs_ = now;
      const qint64 echo = qint64(packet.value(QStringLiteral("e")).toDouble());
      const qint64 hold = qint64(packet.value(QStringLiteral("h")).toDouble());
      if (echo > 0) {
        const qint64 rtt = now - echo - hold;
        if (rtt >= 0 && rtt < 5000) {
          rttSamples_.append({rtt, peerSent + rtt / 2 - now});
          while (rttSamples_.size() > kRttSamples) rttSamples_.removeFirst();
          auto best = rttSamples_.first();
          for (const auto &sample : rttSamples_)
            if (sample.first < best.first) best = sample;
          bestRttMs_.store(best.first);
          clockOffsetMs_.store(best.second);
        }
      }
      if (stale > session_.stallLossMs) {
        // The peer PC answers but its Controller has been frozen: let the
        // loss check run out instead of renewing the session.
        if (now - lastStallLogMs_ > 1000) {
          lastStallLogMs_ = now;
          qWarning().noquote() << "SYNC peer Controller not responding for" << stale << "ms";
        }
        continue;
      }
      lastHeartbeatMs_.store(now);
      if (stale > 400 && now - lastStallLogMs_ > 1000) {
        lastStallLogMs_ = now;
        qInfo().noquote() << "SYNC peer Controller busy for" << stale << "ms (heartbeat kept)";
      }
      // The state was taken `stale` ms before the packet left the peer.
      if (onHeartbeat && packet.contains(QStringLiteral("p")))
        onHeartbeat(generation_, packet.value(QStringLiteral("p")).toObject(), peerSent - stale);
    }
  }

  void checkLoss() {
    if (!active_) return;
    if (monotonicMs() - lastHeartbeatMs_.load() > session_.lossMs) {
      active_ = false;
      if (sendTimer_) sendTimer_->stop();
      if (lossTimer_) lossTimer_->stop();
      if (onLost) onLost(generation_, QStringLiteral("no heartbeat for %1 ms").arg(session_.lossMs));
    }
  }

  QUdpSocket *udp_ = nullptr;
  QTimer *sendTimer_ = nullptr;
  QTimer *lossTimer_ = nullptr;
  Cipher cipher_;
  Session session_;
  quint64 generation_ = 0;
  bool active_ = false;
  quint64 sequence_ = 0;
  qint64 lastPeerSentMs_ = 0;
  qint64 lastPeerReceivedMs_ = 0;
  qint64 lastStallLogMs_ = 0;
  QList<QPair<qint64, qint64>> rttSamples_;  // rtt, offset
  mutable QMutex mutex_;
  QJsonObject payload_;
  qint64 payloadStampMs_ = 0;
  QList<QHostAddress> peerAddresses_;
  std::atomic<bool> paused_{false};
  std::atomic<qint64> lastHeartbeatMs_{0};
  std::atomic<qint64> clockOffsetMs_{0};
  std::atomic<qint64> bestRttMs_{-1};
};

// --------------------------------------------------------------------------
SyncLink::SyncLink(QObject *parent) : QObject(parent) {
  heartbeatTimer_ = new QTimer(this);
  heartbeatTimer_->setTimerType(Qt::PreciseTimer);
  connect(heartbeatTimer_, &QTimer::timeout, this, &SyncLink::pushHeartbeatPayload);
  reconnectTimer_ = new QTimer(this);
  reconnectTimer_->setInterval(kReconnectMs);
  connect(reconnectTimer_, &QTimer::timeout, this, &SyncLink::connectToPeer);
  pumpThread_.setObjectName(QStringLiteral("VidDeck sync heartbeat"));
  pump_ = new HeartbeatPump;
  pump_->onHeartbeat = [this](quint64 generation, const QJsonObject &payload, qint64 peerStateMs) {
    QMetaObject::invokeMethod(this, [this, generation, payload, peerStateMs] {
      if (sessionUp_ && generation == sessionGeneration_) emit heartbeat(payload, peerStateMs);
    }, Qt::QueuedConnection);
  };
  pump_->onLost = [this](quint64 generation, const QString &reason) {
    QMetaObject::invokeMethod(this, [this, generation, reason] {
      if (sessionUp_ && generation == sessionGeneration_) dropSession(reason);
    }, Qt::QueuedConnection);
  };
  pump_->moveToThread(&pumpThread_);
  pumpThread_.start(QThread::TimeCriticalPriority);
}

SyncLink::~SyncLink() {
  stop();
  QMetaObject::invokeMethod(pump_, [this] { delete pump_; }, Qt::BlockingQueuedConnection);
  pump_ = nullptr;
  pumpThread_.quit();
  pumpThread_.wait();
}

qint64 SyncLink::peerToLocalMs(qint64 peerMs) const { return peerMs - pump_->clockOffsetMs(); }
qint64 SyncLink::roundTripMs() const { return pump_->bestRttMs(); }
void SyncLink::setHeartbeatPausedForTest(bool paused) { pump_->setPaused(paused); }

bool SyncLink::start(const LinkSettings &settings, QString *error) {
  stop();
  const auto fail = [&](const QString &text) {
    if (error) *error = text;
    stop();
    return false;
  };
  if (settings.pskKey.size() != kKeyBytes) return fail(QStringLiteral("Set the sync passphrase."));
  if (settings.peerHost.trimmed().isEmpty()) return fail(QStringLiteral("Set the peer address."));
  if (settings.port < 1024 || settings.port > 65530)
    return fail(QStringLiteral("Use a port between 1024 and 65530."));
  settings_ = settings;
  running_ = true;
  resolvePeer();
  bool opened = false;
  QString udpError;
  const quint16 udpPort = udpPortFor(settings_.role, settings_.port);
  QMetaObject::invokeMethod(pump_, [&] { opened = pump_->open(udpPort, &udpError); },
                            Qt::BlockingQueuedConnection);
  if (!opened) return fail(udpError);
  if (settings_.role == Role::Primary) {
    controlServer_ = new QTcpServer(this);
    mediaServer_ = new QTcpServer(this);
    if (!controlServer_->listen(QHostAddress::Any, settings_.port) ||
        !mediaServer_->listen(QHostAddress::Any, quint16(settings_.port + 1)))
      return fail(QStringLiteral("TCP port %1/%2 is in use.")
                      .arg(settings_.port)
                      .arg(settings_.port + 1));
    connect(controlServer_, &QTcpServer::newConnection, this,
            [this] { acceptPending(controlServer_, SecureChannel::Purpose::Control); });
    connect(mediaServer_, &QTcpServer::newConnection, this,
            [this] { acceptPending(mediaServer_, SecureChannel::Purpose::Media); });
  } else {
    reconnectTimer_->start();
    QTimer::singleShot(0, this, &SyncLink::connectToPeer);
  }
  emit statusChanged(QStringLiteral("waiting for peer"));
  return true;
}

void SyncLink::stop() {
  const bool wasUp = sessionUp_;
  running_ = false;
  sessionUp_ = false;
  ++sessionGeneration_;
  heartbeatTimer_->stop();
  reconnectTimer_->stop();
  if (control_) control_->close(QStringLiteral("stopped"));
  if (media_) media_->close(QStringLiteral("stopped"));
  delete controlServer_;
  delete mediaServer_;
  controlServer_ = mediaServer_ = nullptr;
  if (pump_ && pumpThread_.isRunning())
    QMetaObject::invokeMethod(pump_, [this] { pump_->close(); }, Qt::BlockingQueuedConnection);
  if (wasUp) emit peerLost(QStringLiteral("stopped"));
}

void SyncLink::resolvePeer() {
  peerAddresses_.clear();
  pump_->setPeerAddresses({});
  const QHostAddress literal(settings_.peerHost.trimmed());
  if (!literal.isNull()) {
    peerAddresses_.append(literal);
    pump_->setPeerAddresses(peerAddresses_);
    return;
  }
  QHostInfo::lookupHost(settings_.peerHost.trimmed(), this, [this](const QHostInfo &info) {
    if (!running_) return;
    peerAddresses_ = info.addresses();
    pump_->setPeerAddresses(peerAddresses_);
    if (peerAddresses_.isEmpty())
      emit statusChanged(QStringLiteral("cannot resolve %1").arg(settings_.peerHost));
  });
}

bool SyncLink::peerAddressAllowed(const QHostAddress &address) const {
  for (const auto &allowed : peerAddresses_) {
    if (address.isEqual(allowed, QHostAddress::TolerantConversion)) return true;
    // A peer on this PC may arrive as ::1 / 127.0.0.1 either way.
    if (address.isLoopback() && allowed.isLoopback()) return true;
  }
  return false;
}

void SyncLink::acceptPending(QTcpServer *server, SecureChannel::Purpose purpose) {
  while (server->hasPendingConnections()) {
    QTcpSocket *socket = server->nextPendingConnection();
    const bool busy = purpose == SecureChannel::Purpose::Control ? !control_.isNull()
                                                                 : !media_.isNull();
    if (!peerAddressAllowed(socket->peerAddress()) || busy) {
      qWarning().noquote() << "SYNC rejected connection from" << socket->peerAddress().toString()
                           << (busy ? "(already connected)" : "(not the configured peer)");
      socket->abort();
      socket->deleteLater();
      continue;
    }
    attach(socket, false, purpose);
  }
}

void SyncLink::connectToPeer() {
  if (!running_ || settings_.role != Role::Secondary || peerAddresses_.isEmpty()) return;
  if (!control_) {
    auto *socket = new QTcpSocket(this);
    attach(socket, true, SecureChannel::Purpose::Control);
    socket->connectToHost(peerAddresses_.first(), settings_.port);
  }
  if (sessionUp_ && !media_) {
    auto *socket = new QTcpSocket(this);
    attach(socket, true, SecureChannel::Purpose::Media);
    socket->connectToHost(peerAddresses_.first(), quint16(settings_.port + 1));
  }
}

void SyncLink::attach(QTcpSocket *socket, bool client, SecureChannel::Purpose purpose) {
  auto *channel = new SecureChannel(socket, client, purpose, settings_.role, settings_.pskKey, this);
  if (purpose == SecureChannel::Purpose::Control) {
    control_ = channel;
    connect(channel, &SecureChannel::establishedChanged, this, &SyncLink::controlEstablished);
    connect(channel, &SecureChannel::message, this,
            [this](const QJsonObject &message, const QByteArray &) { emit controlMessage(message); });
    connect(channel, &SecureChannel::closed, this, [this](const QString &reason) {
      if (sessionUp_) dropSession(QStringLiteral("control channel: ") + reason);
    });
  } else {
    media_ = channel;
    connect(channel, &SecureChannel::establishedChanged, this, &SyncLink::mediaChannelChanged);
    connect(channel, &SecureChannel::closed, this, &SyncLink::mediaChannelChanged,
            Qt::QueuedConnection);
  }
}

void SyncLink::controlEstablished() {
  if (!control_ || !control_->established()) return;
  // Separate key for UDP so its nonces never overlap the TCP channel's.
  HeartbeatPump::Session session;
  session.key = QMessageAuthenticationCode::hash(QByteArrayLiteral("VidDeck-udp"),
                                                 control_->sessionKey(),
                                                 QCryptographicHash::Sha256);
  session.peerPort = udpPortFor(otherRole(settings_.role), settings_.port);
  session.intervalMs = settings_.heartbeatMs;
  session.lossMs = settings_.lossMs;
  session.stallLossMs = settings_.stallLossMs;
  sessionUp_ = true;
  const quint64 generation = ++sessionGeneration_;
  lastPayloadPushMs_ = 0;
  pushHeartbeatPayload();
  QMetaObject::invokeMethod(pump_, [this, generation, session] {
    pump_->startSession(generation, session);
  }, Qt::QueuedConnection);
  heartbeatTimer_->start(settings_.heartbeatMs);
  qInfo().noquote() << "SYNC peer connected" << roleId(otherRole(settings_.role));
  emit peerConnected();
  emit statusChanged(QStringLiteral("connected"));
  if (settings_.role == Role::Secondary) connectToPeer();  // media channel
}

void SyncLink::dropSession(const QString &reason) {
  if (!sessionUp_) return;
  sessionUp_ = false;
  ++sessionGeneration_;
  heartbeatTimer_->stop();
  QMetaObject::invokeMethod(pump_, [this] { pump_->endSession(); }, Qt::QueuedConnection);
  if (control_) control_->close(reason);
  if (media_) media_->close(reason);
  qWarning().noquote() << "SYNC peer lost:" << reason;
  emit peerLost(reason);
  emit statusChanged(QStringLiteral("peer lost"));
}

bool SyncLink::connected() const { return sessionUp_; }

qint64 SyncLink::lastHeartbeatAgeMs() const {
  return sessionUp_ ? monotonicMs() - pump_->lastHeartbeatMs() : -1;
}

bool SyncLink::sendControl(const QJsonObject &message) {
  return sessionUp_ && control_ && control_->send(message);
}

// Runs on the Controller thread: the state the pump sends next. A long gap
// here means the Controller was busy; the pump kept the heartbeat going.
void SyncLink::pushHeartbeatPayload() {
  if (!sessionUp_) return;
  const qint64 now = monotonicMs();
  if (lastPayloadPushMs_ && now - lastPayloadPushMs_ > 400)
    qInfo().noquote() << "SYNC controller busy for" << now - lastPayloadPushMs_
                      << "ms (heartbeat kept by its own thread)";
  lastPayloadPushMs_ = now;
  pump_->setPayload(heartbeatProvider_ ? heartbeatProvider_() : QJsonObject{});
}

}  // namespace vtrpon::sync
