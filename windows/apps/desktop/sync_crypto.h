#pragma once

// VidDeck primary/secondary sync: authenticated encryption for every packet.
//
// Key schedule
//   pskKey     = PBKDF2-HMAC-SHA256(passphrase, "VidDeck-sync-v1", 200000)
//   sessionKey = HMAC-SHA256(pskKey, "VidDeck-session" || clientNonce || serverNonce)
// The pre-shared key only protects the TCP handshake. Every session (one TCP
// connection pair and the UDP heartbeats that belong to it) uses its own key,
// so packets recorded from an earlier session are rejected.
//
// Packet: "VDS1" | channel(1) | senderId(4) | counter(8) | ciphertext | tag(16)
// AES-256-GCM, nonce = senderId || counter, AAD = the 17 header bytes.

#include <QByteArray>
#include <QHash>
#include <optional>

namespace vtrpon::sync {

constexpr int kKeyBytes = 32;
constexpr int kHeaderBytes = 17;
constexpr int kTagBytes = 16;
constexpr int kNonceBytes = 32;  // handshake nonces

enum class Channel : quint8 { Handshake = 'H', Control = 'C', Heartbeat = 'U', Media = 'M' };

QByteArray randomBytes(int count);
// Slow on purpose (about 0.1-0.3 s); call once when the settings change.
QByteArray derivePskKey(const QString &passphrase);
QByteArray deriveSessionKey(const QByteArray &pskKey, const QByteArray &clientNonce,
                            const QByteArray &serverNonce);
// Short, non-secret fingerprint shown in the settings so both PCs can be
// compared at a glance (first 4 bytes of SHA-256 of the key, hex).
QString keyFingerprint(const QByteArray &key);

// Rejects duplicated and too old counters per sender (64-packet window).
class ReplayWindow {
public:
  bool accept(quint32 senderId, quint64 counter);
  void clear() { senders_.clear(); }

private:
  struct State { quint64 highest = 0; quint64 bitmap = 0; bool any = false; };
  QHash<quint32, State> senders_;
};

class Cipher {
public:
  Cipher();
  ~Cipher();
  Cipher(const Cipher &) = delete;
  Cipher &operator=(const Cipher &) = delete;

  bool setKey(const QByteArray &key);
  bool hasKey() const { return key_ != nullptr; }
  void clear();

  QByteArray seal(Channel channel, const QByteArray &plain);
  // Returns the plain text only for an authentic, fresh packet of `channel`.
  std::optional<QByteArray> open(Channel channel, const QByteArray &packet);
  void resetReplay() { replay_.clear(); }

private:
  void *algorithm_ = nullptr;  // BCRYPT_ALG_HANDLE
  void *key_ = nullptr;        // BCRYPT_KEY_HANDLE
  QByteArray keyObject_;
  quint32 senderId_ = 0;
  quint64 counter_ = 0;
  ReplayWindow replay_;
};

}  // namespace vtrpon::sync
