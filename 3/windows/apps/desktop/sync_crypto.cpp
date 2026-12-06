#include "sync_crypto.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QtEndian>

#include <windows.h>
#include <bcrypt.h>

namespace vtrpon::sync {
namespace {
constexpr char kMagic[4] = {'V', 'D', 'S', '1'};
const QByteArray kPskSalt = QByteArrayLiteral("VidDeck-sync-v1");
constexpr ULONGLONG kPbkdf2Iterations = 200000;
}  // namespace

QByteArray randomBytes(int count) {
  QByteArray bytes(count, Qt::Uninitialized);
  if (count > 0 &&
      !BCRYPT_SUCCESS(BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(bytes.data()),
                                      ULONG(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
    return {};
  return bytes;
}

QByteArray derivePskKey(const QString &passphrase) {
  const QByteArray secret = passphrase.toUtf8();
  if (secret.isEmpty()) return {};
  BCRYPT_ALG_HANDLE hmac = nullptr;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hmac, BCRYPT_SHA256_ALGORITHM, nullptr,
                                                  BCRYPT_ALG_HANDLE_HMAC_FLAG)))
    return {};
  QByteArray key(kKeyBytes, Qt::Uninitialized);
  const NTSTATUS status = BCryptDeriveKeyPBKDF2(
      hmac, reinterpret_cast<PUCHAR>(const_cast<char *>(secret.constData())), ULONG(secret.size()),
      reinterpret_cast<PUCHAR>(const_cast<char *>(kPskSalt.constData())), ULONG(kPskSalt.size()),
      kPbkdf2Iterations, reinterpret_cast<PUCHAR>(key.data()), ULONG(key.size()), 0);
  BCryptCloseAlgorithmProvider(hmac, 0);
  return BCRYPT_SUCCESS(status) ? key : QByteArray();
}

QByteArray deriveSessionKey(const QByteArray &pskKey, const QByteArray &clientNonce,
                            const QByteArray &serverNonce) {
  if (pskKey.size() != kKeyBytes || clientNonce.size() != kNonceBytes ||
      serverNonce.size() != kNonceBytes)
    return {};
  return QMessageAuthenticationCode::hash(
      QByteArrayLiteral("VidDeck-session") + clientNonce + serverNonce, pskKey,
      QCryptographicHash::Sha256);
}

QString keyFingerprint(const QByteArray &key) {
  if (key.isEmpty()) return {};
  return QString::fromLatin1(
      QCryptographicHash::hash(key, QCryptographicHash::Sha256).left(4).toHex().toUpper());
}

bool ReplayWindow::accept(quint32 senderId, quint64 counter) {
  auto &state = senders_[senderId];
  if (!state.any) {
    state.any = true;
    state.highest = counter;
    state.bitmap = 1;
    return true;
  }
  if (counter > state.highest) {
    const quint64 shift = counter - state.highest;
    state.bitmap = shift >= 64 ? 1 : (state.bitmap << shift) | 1;
    state.highest = counter;
    return true;
  }
  const quint64 age = state.highest - counter;
  if (age >= 64) return false;
  const quint64 bit = quint64(1) << age;
  if (state.bitmap & bit) return false;
  state.bitmap |= bit;
  return true;
}

Cipher::Cipher() {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0))) {
    if (BCRYPT_SUCCESS(BCryptSetProperty(
            algorithm, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)),
            ULONG(sizeof(BCRYPT_CHAIN_MODE_GCM)), 0)))
      algorithm_ = algorithm;
    else
      BCryptCloseAlgorithmProvider(algorithm, 0);
  }
}

Cipher::~Cipher() {
  clear();
  if (algorithm_) BCryptCloseAlgorithmProvider(static_cast<BCRYPT_ALG_HANDLE>(algorithm_), 0);
}

void Cipher::clear() {
  if (key_) BCryptDestroyKey(static_cast<BCRYPT_KEY_HANDLE>(key_));
  key_ = nullptr;
  keyObject_.fill('\0');
  keyObject_.clear();
  replay_.clear();
}

