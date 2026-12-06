#include "sync_coordinator.h"

#include <QDebug>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace vtrpon::sync {
namespace {
constexpr int kProjectDebounceMs = 250;
constexpr int kHandoverTimeoutMs = 1500;
// VidDeck 1.23.2: 80 -> 120 ms. Each correction is a flushing seek on the
// follower (a visible jump on the backup output); the field logs showed
// corrections of 80-120 ms right after TAKE that only caused glitches. A
// smooth rate trim is not used: a rate change is a flushing seek as well
// (DeckSourceSession::setRate), changes the shown rate and the pitch.
constexpr qint64 kDriftToleranceMs = 120;     // about 3 frames
constexpr qint64 kPausedToleranceMs = 40;
constexpr qint64 kReadyToleranceMs = 150;
// A drift correction needed again within this time did not hold: the
// cooldown doubles (up to 8x) so a follower never seeks every 1.5 s.
constexpr qint64 kCorrectionHoldMs = 10000;
constexpr int kMaxCorrectionBackoff = 3;
constexpr qint64 kBackoffMaxDeltaMs = 1000;
constexpr qint64 kReadyStableMs = 1000;
constexpr qint64 kRevisionGraceMs = 2000;
constexpr int kDriftSamples = 3;
// VidDeck 1.35.7: how a drift seek landed is measured this long after it.
constexpr qint64 kSeekSettleMs = 1000;
constexpr qint64 kMaxSeekLeadMs = 400;
constexpr qint64 kInStepToleranceMs = 200;     // shown as in step
constexpr qint64 kAsyncGraceMs = 800;          // a TAKE needs this long on the follower
constexpr qint64 kStandbyFollowDelayMs = 300;
constexpr qint64 kStandbyRetryMs = 500;

QString modeId(SyncCoordinator::Mode mode) {
  switch (mode) {
  case SyncCoordinator::Mode::Disabled: return QStringLiteral("disabled");
  case SyncCoordinator::Mode::Standalone: return QStringLiteral("standalone");
  case SyncCoordinator::Mode::Leading: return QStringLiteral("leading");
  case SyncCoordinator::Mode::Following: return QStringLiteral("following");
  case SyncCoordinator::Mode::Recovering: return QStringLiteral("recovering");
  case SyncCoordinator::Mode::HandingOver: return QStringLiteral("handing-over");
  }
  return {};
}

// Playout operations sent to the follower as they happen. Project edits are
// not listed: they travel as project snapshots.
const QSet<QString> &replicatedActions() {
  static const QSet<QString> actions{
      QStringLiteral("TakeSelectedOnAir"), QStringLiteral("OffAir"),
      QStringLiteral("ProgramPlay"), QStringLiteral("ProgramPause"),
      QStringLiteral("ProgramTogglePlayback"), QStringLiteral("ToggleFtb"),
      QStringLiteral("ProgramSeek"), QStringLiteral("ProgramPlaybackRate"),
      QStringLiteral("MasterMute"), QStringLiteral("ToggleItemMute"), QStringLiteral("SetItemVolume"),
      QStringLiteral("SetMasterVolume"), QStringLiteral("AdjustItemVolume"),
      QStringLiteral("AdjustMasterVolume"), QStringLiteral("ResetItemVolume"),
      QStringLiteral("ResetMasterVolume"), QStringLiteral("ItemFadeIn"),
      QStringLiteral("ItemFadeOut"), QStringLiteral("MasterFadeIn"),
      QStringLiteral("MasterFadeOut"), QStringLiteral("OnAirFrameBack"),
      QStringLiteral("OnAirFrameForward"), QStringLiteral("OnAirStepFrames"),
      QStringLiteral("LibraryTake"), QStringLiteral("LibraryReturn"),
      QStringLiteral("ToggleDsk"), QStringLiteral("DskPlay"), QStringLiteral("DskPause"),
  };
  return actions;
}

// Allowed on a follower: they only touch this PC (EDIT preview, selection,
// monitoring, dialogs). Everything else would make the PCs differ.
const QSet<QString> &localOnlyActions() {
  static const QSet<QString> actions{
      QStringLiteral("EditLoadSelected"), QStringLiteral("EditPlay"), QStringLiteral("EditPause"),
      QStringLiteral("EditStop"), QStringLiteral("EditSeek"), QStringLiteral("EditStepFrames"),
      QStringLiteral("EditJumpStart"), QStringLiteral("EditJumpIn"), QStringLiteral("EditJumpOut"),
      QStringLiteral("EditJumpEnd"), QStringLiteral("EditScanBackward"),
      QStringLiteral("EditScanForward"), QStringLiteral("EditScanStop"),
      QStringLiteral("EditFrameBack"), QStringLiteral("EditFrameForward"),
      QStringLiteral("SetEditVolume"), QStringLiteral("AdjustEditVolume"),
      QStringLiteral("ResetEditVolume"), QStringLiteral("SelectItem"),
      QStringLiteral("SelectItemNumber"), QStringLiteral("SelectRelativeItem"),
      QStringLiteral("ActivatePlaylist"), QStringLiteral("TogglePfl"),
      QStringLiteral("OpenSettings"), QStringLiteral("Exit"),
      QStringLiteral("NextOutputDisplay"), QStringLiteral("CopySelectedState"),
      QStringLiteral("CopyItemState"),
  };
  return actions;
}

void rewriteFilePaths(QJsonValue &value, const std::function<QString(const QString &)> &map) {
  if (value.isObject()) {
    QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
      if (it.key() == QStringLiteral("filePath") && it.value().isString()) {
        const QString original = it.value().toString();
        if (!original.isEmpty()) it.value() = map(original);
      } else {
        QJsonValue child = it.value();
        rewriteFilePaths(child, map);
        it.value() = child;
      }
    }
    value = object;
  } else if (value.isArray()) {
    QJsonArray array = value.toArray();
    for (qsizetype index = 0; index < array.size(); ++index) {
      QJsonValue child = array.at(index);
      rewriteFilePaths(child, map);
      array.replace(index, child);
    }
    value = array;
  }
}
}  // namespace

// --- 1.23.2: leader health -------------------------------------------------------
QString LeaderHealthMonitor::problemId(Problem problem) {
  switch (problem) {
  case Problem::None: return {};
  case Problem::Stalled: return QStringLiteral("stalled");
  case Problem::Frozen: return QStringLiteral("frozen");
  case Problem::Jumping: return QStringLiteral("jumping");
  }
  return {};
}

