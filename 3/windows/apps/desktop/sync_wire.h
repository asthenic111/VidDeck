#pragma once

// VidDeck sync: what travels between the primary and the secondary PC
// (operation arguments, playout state, media paths). No networking here.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVariantList>
#include <optional>

namespace vtrpon::sync {

enum class Role { Primary, Secondary };
QString roleId(Role role);  // "primary" / "secondary"
Role otherRole(Role role);

// --- operation arguments -------------------------------------------------
// Each argument becomes {"t": <meta type name>, "v": <value>}. 64-bit integers
// travel as strings (JSON numbers are doubles). Enumerations travel as int.
// Returns nullopt when an argument type is not supported (the operation is
// then not replicated and the caller logs it).
std::optional<QJsonArray> encodeArguments(const QVariantList &arguments);
std::optional<QVariantList> decodeArguments(const QJsonArray &encoded);

// --- playout state (sent in every heartbeat) ------------------------------
struct PlayoutState {
  quint64 onAirItemId = 0;
  qint64 positionMs = -1;  // -1: unknown / not a timed source
  bool playing = false;
  double rate = 1.0;
  bool ftb = false;
  quint64 projectRevision = 0;
  // VidDeck 1.18: the standby (selected) item and whether its CUE is ready,
  // and media this PC still has to receive.
  quint64 selectedItemId = 0;
  bool cueReady = false;
  int pendingMedia = 0;
  int mediaPercent = -1;  // the file being received, -1 = none
  // VidDeck 1.23.2: output health and takeover readiness. Every field is
  // optional on the wire: an older peer does not send them, and a missing
  // field means "unknown" (never a failure).
  // positionMs is the media position of the frame actually presented.
  std::optional<quint64> timelineEpoch;  // +1 on every intended jump (TAKE, seek, loop...)
  std::optional<bool> mediaTimed;        // the ON AIR source has a media timeline
  std::optional<bool> outputStalled;     // ON AIR playing but no new Program frame
  std::optional<bool> renderAlive;       // the Program compositor renders
  std::optional<bool> audioReady;        // the Program audio output is usable
  std::optional<bool> switcherReady;     // false: this PC drives the switcher and it is offline
  std::optional<bool> demoted;           // this PC's output failed; the other PC took over
  // VidDeck 1.26 (MULTI): positionMs / playing are the row's clock (the
  // ON AIR row is longer than its OUT 1 clip), not OUT 1's media position.
  std::optional<bool> rowClock;
  // VidDeck 1.35.4: ms since this follower last seeked to the leader.
  std::optional<qint64> seekAgeMs;

  bool onAir() const { return onAirItemId != 0; }
  QJsonObject toJson() const;
  static PlayoutState fromJson(const QJsonObject &object);
};

// --- project message ---------------------------------------------------
// VidDeck 1.23.0: optional "audioOnly" field of the "project" control
// message. Absent (an older peer) or not a bool means a normal project.
bool projectMessageAudioOnly(const QJsonObject &message);
void setProjectMessageAudioOnly(QJsonObject &message, bool audioOnly);
// VidDeck 1.26: optional "multi" field (MULTI rows on output 2 / 3).
// Absent (an older peer): nullopt, the follower keeps its mode.
std::optional<bool> projectMessageMulti(const QJsonObject &message);
void setProjectMessageMulti(QJsonObject &message, bool multi);

// --- media paths ---------------------------------------------------------
// A path in a replicated project is written as "<origin>|<absolute path on
// the origin PC>". A receiving PC keeps foreign media below its sync folder:
//   <syncRoot>/<origin>/<drive>/<rest>     e.g. D:/Sync/primary/C/Media/a.mp4
//   <syncRoot>/<origin>/UNC/<server>/<share>/<rest>
QString canonicalMediaPath(const QString &localPath, Role self, const QString &syncRoot);
// Empty when the canonical text is malformed or would leave the sync root.
QString localMediaPath(const QString &canonicalPath, Role self, const QString &syncRoot);
// True when `path` is (or would be) a file this PC received into its sync root.
bool isInsideSyncRoot(const QString &path, const QString &syncRoot);

}  // namespace vtrpon::sync
