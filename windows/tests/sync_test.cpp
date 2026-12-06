// VidDeck primary/secondary sync: crypto, wire format, path mapping, and the
// full failover / handover sequence over loopback with fake hosts.

#include "sync_coordinator.h"
#include "sync_crypto.h"
#include "sync_link.h"
#include "sync_media_transfer.h"
#include "sync_wire.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <cstdio>
#include <functional>

using namespace vtrpon::sync;

#define CHECK(condition)                                                                \
  do {                                                                                  \
    if (!(condition)) {                                                                 \
      std::fprintf(stderr, "line %d: check failed: %s\n", __LINE__, #condition);        \
      return 1;                                                                         \
    }                                                                                   \
  } while (false)

namespace {
enum class TestMode { Alpha, Beta, Gamma };

bool waitFor(const std::function<bool()> &condition, int timeoutMs) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < timeoutMs) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    if (condition()) return true;
    QThread::msleep(2);
  }
  return condition();
}

QByteArray projectWith(const QStringList &paths) {
  QJsonArray items;
  quint64 id = 1;
  for (const QString &path : paths)
    items.append(QJsonObject{{QStringLiteral("id"), QString::number(id++)},
                             {QStringLiteral("filePath"), path}});
  const QJsonObject root{{QStringLiteral("playlists"),
                          QJsonArray{QJsonObject{{QStringLiteral("items"), items}}}}};
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QStringList pathsIn(const QByteArray &json) {
  QStringList paths;
  const auto playlists = QJsonDocument::fromJson(json).object().value(QStringLiteral("playlists")).toArray();
  for (const auto &playlist : playlists)
    for (const auto &item : playlist.toObject().value(QStringLiteral("items")).toArray())
      paths.append(item.toObject().value(QStringLiteral("filePath")).toString());
  return paths;
}

class FakeHost final : public SyncHost {
public:
  PlayoutState state;
  QByteArray project;
  QStringList operations;
  bool locked = false;
  QList<Role> switcher;
  int corrections = 0;
  std::function<void(qint64)> onSeek;  // 1.35.7: where a correction seeks to
  bool followCorrections = true;
  QString root;

  // 1.23.2: a playing clock for the ON AIR position (nullptr: static).
  std::function<qint64()> positionClock;
  PlayoutState playoutState() const override {
    PlayoutState current = state;
    if (positionClock) current.positionMs = positionClock();
    return current;
  }
  QByteArray projectJson() const override { return project; }
  bool applyProjectJson(const QByteArray &json, QString *) override {
    project = json;
    return true;
  }
  bool executeOperation(const QString &action, const QVariantList &arguments,
                        const QJsonObject &context) override {
    operations.append(action);
    if (action == QStringLiteral("TakeSelectedOnAir")) {
      state.onAirItemId = context.value(QStringLiteral("selected")).toString().toULongLong();
      state.playing = true;
      state.positionMs = 0;
    } else if (action == QStringLiteral("OffAir")) {
      state.onAirItemId = 0;
      state.playing = false;
      state.positionMs = -1;
    } else if (action == QStringLiteral("ProgramSeek")) {
      state.positionMs = arguments.value(0).toLongLong();
    }
    return true;
  }
  void correctPlayout(const PlayoutState &target) override {
    ++corrections;
    if (!followCorrections) return;
    if (onSeek && target.positionMs >= 0) onSeek(target.positionMs);
    state.onAirItemId = target.onAirItemId;
    state.playing = target.playing;
    state.positionMs = target.positionMs;
    state.ftb = target.ftb;
  }
  void setFollowerLock(bool value) override { locked = value; }
  void selectSwitcherInput(Role active) override { switcher.append(active); }
  int remoteTakes = 0;
  void remoteSwitcherTake() override { ++remoteTakes; }
  QString syncRoot() const override { return root; }
  QList<quint64> standbys;
  void applyStandby(quint64 itemId) override {
    standbys.append(itemId);
    state.selectedItemId = itemId;
    state.cueReady = true;
  }
  // VidDeck 1.23.0: Audio Only mode of the open project.
  bool audioOnly = false;
  QList<bool> peerModes;
  bool projectAudioOnly() const override { return audioOnly; }
  void applyPeerAudioOnly(bool value) override {
    peerModes.append(value);
    audioOnly = value;
  }
  // VidDeck 1.26: MULTI rows.
  bool multi = false;
  QList<bool> peerMulti;
  bool projectMulti() const override { return multi; }
  void applyPeerMulti(bool value) override {
    peerMulti.append(value);
    multi = value;
  }
};

struct Peer {
  FakeHost host;
  SyncLink link;
  SyncCoordinator coordinator{&host, &link};
};

int testCrypto() {
  const QByteArray psk = derivePskKey(QStringLiteral("correct horse"));
  CHECK(psk.size() == kKeyBytes);
  CHECK(derivePskKey(QStringLiteral("correct horse")) == psk);
  CHECK(derivePskKey(QStringLiteral("other")) != psk);
  CHECK(derivePskKey(QString()).isEmpty());
  const QByteArray a = randomBytes(kNonceBytes), b = randomBytes(kNonceBytes);
  CHECK(a.size() == kNonceBytes && a != b);
  const QByteArray session = deriveSessionKey(psk, a, b);
  CHECK(session.size() == 32 && session != deriveSessionKey(psk, b, a));

  Cipher sender, receiver, stranger;
  CHECK(sender.setKey(session) && receiver.setKey(session));
  CHECK(stranger.setKey(deriveSessionKey(psk, b, a)));
  const QByteArray packet = sender.seal(Channel::Control, QByteArrayLiteral("TAKE"));
  CHECK(!packet.isEmpty());
  const auto opened = receiver.open(Channel::Control, packet);
  CHECK(opened && *opened == QByteArrayLiteral("TAKE"));
  CHECK(!receiver.open(Channel::Control, packet));            // replay
  CHECK(!sender.open(Channel::Control, sender.seal(Channel::Control, "x")));  // reflection
  QByteArray tampered = sender.seal(Channel::Control, QByteArrayLiteral("OFF AIR"));
  tampered[kHeaderBytes] = char(tampered[kHeaderBytes] ^ 1);
  CHECK(!receiver.open(Channel::Control, tampered));           // modified text
  CHECK(!receiver.open(Channel::Heartbeat, sender.seal(Channel::Control, "y")));  // channel
  CHECK(!stranger.open(Channel::Control, sender.seal(Channel::Control, "z")));    // wrong key
  // Out-of-order delivery within the window is accepted once.
  const QByteArray first = sender.seal(Channel::Heartbeat, "1");
  const QByteArray second = sender.seal(Channel::Heartbeat, "2");
  CHECK(receiver.open(Channel::Heartbeat, second));
  CHECK(receiver.open(Channel::Heartbeat, first));
  CHECK(!receiver.open(Channel::Heartbeat, first));
  ReplayWindow window;
  CHECK(window.accept(7, 100) && !window.accept(7, 100) && window.accept(7, 99));
  CHECK(window.accept(7, 300) && !window.accept(7, 200));
  CHECK(keyFingerprint(psk).size() == 8);
  return 0;
}

int testWire() {
  const QVariantList arguments{true, 42, qint64(9007199254740993LL), quint64(18446744073709551615ULL),
                               1.25, QStringLiteral("名前"), QStringList{"a", "b"},
                               QVariant::fromValue(TestMode::Gamma)};
  const auto encoded = encodeArguments(arguments);
  CHECK(encoded);
  const auto decoded = decodeArguments(*encoded);
  CHECK(decoded && decoded->size() == arguments.size());
  for (int index = 0; index < arguments.size(); ++index)
    CHECK((*decoded)[index] == arguments[index]);
  CHECK((*decoded)[7].value<TestMode>() == TestMode::Gamma);
  CHECK(!encodeArguments({QVariant::fromValue(QJsonObject{})}));
  CHECK(!decodeArguments(QJsonArray{QJsonObject{{"t", "NoSuchType"}, {"v", 1}}}));

  PlayoutState state;
  state.onAirItemId = 12345678901234ULL;
  state.positionMs = 61234;
  state.playing = true;
  state.rate = 1.5;
  state.ftb = true;
  state.projectRevision = 9;
  const PlayoutState back = PlayoutState::fromJson(state.toJson());
  CHECK(back.onAirItemId == state.onAirItemId && back.positionMs == 61234 && back.playing &&
        back.rate == 1.5 && back.ftb && back.projectRevision == 9 && back.onAir());

  const QString root = QStringLiteral("D:/Sync");
  const QString canonical = canonicalMediaPath(QStringLiteral("C:\\Media\\Show\\a.mp4"),
                                               Role::Primary, root);
  CHECK(canonical == QStringLiteral("primary|C:/Media/Show/a.mp4"));
  const QString onSecondary = localMediaPath(canonical, Role::Secondary, root);
  CHECK(onSecondary == QStringLiteral("D:/Sync/primary/C/Media/Show/a.mp4"));
  CHECK(isInsideSyncRoot(onSecondary, root));
  CHECK(canonicalMediaPath(onSecondary, Role::Secondary, root) == canonical);
  CHECK(localMediaPath(canonical, Role::Primary, root) == QStringLiteral("C:/Media/Show/a.mp4"));
  const QString unc = canonicalMediaPath(QStringLiteral("//nas/share/clip.mov"), Role::Secondary, root);
  CHECK(localMediaPath(unc, Role::Primary, root) == QStringLiteral("D:/Sync/secondary/UNC/nas/share/clip.mov"));
  CHECK(canonicalMediaPath(QStringLiteral("D:/Sync/secondary/UNC/nas/share/clip.mov"), Role::Primary, root) == unc);
  CHECK(localMediaPath(QStringLiteral("primary|C:/../../Windows/x.dll"), Role::Secondary, root)
            .startsWith(QStringLiteral("D:/Sync/")) ||
        localMediaPath(QStringLiteral("primary|C:/../../Windows/x.dll"), Role::Secondary, root).isEmpty());
  CHECK(localMediaPath(QStringLiteral("intruder|C:/a.mp4"), Role::Secondary, root).isEmpty());
  CHECK(localMediaPath(QStringLiteral("no-bar"), Role::Secondary, root).isEmpty());
  CHECK(localMediaPath(QStringLiteral("primary|relative/a.mp4"), Role::Secondary, root).isEmpty());
  CHECK(!isInsideSyncRoot(QStringLiteral("D:/SyncOther/a.mp4"), root));

  // VidDeck 1.23.0: the optional Audio Only field of the project message.
  QJsonObject project{{QStringLiteral("type"), QStringLiteral("project")}};
  CHECK(!projectMessageAudioOnly(project));  // an older peer: normal
  setProjectMessageAudioOnly(project, true);
  CHECK(projectMessageAudioOnly(project));
  CHECK(project.value(QStringLiteral("audioOnly")) == QJsonValue(true));
  setProjectMessageAudioOnly(project, false);
  CHECK(!projectMessageAudioOnly(project));
  project.insert(QStringLiteral("audioOnly"), QStringLiteral("true"));
  CHECK(!projectMessageAudioOnly(project));

  // VidDeck 1.26: optional MULTI field and the row clock flag.
  CHECK(!projectMessageMulti(project));
  setProjectMessageMulti(project, true);
  CHECK(projectMessageMulti(project) == std::optional<bool>(true));
  setProjectMessageMulti(project, false);
  CHECK(projectMessageMulti(project) == std::optional<bool>(false));
  {
    PlayoutState row;
    row.onAirItemId = 5;
    CHECK(!PlayoutState::fromJson(row.toJson()).rowClock);
    row.rowClock = true;
    CHECK(PlayoutState::fromJson(row.toJson()).rowClock == std::optional<bool>(true));
  }

  // VidDeck 1.23.2: optional health / readiness fields.
  CHECK(!back.timelineEpoch && !back.mediaTimed && !back.outputStalled && !back.renderAlive &&
        !back.audioReady && !back.switcherReady);  // not set: not sent
  CHECK(!state.toJson().contains(QStringLiteral("epoch")));
  state.timelineEpoch = 18446744073709551615ULL;
  state.mediaTimed = true;
  state.outputStalled = false;
  state.renderAlive = true;
  state.audioReady = false;
  state.switcherReady = false;
  const PlayoutState health = PlayoutState::fromJson(state.toJson());
  CHECK(health.timelineEpoch && *health.timelineEpoch == 18446744073709551615ULL);
  CHECK(health.mediaTimed == std::optional<bool>(true));
  CHECK(health.outputStalled == std::optional<bool>(false));
  CHECK(health.renderAlive == std::optional<bool>(true));
  CHECK(health.audioReady == std::optional<bool>(false));
  CHECK(health.switcherReady == std::optional<bool>(false));
  // An older peer's heartbeat (1.23.1): every new field unknown.
  QJsonObject older = state.toJson();
  for (const char *key : {"epoch", "timed", "stall", "render", "audio", "switcher"})
    older.remove(QLatin1String(key));
  const PlayoutState old = PlayoutState::fromJson(older);
  CHECK(!old.timelineEpoch && !old.mediaTimed && !old.outputStalled && !old.renderAlive &&
        !old.audioReady && !old.switcherReady && old.positionMs == 61234);
  return 0;
}

// --- VidDeck 1.23.2: leader health ---------------------------------------------------
PlayoutState playingLeader(qint64 positionMs, quint64 epoch = 1) {
  PlayoutState state;
  state.onAirItemId = 5;
  state.playing = true;
  state.positionMs = positionMs;
  state.timelineEpoch = epoch;
  state.mediaTimed = true;
  state.outputStalled = false;
  return state;
}

using Problem = LeaderHealthMonitor::Problem;

// Feeds heartbeats every 100 ms (leader clock = local clock here) from
// `fromMs` to `toMs`; `state` gives the leader's state at a time.
Problem feed(LeaderHealthMonitor &monitor, qint64 fromMs, qint64 toMs,
             const std::function<PlayoutState(qint64)> &state, qint64 *detectedAt = nullptr) {
  Problem problem = Problem::None;
  for (qint64 t = fromMs; t <= toMs; t += 100) {
    // Each state is delivered twice (the pump resends the same state).
    problem = monitor.update(state(t), t, t);
    problem = monitor.update(state(t), t, t + 50);
    if (problem != Problem::None && detectedAt && !*detectedAt) *detectedAt = t;
  }
  return problem;
}

int testLeaderHealth() {
  // Normal playback with frame-quantised positions and stamp jitter.
  {
    LeaderHealthMonitor monitor;
    const auto normal = [](qint64 t) {
      const qint64 jitter = (t / 100) % 3 == 0 ? 30 : 0;
      return playingLeader(((t - jitter) / 40) * 40);
    };
    CHECK(feed(monitor, 0, 20000, normal) == Problem::None);
    // Rate 2.0.
    LeaderHealthMonitor fast;
    CHECK(feed(fast, 0, 10000, [](qint64 t) {
      PlayoutState state = playingLeader(2 * t);
      state.rate = 2.0;
      return state;
    }) == Problem::None);
  }
  // Freeze (the field case: position stuck at 27938 while "playing").
  {
    LeaderHealthMonitor monitor;
    qint64 detected = 0;
    const auto frozen = [](qint64 t) { return playingLeader(t < 5000 ? 25000 + t : 30000 + (t - 5000) / 50); };
    CHECK(feed(monitor, 0, 9000, frozen, &detected) == Problem::Frozen);
    std::printf("freeze detected %lld ms after it began\n", detected - 5000);
    CHECK(detected >= 6000 && detected <= 7600);  // window + persist
    CHECK(monitor.detail().startsWith(QStringLiteral("position 300")));
    CHECK(LeaderHealthMonitor::problemId(monitor.problem()) == QStringLiteral("frozen"));
    // Healthy again only after it played normally for the persist time.
    CHECK(feed(monitor, 9100, 9300, [](qint64 t) { return playingLeader(30080 + t - 9100); }) ==
          Problem::Frozen);
    CHECK(feed(monitor, 9400, 12000, [](qint64 t) { return playingLeader(30080 + t - 9100); }) ==
          Problem::None);
  }
  // The leader reports its own output stalled.
  {
    LeaderHealthMonitor monitor;
    qint64 detected = 0;
    CHECK(feed(monitor, 0, 5000, [](qint64 t) {
      PlayoutState state = playingLeader(t);
      state.outputStalled = t >= 3000;
      return state;
    }, &detected) == Problem::Stalled);
    CHECK(detected >= 3900 && detected <= 4200);
  }
  // A short repeating section without an epoch change (buggy loop).
  {
    LeaderHealthMonitor monitor;
    qint64 detected = 0;
    // 0..2000: normal; then repeats 10000..12500 every 2.5 s.
    const auto looping = [](qint64 t) {
      if (t < 2000) return playingLeader(8000 + t);
      return playingLeader(10000 + (t - 2000) % 2500);
    };
    CHECK(feed(monitor, 0, 12000, looping, &detected) == Problem::Jumping);
    CHECK(detected >= 7000 && detected <= 8500);  // second jump + persist
    CHECK(LeaderHealthMonitor::problemId(monitor.problem()) == QStringLiteral("jumping"));
  }
  // A single unexplained jump is logged, not a failure.
  {
    LeaderHealthMonitor monitor;
    CHECK(feed(monitor, 0, 20000, [](qint64 t) {
      return playingLeader(t < 6000 ? t : t - 3000);
    }) == Problem::None);
  }
  // Seeks, loops and TAKEs with an epoch change are intended.
  {
    LeaderHealthMonitor monitor;
    CHECK(feed(monitor, 0, 30000, [](qint64 t) {
      const quint64 epoch = quint64(t / 2500);  // seek back every 2.5 s
      return playingLeader(1000 + t % 2500, epoch + 1);
    }) == Problem::None);
    // A TAKE that starts slowly (position held for 1 s) is inside the grace.
    LeaderHealthMonitor take;
    CHECK(feed(take, 0, 8000, [](qint64 t) {
      return playingLeader(t < 1000 ? 0 : t - 1000, t < 3000 ? 1 : 2);
    }) == Problem::None);
  }
  // Paused, OFF AIR, FTB, still images / live inputs, older peer: never judged.
  {
    const auto check = [](const std::function<void(PlayoutState &)> &change) {
      LeaderHealthMonitor monitor;
      return feed(monitor, 0, 8000, [&](qint64) {
        PlayoutState state = playingLeader(4000);  // not moving
        change(state);
        return state;
      });
    };
    CHECK(check([](PlayoutState &) {}) == Problem::Frozen);  // the control case
    CHECK(check([](PlayoutState &s) { s.playing = false; }) == Problem::None);
    CHECK(check([](PlayoutState &s) { s.onAirItemId = 0; }) == Problem::None);
    CHECK(check([](PlayoutState &s) { s.ftb = true; }) == Problem::None);
    CHECK(check([](PlayoutState &s) { s.positionMs = -1; }) == Problem::None);
    CHECK(check([](PlayoutState &s) { s.mediaTimed = false; }) == Problem::None);
    CHECK(check([](PlayoutState &s) { s.mediaTimed.reset(); }) == Problem::None);
    CHECK(check([](PlayoutState &s) {
      s.timelineEpoch.reset();
      s.mediaTimed.reset();
      s.outputStalled.reset();
    }) == Problem::None);  // a 1.23.1 peer
    CHECK(check([](PlayoutState &s) {
      s.timelineEpoch.reset();
      s.outputStalled = true;
    }) == Problem::None);
  }
  // End of clip: playbin stays PLAYING on the last frame while the next
  // clip loads; the leader sends timed=false then. When it is judgeable
  // again the window and the grace start over.
  {
    LeaderHealthMonitor monitor;
    qint64 detected = 0;
    CHECK(feed(monitor, 0, 12000, [](qint64 t) {
      PlayoutState state = playingLeader(t < 3000 ? t : 3000);
      state.mediaTimed = t < 3000 || t >= 8000;
      return state;
    }, &detected) == Problem::Frozen);
    CHECK(detected >= 8000 + 1500 + 1000);  // grace + window/persist after 8 s
    // Suspect before it is declared: drift corrections pause.
    LeaderHealthMonitor early;
    feed(early, 0, 3600, [](qint64 t) { return playingLeader(t < 3000 ? t : 3000); });
    CHECK(early.suspect() && early.problem() == Problem::None);
  }
  // A busy leader Controller resends an old state: no new sample, no freeze.
  {
    LeaderHealthMonitor monitor;
    Problem problem = Problem::None;
    for (qint64 t = 0; t <= 2000; t += 100) problem = monitor.update(playingLeader(t), t, t);
    for (qint64 t = 2100; t <= 6000; t += 100)
      problem = monitor.update(playingLeader(2000), 2000, t);  // same stamp
    CHECK(problem == Problem::None);
  }
  return 0;
}

int testReadiness() {
  ReadinessInputs in;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::PeerMissing);
  in.connected = true;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::PeerMissing);  // no heartbeat yet
  in.syncKnown = true;
  CHECK(takeoverReadinessIssues(in) == 0);  // also an older peer (fields unknown)
  in.project = false;
  in.pendingMedia = 2;
  in.standby = false;
  in.onAir = false;
  CHECK(takeoverReadinessIssues(in) == (TakeoverReadiness::Project | TakeoverReadiness::Media |
                                        TakeoverReadiness::Standby | TakeoverReadiness::OnAir));
  in = {};
  in.connected = in.syncKnown = true;
  in.follower.renderAlive = false;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Render);
  in.follower.renderAlive = true;
  in.follower.outputStalled = true;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Render);
  in.follower.outputStalled = false;
  in.follower.audioReady = false;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Audio);
  in.follower.audioReady = true;
  in.leader.switcherReady = false;  // the leader is the switcher PC (secondary after failover)
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Switcher);
  in.leader.switcherReady = true;
  in.follower.switcherReady = false;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Switcher);
  in.follower.switcherReady = true;
  in.follower.demoted = true;
  CHECK(takeoverReadinessIssues(in) == TakeoverReadiness::Demoted);
  in.follower.demoted = false;
  // The leader's own render / audio state does not decide the readiness.
  in.leader.renderAlive = false;
  in.leader.audioReady = false;
  CHECK(takeoverReadinessIssues(in) == 0);
  TakeoverReadiness readiness;
  CHECK(!readiness.ready());
  readiness.known = true;
  CHECK(readiness.ready());
  CHECK(TakeoverReadiness::issueIds(TakeoverReadiness::Media | TakeoverReadiness::Audio) ==
        QStringList({QStringLiteral("media"), QStringLiteral("audio")}));
  return 0;
}

