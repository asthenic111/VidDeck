#pragma once

#include "source_timecode.h"
#include "preview_counter.h"
#include "playlist_item.h"

#include <QWidget>
#include <QColor>
#include <QJsonObject>
#include "controller_operations.h"

#include <array>
#include <optional>

class QAction;
class QImage;
class QMenu;
class AudioMeterWidget;
class QDoubleSpinBox;
class QSpinBox;
class QDialog;
class QDial;
class QLabel;
class QPaintEvent;
class AudioFaderWidget;
class QPushButton;
class RangeMarkerSlider;
class QEvent;
class QToolButton;
class QVBoxLayout;
class QTimer;
class QVariantAnimation;

class ProgramPanel final : public QWidget {
  Q_OBJECT

public:
  enum class DskCueState { Empty, Loading, Ready, Error };

  explicit ProgramPanel(QWidget *parent = nullptr,
                        ControllerOperations *operations = nullptr);
  ControllerOperations *operations() const { return operations_; }

  void setPlayerBackground(const QColor &color);
  QWidget *monitorWindow() const;
  void setFile(const QString &fileName, const QString &absolutePath);
  void clearFile();
  void setProgramFault(const QString &detail);
  void clearProgramFault();
  void setTimelineDuration(qint64 durationMs);
  void setTimelinePosition(qint64 positionMs);
  qint64 timelinePosition() const;
  bool isTimelineSliderDown() const;
  void setRangeMarkers(qint64 inPointMs, std::optional<qint64> outPointMs);
  void clearRangeMarkers();
  void setRemainingTime(qint64 remainingMs);
  // VidDeck 1.17 ShowTime: counters run Start -> End (nullopt = IN -> OUT).
  void setShowTimeRange(std::optional<PlaylistShowTimeRange> range);
  void setTotalRemainingTime(qint64 remainingMs);
  void setTotalRemainingInfinite();
  void clearTotalRemainingTime();
  bool totalModeEnabled() const;
  // VidDeck 1.36.12: counters for the ON AIR preview (PreviewCounterKind
  // mask). The total is also worked out while the preview shows it.
  void setPreviewCounterKinds(int kinds);
  bool totalRemainingNeeded() const;
  QList<vtrpon::PreviewCounterItem> previewCounters() const;
  void applyTimeSettings();
  void setEndMode(const PlaylistItemSettings &settings,
                  int currentPlayCount);
  void clearEndMode();
  void setOffAirButtonVisible(bool visible);
  void setFtbControlsVisible(bool visible);
  void setPlaybackRateControlsVisible(bool visible);
  void setPlaybackRateControlsEnabled(bool enabled);
  void setPlaybackRate(double rate);
  void setItemFaderValue(int value);
  void setItemFadeProgress(qreal progress);
  double itemGain() const;
  int itemDelayFrames() const;
  double masterGain() const;
  void setItemDelayFrames(int frames);
  bool masterFaderAtSilence() const;
  void setPlaybackState(bool hasOnAirMedia, bool playing);
  // VidDeck 1.15: playout state shown on the Stream Deck keys.
  bool hasOnAirMedia() const { return hasOnAirMedia_; }
  bool onAirPlaying() const;
  bool ftbActive() const;
  bool itemMuted() const;
  QString onAirFileName() const { return fileName_; }
  // Remaining time to OUT, or to the ShowTime End when one is set.
  qint64 remainingMs() const {
    return showTimeRange_ ? (std::max)(showTimeRange_->endMs - timelinePositionMs_, qint64{0})
                          : remainingMs_;
  }
  int itemFaderValue() const;
  int masterFaderValue() const;
  void setFtbButtonActive(bool active);
  // VidDeck: the MAL replaces the DSK controls under the ON AIR status.
  void setLibraryWidget(QWidget *widget);
  void setMasterClipLimit(bool enabled, double ceilingDb);
  void setMasterClipLimiting(bool limiting);
  void setDskSelectionAvailable(bool available);
  void setDskCueState(DskCueState state, const QString &fileName = {},
                      const QString &detail = {});
  void setDskPendingOn(bool pending);
  void setDskOn(bool on);
  void setDskPlaybackState(bool playing, bool enabled = true);
  void setMuteAppearance(bool explicitlyMuted, bool effectivelyMuted);
  void setInputSignalAppearance(bool active, bool clipped);
  bool setItemMeter(double leftPeakDb, double rightPeakDb, bool clipped,
                    double leftRmsDb = -60.0, double rightRmsDb = -60.0);
  bool setMasterMeter(double leftPeakDb, double rightPeakDb, bool clipped,
                      double leftRmsDb = -60.0, double rightRmsDb = -60.0);
  void setMomentaryLoudness(double itemLufs, double masterLufs);
  void resetAudioPresentation();
  void setPlayPauseShortcutLabel(const QString &shortcut);
  void triggerShortcutAction(ControllerOperations::Action action,
                             const char *inputSource = "Shortcut");

