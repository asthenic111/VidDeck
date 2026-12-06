#pragma once

// VidDeck primary/secondary redundancy: who leads, who follows, failover and
// the handover back to the primary. The application side is reached only
// through SyncHost, so the state machine can be tested without the UI.
//
// Modes
//   Standalone  no peer session; this PC works on its own (failover on the
//               secondary, or simply alone)
//   Leading     peer connected; local operations are applied here and sent
//   Following   peer connected; operations and the project come from the
//               peer, local playout operations are refused
//   Recovering  primary came back while the secondary leads: following the
//               secondary until it is in step, then waiting for the handover
//   HandingOver secondary has asked the primary to lead (waits for the ack)
//
// Rules (user decisions, 2026-12-02)
//   - The secondary always does what the primary does (hot standby).
//   - Primary lost for 0.5 s -> the secondary goes on by itself, the operator
//     uses it, and the switcher is set to the secondary (when enabled).
//   - Primary back during ON AIR -> it takes the secondary's project and
//     playout first; the moment the secondary goes OFF AIR the primary leads
//     again. If the secondary is already off air, that happens at once.

#include "sync_link.h"
#include "sync_wire.h"

#include <QElapsedTimer>
#include <QList>
#include <QStringList>
#include <QObject>
#include <QTimer>