void LeaderHealthMonitor::reset() {
  active_ = false;
  samples_.clear();
  jumpTimesMs_.clear();
  lastJump_.clear();
  suspectSinceMs_ = clearSinceMs_ = 0;
  problem_ = Problem::None;
  detail_.clear();
}

LeaderHealthMonitor::Problem LeaderHealthMonitor::update(const PlayoutState &leader,
                                                         qint64 stateMs, qint64 nowMs) {
  // An older peer (no epoch) or a source without a media timeline: unknown.
  const bool judged = leader.timelineEpoch.has_value() && leader.mediaTimed.value_or(false) &&
                      leader.onAir() && leader.playing && leader.rate > 0.0 && !leader.ftb &&
                      leader.positionMs >= 0;
  if (!judged) {
    reset();
    return problem_;
  }
  if (!active_ || leader.onAirItemId != itemId_ || *leader.timelineEpoch != epoch_ ||
      std::abs(leader.rate - rate_) > 1e-6) {
    // TAKE, seek, loop, rate change...: a new timeline, judged after a grace.
    reset();
    active_ = true;
    itemId_ = leader.onAirItemId;
    epoch_ = *leader.timelineEpoch;
    rate_ = leader.rate;
    graceUntilMs_ = nowMs + timing_.graceMs;
    samples_.append({stateMs, leader.positionMs});
    return problem_;
  }
  const bool inGrace = nowMs < graceUntilMs_;
  if (stateMs > samples_.last().stateMs) {  // the same state is sent several times
    const Sample previous = samples_.last();
    const double expected = double(stateMs - previous.stateMs) * rate_;
    const double error = double(leader.positionMs - previous.positionMs) - expected;
    const bool jumped = !inGrace && (error < -double(timing_.backwardToleranceMs) ||
                                     error > double(timing_.forwardToleranceMs));
    if (jumped) {
      jumpTimesMs_.append(nowMs);
      lastJump_ = QStringLiteral("%1 -> %2 ms").arg(previous.positionMs).arg(leader.positionMs);
      qInfo().noquote() << "SYNC leader position jumped without a timeline change:" << lastJump_
                        << "in" << stateMs - previous.stateMs << "ms";
    }
    samples_.append({stateMs, leader.positionMs});
    // A TAKE may start slowly; a jump is judged by itself (not as a freeze).
    if (inGrace || jumped) samples_ = {samples_.last()};
    while (samples_.size() > 2 &&
           samples_.last().stateMs - samples_.at(1).stateMs >= timing_.windowMs)
      samples_.removeFirst();
  }
  while (!jumpTimesMs_.isEmpty() && nowMs - jumpTimesMs_.first() > timing_.jumpWindowMs)
    jumpTimesMs_.removeFirst();

  Problem candidate = Problem::None;
  QString detail;
  if (!inGrace) {
    const Sample &first = samples_.first();
    const Sample &last = samples_.last();
    const qint64 span = last.stateMs - first.stateMs;
    const qint64 progress = last.positionMs - first.positionMs;
    if (leader.outputStalled.value_or(false)) {
      candidate = Problem::Stalled;
      detail = QStringLiteral("the leader reports no new Program frame (position %1 ms)")
                   .arg(leader.positionMs);
    } else if (span >= timing_.windowMs &&
               double(progress) < timing_.minProgress * double(span) * rate_) {
      candidate = Problem::Frozen;
      detail = QStringLiteral("position %1 -> %2 ms in %3 ms at rate %4")
                   .arg(first.positionMs)
                   .arg(last.positionMs)
                   .arg(span)
                   .arg(rate_, 0, 'f', 2);
    } else if (jumpTimesMs_.size() >= 2) {
      candidate = Problem::Jumping;
      detail = QStringLiteral("%1 jumps without a timeline change in %2 s (last %3)")
                   .arg(jumpTimesMs_.size())
                   .arg(timing_.jumpWindowMs / 1000)
                   .arg(lastJump_);
    }
  }
  if (candidate == Problem::None) {
    suspectSinceMs_ = 0;
    if (problem_ != Problem::None) {
      if (!clearSinceMs_) clearSinceMs_ = nowMs;
      if (nowMs - clearSinceMs_ >= timing_.persistMs) {
        qInfo().noquote() << "SYNC leader output healthy again";
        problem_ = Problem::None;
        detail_.clear();
      }
    }
    return problem_;
  }
  clearSinceMs_ = 0;
  if (!suspectSinceMs_) suspectSinceMs_ = nowMs;
  if (problem_ == Problem::None && nowMs - suspectSinceMs_ >= timing_.persistMs) {
    problem_ = candidate;
    detail_ = detail + QStringLiteral(" item=%1 epoch=%2").arg(itemId_).arg(epoch_);
  }
  return problem_;
}

// --- 1.23.2: takeover readiness ------------------------------------------------------
QStringList TakeoverReadiness::issueIds(quint32 issues) {
  static const std::pair<quint32, const char *> names[] = {
      {PeerMissing, "peer"}, {Project, "project"}, {Media, "media"},   {Standby, "standby"},
      {OnAir, "on-air"},     {Switcher, "switcher"}, {Render, "render"}, {Audio, "audio"},
      {Demoted, "demoted"}};
  QStringList ids;
  for (const auto &[bit, name] : names)
    if (issues & bit) ids.append(QString::fromLatin1(name));
  return ids;
}

quint32 takeoverReadinessIssues(const ReadinessInputs &in) {
  if (!in.connected || !in.syncKnown) return TakeoverReadiness::PeerMissing;
  quint32 issues = 0;
  if (!in.project) issues |= TakeoverReadiness::Project;
  if (in.pendingMedia > 0) issues |= TakeoverReadiness::Media;
  if (!in.standby) issues |= TakeoverReadiness::Standby;
  if (!in.onAir) issues |= TakeoverReadiness::OnAir;
  // Missing fields (an older peer) are unknown, not a failure.
  if (!in.follower.switcherReady.value_or(true) || !in.leader.switcherReady.value_or(true))
    issues |= TakeoverReadiness::Switcher;
  if (!in.follower.renderAlive.value_or(true) || in.follower.outputStalled.value_or(false))
    issues |= TakeoverReadiness::Render;
  if (!in.follower.audioReady.value_or(true)) issues |= TakeoverReadiness::Audio;
  if (in.follower.demoted.value_or(false)) issues |= TakeoverReadiness::Demoted;
  return issues;
}