  // VidDeck: "2CH" in stereo mode, "16CH" in multichannel routing mode.
  void setAudioChannelMode(bool multichannel);

  // VidDeck 1.24 multi-output view: quad monitor (OUT1 top left, OUT2 top
  // right, OUT3 bottom left), three time counters, no CLIP fader, playback
  // speed or Filler Content.
  void setMultiView(bool on);
  bool multiView() const { return multiView_; }
  struct AuxTimerState {
    bool enabled = false;      // the output is configured
    bool present = false;      // a clip is on the output
    QString clip;              // "3  name"
    qint64 positionMs = -1;
    qint64 durationMs = -1;
    bool solo = false;
    // VidDeck 1.32.0: the same counter as OUT 1 (red in the last 5 s,
    // ShowTime, source timecode, ERROR).
    QString filePath;                 // for the source timecode
    qint64 mediaPositionMs = -1;      // position in the file
    std::optional<PlaylistShowTimeRange> showTime; // in file positions
    bool fault = false;               // the clip could not be played
    QString faultDetail;
    bool operator==(const AuxTimerState &) const = default;
  };
  void setAuxTimer(int deck, const AuxTimerState &state);
  // deck 0 = OUT2, 1 = OUT3; a null image shows black.
  // VidDeck 1.29: ON AIR badge of the OUT 1 quadrant (like OUT 2 / OUT 3).
  void setOut1OnAir(bool onAir);
  void setAuxPreview(int deck, const QImage &frame, bool onAir);
  // VidDeck 1.32.0: FTB darkens the OUT 2 / OUT 3 views like OUT 1.
  void setAuxFtbCoverage(double coverage);
  // VidDeck: "SINGLE" or "MULTI" (multi-output mode with outputs 2/3 on).
  void setVideoOutputMode(bool multi);
  // VidDeck 1.23.0: an Audio Only project has no external video output; the
  // button shows AUDIO and is disabled.
  void setVideoOutputAvailable(bool available);
  // VidDeck 1.28: MULTI | SINGLE shown only when multi output is configured.
  void setVideoOutputModeSwitchVisible(bool visible);

signals:
  // VidDeck 1.36.12: a value shown by previewCounters() changed.
  void previewCountersChanged();
  // VidDeck 1.24: MULTI / SINGLE buttons; frame step of output 2/3.
  void videoOutputModeRequested(bool multi);
  void auxFrameStepRequested(int deck, int frames);