namespace vtrpon::sync {

// VidDeck 1.23.2: watches the leader's ON AIR output through its heartbeat
// (field case 2026-12-03: the primary's picture froze while the app, the
// link and its ON AIR state stayed alive). Fed on the follower with every
// heartbeat; reports a problem only after it persisted.
//   Stalled  the leader itself reports no new Program frame
//   Frozen   playing, but the presented position advanced less than half
//            of the elapsed time x rate over the window
//   Jumping  the position jumped back (or far forward) twice without an
//            intended jump (timeline epoch unchanged): a repeating section
// Not judged: paused, OFF AIR, FTB, sources without a media timeline
// (still images, live inputs), the first moments after a TAKE / seek /
// loop (epoch change), and a peer that does not send the new fields.
class LeaderHealthMonitor {
public:
  enum class Problem { None, Stalled, Frozen, Jumping };
  struct Timing {
    qint64 windowMs = 1000;       // freeze window
    qint64 persistMs = 1000;      // a condition must last this long
    qint64 graceMs = 1500;        // after TAKE / epoch change / rate change
    qint64 jumpWindowMs = 15000;  // two jumps within this are a loop
    qint64 backwardToleranceMs = 200;
    qint64 forwardToleranceMs = 500;
    double minProgress = 0.5;
  };
  void setTiming(const Timing &timing) { timing_ = timing; }
  void reset();
  // `stateMs`: when the leader produced `leader` (only differences are
  // used, so the leader's own clock is fine); `nowMs`: local monotonic.
  Problem update(const PlayoutState &leader, qint64 stateMs, qint64 nowMs);
  Problem problem() const { return problem_; }
  // A condition is being watched (or already a problem).
  bool suspect() const { return suspectSinceMs_ != 0 || problem_ != Problem::None; }
  QString detail() const { return detail_; }
  static QString problemId(Problem problem);  // "stalled" / "frozen" / "jumping"

private:
  struct Sample {
    qint64 stateMs = 0;
    qint64 positionMs = 0;
  };
  Timing timing_;
  bool active_ = false;
  quint64 itemId_ = 0;
  quint64 epoch_ = 0;
  double rate_ = 1.0;
  qint64 graceUntilMs_ = 0;
  QList<Sample> samples_;
  QList<qint64> jumpTimesMs_;
  QString lastJump_;
  qint64 suspectSinceMs_ = 0;
  qint64 clearSinceMs_ = 0;
  Problem problem_ = Problem::None;
  QString detail_;
};

// VidDeck 1.23.2: could the following PC take over right now? Shown on
// both PCs (also OFF AIR) and logged when it changes.
struct TakeoverReadiness {
  enum Issue : quint32 {
    PeerMissing = 1u << 0,  // no session / heartbeat
    Project = 1u << 1,      // project revision not applied
    Media = 1u << 2,        // files still copying
    Standby = 1u << 3,      // standby clip differs or its CUE is not ready
    OnAir = 1u << 4,        // different ON AIR clip or position
    Switcher = 1u << 5,     // the PC that drives the switcher is offline from it
    Render = 1u << 6,       // the follower's Program output does not render / stalled
    Audio = 1u << 7,        // the follower's Program audio output failed
    Demoted = 1u << 8,      // the follower's output failed earlier (restart it)
  };
  bool known = false;  // false: redundancy off
  quint32 issues = 0;
  bool ready() const { return known && issues == 0; }
  bool operator==(const TakeoverReadiness &) const = default;
  static QStringList issueIds(quint32 issues);  // for the log
};

struct ReadinessInputs {
  bool connected = false;
  bool syncKnown = false;      // a heartbeat has been evaluated
  bool project = true;
  int pendingMedia = 0;
  bool standby = true;
  bool onAir = true;           // false only after the ASYNC grace
  PlayoutState follower;       // the PC that would take over
  PlayoutState leader;
};
quint32 takeoverReadinessIssues(const ReadinessInputs &inputs);

class SyncHost {
public:
  virtual ~SyncHost() = default;
  virtual PlayoutState playoutState() const = 0;
  // Project document (playlist JSON) with this PC's own file paths.
  virtual QByteArray projectJson() const = 0;
  // Replace the project with the peer's (paths already made local). The host
  // must not interrupt what is on air; it may defer and return true.
  virtual bool applyProjectJson(const QByteArray &json, QString *error) = 0;
  // Run a replicated operation as if the operator had used it here.
  virtual bool executeOperation(const QString &action, const QVariantList &arguments,
                                const QJsonObject &context) = 0;
  // Bring playout in step with the leader: `target` with its position
  // already advanced to "now" on this PC.
  virtual void correctPlayout(const PlayoutState &target) = 0;
  // Followers refuse local playout operations (the UI shows why).
  virtual void setFollowerLock(bool locked) = 0;
  // Called when leadership changes; the host switches the external switcher
  // to `active` when that option is enabled and a switcher is connected.
  virtual void selectSwitcherInput(Role active) = 0;
  // 1.18.1: the secondary (the PC connected to the Roland) asks the leading
  // primary to take ON AIR because the switcher selected VidDeck's input.
  virtual void remoteSwitcherTake() {}
  virtual QString syncRoot() const = 0;
  // VidDeck 1.18: make `itemId` the standby (selected) item, so its CUE is
  // prepared before the leader takes it ON AIR.
  virtual void applyStandby(quint64 itemId) { (void)itemId; }
  // VidDeck 1.23.0: the open project is Audio Only (no external video
  // output). Sent with the project; the secondary follows the primary.
  virtual bool projectAudioOnly() const { return false; }
  // Called on the secondary when the following project arrives (false also
  // when an older primary does not send the field).
  virtual void applyPeerAudioOnly(bool audioOnly) { (void)audioOnly; }
  // VidDeck 1.26: MULTI (rows on output 2 / 3). Sent with the project; the
  // secondary follows the primary. While MULTI is ON AIR, a take back by
  // the operator waits for the next row.
  virtual bool projectMulti() const { return false; }
  virtual void applyPeerMulti(bool multi) { (void)multi; }
};

class SyncCoordinator final : public QObject {
  Q_OBJECT
public:
  enum class Mode { Disabled, Standalone, Leading, Following, Recovering, HandingOver };
  Q_ENUM(Mode)

  SyncCoordinator(SyncHost *host, SyncLink *link, QObject *parent = nullptr);

  void enable(Role role);
  void disable();
  Mode mode() const { return mode_; }
  Role role() const { return role_; }
  bool peerConnected() const { return link_->connected(); }
  bool tookOver() const { return tookOver_; }
  // Secondary: the returned primary is in step and takes over at OFF AIR.
  bool peerReady() const { return peerReady_; }
  QString statusText() const;