SyncCoordinator::SyncCoordinator(SyncHost *host, SyncLink *link, QObject *parent)
    : QObject(parent), host_(host), link_(link) {
  projectDebounce_.setSingleShot(true);
  projectDebounce_.setInterval(kProjectDebounceMs);
  connect(&projectDebounce_, &QTimer::timeout, this, &SyncCoordinator::flushProject);
  handoverTimeout_.setSingleShot(true);
  connect(&handoverTimeout_, &QTimer::timeout, this, [this] {
    if (mode_ != Mode::HandingOver) return;
    qWarning() << "SYNC handover was not acknowledged; the secondary keeps leading";
    setMode(link_->connected() ? Mode::Leading : Mode::Standalone);
  });
  connect(link_, &SyncLink::peerConnected, this, &SyncCoordinator::peerConnected_);
  connect(link_, &SyncLink::peerLost, this, &SyncCoordinator::peerLost_);
  connect(link_, &SyncLink::controlMessage, this, &SyncCoordinator::controlMessage);
  connect(link_, &SyncLink::heartbeat, this, &SyncCoordinator::heartbeat);
  link_->setHeartbeatProvider([this] { return heartbeatPayload(); });
}

bool SyncCoordinator::isReplicatedAction(const QString &action) {
  return replicatedActions().contains(action);
}

void SyncCoordinator::setTimingForTest(int mismatchGraceMs, int correctionCooldownMs) {
  mismatchGraceMs_ = mismatchGraceMs;
  correctionCooldownMs_ = correctionCooldownMs;
}

void SyncCoordinator::enable(Role role) {
  role_ = role;
  tookOver_ = false;
  demoted_ = false;
  demotedReason_.clear();
  healthTakeoverReason_.clear();
  peerReady_ = readySent_ = false;
  setMode(Mode::Standalone);
  if (link_->connected()) peerConnected_();
}

void SyncCoordinator::disable() {
  projectDebounce_.stop();
  handoverTimeout_.stop();
  host_->setFollowerLock(false);
  setMode(Mode::Disabled);
  readiness_ = pendingReadiness_ = {};
  pendingReadinessSinceMs_ = 0;
  emit readinessChanged();
}

QString SyncCoordinator::statusText() const {
  QString text = roleId(role_) + QLatin1Char(' ') + modeId(mode_);
  if (link_->connected() && link_->roundTripMs() >= 0)
    text += QStringLiteral(" rtt=%1ms").arg(link_->roundTripMs());
  if (!lastReason_.isEmpty()) text += QStringLiteral(" (") + lastReason_ + QLatin1Char(')');
  return text;
}

void SyncCoordinator::setMode(Mode mode) {
  if (mode_ == mode) return;
  qInfo().noquote() << "SYNC mode" << modeId(mode_) << "->" << modeId(mode)
                    << "role=" << roleId(role_);
  mode_ = mode;
  if (mode_ != Mode::Recovering) {
    takeBackRequested_ = false;
    peerRowTakeBackWaiting_ = false;
  }
  if (mode_ != Mode::Leading) {
    rowTakeBackPending_ = false;
    rowTakeBackItem_ = 0;
    rowTakeBackRowSinceMs_ = 0;
  }
  if (mode_ != Mode::Leading) healthTakeoverReason_.clear();
  health_.reset();
  leaderUnhealthy_ = false;
  unresolvedCorrections_ = 0;
  onAirMismatchSinceMs_ = 0;
  peerSync_ = {};
  asyncOnAir_ = false;
  asyncSinceMs_ = standbyMismatchSinceMs_ = 0;
  host_->setFollowerLock(following() || mode_ == Mode::HandingOver);
  emit modeChanged(mode_);
  emit statusChanged();
  if (mode_ != Mode::Disabled && !link_->connected()) {
    PlayoutState none;
    updateReadiness(none, none, monotonicMs());
  }
}

QJsonObject SyncCoordinator::heartbeatPayload() const {
  PlayoutState state = host_->playoutState();
  state.projectRevision = mode_ == Mode::Leading || mode_ == Mode::HandingOver
                              ? projectRevision_
                              : appliedPeerRevision_;
  if (demoted_) state.demoted = true;
  return {{QStringLiteral("mode"), modeId(mode_)},
          {QStringLiteral("tookOver"), tookOver_},
          {QStringLiteral("st"), state.toJson()}};
}

// --- session ---------------------------------------------------------------
void SyncCoordinator::peerConnected_() {
  if (mode_ == Mode::Disabled) return;
  peerHello_ = false;
  readySent_ = false;
  peerReady_ = false;
  mismatchSinceMs_ = 0;
  driftCount_ = 0;
  appliedPeerRevision_ = 0;
  alignedSinceMs_ = 0;
  const PlayoutState state = host_->playoutState();
  helloSent_ = link_->sendControl({{QStringLiteral("type"), QStringLiteral("hello")},
                                   {QStringLiteral("role"), roleId(role_)},
                                   {QStringLiteral("tookOver"), tookOver_},
                                   // 1.23.2: this PC's output failed; it must not lead again
                                   {QStringLiteral("demoted"), demoted_},
                                   {QStringLiteral("onAir"), state.onAir()}});
}

void SyncCoordinator::decideRoles() {
  // The secondary leads only when it took over after losing the primary; a
  // secondary that merely started first never overwrites the primary.
  // 1.23.2: a PC whose output failed (demoted, until it restarts) never
  // leads again by itself: a restarted secondary leads when the primary
  // reports itself demoted, and a demoted primary keeps following.
  const bool peerDemoted = peerHelloMessage_.value(QStringLiteral("demoted")).toBool();
  if (role_ == Role::Secondary && peerDemoted && !demoted_ && !tookOver_) {
    qWarning() << "SYNC the primary reports its ON AIR output failed: the secondary leads";
    tookOver_ = true;
  }
  const bool secondaryLeads =
      role_ == Role::Secondary
          ? tookOver_
          : peerHelloMessage_.value(QStringLiteral("tookOver")).toBool() ||
                (demoted_ && !peerDemoted);
  lastReason_.clear();
  if (role_ == Role::Primary) {
    setMode(secondaryLeads ? Mode::Recovering : Mode::Leading);
    if (secondaryLeads && !demoted_)
      emit notice(QStringLiteral("Secondary is leading. Taking its project and ON AIR state; "
                                 "the primary leads again when the secondary goes OFF AIR."),
                  false);
  } else {
    setMode(secondaryLeads ? Mode::Leading : Mode::Following);
  }
  if (mode_ == Mode::Leading) sendProject();
}