  void playerBackgroundRequested(const QColor &color);
  void offAirRequested();
  void playRequested();
  void pauseRequested();
  void ftbRequested();
  void dskToggleRequested();
  void dskPlayRequested();
  void dskPauseRequested();
  void seekRequested(qint64 positionMs);
  void frameStepRequested(int frameCount);
  void channelMixerRequested();
  void videoOutputRequested();
  void itemVolumeChanged(double linearGain);
  void masterVolumeChanged(double linearGain);
  // VidDeck audio clip limit (LIMIT button; right-click sets the ceiling).
  void masterClipLimitChanged(bool enabled, double ceilingDb);
  void itemDelayChanged(int frames);
  void masterDelayChanged(int frames);
  void masterMuteChanged(bool muted);
  void itemMuteChanged(bool muted);
  void playbackRateRequested(double rate);

protected:
  void changeEvent(QEvent *event) override;
  void paintEvent(QPaintEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  ControllerOperations *operations_ = nullptr;
  QColor playerBackgroundColor_{Qt::black};
  QToolButton *backgroundColorButton_ = nullptr;
  QMenu *backgroundColorMenu_ = nullptr;
  std::array<QAction *, 4> backgroundColorActions_{};
  QAction *backgroundColorTitleAction_ = nullptr;
  QAction *otherBackgroundColorAction_ = nullptr;
  struct FadeControlWidgets {
    QWidget *control = nullptr;
    QPushButton *button = nullptr;
    QDoubleSpinBox *durationSpinBox = nullptr;
    QToolButton *increaseButton = nullptr;
    QToolButton *decreaseButton = nullptr;
    double durationSeconds = 0.0;
  };

  enum class ManualFadeTarget { None, Item, Master };

  FadeControlWidgets createFadeControl(const QString &objectNamePrefix,
                                       const QString &buttonText,
                                       QWidget *parent);
  void retranslateFadeControl(FadeControlWidgets &control,
                              const QString &channelName,
                              const QString &fadeName);
  void startManualFade(AudioFaderWidget *fader, QPushButton *button,
                       double durationSeconds, double targetGain,
                       ManualFadeTarget target);
  void cancelManualFade();
  void handleUserFaderOperation(AudioFaderWidget *fader);
  void retranslateUi();
  void updateBackgroundPresentation();
  void updateFilePresentation();
  void updateRemainingPresentation();
  void updateRemainingLabel();
  struct RemainingDisplay {
    QString value;
    bool alert = false;
    bool infinite = false;
  };
  // The remaining (or total) time as REMAIN TIMER shows it.
  RemainingDisplay remainingDisplay(bool totalMode) const;
  void emitPreviewCounters();
  void applyTimeModeTexts();
  QPushButton *timeModeButton_ = nullptr;
  QLabel *remainingTimeTitle_ = nullptr;
  QPushButton *frameBackButton_ = nullptr;
  QPushButton *frameForwardButton_ = nullptr;
  vtrpon::DeckTimeMode timeMode_ = vtrpon::DeckTimeMode::Remaining;
  vtrpon::SourceTimecodeInfo sourceTimecode_;
  qint64 timelinePositionMs_ = 0;
  void updateEndModePresentation();
  void updateDskControls();

  QWidget *monitorWindow_ = nullptr;
  QLabel *inputSignalIndicator_ = nullptr;
  QLabel *fileLabel_ = nullptr;
  QLabel *remainingTimeLabel_ = nullptr;
  QPushButton *totalModeButton_ = nullptr;
  QLabel *endModeLabel_ = nullptr;
  QWidget *playbackRatePanel_ = nullptr;
  QWidget *ftbPanel_ = nullptr;
  QVBoxLayout *libraryHost_ = nullptr;
  QPushButton *limitButton_ = nullptr;
  QPushButton *channelMixerButton_ = nullptr;
  QPushButton *videoOutputButton_ = nullptr;  // SINGLE
  QPushButton *multiOutputButton_ = nullptr;  // MULTI (VidDeck 1.24)
  bool multiView_ = false;
  QWidget *quadHost_ = nullptr;
  // VidDeck 1.34.0: nothing is drawn over the 4-split pictures; the empty
  // fourth quadrant shows a 2x2 map of where OUT 1 / 2 / 3 are.
  QWidget *quadLegend_ = nullptr;
  bool out1OnAir_ = false;
  QLabel *out1TimerTag_ = nullptr;
  std::array<QWidget *, 2> auxMonitors_{};
  std::array<QWidget *, 2> auxTimerPanels_{};
  std::array<QLabel *, 2> auxTimerClips_{};
  std::array<QLabel *, 2> auxTimerValues_{};
  std::array<QWidget *, 2> auxTimerBars_{};
  std::array<AuxTimerState, 2> auxTimers_{};
  std::array<QString, 2> auxTimecodePaths_{};
  std::array<vtrpon::SourceTimecodeInfo, 2> auxTimecodes_{};
  QList<QWidget *> itemColumnWidgets_;
  QWidget *libraryWidget_ = nullptr;
  void layoutQuadMonitor();
  void updateAuxTimer(int deck);
  bool videoOutputAvailable_ = true;
  bool videoOutputMulti_ = false;
  bool videoOutputSwitchVisible_ = false;
  QPushButton *itemMuteButton_ = nullptr;
  double limitCeilingDb_ = -1.0;
  void updateLimitPresentation();
  QLabel *playbackRateTitle_ = nullptr;
  std::array<QPushButton *, 7> playbackRateButtons_{};
  AudioMeterWidget *itemMeter_ = nullptr;
  QWidget *audioStrip_ = nullptr;
  AudioMeterWidget *masterMeter_ = nullptr;
  AudioFaderWidget *itemFader_ = nullptr;
  AudioFaderWidget *masterFader_ = nullptr;
  QSpinBox *itemDelaySpin_ = nullptr;
  QSpinBox *masterDelaySpin_ = nullptr;
  FadeControlWidgets itemFadeInControl_;
  FadeControlWidgets itemFadeOutControl_;
  FadeControlWidgets masterFadeInControl_;
  FadeControlWidgets masterFadeOutControl_;
  QVariantAnimation *manualFadeAnimation_ = nullptr;
  QPushButton *activeFadeButton_ = nullptr;
  RangeMarkerSlider *seekBar_ = nullptr;
  QPushButton *offAirButton_ = nullptr;
  QPushButton *ftbButton_ = nullptr;
  QPushButton *dskOnButton_ = nullptr;
  QPushButton *dskPlayButton_ = nullptr;
  QPushButton *dskPauseButton_ = nullptr;
  QPushButton *pauseButton_ = nullptr;
  QPushButton *muteButton_ = nullptr;
  QPushButton *playButton_ = nullptr;
  DskCueState dskCueState_ = DskCueState::Empty;
  bool dskSelectionAvailable_ = false;
  bool dskPendingOn_ = false;
  bool dskOn_ = false;
  bool dskPlaying_ = false;
  bool dskTransportEnabled_ = true;
  QString dskFileName_;
  QString dskDetail_;
  QString fileName_;
  QString fileAbsolutePath_;
  QString programFaultDetail_;
  QString playPauseShortcut_;
  qint64 remainingMs_ = 0;
  std::optional<qint64> totalRemainingMs_ = std::nullopt;
  std::optional<PlaylistShowTimeRange> showTimeRange_ = std::nullopt;
  double playbackRate_ = 1.0;
  std::optional<PlaylistItemSettings> endModeSettings_ = std::nullopt;
  int currentPlayCount_ = 0;
  bool hasOnAirMedia_ = false;
  bool ftbControlsEnabled_ = true;
  bool programFault_ = false;
  bool totalRemainingInfinite_ = false;
  int previewCounterKinds_ = 0;
  QList<vtrpon::PreviewCounterItem> lastPreviewCounters_;
  bool inputSignalActive_ = false;
  bool inputSignalClipped_ = false;
  double itemNominalGain_ = 1.0;
  ManualFadeTarget manualFadeTarget_ = ManualFadeTarget::None;
  bool itemAudioAutomationOverridden_ = false;
};