  // VidDeck 1.18: how far the follower is in step with the leader (seen
  // from either side). `known` is false until a heartbeat has arrived.
  struct PeerSync {
    bool known = false;
    bool project = true;     // project (settings) applied
    int pendingMedia = 0;    // files still being copied to the follower
    int mediaPercent = -1;
    bool standby = true;     // same standby item, CUE ready
    bool onAir = true;       // same ON AIR item, position within tolerance
    // VidDeck 1.35.4: follower position minus leader position (ms), when
    // both are ON AIR on the same clip; shown in the footer.
    bool offsetKnown = false;
    qint64 offsetMs = 0;
    qint64 peerSeekAgeMs = -1;  // leader: ms since the follower last seeked
    bool inSync() const { return known && project && pendingMedia == 0 && standby && onAir; }
    bool operator==(const PeerSync &) const = default;
  };
  PeerSync peerSync() const { return peerSync_; }
  // VidDeck 1.35.4: ms since this follower last seeked to the leader for
  // drift or a state difference (-1 = never).
  qint64 msSinceLastCorrection() const;
  // Leader is ON AIR while the follower is not in step.
  bool asyncOnAir() const { return asyncOnAir_; }
  // Leader: the standby item changed here.
  void localStandby(quint64 itemId);
  // Primary following a secondary that took over: lead again now (when in
  // step) instead of waiting for the secondary's OFF AIR.
  bool canTakeBack() const;
  void requestTakeBack();
  // 1.18.1: follower -> leader, "the switcher selected VidDeck: take ON AIR".
  void requestRemoteTake();
  bool takeBackRequested() const { return takeBackRequested_; }
  // VidDeck 1.26: the secondary waits for the next MULTI row to hand over
  // (seen on both PCs).
  bool takeBackWaitingForRow() const { return rowTakeBackPending_ || peerRowTakeBackWaiting_; }

  // VidDeck 1.23.2: leader health, takeover and readiness.
  // This PC was the leader and the other PC took over because this PC's
  // ON AIR output stopped. It follows until the operator takes back (after
  // a restart); project changes are locked meanwhile.
  bool demoted() const { return demoted_; }
  QString demotedReason() const { return demotedReason_; }
  // This PC took over while connected because the leader's output failed.
  QString healthTakeoverReason() const { return healthTakeoverReason_; }
  // The leader's output is unhealthy and this PC no longer follows it.
  bool leaderUnhealthy() const { return leaderUnhealthy_; }
  TakeoverReadiness readiness() const { return readiness_; }
  void setHealthTimingForTest(const LeaderHealthMonitor::Timing &timing) {
    health_.setTiming(timing);
  }
  void setReadinessDebounceForTest(int ms) { readinessDebounceMs_ = ms; }
  // 1.23.2: while held, the project is not sent (the startup project is
  // still loading); released, a pending project goes out at once.
  void setProjectHold(bool hold);

  // From the host: a top-level operation is about to run locally.
  // Returns false when it must be refused (this PC is following).
  bool allowLocalOperation(const QString &action, const QString &source) const;
  void localOperation(const QString &action, const QVariantList &arguments,
                      const QJsonObject &context);
  // The project changed locally (debounced before it is sent).
  void projectChanged();
  // The host's ON AIR state changed (used for the handover).
  void onAirChanged(bool onAir);