void SyncCoordinator::peerLost_(const QString &reason) {
  if (mode_ == Mode::Disabled) return;
  peerHello_ = helloSent_ = false;
  handoverTimeout_.stop();
  lastReason_ = reason;
  const bool wasFollowing = following();
  const bool wasHandingOver = mode_ == Mode::HandingOver;
  setMode(Mode::Standalone);
  updateReadiness({}, {}, monotonicMs());
  if (role_ == Role::Secondary && (wasFollowing || wasHandingOver)) {
    tookOver_ = true;
    emit statusChanged();
    host_->selectSwitcherInput(Role::Secondary);
    emit notice(QStringLiteral("PRIMARY LOST - the secondary continues on its own (%1).")
                    .arg(reason),
                true);
  } else if (role_ == Role::Primary && wasFollowing) {
    host_->selectSwitcherInput(Role::Primary);
    emit notice(QStringLiteral("SECONDARY LOST - the primary continues on its own (%1).")
                    .arg(reason),
                true);
  } else {
    emit notice(QStringLiteral("Sync peer lost (%1).").arg(reason), true);
  }
}

// --- local events ------------------------------------------------------------
bool SyncCoordinator::allowLocalOperation(const QString &action, const QString &source) const {
  if (source == QStringLiteral("Sync")) return true;
  if (!following() && mode_ != Mode::HandingOver) return true;
  return localOnlyActions().contains(action);
}

void SyncCoordinator::localOperation(const QString &action, const QVariantList &arguments,
                                     const QJsonObject &context) {
  if (mode_ != Mode::Leading || !isReplicatedAction(action)) return;
  const auto encoded = encodeArguments(arguments);
  if (!encoded) {
    qWarning().noquote() << "SYNC cannot send arguments of" << action;
    return;
  }
  flushProject();  // the peer must know every item the operation refers to
  link_->sendControl({{QStringLiteral("type"), QStringLiteral("op")},
                      {QStringLiteral("action"), action},
                      {QStringLiteral("args"), *encoded},
                      {QStringLiteral("ctx"), context}});
}

void SyncCoordinator::localStandby(quint64 itemId) {
  if (mode_ != Mode::Leading && mode_ != Mode::HandingOver) return;
  flushProject();  // the follower must know the item first
  link_->sendControl({{QStringLiteral("type"), QStringLiteral("standby")},
                      {QStringLiteral("item"), QString::number(itemId)}});
}

bool SyncCoordinator::canTakeBack() const {
  if (role_ != Role::Primary || mode_ != Mode::Recovering || !link_->connected()) return false;
  // 1.23.2: never back to a PC whose own ON AIR output does not work.
  const PlayoutState local = host_->playoutState();
  return !local.outputStalled.value_or(false) && local.renderAlive.value_or(true);
}

void SyncCoordinator::requestTakeBack() {
  if (!canTakeBack()) return;
  takeBackRequested_ = true;
  qInfo() << "SYNC primary asked to lead again now (ready sent:" << readySent_ << ")";
  if (readySent_)
    link_->sendControl({{QStringLiteral("type"), QStringLiteral("takeBack")}});
  emit statusChanged();
}

void SyncCoordinator::requestRemoteTake() {
  if (!following()) return;
  qInfo() << "SYNC switcher take forwarded to the leading PC";
  link_->sendControl({{QStringLiteral("type"), QStringLiteral("remoteTake")}});
}

void SyncCoordinator::projectChanged() {
  if (mode_ != Mode::Leading && mode_ != Mode::HandingOver) return;
  projectDirty_ = true;
  projectDebounce_.start();
}

void SyncCoordinator::flushProject() {
  if (!projectDirty_) return;
  sendProject();
}

void SyncCoordinator::onAirChanged(bool onAir) {
  if (!onAir && role_ == Role::Secondary && mode_ == Mode::Leading && peerReady_)
    beginHandover();
}

// VidDeck 1.26: secondary, take back pending while MULTI is ON AIR. Hands
// over at the start of the next row once the primary is in step with it
// (within the first seconds; else it waits for the row after).
void SyncCoordinator::maybeRowHandover(const PlayoutState &local, qint64 now) {
  if (!rowTakeBackPending_ || role_ != Role::Secondary || mode_ != Mode::Leading) return;
  constexpr qint64 kRowStartWindowMs = 5000;
  if (!local.onAir()) {
    rowTakeBackPending_ = false;
    beginHandover();
    return;
  }
  if (local.onAirItemId == rowTakeBackItem_) return;
  if (!rowTakeBackRowSinceMs_) rowTakeBackRowSinceMs_ = now;
  if (peerSync_.known && peerSync_.onAir && peerSync_.project && peerSync_.pendingMedia == 0) {
    qInfo() << "SYNC handing over at the start of MULTI row" << local.onAirItemId;
    rowTakeBackPending_ = false;
    beginHandover();
    return;
  }
  if (now - rowTakeBackRowSinceMs_ > kRowStartWindowMs) {
    // The primary did not get in step at this row's start: the next one.
    qInfo() << "SYNC take back: primary not in step at the start of row" << local.onAirItemId
            << "- waiting for the next row";
    rowTakeBackItem_ = local.onAirItemId;
    rowTakeBackRowSinceMs_ = 0;
  }
}

// --- project ------------------------------------------------------------------
QByteArray SyncCoordinator::rewritePaths(const QByteArray &json, bool toCanonical) const {
  QJsonParseError error;
  const QJsonDocument document = QJsonDocument::fromJson(json, &error);
  if (error.error != QJsonParseError::NoError) return {};
  const QString root = host_->syncRoot();
  QJsonValue value = document.isObject() ? QJsonValue(document.object())
                                         : QJsonValue(document.array());
  bool invalid = false;
  rewriteFilePaths(value, [&](const QString &path) {
    if (toCanonical) return canonicalMediaPath(path, role_, root);
    const QString local = localMediaPath(path, role_, root);
    if (local.isEmpty()) invalid = true;
    return local;
  });
  if (invalid) return {};
  return value.isObject() ? QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact)
                          : QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact);
}

