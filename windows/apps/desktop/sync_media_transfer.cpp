#include "sync_media_transfer.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QStorageInfo>

#include <windows.h>

namespace vtrpon::sync {
namespace {
constexpr qint64 kChunkBytes = 256 * 1024;
constexpr qint64 kMaxBuffered = 1024 * 1024;
constexpr int kPumpMs = 20;
constexpr int kRetryMs = 5000;

QString partPathFor(const QString &root, const QString &canonical) {
  const QByteArray id =
      QCryptographicHash::hash(canonical.toUtf8(), QCryptographicHash::Sha256).toHex().left(32);
  return QDir::cleanPath(root + QStringLiteral("/.incoming/") + QString::fromLatin1(id) +
                         QStringLiteral(".part"));
}

bool moveIntoPlace(const QString &from, const QString &to) {
  return MoveFileExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(from).utf16()),
                     reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(to).utf16()),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
}  // namespace

SyncMediaTransfer::SyncMediaTransfer(SyncLink *link, Callbacks callbacks, QObject *parent)
    : QObject(parent), link_(link), callbacks_(std::move(callbacks)) {
  pumpTimer_.setInterval(kPumpMs);
  connect(&pumpTimer_, &QTimer::timeout, this, &SyncMediaTransfer::pump);
  retryTimer_.setSingleShot(true);
  retryTimer_.setInterval(kRetryMs);
  connect(&retryTimer_, &QTimer::timeout, this, &SyncMediaTransfer::refresh);
  connect(link_, &SyncLink::mediaChannelChanged, this, &SyncMediaTransfer::channelChanged);
}

SyncMediaTransfer::~SyncMediaTransfer() { stop(); }

void SyncMediaTransfer::stop() {
  pumpTimer_.stop();
  retryTimer_.stop();
  queue_.clear();
  queued_.clear();
  pendingBytes_ = 0;
  receiving_.reset();  // the .part file stays for a later resume
  sending_.reset();
  emit progressChanged();
}

void SyncMediaTransfer::channelChanged() {
  SecureChannel *channel = link_->mediaChannel();
  if (channel == channel_ && channel && channel->established()) return;
  if (channel_) channel_->disconnect(this);
  channel_ = channel && channel->established() ? channel : nullptr;
  peerHold_ = holdSent_ = false;
  receiving_.reset();
  sending_.reset();
  if (!channel_) {
    pumpTimer_.stop();
    emit progressChanged();
    return;
  }
  connect(channel_, &SecureChannel::message, this, &SyncMediaTransfer::message);
  pumpTimer_.start();
  refresh();
}

qint64 SyncMediaTransfer::currentRate() const {
  if (callbacks_.onAir && callbacks_.onAir())
    return settings_.allowDuringOnAir ? settings_.onAirRateBytesPerSecond : 0;
  return settings_.rateBytesPerSecond;
}

bool SyncMediaTransfer::allowedNow() const { return currentRate() > 0; }

void SyncMediaTransfer::refresh() {
  const QString root = callbacks_.syncRoot ? callbacks_.syncRoot() : QString();
  if (root.isEmpty() || !callbacks_.projectMediaPaths) return;
  for (const QString &path : callbacks_.projectMediaPaths()) {
    if (!isInsideSyncRoot(path, root) || QFileInfo::exists(path)) continue;
    const QString canonical = canonicalMediaPath(path, role_, root);
    if (canonical.startsWith(roleId(role_) + QLatin1Char('|'))) continue;  // not foreign
    if (queued_.contains(canonical)) continue;
    if (receiving_ && receiving_->canonical == canonical) continue;
    queued_.insert(canonical);
    queue_.append(canonical);
  }
  emit progressChanged();
  requestNext();
}

void SyncMediaTransfer::requestNext() {
  if (!channel_ || receiving_ || queue_.isEmpty()) return;
  paused_ = !allowedNow();
  if (paused_) {
    emit progressChanged();
    return;
  }
  const QString root = callbacks_.syncRoot();
  auto incoming = std::make_unique<Incoming>();
  incoming->canonical = queue_.takeFirst();
  queued_.remove(incoming->canonical);
  incoming->localPath = localMediaPath(incoming->canonical, role_, root);
  if (incoming->localPath.isEmpty()) {
    requestNext();
    return;
  }
  incoming->partPath = partPathFor(root, incoming->canonical);
  // Always from the start: hashing a large partial file in one go would
  // block the GUI thread, which also drives playout.
  QFile::remove(incoming->partPath);
  receiving_ = std::move(incoming);
  channel_->send({{QStringLiteral("type"), QStringLiteral("get")},
                  {QStringLiteral("path"), receiving_->canonical}});
  emit progressChanged();
}