bool Cipher::setKey(const QByteArray &key) {
  clear();
  if (!algorithm_ || key.size() != kKeyBytes) return false;
  DWORD objectLength = 0, written = 0;
  if (!BCRYPT_SUCCESS(BCryptGetProperty(static_cast<BCRYPT_ALG_HANDLE>(algorithm_),
                                        BCRYPT_OBJECT_LENGTH,
                                        reinterpret_cast<PUCHAR>(&objectLength),
                                        sizeof(objectLength), &written, 0)))
    return false;
  keyObject_.resize(int(objectLength));
  BCRYPT_KEY_HANDLE handle = nullptr;
  if (!BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(
          static_cast<BCRYPT_ALG_HANDLE>(algorithm_), &handle,
          reinterpret_cast<PUCHAR>(keyObject_.data()), objectLength,
          reinterpret_cast<PUCHAR>(const_cast<char *>(key.constData())), ULONG(key.size()), 0)))
    return false;
  key_ = handle;
  const QByteArray id = randomBytes(4);
  senderId_ = id.size() == 4 ? qFromBigEndian<quint32>(id.constData()) : 0;
  counter_ = 0;
  return true;
}

QByteArray Cipher::seal(Channel channel, const QByteArray &plain) {
  if (!key_) return {};
  QByteArray packet(kHeaderBytes + plain.size() + kTagBytes, Qt::Uninitialized);
  char *header = packet.data();
  memcpy(header, kMagic, 4);
  header[4] = char(channel);
  qToBigEndian(senderId_, header + 5);
  qToBigEndian(++counter_, header + 9);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = reinterpret_cast<PUCHAR>(header + 5);
  info.cbNonce = 12;
  info.pbAuthData = reinterpret_cast<PUCHAR>(header);
  info.cbAuthData = kHeaderBytes;
  info.pbTag = reinterpret_cast<PUCHAR>(packet.data() + kHeaderBytes + plain.size());
  info.cbTag = kTagBytes;
  ULONG written = 0;
  const NTSTATUS status = BCryptEncrypt(
      static_cast<BCRYPT_KEY_HANDLE>(key_),
      reinterpret_cast<PUCHAR>(const_cast<char *>(plain.constData())), ULONG(plain.size()), &info,
      nullptr, 0, reinterpret_cast<PUCHAR>(packet.data() + kHeaderBytes), ULONG(plain.size()),
      &written, 0);
  return BCRYPT_SUCCESS(status) ? packet : QByteArray();
}

std::optional<QByteArray> Cipher::open(Channel channel, const QByteArray &packet) {
  if (!key_ || packet.size() < kHeaderBytes + kTagBytes) return std::nullopt;
  const char *header = packet.constData();
  if (memcmp(header, kMagic, 4) != 0 || quint8(header[4]) != quint8(channel)) return std::nullopt;
  const quint32 senderId = qFromBigEndian<quint32>(header + 5);
  const quint64 counter = qFromBigEndian<quint64>(header + 9);
  // Both ends share the session key: refuse our own packets reflected back.
  if (senderId == senderId_) return std::nullopt;
  const int cipherBytes = int(packet.size()) - kHeaderBytes - kTagBytes;
  QByteArray plain(cipherBytes, Qt::Uninitialized);
  QByteArray nonce(header + 5, 12);
  QByteArray tag(header + kHeaderBytes + cipherBytes, kTagBytes);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = reinterpret_cast<PUCHAR>(nonce.data());
  info.cbNonce = 12;
  info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char *>(header));
  info.cbAuthData = kHeaderBytes;
  info.pbTag = reinterpret_cast<PUCHAR>(tag.data());
  info.cbTag = kTagBytes;
  ULONG written = 0;
  const NTSTATUS status = BCryptDecrypt(
      static_cast<BCRYPT_KEY_HANDLE>(key_),
      reinterpret_cast<PUCHAR>(const_cast<char *>(header + kHeaderBytes)), ULONG(cipherBytes),
      &info, nullptr, 0, reinterpret_cast<PUCHAR>(plain.data()), ULONG(cipherBytes), &written, 0);
  if (!BCRYPT_SUCCESS(status)) return std::nullopt;
  // Only authentic packets may move the replay window.
  if (!replay_.accept(senderId, counter)) return std::nullopt;
  return plain;
}

}  // namespace vtrpon::sync