void SyncCoordinator::sendProject() {
  projectDebounce_.stop();
  if (projectHold_) {
    // 1.23.2: the startup project is still loading; send it once loaded.
    projectDirty_ = true;
    return;
  }
  projectDirty_ = false;
  if (mode_ != Mode::Leading && mode_ != Mode::HandingOver) return;
  const QByteArray canonical = rewritePaths(host_->projectJson(), true);
  if (canonical.isEmpty()) return;
  ++projectRevision_;
  QJsonObject message{{QStringLiteral("type"), QStringLiteral("project")},
                      {QStringLiteral("rev"), QString::number(projectRevision_)},
                      {QStringLiteral("doc"), QString::fromUtf8(canonical)}};
  setProjectMessageAudioOnly(message, host_->projectAudioOnly());
  setProjectMessageMulti(message, host_->projectMulti());
  link_->sendControl(message);
}

void SyncCoordinator::applyProject(const QJsonObject &message) {
  if (!following()) return;
  const quint64 revision = message.value(QStringLiteral("rev")).toString().toULongLong();
  const QByteArray local = rewritePaths(message.value(QStringLiteral("doc")).toString().toUtf8(), false);
  QString error;
  if (local.isEmpty() || !host_->applyProjectJson(local, &error)) {
    qWarning().noquote() << "SYNC could not apply the peer project:" << error;
    lastReason_ = QStringLiteral("project not applied: ") + error;
    emit statusChanged();
    return;
  }
  appliedPeerRevision_ = revision;
  revisionMismatchSinceMs_ = 0;
  // VidDeck 1.23.0: only the secondary follows the primary's Audio Only
  // mode. The primary following a secondary that took over keeps its own.
  if (role_ == Role::Secondary) host_->applyPeerAudioOnly(projectMessageAudioOnly(message));
  // VidDeck 1.26: the secondary follows the primary's MULTI mode too.
  if (role_ == Role::Secondary)
    if (const auto multi = projectMessageMulti(message)) host_->applyPeerMulti(*multi);
  emit statusChanged();
}

// --- messages from the peer -------------------------------------------------------
void SyncCoordinator::controlMessage(const QJsonObject &message) {
  if (mode_ == Mode::Disabled) return;
  const QString type = message.value(QStringLiteral("type")).toString();
  if (type == QStringLiteral("hello")) {
    if (message.value(QStringLiteral("role")).toString() != roleId(otherRole(role_))) return;
    if (!helloSent_) peerConnected_();
    peerHelloMessage_ = message;
    peerHello_ = true;
    decideRoles();
  } else if (type == QStringLiteral("project")) {
    applyProject(message);
  } else if (type == QStringLiteral("needProject")) {
    if (mode_ == Mode::Leading || mode_ == Mode::HandingOver) sendProject();
  } else if (type == QStringLiteral("standby")) {
    if (!following()) return;
    const quint64 item = message.value(QStringLiteral("item")).toString().toULongLong();
    standbyMismatchSinceMs_ = 0;
    if (item && host_->playoutState().selectedItemId != item) {
      lastStandbyApplyMs_ = monotonicMs();
      host_->applyStandby(item);
    }
  } else if (type == QStringLiteral("takeBack")) {
    if (role_ == Role::Secondary && mode_ == Mode::Leading) {
      peerReady_ = true;
      const PlayoutState local = host_->playoutState();
      if (local.onAir() && host_->projectMulti()) {
        // VidDeck 1.26: a MULTI row is not handed over in its middle (OUT 2
        // / OUT 3 and the row clock); the next row starts on both PCs and
        // is handed over then. OFF AIR hands over at once.
        rowTakeBackPending_ = true;
        rowTakeBackItem_ = local.onAirItemId;
        rowTakeBackRowSinceMs_ = 0;
        qInfo() << "SYNC take back waits for the next MULTI row (ON AIR item" << local.onAirItemId << ")";
        link_->sendControl({{QStringLiteral("type"), QStringLiteral("takeBackWaiting")}});
        emit notice(QStringLiteral("The primary operator asked to lead again. Handing over at the "
                                   "start of the next row."),
                    false);
        emit statusChanged();
        return;
      }
      emit notice(QStringLiteral("The primary operator asked to lead again. Handing over now."),
                  false);
      beginHandover();
    }
  } else if (type == QStringLiteral("takeBackWaiting")) {
    if (role_ == Role::Primary && mode_ == Mode::Recovering) {
      peerRowTakeBackWaiting_ = true;
      emit statusChanged();
    }
  } else if (type == QStringLiteral("takeover")) {
    // 1.23.2: the other PC took over because this PC's output failed.
    if (mode_ == Mode::Leading || mode_ == Mode::HandingOver)
      demote(message.value(QStringLiteral("reason")).toString());
  } else if (type == QStringLiteral("remoteTake")) {
    if (mode_ == Mode::Leading) host_->remoteSwitcherTake();
  } else if (type == QStringLiteral("op")) {
    if (!following()) return;
    const QString action = message.value(QStringLiteral("action")).toString();
    const auto arguments = decodeArguments(message.value(QStringLiteral("args")).toArray());
    if (!isReplicatedAction(action) || !arguments) {
      qWarning().noquote() << "SYNC ignored operation" << action;
      return;
    }
    if (!host_->executeOperation(action, *arguments, message.value(QStringLiteral("ctx")).toObject()))
      qWarning().noquote() << "SYNC follower could not run" << action
                           << "(playout is corrected from the heartbeat)";
  } else if (type == QStringLiteral("ready")) {
    if (role_ == Role::Secondary && mode_ == Mode::Leading) {
      peerReady_ = true;
      emit statusChanged();
      emit notice(QStringLiteral("Primary is back and in step. It takes over when the "
                                 "secondary goes OFF AIR."),
                  false);
      if (!host_->playoutState().onAir()) beginHandover();
    }
  } else if (type == QStringLiteral("handover")) {
    if (role_ == Role::Primary && mode_ == Mode::Recovering) completeHandoverAsPrimary();
  } else if (type == QStringLiteral("handoverAck")) {
    if (role_ == Role::Secondary && mode_ == Mode::HandingOver) {
      handoverTimeout_.stop();
      tookOver_ = false;
      peerReady_ = false;
      setMode(Mode::Following);
      // 1.18.1: the secondary is the PC connected to the switcher.
      host_->selectSwitcherInput(Role::Primary);
      emit notice(QStringLiteral("The primary leads again. The secondary follows."), false);
    }
  }
}

void SyncCoordinator::beginHandover() {
  if (mode_ != Mode::Leading || !link_->connected()) return;
  flushProject();
  setMode(Mode::HandingOver);
  link_->sendControl({{QStringLiteral("type"), QStringLiteral("handover")}});
  handoverTimeout_.start(kHandoverTimeoutMs);
}