void SyncMediaTransfer::message(const QJsonObject &message, const QByteArray &payload) {
  const QString type = message.value(QStringLiteral("type")).toString();
  if (type == QStringLiteral("get")) serveRequest(message);
  else if (type == QStringLiteral("meta")) startIncoming(message);
  else if (type == QStringLiteral("chunk")) receiveChunk(message, payload);
  else if (type == QStringLiteral("end")) finishIncoming(message);
  else if (type == QStringLiteral("hold")) peerHold_ = message.value(QStringLiteral("hold")).toBool();
  else if (type == QStringLiteral("refused") && receiving_ &&
           message.value(QStringLiteral("path")).toString() == receiving_->canonical)
    failIncoming(message.value(QStringLiteral("reason")).toString(), true);
}

// --- receiving ---------------------------------------------------------------
void SyncMediaTransfer::startIncoming(const QJsonObject &message) {
  if (!receiving_ || message.value(QStringLiteral("path")).toString() != receiving_->canonical)
    return;
  receiving_->size = qint64(message.value(QStringLiteral("size")).toDouble(-1));
  const qint64 offset = qint64(message.value(QStringLiteral("offset")).toDouble());
  if (receiving_->size < 0 || offset != receiving_->received) {
    failIncoming(QStringLiteral("bad transfer header"), true);
    return;
  }
  const QString root = callbacks_.syncRoot();
  QDir().mkpath(QFileInfo(receiving_->partPath).absolutePath());
  QDir().mkpath(QFileInfo(receiving_->localPath).absolutePath());
  const QStorageInfo storage(QFileInfo(receiving_->partPath).absolutePath());
  if (storage.isValid() &&
      storage.bytesAvailable() < receiving_->size - offset + settings_.freeSpaceMarginBytes) {
    failIncoming(QStringLiteral("not enough free disk space in the sync folder"), false);
    return;
  }
  receiving_->file = std::make_unique<QFile>(receiving_->partPath);
  if (!receiving_->file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    failIncoming(receiving_->file->errorString(), false);
    return;
  }
  pendingBytes_ = receiving_->size - offset;
  emit progressChanged();
}

void SyncMediaTransfer::receiveChunk(const QJsonObject &message, const QByteArray &payload) {
  if (!receiving_ || !receiving_->file ||
      message.value(QStringLiteral("path")).toString() != receiving_->canonical)
    return;
  const qint64 offset = qint64(message.value(QStringLiteral("offset")).toDouble());
  if (offset != receiving_->received || receiving_->received + payload.size() > receiving_->size) {
    failIncoming(QStringLiteral("out-of-order data"), true);
    return;
  }
  if (receiving_->file->write(payload) != payload.size()) {
    failIncoming(receiving_->file->errorString(), false);
    return;
  }
  receiving_->hash.addData(payload);
  receiving_->received += payload.size();
  pendingBytes_ = receiving_->size - receiving_->received;
  emit progressChanged();
}

void SyncMediaTransfer::finishIncoming(const QJsonObject &message) {
  if (!receiving_ || message.value(QStringLiteral("path")).toString() != receiving_->canonical)
    return;
  const QByteArray expected =
      QByteArray::fromHex(message.value(QStringLiteral("sha256")).toString().toLatin1());
  if (receiving_->file) receiving_->file->close();
  if (receiving_->received != receiving_->size || receiving_->hash.result() != expected) {
    QFile::remove(receiving_->partPath);
    failIncoming(QStringLiteral("checksum mismatch; the file is fetched again"), true);
    return;
  }
  const QString target = receiving_->localPath;
  if (callbacks_.pathOnAir && callbacks_.pathOnAir(target)) {
    // Keep the verified copy; it is moved in on the next refresh.
    failIncoming(QStringLiteral("the file is on air; it is replaced later"), true);
    return;
  }
  if (!moveIntoPlace(receiving_->partPath, target)) {
    failIncoming(QStringLiteral("could not move the file into the sync folder"), true);
    return;
  }
  qInfo().noquote() << "SYNC media received" << target << receiving_->size << "bytes";
  receiving_.reset();
  pendingBytes_ = 0;
  emit fileReady(target);
  emit progressChanged();
  requestNext();
}

