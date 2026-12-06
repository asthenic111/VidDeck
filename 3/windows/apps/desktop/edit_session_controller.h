#pragma once

#include "audio_routing_settings.h"
#include <array>
#include <optional>
#include "edit_player.h"
#include "playlist_item.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <optional>
#include <functional>
#include <memory>
#include <vector>

class EditPanel;
class PlaylistModel;
class PlaylistPanel;
class EditPflOutput;

class EditSessionController final : public QObject {
  Q_OBJECT

public:
  EditSessionController(EditPanel *panel, PlaylistPanel *playlistPanel,
                        PlaylistModel *playlistModel,
                        QObject *parent = nullptr);
  ~EditSessionController() override;

  VideoFrameCapture captureStillFrame() const { return player_.captureStillFrame(); }
  bool isAvailable() const;
  // Settings shown in EDIT (saved item + unapplied draft).
  std::optional<PlaylistItemSettings> editorSettings() const;
  bool prepareForItemRemoval(quint64 itemId);
  bool deferItemRemoval(quint64 itemId, std::function<void()> continuation);
  void refreshWindowHandle();
  void shutdown();
  void requestShutdown();
  bool shutdownComplete() const;
  void setPflOutputDeviceId(const QString &id);
  void setPflEnabled(bool enabled);

signals:
  void pflRequested(bool enabled);
  void pflOutputError(const QString &message);

public slots:
  void toggleStartMode();
  void toggleFadeOut();
  bool resetEditor();
  // VidDeck 1.16: EDIT changes are kept as a draft; Apply saves them to the
  // item and clears EDIT. Unloading EDIT without Apply discards them.
  void applySettings();
  // VidDeck 1.16.1: the clip is about to go ON AIR. If it is open in EDIT,
  // apply the unsaved settings and clear EDIT; returns true when it was.
  bool applyBeforeOnAir(quint64 itemId);
  void loadSelectedItem();
  // VidDeck MAL: opens a library clip (not a playlist row) in EDIT.
  // VidDeck 1.25: MULTI row timing of the EDIT clip (draft, like the others).
  void setRowTiming(PlaylistRowTiming timing);
  void setRowStart(qint64 startMs);
  void setRowLength(PlaylistRowLength length);
  quint64 editItemId() const { return editItemId_; }
  void loadItemById(quint64 itemId);
  void play();
  void pause();
  void stopPlayback();
  void jumpToStart();
  void jumpToIn();
  void jumpToOut();
  void jumpToEnd();
  void startScanBackward();
  void startScanForward();
  void stopScan();
  void setInPoint();
  void setOutPoint();
  void setInPointTime(qint64 positionMs);
  void setOutPointTime(qint64 positionMs);
  void setStartMode(PlaylistStartMode mode);
  void setEndMode(PlaylistEndMode mode);
  void setGotoTarget(quint64 itemId);
  void setRepeatOptions(int count, PlaylistRepeatEndMode endMode);
  void setFadeIn(bool enabled, qint64 durationMs);
  void setFadeOut(bool enabled, qint64 durationMs);
  void setEndCrossfade(bool enabled, qint64 durationMs);
  void setNominalVolume(int volumeTenthsDb);
  void setNominalDelayFrames(int frames);
  void setAspectMode(PlaylistAspectMode mode);
  void seek(qint64 positionMs);
  void stepFrames(int frameCount);
  // VidDeck 16 ch: per-channel trims of the item in EDIT.
  bool setChannelTrim(int channel, int tenthsDb);
  std::optional<std::array<int, 16>> channelTrims() const;
  bool channelTrimsEditable() const;
  std::array<double, 16> channelPeaksDb() const;
  int sourceChannels() const;
  // VidDeck 1.8: channel check boxes in EDIT (channel 0-15).
  void setAudioChannelEnabled(int channel, bool enabled);
  // VidDeck 1.11: playlist / Filler thumbnail frame (nullopt = automatic).
  void setThumbnailCurrent();
  void setThumbnailPosition(qint64 positionMs);
  void setThumbnailAuto();
  // VidDeck 1.17 ShowTime: Start (start = true) or End of the counters.
  // positionMs nullopt = the current EDIT position; reset = follow IN / OUT.
  void setShowTimePoint(bool start, std::optional<qint64> positionMs, bool reset);
  void applyAudioRouting(const vtrpon::AudioRoutingConfig &config);

private:
  // The loaded item with the unapplied EDIT draft on top.
  std::optional<PlaylistItemState> editState() const;
  bool storeDraft(const PlaylistItemSettings &settings);
  void discardDraft();
  bool hasUnappliedChanges() const;
  bool editIsOnAir() const;
  void commitDraftAndRelease();
  bool editSettingsLocked() const;
  // loading: the new clip is shown while its file is still preparing.
  void presentEditorState(bool loading);
  void updateAudioChannelPanel();
  void updateThumbnailPanel();
  void applyThumbnailPosition(std::optional<qint64> positionMs);
  void loadItem(quint64 itemId, const QString &path);
  void updateEditorState();
  void setSelectedEditPoint(
      bool setInPoint,
      std::optional<qint64> requestedPositionMs = std::nullopt);
  void requestSeek(qint64 positionMs, const QString &name);
  void startScan(int direction);
  bool stopScanInternal(bool boundaryReached = false);
  void runTransport(const QString &name, bool succeeded);
  void resetAudioPresentation();
  void updateInputSignalIndicator(const EditPlayer::AudioLevel &inputLevel);
  void updateUi();

  QPointer<EditPanel> panel_;
  QPointer<PlaylistPanel> playlistPanel_;
  QPointer<PlaylistModel> playlistModel_;
  EditPlayer player_;
  int shownSourceChannels_ = -1;
  EditPflOutput *pflOutput_ = nullptr;
  int appliedPflChannelOffset_ = vtrpon::savedAudioRoutingConfig().pflChannelOffset;
  QTimer timer_;
  std::optional<qint64> pendingSeekMs_ = std::nullopt;
  bool pendingSeekAccurate_ = false;
  std::optional<qint64> seekLockMs_ = std::nullopt;
  std::optional<qint64> reverseScanPositionMs_ = std::nullopt;
  QElapsedTimer reverseScanElapsed_;
  QElapsedTimer inputSignalClock_;
  qint64 inputSignalUntilMs_ = 0;
  qint64 inputClipUntilMs_ = 0;
  qint64 reverseScanBasePositionMs_ = 0;
  int seekLockTicks_ = 0;
  qint64 seekLockToleranceMs_ = 1000;
  int suppressScanEosTicks_ = 0;
  quint64 editItemId_ = 0;
  std::optional<PlaylistItemSettings> draft_;
  std::optional<PlaylistItemSettings> draftBase_;
  QString editFileName_;
  int scanDirection_ = 0;
  bool resumeAfterScan_ = false;
  bool shutdown_ = false;
  bool loadPending_ = false;
  bool mediaOfflineShown_ = false;
  quint64 removalPendingId_ = 0;
  std::vector<std::function<void()>> removalContinuations_;
};