void SyncCoordinator::completeHandoverAsPrimary() {
  demoted_ = false;
  demotedReason_.clear();
  setMode(Mode::Leading);
  readySent_ = false;
  link_->sendControl({{QStringLiteral("type"), QStringLiteral("handoverAck")}});
  host_->selectSwitcherInput(Role::Primary);
  sendProject();
  emit notice(QStringLiteral("The primary leads again."), false);
}

void SyncCoordinator::maybeReady() {
  if (role_ != Role::Primary || mode_ != Mode::Recovering || readySent_) return;
  // 1.23.2: after a takeover for a failed output only an explicit take back.
  if (demoted_ && !takeBackRequested_) return;
  readySent_ = link_->sendControl({{QStringLiteral("type"), QStringLiteral("ready")}});
  if (readySent_ && takeBackRequested_)
    link_->sendControl({{QStringLiteral("type"), QStringLiteral("takeBack")}});
}

// --- heartbeat: keep the follower in step ---------------------------------------------
void SyncCoordinator::heartbeat(const QJsonObject &payload, qint64 peerSentMs) {
  if (mode_ == Mode::Leading || mode_ == Mode::HandingOver) {
    evaluatePeer(PlayoutState::fromJson(payload.value(QStringLiteral("st")).toObject()),
                 link_->peerToLocalMs(peerSentMs));
    return;
  }
  if (!following()) return;
  const PlayoutState leader = PlayoutState::fromJson(payload.value(QStringLiteral("st")).toObject());
  const PlayoutState local = host_->playoutState();
  const qint64 now = monotonicMs();

  if (leader.projectRevision > appliedPeerRevision_) {
    if (!revisionMismatchSinceMs_) revisionMismatchSinceMs_ = now;
    if (now - revisionMismatchSinceMs_ > kRevisionGraceMs) {
      revisionMismatchSinceMs_ = now;
      link_->sendControl({{QStringLiteral("type"), QStringLiteral("needProject")}});
    }
  } else {
    revisionMismatchSinceMs_ = 0;
  }

  PlayoutState target = leader;
  if (leader.playing && leader.positionMs >= 0) {
    const qint64 age = std::max<qint64>(0, now - link_->peerToLocalMs(peerSentMs));
    target.positionMs = leader.positionMs + qint64(std::llround(double(age) * leader.rate));
  }
  const bool stateDiffers = leader.onAirItemId != local.onAirItemId ||
                            leader.playing != local.playing || leader.ftb != local.ftb;
  // VidDeck 1.26: positions on different clocks (MULTI row clock on one
  // PC, OUT 1's media position on the other) are not compared: not in
  // step, but no seek either.
  const bool clockDiffers = !stateDiffers &&
                            leader.rowClock.value_or(false) != local.rowClock.value_or(false);
  const qint64 delta = (!clockDiffers && target.positionMs >= 0 && local.positionMs >= 0)
                           ? local.positionMs - target.positionMs
                           : 0;
  // 1.23.2: a leader whose output froze / loops is not followed (the field
  // case: ~8000 seeks back to a frozen position); the follower takes over
  // or, when it cannot, keeps playing on its own.
  checkLeaderHealth(payload, leader, local, peerSentMs, now);
  if (!following()) return;  // took over
  const bool cooled = now - lastCorrectionMs_ >= correctionCooldownMs_;
  bool correct = false;
  bool drift = false;
  // 1.23.2: the back-off is for small offsets that keep coming back; a
  // large offset is corrected at the normal cooldown.
  const bool smallDrift = std::abs(delta) < kBackoffMaxDeltaMs;
  const qint64 driftCooldown =
      smallDrift ? qint64(correctionCooldownMs_)
                       << std::min(unresolvedCorrections_, kMaxCorrectionBackoff)
                 : qint64(correctionCooldownMs_);
  if (leaderUnhealthy_) {
    mismatchSinceMs_ = 0;
    driftCount_ = 0;
  } else if (stateDiffers) {
    if (!mismatchSinceMs_) mismatchSinceMs_ = now;
    correct = now - mismatchSinceMs_ >= mismatchGraceMs_ && cooled;
    driftCount_ = 0;
    leadCheckAtMs_ = 0;  // a TAKE / pause: nothing to measure
  } else {
    mismatchSinceMs_ = 0;
    const qint64 tolerance = leader.playing ? kDriftToleranceMs : kPausedToleranceMs;
    if (leadCheckAtMs_ && now - leadCheckAtMs_ >= kSeekSettleMs) {
      leadCheckAtMs_ = 0;
      if (leader.playing && !clockDiffers && target.positionMs >= 0 && local.positionMs >= 0 &&
          std::abs(delta) < kMaxSeekLeadMs) {
        // First sample in full, then half steps (seek times vary).
        const qint64 step = leadSamples_++ == 0 ? -delta : -delta / 2;
        seekLeadMs_ = std::clamp<qint64>(seekLeadMs_ + step, 0, kMaxSeekLeadMs);
        qInfo().noquote() << "SYNC seek landed" << delta << "ms off; lead now" << seekLeadMs_ << "ms";
      }
    }
    driftCount_ = std::abs(delta) > tolerance ? driftCount_ + 1 : 0;
    // A drift correction that did not hold waits longer each time. None
    // while the leader's output is suspect: the backup must not jump back
    // to a frozen position right before it goes to air.
    drift = driftCount_ >= kDriftSamples && now - lastCorrectionMs_ >= driftCooldown &&
            !health_.suspect();
    correct = drift;
  }
  if (correct) {
    if (drift && !smallDrift) {
      unresolvedCorrections_ = 0;
    } else if (drift) {
      const bool heldBefore = !lastDriftCorrectionMs_ ||
                              now - lastDriftCorrectionMs_ >= driftCooldown + kCorrectionHoldMs;
      unresolvedCorrections_ = heldBefore ? 0 : unresolvedCorrections_ + 1;
      lastDriftCorrectionMs_ = now;
      if (unresolvedCorrections_ > 0 && unresolvedCorrections_ <= kMaxCorrectionBackoff)
        qInfo().noquote() << "SYNC drift correction did not hold; the next one waits"
                          << (qint64(correctionCooldownMs_) << unresolvedCorrections_) << "ms";
    } else {
      unresolvedCorrections_ = 0;
    }
    qInfo().noquote() << "SYNC correcting playout: leader item" << leader.onAirItemId
                      << "pos" << target.positionMs << "local item" << local.onAirItemId
                      << "pos" << local.positionMs << "lead" << seekLeadMs_;
    lastCorrectionMs_ = now;
    mismatchSinceMs_ = 0;
    driftCount_ = 0;
    if (drift && leader.playing && target.positionMs >= 0) {
      target.positionMs += seekLeadMs_;  // VidDeck 1.35.7
      leadCheckAtMs_ = now;
    } else {
      leadCheckAtMs_ = 0;
    }
    host_->correctPlayout(target);
    emit statusChanged();  // VidDeck 1.35.4: the footer shows SEEK
  }

  followStandby(leader, local, now);
  evaluateSelf(leader, local, delta, stateDiffers || clockDiffers);
  PlayoutState self = local;
  if (demoted_) self.demoted = true;
  updateReadiness(self, leader, now);

  if (mode_ == Mode::Recovering) {
    const bool aligned = !stateDiffers && !clockDiffers && std::abs(delta) <= kReadyToleranceMs &&
                         appliedPeerRevision_ > 0 &&
                         appliedPeerRevision_ >= leader.projectRevision;
    if (!aligned) {
      alignedSinceMs_ = 0;
    } else {
      if (!alignedSinceMs_) alignedSinceMs_ = now;
      if (now - alignedSinceMs_ >= kReadyStableMs) maybeReady();
    }
  }
}