void SyncMediaTransfer::failIncoming(const QString &detail, bool retryLater) {
  const QString path = receiving_ ? receiving_->localPath : QString();
  if (receiving_ && receiving_->file) receiving_->file->close();
  receiving_.reset();
  pendingBytes_ = 0;
  qWarning().noquote() << "SYNC media transfer failed:" << path << detail;
  emit transferError(path, detail);
  emit progressChanged();
  if (retryLater) retryTimer_.start();
  requestNext();
}

// --- sending -------------------------------------------------------------------
void SyncMediaTransfer::serveRequest(const QJsonObject &message) {
  const QString canonical = message.value(QStringLiteral("path")).toString();
  const auto refuse = [&](const QString &reason) {
    channel_->send({{QStringLiteral("type"), QStringLiteral("refused")},
                    {QStringLiteral("path"), canonical},
                    {QStringLiteral("reason"), reason}});
  };
  if (sending_) {
    refuse(QStringLiteral("busy"));
    return;
  }
  if (currentRate() <= 0) {
    refuse(QStringLiteral("the sending PC is ON AIR"));
    return;
  }
  const QString local = localMediaPath(canonical, role_, callbacks_.syncRoot());
  // Only files of the current project are ever served.
  QSet<QString> allowed;
  for (const QString &path : callbacks_.projectMediaPaths())
    allowed.insert(QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded());
  if (local.isEmpty() || !allowed.contains(QDir::cleanPath(local).toCaseFolded())) {
    refuse(QStringLiteral("not part of the project"));
    return;
  }
  auto outgoing = std::make_unique<Outgoing>();
  outgoing->canonical = canonical;
  outgoing->file = std::make_unique<QFile>(local);
  if (!outgoing->file->open(QIODevice::ReadOnly)) {
    refuse(QStringLiteral("cannot open the file"));
    return;
  }
  outgoing->size = outgoing->file->size();
  channel_->send({{QStringLiteral("type"), QStringLiteral("meta")},
                  {QStringLiteral("path"), canonical},
                  {QStringLiteral("size"), double(outgoing->size)},
                  {QStringLiteral("offset"), 0.0}});
  sending_ = std::move(outgoing);
  tokens_ = 0;
  lastPumpMs_ = monotonicMs();
}

void SyncMediaTransfer::pump() {
  const qint64 now = monotonicMs();
  const qint64 elapsed = std::max<qint64>(0, now - lastPumpMs_);
  lastPumpMs_ = now;
  const qint64 rate = currentRate();
  // Receiving side: ask the sender to hold while this PC is ON AIR, so the
  // disk is left to playout.
  const bool holdWanted = receiving_ && rate <= 0;
  if (channel_ && holdWanted != holdSent_) {
    holdSent_ = holdWanted;
    channel_->send({{QStringLiteral("type"), QStringLiteral("hold")},
                    {QStringLiteral("hold"), holdWanted}});
  }
  paused_ = (receiving_ || !queue_.isEmpty()) && rate <= 0;
  if (!receiving_ && !queue_.isEmpty()) requestNext();
  if (!sending_ || !channel_) return;
  if (rate <= 0 || peerHold_) return;  // ON AIR on either PC: hold the transfer
  tokens_ = std::min<qint64>(tokens_ + rate * elapsed / 1000, rate / 4 + kChunkBytes);
  while (sending_ && tokens_ >= kChunkBytes / 4 && channel_->bytesToWrite() < kMaxBuffered) {
    const QByteArray block = sending_->file->read(std::min(kChunkBytes, tokens_));
    if (block.isEmpty()) {
      channel_->send({{QStringLiteral("type"), QStringLiteral("end")},
                      {QStringLiteral("path"), sending_->canonical},
                      {QStringLiteral("sha256"),
                       QString::fromLatin1(sending_->hash.result().toHex())}});
      sending_.reset();
      break;
    }
    sending_->hash.addData(block);
    channel_->send({{QStringLiteral("type"), QStringLiteral("chunk")},
                    {QStringLiteral("path"), sending_->canonical},
                    {QStringLiteral("offset"), double(sending_->sent)}},
                   block);
    sending_->sent += block.size();
    tokens_ -= block.size();
  }
}

}  // namespace vtrpon::sync
