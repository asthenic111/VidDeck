#pragma once

// VidDeck redundancy in the running application: implements SyncHost on top
// of the playlist model and the ON AIR controller, owns the link, the
// coordinator and the media transfer, and shows the state (banner and the
// footer label). Nothing runs until the user enables it in Settings.

#include "controller_operations.h"
#include "sync_coordinator.h"
#include "sync_link.h"
#include "sync_media_transfer.h"
#include "sync_settings.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>

#include <functional>

class PlaylistModel;
class PlaylistPanel;
class ProgramPlayoutController;
class UserInfoCenter;
class QLabel;
class QPushButton;
class QWidget;
namespace vtrpon {
class SwitcherController;
}

class SyncRuntime final : public QObject, public vtrpon::sync::SyncHost {
  Q_OBJECT
public:
  struct Dependencies {
    ControllerOperations *operations = nullptr;
    PlaylistModel *model = nullptr;
    PlaylistPanel *playlistPanel = nullptr;
    ProgramPlayoutController *program = nullptr;
    vtrpon::SwitcherController *switcher = nullptr;
    UserInfoCenter *userInfo = nullptr;
  };
  SyncRuntime(const Dependencies &dependencies, QObject *parent = nullptr);
  ~SyncRuntime() override;

  // Reads the saved settings and starts or stops redundancy.
  void applySettings();
  void shutdown();
  bool active() const { return settings_.enabled; }
  QString statusLine() const;
  QString footerText() const;  // VidDeck 1.35.4: short form for the status bar (lamps only since 1.39.5)
  bool recentSeek() const;     // VidDeck 1.35.4: SEEK mark in the footer
  // Widgets placed by the main window.
  QWidget *createBanner(QWidget *parent);
  QLabel *createFooterLabel(QWidget *parent);
  // VidDeck 1.39.5: the redundancy messages for the footer message area.
  QLabel *createFooterMessageLabel(QWidget *parent);
  QStringList footerMessages() const;
  // The playlist changed locally (any model signal).
  void projectEdited();
  // VidDeck MAL: TAKE / RETURN are not ControllerOperations.
  bool libraryTake(quint64 itemId);
  bool libraryReturn();
  // VidDeck 1.23.2: after the other PC took over because this PC's ON AIR
  // output failed, opening / creating / restoring a project is refused
  // here (shows why). Returns true when the change may go ahead.
  bool allowProjectChange();
  // VidDeck 1.23.2 startup: `decided` once the session decided who leads
  // (or redundancy is off); `peerLeads` when this PC follows the other PC
  // and so takes its project instead of opening one.
  void startupPeerState(bool *decided, bool *peerLeads) const;
  // This PC follows the other PC (its project comes from there).
  bool followingPeer() const;
  // While held the project is not sent to the other PC (startup project
  // still loading); see SyncCoordinator::setProjectHold.
  void setProjectHold(bool hold) { coordinator_.setProjectHold(hold); }
  // "Takeover: OK" / "Takeover: NOT READY (...)"; empty when off.
  QString readinessText() const;

  // SyncHost
  vtrpon::sync::PlayoutState playoutState() const override;
  QByteArray projectJson() const override;
  bool applyProjectJson(const QByteArray &json, QString *error) override;
  bool executeOperation(const QString &action, const QVariantList &arguments,
                        const QJsonObject &context) override;
  void correctPlayout(const vtrpon::sync::PlayoutState &target) override;
  void setFollowerLock(bool locked) override;
  void selectSwitcherInput(vtrpon::sync::Role active) override;
  QString syncRoot() const override { return settings_.syncRoot; }
  void applyStandby(quint64 itemId) override;
  void remoteSwitcherTake() override;
  bool projectAudioOnly() const override { return audioOnlyProvider ? audioOnlyProvider() : false; }
  void applyPeerAudioOnly(bool audioOnly) override { emit peerAudioOnlyReceived(audioOnly); }
  // VidDeck 1.23.0: the mode of the open project (set by the main window).
  std::function<bool()> audioOnlyProvider;
  // VidDeck 1.26: MULTI rows are on (set by the main window).
  std::function<bool()> multiProvider;
  bool projectMulti() const override { return multiProvider ? multiProvider() : false; }
  void applyPeerMulti(bool multi) override { emit peerMultiReceived(multi); }

signals:
  // The peer's project replaced this PC's: the main window forgets the
  // local project file so Save does not overwrite it.
  void projectReplaced();
  // The primary's project mode arrived (secondary only).
  void peerAudioOnlyReceived(bool audioOnly);
  // The primary's MULTI mode arrived (secondary only).
  void peerMultiReceived(bool multi);

private:
  void applySwitcherRedundancy();
  bool switcherReadyForTakeover() const;
  QString problemText(const QString &problemId) const;
  QString demotedText() const;
  bool allowTopLevel(ControllerOperations::Action action, const char *source);
  QJsonObject operationContext() const;
  bool selectItem(quint64 itemId);
  bool run(ControllerOperations::Action action, const QVariantList &arguments = {});
  QStringList projectMediaPaths() const;
  bool pathOnAir(const QString &path) const;
  void updateIndicators();
  void updateFooter();  // VidDeck 1.35.4: footer only (refreshed every 500 ms)
  QString footerTooltipText() const;  // VidDeck 1.39.5
  QString syncDetail(bool *warning) const;
  QString asyncReasons() const;
  // 1.18: the primary is following a secondary that took over.
  void maybeOfferTakeBack(bool requested = false);

  Dependencies deps_;
  vtrpon::sync::SyncSettings settings_;
  // Key the link was started with: a new passphrase alone must restart it.
  QByteArray appliedKey_;
  vtrpon::sync::SyncLink link_;
  vtrpon::sync::SyncCoordinator coordinator_;
  vtrpon::sync::SyncMediaTransfer transfer_;
  bool ftb_ = false;
  bool shutDown_ = false;
  QPointer<ControllerOperations> operationsGuard_;
  bool locked_ = false;
  bool applyingProject_ = false;
  bool projectReplacedOnce_ = false;
  bool peerWasConnected_ = false;
  qint64 lastLockNoticeMs_ = 0;
  QJsonObject pendingContext_;
  QPointer<QWidget> banner_;
  QPointer<QLabel> bannerLabel_;
  QPointer<QLabel> footerLabel_;
  QPointer<QLabel> footerMessageLabel_;
  QPointer<QPushButton> takeBackButton_;
  bool appInactiveSeen_ = false;
  bool takeBackOffered_ = false;
  bool takeBackDialogOpen_ = false;
};