int testFailoverSequence() {
  QTemporaryDir primaryRoot, secondaryRoot, media;
  CHECK(primaryRoot.isValid() && secondaryRoot.isValid() && media.isValid());
  const QString clip = media.filePath(QStringLiteral("clip.mp4"));
  {
    QFile file(clip);
    CHECK(file.open(QIODevice::WriteOnly));
    QByteArray block(1024 * 1024 + 4321, Qt::Uninitialized);
    for (int index = 0; index < block.size(); ++index) block[index] = char(index * 31 + 7);
    file.write(block);
  }
  const quint16 port = quint16(47900 + (QCoreApplication::applicationPid() % 400) * 4);
  const QByteArray psk = derivePskKey(QStringLiteral("viddeck-test"));

  auto primary = std::make_unique<Peer>();
  auto secondary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  secondary->host.root = secondaryRoot.path();
  primary->host.project = projectWith({clip});
  primary->host.audioOnly = true;  // 1.23.0: an Audio Only project
  primary->coordinator.setTimingForTest(150, 300);
  secondary->coordinator.setTimingForTest(150, 300);

  LinkSettings settings;
  settings.peerHost = QStringLiteral("127.0.0.1");
  settings.port = port;
  settings.pskKey = psk;

  // A peer with the wrong passphrase never gets a session.
  {
    Peer wrong;
    LinkSettings wrongSettings = settings;
    wrongSettings.role = Role::Secondary;
    wrongSettings.pskKey = derivePskKey(QStringLiteral("not the passphrase"));
    LinkSettings primarySettings = settings;
    primarySettings.role = Role::Primary;
    QString error;
    CHECK(primary->link.start(primarySettings, &error));
    CHECK(wrong.link.start(wrongSettings, &error));
    CHECK(!waitFor([&] { return primary->link.connected() || wrong.link.connected(); }, 1500));
    wrong.link.stop();
    primary->link.stop();
  }

  const auto startPrimary = [&](Peer &peer) {
    LinkSettings s = settings;
    s.role = Role::Primary;
    QString error;
    peer.coordinator.enable(Role::Primary);
    return peer.link.start(s, &error);
  };
  const auto startSecondary = [&](Peer &peer) {
    LinkSettings s = settings;
    s.role = Role::Secondary;
    QString error;
    peer.coordinator.enable(Role::Secondary);
    return peer.link.start(s, &error);
  };

  CHECK(startPrimary(*primary));
  CHECK(startSecondary(*secondary));
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 3000));
  CHECK(secondary->host.locked && !primary->host.locked);
  CHECK(secondary->coordinator.allowLocalOperation("EditPlay", "UI"));
  CHECK(!secondary->coordinator.allowLocalOperation("TakeSelectedOnAir", "UI"));
  CHECK(!secondary->coordinator.allowLocalOperation("RenamePlaylist", "UI"));
  CHECK(secondary->coordinator.allowLocalOperation("TakeSelectedOnAir", "Sync"));

  // The project arrives with paths below the secondary's sync folder.
  CHECK(waitFor([&] { return !secondary->host.project.isEmpty(); }, 2000));
  const QString mapped = pathsIn(secondary->host.project).value(0);
  CHECK(isInsideSyncRoot(mapped, secondaryRoot.path()));
  // 1.23.0: the secondary follows the primary's Audio Only mode.
  CHECK(waitFor([&] { return secondary->host.audioOnly; }, 2000));

  // Media transfer: the secondary fetches the clip from the primary.
  SyncMediaTransfer::Callbacks primaryMedia{
      [&] { return primaryRoot.path(); }, [&] { return pathsIn(primary->host.project); },
      [&] { return primary->host.state.onAir(); }, [](const QString &) { return false; }};
  SyncMediaTransfer::Callbacks secondaryMedia{
      [&] { return secondaryRoot.path(); }, [&] { return pathsIn(secondary->host.project); },
      [&] { return secondary->host.state.onAir(); }, [](const QString &) { return false; }};
  SyncMediaTransfer primaryTransfer(&primary->link, primaryMedia);
  SyncMediaTransfer secondaryTransfer(&secondary->link, secondaryMedia);
  primaryTransfer.setRole(Role::Primary);
  secondaryTransfer.setRole(Role::Secondary);
  MediaTransferSettings fast;
  fast.rateBytesPerSecond = 64LL * 1024 * 1024;
  fast.freeSpaceMarginBytes = 0;
  primaryTransfer.setSettings(fast);
  secondaryTransfer.setSettings(fast);
  CHECK(waitFor([&] { return secondary->link.mediaChannel() && secondary->link.mediaChannel()->established(); }, 3000));
  secondaryTransfer.refresh();
  CHECK(waitFor([&] { return QFileInfo::exists(mapped); }, 5000));
  {
    QFile a(clip), b(mapped);
    CHECK(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
    CHECK(a.readAll() == b.readAll());
  }
  // A path outside the project is refused.
  QString refused;
  QObject::connect(&secondaryTransfer, &SyncMediaTransfer::transferError,
                   [&](const QString &, const QString &detail) { refused = detail; });
  secondary->host.project = projectWith({secondaryRoot.filePath(QStringLiteral("primary/C/Windows/win.ini"))});
  secondaryTransfer.refresh();
  CHECK(waitFor([&] { return refused.contains(QStringLiteral("not part of the project")); }, 3000));
  secondary->host.project = projectWith({mapped});
  // 1.23.0: a later mode change on the primary is followed too.
  primary->host.audioOnly = false;
  primary->coordinator.projectChanged();
  CHECK(waitFor([&] { return !secondary->host.audioOnly; }, 3000));
  primary->host.audioOnly = true;
  primary->coordinator.projectChanged();
  CHECK(waitFor([&] { return secondary->host.audioOnly; }, 3000));
  CHECK(primary->host.peerModes.isEmpty());

  // Operations are replayed on the follower.
  primary->host.state.onAirItemId = 1;
  primary->host.state.playing = true;
  primary->host.state.positionMs = 0;
  primary->coordinator.localOperation(QStringLiteral("TakeSelectedOnAir"), {},
                                      {{QStringLiteral("selected"), QStringLiteral("1")}});
  CHECK(waitFor([&] { return secondary->host.state.onAirItemId == 1; }, 2000));
  CHECK(secondary->host.operations.contains(QStringLiteral("TakeSelectedOnAir")));
  primary->coordinator.localOperation(QStringLiteral("RenamePlaylist"), {}, {});  // not sent

  // 1.18: the standby item follows the leader (message, and the heartbeat
  // repairs a missed one), and the leader sees the follower's CUE ready.
  primary->host.state.selectedItemId = 2;
  primary->host.state.cueReady = true;
  primary->coordinator.localStandby(2);
  CHECK(waitFor([&] { return secondary->host.state.selectedItemId == 2; }, 2000));
  primary->host.state.selectedItemId = 1;  // no message this time
  CHECK(waitFor([&] { return secondary->host.state.selectedItemId == 1; }, 3000));
  CHECK(waitFor([&] {
    const auto sync = primary->coordinator.peerSync();
    return sync.known && sync.standby && sync.project && sync.onAir;
  }, 3000));
  CHECK(!primary->coordinator.asyncOnAir());

  // 1.18: a busy Controller thread (window in the background, a dialog)
  // must not look like a lost PC: the heartbeat has its own thread.
  QThread::msleep(1500);
  waitFor([] { return false; }, 600);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Following);
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Leading);

  // 1.18: ON AIR while the follower is not in step is flagged as ASYNC.
  secondary->host.followCorrections = false;
  secondary->host.state.onAirItemId = 0;
  secondary->host.state.playing = false;
  CHECK(waitFor([&] { return primary->coordinator.asyncOnAir(); }, 3000));
  CHECK(!primary->coordinator.peerSync().onAir);
  secondary->host.followCorrections = true;
  secondary->host.state.onAirItemId = 1;
  secondary->host.state.playing = true;
  secondary->host.state.positionMs = primary->host.state.positionMs;
  CHECK(waitFor([&] { return !primary->coordinator.asyncOnAir(); }, 3000));

  // Drift: the follower is moved back in step.
  primary->host.state.positionMs = 5000;
  secondary->host.state.positionMs = 1000;
  const int before = secondary->host.corrections;
  // The heartbeat thread sends the state the Controller handed it up to one
  // interval earlier, so a first correction may still aim at the old position.
  CHECK(waitFor([&] {
    return secondary->host.corrections > before &&
           std::abs(secondary->host.state.positionMs - 5000) < 1000;
  }, 5000));

  // 1.35.7: the follower's seek lands 130 ms behind (its output stands
  // still while it seeks). The shortfall is learned and added to the next
  // target, so the follower ends in step instead of seeking again and again.
  {
    QElapsedTimer playClock;
    playClock.start();
    qint64 secondaryBase = 20000 - 400;
    primary->host.positionClock = [&] { return 20000 + playClock.elapsed(); };
    secondary->host.positionClock = [&] { return secondaryBase + playClock.elapsed(); };
    secondary->host.onSeek = [&](qint64 target) { secondaryBase = target - 130 - playClock.elapsed(); };
    const int start = secondary->host.corrections;
    const auto offset = [&] { return (secondaryBase + playClock.elapsed()) - (20000 + playClock.elapsed()); };
    CHECK(waitFor([&] {
      return secondary->host.corrections >= start + 2 && std::abs(offset()) < 60;
    }, 20000));
    const int settled = secondary->host.corrections;
    waitFor([] { return false; }, 2500);
    std::printf("seek lead: %d corrections, offset %lld ms\n", settled - start, qint64(offset()));
    CHECK(secondary->host.corrections == settled && std::abs(offset()) < 60);
    secondary->host.onSeek = nullptr;
    primary->host.positionClock = nullptr;
    secondary->host.positionClock = nullptr;
    primary->host.state.positionMs = 5000;
    secondary->host.state.positionMs = 5000;
  }
  // Primary lost: heartbeats stop while TCP stays open (frozen PC, pulled
  // cable). The secondary must notice within about 0.5 s and go on alone.
  QElapsedTimer lossTimer;
  lossTimer.start();
  primary->link.setHeartbeatPausedForTest(true);
  CHECK(waitFor([&] { return secondary->coordinator.mode() == SyncCoordinator::Mode::Standalone; }, 2000));
  const qint64 detectedMs = lossTimer.elapsed();
  std::printf("loss detected after %lld ms\n", detectedMs);
  CHECK(detectedMs >= 400 && detectedMs <= 800);
  primary->coordinator.disable();
  primary->link.stop();
  CHECK(secondary->coordinator.tookOver() && !secondary->host.locked);
  CHECK(secondary->host.audioOnly);  // 1.23.0: keeps its mode after a failover
  CHECK(secondary->host.switcher.value(0) == Role::Secondary);
  CHECK(secondary->host.state.onAirItemId == 1);  // never interrupted
  CHECK(secondary->coordinator.allowLocalOperation("TakeSelectedOnAir", "UI"));

  // The operator keeps working on the secondary.
  secondary->host.state.onAirItemId = 2;
  secondary->host.state.positionMs = 2000;
  secondary->host.project = projectWith({mapped, secondaryRoot.filePath("local-only.mp4")});

  // Primary comes back (a new process): it follows the secondary first.
  primary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  primary->host.project = projectWith({clip});
  primary->coordinator.setTimingForTest(150, 300);
  CHECK(startPrimary(*primary));
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Recovering &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Leading;
  }, 4000));
  CHECK(primary->host.locked && !secondary->host.locked);
  CHECK(waitFor([&] { return pathsIn(primary->host.project).size() == 2; }, 2000));
  CHECK(pathsIn(primary->host.project).value(0) == QDir::cleanPath(clip));  // own file again
  // 1.23.0: the recovering primary does not take the secondary's mode.
  CHECK(primary->host.peerModes.isEmpty() && !primary->host.audioOnly);
  CHECK(waitFor([&] { return primary->host.state.onAirItemId == 2; }, 3000));
  // In step, but the secondary is ON AIR: no handover yet.
  CHECK(waitFor([&] { return secondary->coordinator.peerReady(); }, 5000));
  waitFor([] { return false; }, 300);
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Recovering);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Leading);
  // OFF AIR on the secondary: replicated, then the primary leads.
  secondary->host.state.onAirItemId = 0;
  secondary->host.state.playing = false;
  secondary->host.state.positionMs = -1;
  secondary->coordinator.localOperation(QStringLiteral("OffAir"), {}, {});
  secondary->coordinator.onAirChanged(false);
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 4000));
  CHECK(primary->host.state.onAirItemId == 0);
  CHECK(primary->host.switcher.value(0) == Role::Primary);
  CHECK(!primary->host.locked && secondary->host.locked && !secondary->coordinator.tookOver());
  // 1.18.1: the secondary holds the switcher and puts the primary back.
  CHECK(secondary->host.switcher.endsWith(Role::Primary));
  // 1.18.1: a switcher take on the secondary is forwarded to the primary.
  secondary->coordinator.requestRemoteTake();
  CHECK(waitFor([&] { return primary->host.remoteTakes == 1; }, 2000));
  CHECK(secondary->host.remoteTakes == 0);

  // 1.18: a second failover; this time the primary operator asks to lead
  // again while the secondary is still ON AIR.
  primary->link.setHeartbeatPausedForTest(true);
  CHECK(waitFor([&] { return secondary->coordinator.mode() == SyncCoordinator::Mode::Standalone; }, 2000));
  primary->coordinator.disable();
  primary->link.stop();
  CHECK(secondary->coordinator.tookOver());
  secondary->host.state.onAirItemId = 1;
  secondary->host.state.playing = true;
  secondary->host.state.positionMs = 3000;
  primary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  primary->host.project = projectWith({clip});
  primary->coordinator.setTimingForTest(150, 300);
  CHECK(startPrimary(*primary));
  CHECK(waitFor([&] { return primary->coordinator.canTakeBack(); }, 4000));
  primary->coordinator.requestTakeBack();
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 6000));
  CHECK(primary->host.state.onAirItemId == 1);         // took the same ON AIR
  CHECK(secondary->host.state.onAirItemId == 1);       // never interrupted
  CHECK(primary->host.switcher.value(0) == Role::Primary);

  primary->link.stop();
  secondary->link.stop();
  return 0;
}
// VidDeck 1.23.2: the primary stays connected but its ON AIR picture froze
// (field case 2026-12-03). The secondary takes over, the primary is demoted
// and cannot fight back; it returns only on an explicit take back.
int testHealthTakeover() {
  QTemporaryDir primaryRoot, secondaryRoot;
  CHECK(primaryRoot.isValid() && secondaryRoot.isValid());
  const quint16 port = quint16(47900 + (QCoreApplication::applicationPid() % 400) * 4);
  LinkSettings settings;
  settings.peerHost = QStringLiteral("127.0.0.1");
  settings.port = port;
  settings.pskKey = derivePskKey(QStringLiteral("viddeck-health"));
  auto primary = std::make_unique<Peer>();
  auto secondary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  secondary->host.root = secondaryRoot.path();
  primary->host.project = projectWith({});
  for (Peer *peer : {primary.get(), secondary.get()}) {
    peer->coordinator.setTimingForTest(150, 300);
    peer->coordinator.setReadinessDebounceForTest(100);
    peer->host.state.timelineEpoch = 1;
    peer->host.state.outputStalled = false;
    peer->host.state.renderAlive = true;
    peer->host.state.audioReady = true;
    peer->host.state.switcherReady = true;
  }
  QStringList secondaryFailures, primaryDemotions;
  QObject::connect(&secondary->coordinator, &SyncCoordinator::leaderFailure,
                   [&](const QString &id, bool tookOver) {
                     secondaryFailures.append(id + (tookOver ? "+" : "-"));
                   });
  QObject::connect(&primary->coordinator, &SyncCoordinator::demotedByPeer,
                   [&](const QString &id) { primaryDemotions.append(id); });
  LinkSettings primarySettings = settings, secondarySettings = settings;
  primarySettings.role = Role::Primary;
  secondarySettings.role = Role::Secondary;
  QString error;
  primary->coordinator.enable(Role::Primary);
  secondary->coordinator.enable(Role::Secondary);
  // The startup project is still loading: nothing is sent until released.
  primary->coordinator.setProjectHold(true);
  CHECK(primary->link.start(primarySettings, &error));
  CHECK(secondary->link.start(secondarySettings, &error));
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 3000));
  waitFor([] { return false; }, 500);
  CHECK(secondary->host.project.isEmpty());
  primary->coordinator.setProjectHold(false);
  CHECK(waitFor([&] { return !secondary->host.project.isEmpty(); }, 2000));
  // OFF AIR and in step: takeover readiness OK on both PCs.
  CHECK(waitFor([&] {
    return primary->coordinator.readiness().ready() && secondary->coordinator.readiness().ready();
  }, 3000));
  // The follower's audio output fails: NOT READY on both PCs.
  secondary->host.state.audioReady = false;
  CHECK(waitFor([&] {
    return primary->coordinator.readiness().issues == TakeoverReadiness::Audio &&
           secondary->coordinator.readiness().issues == TakeoverReadiness::Audio;
  }, 3000));
  secondary->host.state.audioReady = true;
  CHECK(waitFor([&] { return primary->coordinator.readiness().ready(); }, 3000));

  // The primary plays a clip ON AIR (its position runs with the clock).
  QElapsedTimer clock;
  clock.start();
  std::atomic<qint64> frozenAt{-1};
  primary->host.state.onAirItemId = 1;
  primary->host.state.playing = true;
  primary->host.state.mediaTimed = true;
  primary->host.positionClock = [&] {
    const qint64 frozen = frozenAt.load();
    return frozen >= 0 ? frozen : 10000 + clock.elapsed();
  };
  primary->coordinator.localOperation(QStringLiteral("TakeSelectedOnAir"), {},
                                      {{QStringLiteral("selected"), QStringLiteral("1")}});
  CHECK(waitFor([&] { return secondary->host.state.onAirItemId == 1; }, 2000));
  // Healthy playback: no takeover.
  waitFor([] { return false; }, 3000);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Following);
  CHECK(!secondary->coordinator.leaderUnhealthy() && secondaryFailures.isEmpty());

  // The follower is not ON AIR with the same clip: it must not take over
  // (it would switch the switcher to black / another clip).
  secondary->host.followCorrections = false;
  secondary->host.state.onAirItemId = 0;
  secondary->host.state.playing = false;
  frozenAt = 10000 + clock.elapsed();
  CHECK(waitFor([&] { return secondary->coordinator.leaderUnhealthy(); }, 5000));
  CHECK(secondaryFailures == QStringList{QStringLiteral("frozen-")});
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Following);
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Leading);
  // A new timeline (seek) on the primary: healthy again, followed again.
  primary->host.state.timelineEpoch = 2;
  frozenAt = -1;
  secondary->host.followCorrections = true;
  secondary->host.state.onAirItemId = 1;
  secondary->host.state.playing = true;
  CHECK(waitFor([&] { return !secondary->coordinator.leaderUnhealthy(); }, 3000));
  waitFor([] { return false; }, 2500);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Following);
  secondaryFailures.clear();

  // The primary's picture freezes; the app, the link and "ON AIR, playing"
  // stay alive.
  QElapsedTimer detection;
  detection.start();
  frozenAt = 10000 + clock.elapsed();
  int correctionsWhileSuspect = -1;
  CHECK(waitFor([&] {
    if (correctionsWhileSuspect < 0 && detection.elapsed() >= 900)
      correctionsWhileSuspect = secondary->host.corrections;
    return secondary->coordinator.mode() == SyncCoordinator::Mode::Leading;
  }, 5000));
  // No jump back to the frozen position while the leader is suspect.
  CHECK(correctionsWhileSuspect >= 0 && secondary->host.corrections == correctionsWhileSuspect);
  std::printf("frozen leader taken over after %lld ms\n", detection.elapsed());
  CHECK(detection.elapsed() >= 1000 && detection.elapsed() <= 3500);
  CHECK(secondaryFailures == QStringList{QStringLiteral("frozen+")});
  CHECK(secondary->coordinator.tookOver() && !secondary->host.locked);
  CHECK(secondary->coordinator.healthTakeoverReason() == QStringLiteral("frozen"));
  CHECK(secondary->host.switcher.endsWith(Role::Secondary));
  CHECK(secondary->host.state.onAirItemId == 1);  // keeps ON AIR
  // The old leader stops leading at once: demoted, following, locked.
  CHECK(waitFor([&] { return primary->coordinator.mode() == SyncCoordinator::Mode::Recovering; },
                2000));
  CHECK(primary->coordinator.demoted() && primary->host.locked);
  CHECK(primaryDemotions == QStringList{QStringLiteral("frozen")});
  CHECK(primary->coordinator.demotedReason() == QStringLiteral("frozen"));
  CHECK(!primary->coordinator.allowLocalOperation("TakeSelectedOnAir", "UI"));
  CHECK(!primary->coordinator.allowLocalOperation("RemoveItem", "UI"));
  CHECK(primary->coordinator.peerConnected());
  // Readiness: the demoted PC cannot back up (both PCs show it).
  CHECK(waitFor([&] {
    return (secondary->coordinator.readiness().issues & TakeoverReadiness::Demoted) &&
           (primary->coordinator.readiness().issues & TakeoverReadiness::Demoted);
  }, 3000));

  // No flapping: the demoted primary does not become ready by itself, even
  // when the secondary goes OFF AIR, and it never takes over by health.
  primary->host.positionClock = nullptr;
  primary->host.state.outputStalled = true;  // its own output still broken
  CHECK(!primary->coordinator.canTakeBack());
  secondary->host.state.timelineEpoch = 7;  // the new leader looks frozen to it
  secondary->host.state.mediaTimed = true;
  CHECK(waitFor([&] { return primary->coordinator.leaderUnhealthy(); }, 7000));
  waitFor([] { return false; }, 500);  // stops following, no takeover
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Recovering);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Leading);
  CHECK(!secondary->coordinator.peerReady());
  secondary->host.state.timelineEpoch.reset();
  secondary->host.state.onAirItemId = 0;
  secondary->host.state.playing = false;
  secondary->host.state.positionMs = -1;
  secondary->coordinator.localOperation(QStringLiteral("OffAir"), {}, {});
  secondary->coordinator.onAirChanged(false);
  waitFor([] { return false; }, 1500);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Leading);
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Recovering);
  CHECK(!primary->coordinator.leaderUnhealthy());

  // The secondary restarts (tookOver no longer set): the demoted primary
  // still must not lead; the new secondary leads.
  secondary->coordinator.disable();
  secondary->link.stop();
  secondary = std::make_unique<Peer>();
  secondary->host.root = secondaryRoot.path();
  secondary->host.project = projectWith({});
  secondary->coordinator.setTimingForTest(150, 300);
  secondary->coordinator.enable(Role::Secondary);
  CHECK(secondary->link.start(secondarySettings, &error));
  CHECK(waitFor([&] {
    return secondary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           primary->coordinator.mode() == SyncCoordinator::Mode::Recovering &&
           primary->coordinator.peerConnected();
  }, 5000));
  CHECK(primary->coordinator.demoted() && secondary->coordinator.tookOver());

  // The operator takes back explicitly once this PC's output works again.
  primary->host.state.outputStalled = false;
  CHECK(waitFor([&] { return primary->coordinator.canTakeBack(); }, 2000));
  primary->coordinator.requestTakeBack();
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 6000));
  CHECK(!primary->coordinator.demoted() && !secondary->coordinator.tookOver());
  CHECK(secondary->coordinator.healthTakeoverReason().isEmpty());

  primary->link.stop();
  secondary->link.stop();
  return 0;
}
}  // namespace