// --- 1.18: standby follow and the in-step view ------------------------------------
void SyncCoordinator::followStandby(const PlayoutState &leader, const PlayoutState &local,
                                   qint64 now) {
  // VidDeck 1.27: not while the ON AIR item is still being followed: the
  // correction selects the leader's ON AIR item and TAKEs it; changing the
  // selection before that TAKE has landed cancels it (seen with MULTI rows,
  // whose TAKE takes longer).
  if (!leader.selectedItemId || leader.selectedItemId == local.selectedItemId ||
      leader.onAirItemId != local.onAirItemId) {
    standbyMismatchSinceMs_ = 0;
    return;
  }
  // The "standby" message normally arrives first; this repairs a missed one
  // (or a local auto-standby that chose differently).
  if (!standbyMismatchSinceMs_) {
    standbyMismatchSinceMs_ = now;
    return;
  }
  if (now - standbyMismatchSinceMs_ < kStandbyFollowDelayMs ||
      now - lastStandbyApplyMs_ < kStandbyRetryMs)
    return;
  lastStandbyApplyMs_ = now;
  qInfo().noquote() << "SYNC following the leader's standby item" << leader.selectedItemId;
  host_->applyStandby(leader.selectedItemId);
}

void SyncCoordinator::setPeerSync(const PeerSync &sync, bool asyncOnAir) {
  if (sync == peerSync_ && asyncOnAir == asyncOnAir_) return;
  if (asyncOnAir != asyncOnAir_)
    qInfo().noquote() << "SYNC" << (asyncOnAir ? "ON AIR while the follower is NOT in step"
                                               : "follower in step again")
                      << "project=" << sync.project << "media=" << sync.pendingMedia
                      << "standby=" << sync.standby << "onAir=" << sync.onAir;
  peerSync_ = sync;
  asyncOnAir_ = asyncOnAir;
  emit statusChanged();
}

void SyncCoordinator::evaluatePeer(const PlayoutState &peer, qint64 peerStateLocalMs) {
  const PlayoutState local = host_->playoutState();
  const qint64 now = monotonicMs();
  PeerSync sync;
  sync.known = true;
  sync.project = !projectDirty_ && peer.projectRevision >= projectRevision_;
  sync.pendingMedia = peer.pendingMedia;
  sync.mediaPercent = peer.mediaPercent;
  sync.peerSeekAgeMs = peer.seekAgeMs.value_or(-1);
  sync.standby = local.selectedItemId == 0 ||
                 (peer.selectedItemId == local.selectedItemId && (!local.cueReady || peer.cueReady));
  bool onAir = peer.onAirItemId == local.onAirItemId && peer.playing == local.playing &&
               peer.ftb == local.ftb &&
               peer.rowClock.value_or(false) == local.rowClock.value_or(false);
  if (onAir && local.onAir() && peer.positionMs >= 0 && local.positionMs >= 0) {
    qint64 peerPosition = peer.positionMs;
    if (peer.playing)
      peerPosition += qint64(std::llround(double(std::max<qint64>(0, now - peerStateLocalMs)) *
                                          peer.rate));
    onAir = std::abs(local.positionMs - peerPosition) <= kInStepToleranceMs;
    sync.offsetKnown = true;
    sync.offsetMs = peerPosition - local.positionMs;  // follower - leader
  }
  sync.onAir = onAir;
  // ASYNC = this PC is ON AIR and the follower could not take over the same
  // picture: wrong clip or position, project not applied, media missing.
  // The next standby is not part of it (shown separately).
  const bool behind = !sync.project || sync.pendingMedia > 0 || !sync.onAir;
  bool async = false;
  if (!local.onAir() || !behind) {
    asyncSinceMs_ = 0;
  } else {
    if (!asyncSinceMs_) asyncSinceMs_ = now;
    async = asyncOnAir_ || now - asyncSinceMs_ >= kAsyncGraceMs;
  }
  setPeerSync(sync, async);
  updateReadiness(peer, local, now);
  maybeRowHandover(local, now);
}

void SyncCoordinator::evaluateSelf(const PlayoutState &leader, const PlayoutState &local,
                                   qint64 delta, bool stateDiffers) {
  PeerSync sync;
  sync.known = true;
  sync.project = appliedPeerRevision_ > 0 && appliedPeerRevision_ >= leader.projectRevision;
  sync.pendingMedia = local.pendingMedia;
  sync.mediaPercent = local.mediaPercent;
  sync.standby = leader.selectedItemId == 0 ||
                 (local.selectedItemId == leader.selectedItemId &&
                  (!leader.cueReady || local.cueReady));
  sync.onAir = !stateDiffers && std::abs(delta) <= kInStepToleranceMs;
  sync.offsetKnown = !stateDiffers && leader.onAirItemId != 0 && leader.positionMs >= 0 &&
                     local.positionMs >= 0 &&
                     leader.rowClock.value_or(false) == local.rowClock.value_or(false);
  sync.offsetMs = sync.offsetKnown ? delta : 0;  // follower - leader
  setPeerSync(sync, false);
}

qint64 SyncCoordinator::msSinceLastCorrection() const {
  return lastCorrectionMs_ > 0 ? monotonicMs() - lastCorrectionMs_ : -1;
}