  static bool isReplicatedAction(const QString &action);
  // Tests: fixed thresholds can be shortened.
  void setTimingForTest(int mismatchGraceMs, int correctionCooldownMs);

signals:
  void modeChanged(SyncCoordinator::Mode mode);
  void statusChanged();
  void notice(const QString &text, bool warning);
  // 1.23.2 (the host shows localized texts): the leader's output failed;
  // `tookOver` is false when this PC could not take over (it stopped
  // following instead).
  void leaderFailure(const QString &problemId, bool tookOver);
  // The other PC took over because this PC's output failed.
  void demotedByPeer(const QString &problemId);
  void readinessChanged();

private:
  void setMode(Mode mode);
  void peerConnected_();
  void peerLost_(const QString &reason);
  void controlMessage(const QJsonObject &message);
  void heartbeat(const QJsonObject &payload, qint64 peerSentMs);
  void decideRoles();
  void sendProject();
  void flushProject();
  void applyProject(const QJsonObject &message);
  void maybeReady();
  void beginHandover();
  void completeHandoverAsPrimary();
  QJsonObject heartbeatPayload() const;
  bool following() const { return mode_ == Mode::Following || mode_ == Mode::Recovering; }
  QByteArray rewritePaths(const QByteArray &json, bool toCanonical) const;
  void evaluatePeer(const PlayoutState &peer, qint64 peerStateLocalMs);
  void evaluateSelf(const PlayoutState &leader, const PlayoutState &local, qint64 delta,
                    bool stateDiffers);
  void setPeerSync(const PeerSync &sync, bool asyncOnAir);
  void checkLeaderHealth(const QJsonObject &payload, const PlayoutState &leader,
                         const PlayoutState &local, qint64 peerSentMs, qint64 now);
  void takeOverFromUnhealthyLeader(const QString &problemId);
  void demote(const QString &problemId);
  void updateReadiness(const PlayoutState &follower, const PlayoutState &leader, qint64 now);
  void publishReadiness(const TakeoverReadiness &readiness);
  void followStandby(const PlayoutState &leader, const PlayoutState &local, qint64 now);
  void maybeRowHandover(const PlayoutState &local, qint64 now);

  SyncHost *host_;
  SyncLink *link_;
  Role role_ = Role::Primary;
  Mode mode_ = Mode::Disabled;
  bool tookOver_ = false;       // secondary: led after losing the primary
  bool helloSent_ = false;
  bool peerHello_ = false;
  QJsonObject peerHelloMessage_;
  bool readySent_ = false;
  bool peerReady_ = false;      // secondary: the returned primary is in step
  quint64 projectRevision_ = 0;
  quint64 appliedPeerRevision_ = 0;
  bool projectDirty_ = false;
  QTimer projectDebounce_;
  QTimer handoverTimeout_;
  // drift correction
  qint64 mismatchSinceMs_ = 0;
  int driftCount_ = 0;
  qint64 lastCorrectionMs_ = 0;
  qint64 revisionMismatchSinceMs_ = 0;
  qint64 alignedSinceMs_ = 0;
  int mismatchGraceMs_ = 400;
  int correctionCooldownMs_ = 1500;
  QString lastReason_;
  // 1.18: standby follow, in-step view, take back
  PeerSync peerSync_;
  bool asyncOnAir_ = false;
  qint64 asyncSinceMs_ = 0;
  qint64 standbyMismatchSinceMs_ = 0;
  qint64 lastStandbyApplyMs_ = 0;
  bool takeBackRequested_ = false;
  // 1.23.2: leader health, takeover, readiness, chase back-off
  LeaderHealthMonitor health_;
  bool leaderUnhealthy_ = false;
  bool demoted_ = false;
  QString demotedReason_;
  QString healthTakeoverReason_;
  TakeoverReadiness readiness_;
  TakeoverReadiness pendingReadiness_;
  qint64 pendingReadinessSinceMs_ = 0;
  int readinessDebounceMs_ = 700;
  qint64 onAirMismatchSinceMs_ = 0;
  bool projectHold_ = false;
  // 1.26: take back requested while MULTI is ON AIR (secondary side).
  bool rowTakeBackPending_ = false;
  quint64 rowTakeBackItem_ = 0;      // the row ON AIR when it was asked
  qint64 rowTakeBackRowSinceMs_ = 0; // the next row started
  bool peerRowTakeBackWaiting_ = false; // primary side: shown in the banner
  int unresolvedCorrections_ = 0;  // drift corrections that did not hold
  qint64 lastDriftCorrectionMs_ = 0;
  // VidDeck 1.35.7: a seek takes time (the follower's output stands still
  // meanwhile), so it landed ~130 ms behind every time and the correction
  // "did not hold". The measured shortfall is added to the next target.
  qint64 seekLeadMs_ = 0;
  qint64 leadCheckAtMs_ = 0;   // a correction to measure (0 = none)
  int leadSamples_ = 0;
};

}  // namespace vtrpon::sync