// VidDeck 1.26: MULTI. The secondary follows the primary's MULTI mode;
// positions on different clocks (row clock / OUT 1) are not corrected; a
// take back while a MULTI row is ON AIR waits for the next row.
int testMultiRowTakeBack() {
  QTemporaryDir primaryRoot, secondaryRoot;
  CHECK(primaryRoot.isValid() && secondaryRoot.isValid());
  const quint16 port = quint16(47900 + (QCoreApplication::applicationPid() % 400) * 4 + 2);
  LinkSettings settings;
  settings.peerHost = QStringLiteral("127.0.0.1");
  settings.port = port;
  settings.pskKey = derivePskKey(QStringLiteral("viddeck-multi"));
  const auto start = [&](Peer &peer, Role role) {
    LinkSettings s = settings;
    s.role = role;
    QString error;
    peer.coordinator.enable(role);
    return peer.link.start(s, &error);
  };
  auto primary = std::make_unique<Peer>();
  auto secondary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  secondary->host.root = secondaryRoot.path();
  primary->host.project = projectWith({});
  primary->host.multi = true;
  for (Peer *peer : {primary.get(), secondary.get()}) peer->coordinator.setTimingForTest(150, 300);
  CHECK(start(*primary, Role::Primary));
  CHECK(start(*secondary, Role::Secondary));
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 4000));
  CHECK(waitFor([&] { return secondary->host.multi; }, 3000));  // follows MULTI
  primary->host.multi = false;
  primary->coordinator.projectChanged();
  CHECK(waitFor([&] { return !secondary->host.multi; }, 3000));
  primary->host.multi = true;
  primary->coordinator.projectChanged();
  CHECK(waitFor([&] { return secondary->host.multi; }, 3000));

  // Row clock on the primary, OUT 1 position on the secondary: no seek.
  primary->host.state.onAirItemId = 1;
  primary->host.state.playing = true;
  primary->host.state.positionMs = 9000;
  primary->host.state.rowClock = true;
  secondary->host.state = primary->host.state;
  secondary->host.state.positionMs = 1000;
  secondary->host.state.rowClock = false;
  secondary->host.followCorrections = false;
  const int before = secondary->host.corrections;
  waitFor([] { return false; }, 1200);
  CHECK(secondary->host.corrections == before);
  CHECK(!primary->coordinator.peerSync().onAir);  // shown as not in step
  // Same clock: corrected as usual.
  secondary->host.state.rowClock = true;
  secondary->host.followCorrections = true;
  CHECK(waitFor([&] { return secondary->host.corrections > before; }, 3000));

  // Failover: the secondary leads, still ON AIR in a MULTI row.
  primary->link.setHeartbeatPausedForTest(true);
  CHECK(waitFor([&] { return secondary->coordinator.mode() == SyncCoordinator::Mode::Standalone; }, 2000));
  primary->coordinator.disable();
  primary->link.stop();
  secondary->host.multi = true;
  secondary->host.state.onAirItemId = 1;
  secondary->host.state.playing = true;
  secondary->host.state.rowClock = true;
  QElapsedTimer clock;
  clock.start();
  secondary->host.positionClock = [&clock] { return 3000 + clock.elapsed(); };
  primary = std::make_unique<Peer>();
  primary->host.root = primaryRoot.path();
  primary->host.project = projectWith({});
  primary->host.multi = true;
  primary->host.state.rowClock = true; // its own MULTI row clock
  primary->host.positionClock = [&clock] { return 3000 + clock.elapsed(); };
  primary->coordinator.setTimingForTest(150, 300);
  CHECK(start(*primary, Role::Primary));
  CHECK(waitFor([&] { return primary->coordinator.canTakeBack(); }, 5000));
  primary->coordinator.requestTakeBack();
  // Waits: the row is ON AIR on the secondary.
  CHECK(waitFor([&] { return secondary->coordinator.takeBackWaitingForRow(); }, 4000));
  CHECK(waitFor([&] { return primary->coordinator.takeBackWaitingForRow(); }, 2000));
  waitFor([] { return false; }, 800);
  CHECK(secondary->coordinator.mode() == SyncCoordinator::Mode::Leading);
  CHECK(primary->coordinator.mode() == SyncCoordinator::Mode::Recovering);
  // The next row starts (on both: the primary follows the TAKE).
  QElapsedTimer rowClock;
  rowClock.start();
  secondary->host.positionClock = [&rowClock] { return rowClock.elapsed(); };
  primary->host.positionClock = [&rowClock] { return rowClock.elapsed(); };
  secondary->host.state.onAirItemId = 2;
  CHECK(waitFor([&] {
    return primary->coordinator.mode() == SyncCoordinator::Mode::Leading &&
           secondary->coordinator.mode() == SyncCoordinator::Mode::Following;
  }, 6000));
  CHECK(primary->host.state.onAirItemId == 2);
  std::printf("MULTI take back handed over %lld ms into the next row\n", rowClock.elapsed());
  CHECK(rowClock.elapsed() < 5000);
  CHECK(!secondary->coordinator.takeBackWaitingForRow() && !primary->coordinator.takeBackWaitingForRow());
  primary->link.stop();
  secondary->link.stop();
  return 0;
}

int main(int argc, char **argv) {
  QCoreApplication application(argc, argv);
  if (int failed = testCrypto()) return failed;
  if (int failed = testWire()) return failed;
  if (int failed = testLeaderHealth()) return failed;
  if (int failed = testReadiness()) return failed;
  if (int failed = testFailoverSequence()) return failed;
  if (int failed = testHealthTakeover()) return failed;
  if (int failed = testMultiRowTakeBack()) return failed;
  std::printf("PASS: sync crypto, wire, failover and handover\n");
  return 0;
}