// --- 1.23.2: leader health and takeover ---------------------------------------------
void SyncCoordinator::checkLeaderHealth(const QJsonObject &payload, const PlayoutState &leader,
                                        const PlayoutState &local, qint64 peerSentMs,
                                        qint64 now) {
  const auto problem = health_.update(leader, peerSentMs, now);
  if (problem == LeaderHealthMonitor::Problem::None) {
    if (leaderUnhealthy_) {
      leaderUnhealthy_ = false;
      qInfo() << "SYNC following the leader's position again";
      emit statusChanged();
    }
    return;
  }
  if (leaderUnhealthy_) return;
  leaderUnhealthy_ = true;
  const QString id = LeaderHealthMonitor::problemId(problem);
  qWarning().noquote() << "SYNC leader output unhealthy:" << id << "-" << health_.detail();
  const bool peerLeads = payload.value(QStringLiteral("mode")).toString() == QStringLiteral("leading");
  QString refusal;
  if (!peerLeads) refusal = QStringLiteral("the other PC is not leading");
  else if (demoted_) refusal = QStringLiteral("this PC's own output failed before");
  else if (local.outputStalled.value_or(false) || !local.renderAlive.value_or(true))
    refusal = QStringLiteral("this PC's own output does not work");
  else if (!peerSync_.known || !peerSync_.project || local.pendingMedia > 0)
    refusal = QStringLiteral("this PC has not received the project / media yet");
  else if (local.onAirItemId != leader.onAirItemId || !local.playing)
    refusal = QStringLiteral("this PC is not ON AIR with the same clip");
  if (refusal.isEmpty()) {
    takeOverFromUnhealthyLeader(id);
    return;
  }
  qWarning().noquote() << "SYNC not taking over (" + refusal +
                              "); playing on locally without following the leader's position";
  emit leaderFailure(id, false);
  emit statusChanged();
}

void SyncCoordinator::takeOverFromUnhealthyLeader(const QString &problemId) {
  qWarning().noquote() << "SYNC taking over from the leader: its ON AIR output is" << problemId;
  // First, so the old leader stops leading before the project arrives. If
  // it cannot be sent the session is going down: the loss path takes over
  // (never two leaders).
  if (!link_->sendControl({{QStringLiteral("type"), QStringLiteral("takeover")},
                           {QStringLiteral("reason"), problemId},
                           {QStringLiteral("role"), roleId(role_)}})) {
    qWarning() << "SYNC takeover message not sent; waiting for the connection loss";
    emit statusChanged();
    return;
  }
  if (role_ == Role::Secondary) tookOver_ = true;
  peerReady_ = readySent_ = false;
  lastReason_ = QStringLiteral("leader output ") + problemId;
  setMode(Mode::Leading);
  healthTakeoverReason_ = problemId;
  host_->selectSwitcherInput(role_);
  sendProject();
  emit leaderFailure(problemId, true);
  emit statusChanged();
}

void SyncCoordinator::demote(const QString &problemId) {
  qWarning().noquote() << "SYNC the other PC took over: this PC's ON AIR output was reported"
                       << problemId;
  handoverTimeout_.stop();
  demoted_ = true;
  demotedReason_ = problemId;
  peerReady_ = readySent_ = false;
  lastReason_ = QStringLiteral("output ") + problemId + QStringLiteral(", the other PC took over");
  if (role_ == Role::Secondary) {
    tookOver_ = false;
    setMode(Mode::Following);
  } else {
    setMode(Mode::Recovering);
  }
  // Only the secondary drives the switcher; on the primary this is a no-op.
  host_->selectSwitcherInput(otherRole(role_));
  emit demotedByPeer(problemId);
  emit statusChanged();
}

// --- 1.23.2: takeover readiness ------------------------------------------------------
void SyncCoordinator::updateReadiness(const PlayoutState &follower, const PlayoutState &leader,
                                      qint64 now) {
  if (mode_ == Mode::Disabled) return;
  ReadinessInputs in;
  in.connected = link_->connected() && mode_ != Mode::Standalone;
  in.syncKnown = peerSync_.known;
  in.project = peerSync_.project;
  in.pendingMedia = peerSync_.pendingMedia;
  in.standby = peerSync_.standby;
  // A TAKE needs a moment on the follower: the clip / position counts
  // only after the ASYNC grace.
  if (peerSync_.onAir || !in.syncKnown) onAirMismatchSinceMs_ = 0;
  else if (!onAirMismatchSinceMs_) onAirMismatchSinceMs_ = now;
  in.onAir = !onAirMismatchSinceMs_ || now - onAirMismatchSinceMs_ < kAsyncGraceMs;
  in.follower = follower;
  in.leader = leader;
  TakeoverReadiness readiness;
  readiness.known = true;
  readiness.issues = takeoverReadinessIssues(in);
  publishReadiness(readiness);
}

void SyncCoordinator::publishReadiness(const TakeoverReadiness &readiness) {
  const qint64 now = monotonicMs();
  if (readiness == readiness_) {
    pendingReadinessSinceMs_ = 0;
    return;
  }
  // OK and a lost peer are shown at once; other problems only when they
  // last (a new standby clip needs a moment to CUE on both PCs).
  const bool immediate = readiness.ready() || !readiness_.known ||
                         (readiness.issues & TakeoverReadiness::PeerMissing);
  if (!immediate) {
    if (!pendingReadinessSinceMs_ || !(readiness == pendingReadiness_)) {
      pendingReadiness_ = readiness;
      pendingReadinessSinceMs_ = now;
      return;
    }
    if (now - pendingReadinessSinceMs_ < readinessDebounceMs_) return;
  }
  pendingReadinessSinceMs_ = 0;
  readiness_ = readiness;
  if (readiness_.ready())
    qInfo().noquote() << "SYNC takeover readiness: OK";
  else
    qInfo().noquote() << "SYNC takeover readiness: NOT READY"
                      << TakeoverReadiness::issueIds(readiness_.issues).join(QStringLiteral(", "));
  emit readinessChanged();
  emit statusChanged();
}

}  // namespace vtrpon::sync

namespace vtrpon::sync {
void SyncCoordinator::setProjectHold(bool hold) {
  if (projectHold_ == hold) return;
  projectHold_ = hold;
  qInfo() << "SYNC project sending" << (hold ? "held until the startup project is loaded"
                                             : "released");
  if (!hold && projectDirty_ && (mode_ == Mode::Leading || mode_ == Mode::HandingOver))
    sendProject();
}
}  // namespace vtrpon::sync
