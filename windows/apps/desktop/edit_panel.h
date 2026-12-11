#pragma once

#include "playlist_item.h"
#include "language_text.h"

#include <QList>
#include <QImage>
#include <QSet>
#include <QWidget>
#include "controller_operations.h"
#include "source_timecode.h"

#include <optional>

class AudioMeterWidget;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPaintEvent;
class QSpinBox;
class AudioFaderWidget;
class QPushButton;
class QToolButton;
class RangeMarkerSlider;
class AudioWaveformWidget;
class UserInfoCenter;
class QEvent;

class EditPanel final : public QWidget {
  Q_OBJECT

public:
  explicit EditPanel(UserInfoCenter *userInfoCenter,
                     QWidget *parent = nullptr,
                     ControllerOperations *operations = nullptr);

  QWidget *videoSurface() const;
  void setFile(const QString &fileName, const QString &absolutePath);
  void clearFile();
  void setStatus(const QString &text, bool error = false);
  void setStatus(const vtrpon::LocalizedText &text, bool error = false);
  void setStatusToolTip(const QString &text);
  void setTransportEnabled(bool enabled);
  void setPlaybackState(bool playbackActive);
  void setEditorState(const std::optional<PlaylistItemSettings> &settings,
                      bool editPointsEnabled, bool otherSettingsEnabled,
                      const QList<PlaylistItemState> &gotoTargets = {},
                      const QSet<quint64> &offlineGotoTargets = {});
  void setGotoTargetOffline(quint64 itemId, bool offline);
  void resetForLoadedMedia();
  void setTimelineDuration(qint64 durationMs);
  void setTimelinePosition(qint64 positionMs);
  QString timeDisplayText() const;
  bool isTimelineSliderDown() const;
  void setAudioLevel(double leftPeakDb, double rightPeakDb, bool clipped,
                     double leftRmsDb = -60.0, double rightRmsDb = -60.0);
  void setMomentaryLoudness(double lufs);
  void setInputSignalAppearance(bool active, bool clipped);
  void resetAudioPresentation();
  int nominalVolumeValue() const;
  void setPflState(bool enabled, bool canEnable, const QString &status);
  // VidDeck 1.8: channels of the EDIT media (0 = no audio) and the checked
  // (playing) channels, bit i = channel i + 1.
  void setAudioChannelState(int sourceChannels, int enabledMask, bool editable);
  // VidDeck 1.11: frame used for the playlist / Filler thumbnail.
  void setThumbnailState(std::optional<qint64> positionMs, bool editable);
  // VidDeck 1.16: Apply saves the EDIT draft; pending = unapplied changes.
  void setApplyState(bool enabled, bool pending);
  // VidDeck 1.25 (MULTI): the clip belongs to a row whose other clips are at
  // most othersLongestMs long; nullopt hides the MULTI ROW section.
  // VidDeck 1.25/1.26: the row of the EDIT clip (MULTI); nullopt hides the
  // MULTI ROW section.
  struct RowContext {
    qint64 othersLongestMs = 0; // longest other clip of the row
    bool mainClip = false;      // the EDIT clip is the OUT 1 clip
    bool out1Length = false;    // saved row length of the OUT 1 clip
    qint64 out1Ms = -1;         // OUT 1 length
    bool operator==(const RowContext &) const = default;
  };
  void setRowTimingContext(std::optional<RowContext> context);

signals:
  void applyRequested();
  void thumbnailCurrentRequested();
  void thumbnailPositionRequested(qint64 positionMs);
  void thumbnailAutoRequested();
  // VidDeck 1.17 ShowTime (start = true: Start, false: End).
  void showPointCurrentRequested(bool start);
  void showPointTimeRequested(bool start, qint64 positionMs);
  void showPointResetRequested(bool start);
  void audioChannelEnabledRequested(int channel, bool enabled);
  void playRequested();
  void pflRequested(bool enabled);
  void pauseRequested();
  void stopRequested();
  void jumpToStartRequested();
  void jumpToInRequested();
  void jumpToOutRequested();
  void jumpToEndRequested();
  void scanBackwardRequested();
  void scanForwardRequested();
  void scanStopRequested();
  void setInRequested();
  void setOutRequested();
  void inPointTimeRequested(qint64 positionMs);
  void outPointTimeRequested(qint64 positionMs);
  void startModeRequested(PlaylistStartMode mode);
  void endModeRequested(PlaylistEndMode mode);
  void gotoTargetRequested(quint64 itemId);
  void repeatOptionsRequested(int count, PlaylistRepeatEndMode endMode);
  void fadeInRequested(bool enabled, qint64 durationMs);
  void fadeOutRequested(bool enabled, qint64 durationMs);
  void endCrossfadeRequested(bool enabled, qint64 durationMs);
  void nominalVolumeRequested(int volumeTenthsDb);
  void nominalDelayRequested(int frames);
  void aspectModeRequested(PlaylistAspectMode mode);
  void rowTimingRequested(PlaylistRowTiming timing);
  void rowStartRequested(qint64 startMs);
  void rowLengthRequested(PlaylistRowLength length);
  void seekRequested(qint64 positionMs);
  void frameStepRequested(int frameCount);

protected:
  void changeEvent(QEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

private:
    ControllerOperations *operations_ = nullptr;
  void retranslateUi();
  void commitEditPointTime(QLineEdit *editor, bool inPoint);
  void commitShowPointTime(bool start);
  void updateShowPointDisplays();
  // VidDeck 1.17: Start / End of the EDIT counter, nullopt = no ShowTime.
  std::optional<PlaylistShowTimeRange> showTimeRange() const;
  void updateEditPointTimeDisplays();
  void updateEditPointButtonAppearance();
  void updateFilePresentation();
  void updateGotoTargetItems(quint64 selectedTargetItemId);
  void updateGotoTargetAvailability(int index, const PlaylistItemState &target);
  void updateRepeatEndModeItems(PlaylistRepeatEndMode selectedMode);
  void updateTimeDisplay();
  void updateRowTimingPresentation();
  void applyTimeModeTexts();
  QLabel *timeDisplay_ = nullptr;
  QPushButton *timeModeButton_ = nullptr;
  QPushButton *frameBackButton_ = nullptr;
  QPushButton *frameForwardButton_ = nullptr;
  vtrpon::DeckTimeMode timeMode_ = vtrpon::DeckTimeMode::Elapsed;
  vtrpon::SourceTimecodeInfo sourceTimecode_;
  qint64 timelinePositionMs_ = 0;
  bool nominalSettingsEnabled_ = false;
  bool pflRequestedEnabled_ = false;
  bool pflAvailable_ = false;

  QWidget *videoMonitor_ = nullptr;
  QWidget *videoSurface_ = nullptr;
  AudioMeterWidget *meter_ = nullptr;
  QLabel *inputSignalIndicator_ = nullptr;
  QLabel *fileLabel_ = nullptr;
  AudioFaderWidget *nominalVolumeFader_ = nullptr;
  QSpinBox *nominalDelaySpin_ = nullptr;
  QPushButton *pflButton_ = nullptr;
  QLabel *audioChannelInfo_ = nullptr;
  std::array<QCheckBox *, 16> audioChannelBoxes_{};
  int audioChannelCount_ = 0;
  int audioChannelMask_ = 0;
  bool audioChannelEditable_ = false;
  QPushButton *thumbnailCurrentButton_ = nullptr;
  QLineEdit *thumbnailTimeEdit_ = nullptr;
  QPushButton *thumbnailAutoButton_ = nullptr;
  QPushButton *applyButton_ = nullptr;
  std::optional<qint64> thumbnailPositionMs_;
  bool thumbnailEditable_ = false;
  UserInfoCenter *userInfoCenter_ = nullptr;
  QString pendingStatusDetail_;
  QString fileName_;
  QString fileAbsolutePath_;
  RangeMarkerSlider *seekBar_ = nullptr;
  AudioWaveformWidget *waveform_ = nullptr;
  QPushButton *jumpToStartButton_ = nullptr;
  QPushButton *jumpToInButton_ = nullptr;
  QPushButton *rewindButton_ = nullptr;
  QPushButton *playButton_ = nullptr;
  QPushButton *pauseButton_ = nullptr;
  QPushButton *forwardButton_ = nullptr;
  QPushButton *jumpToOutButton_ = nullptr;
  QPushButton *jumpToEndButton_ = nullptr;
  QPushButton *inButton_ = nullptr;
  QPushButton *outButton_ = nullptr;
  QLineEdit *inPointTimeEdit_ = nullptr;
  QLineEdit *outPointTimeEdit_ = nullptr;
  QPushButton *showStartButton_ = nullptr;
  QPushButton *showEndButton_ = nullptr;
  QLineEdit *showStartTimeEdit_ = nullptr;
  QLineEdit *showEndTimeEdit_ = nullptr;
  bool showPointsEditable_ = false;
  QPushButton *startPauseButton_ = nullptr;
  QPushButton *startPlayButton_ = nullptr;
  QPushButton *endStopButton_ = nullptr;
  QPushButton *endPauseButton_ = nullptr;
  QPushButton *endRepeatButton_ = nullptr;
  QPushButton *endNextButton_ = nullptr;
  QPushButton *endGotoButton_ = nullptr;
  QCheckBox *fadeInCheckBox_ = nullptr;
  QWidget *fadeInDurationControl_ = nullptr;
  QDoubleSpinBox *fadeInDurationSpinBox_ = nullptr;
  QToolButton *fadeInDurationIncreaseButton_ = nullptr;
  QToolButton *fadeInDurationDecreaseButton_ = nullptr;
  QCheckBox *fadeOutCheckBox_ = nullptr;
  QWidget *fadeOutDurationControl_ = nullptr;
  QDoubleSpinBox *fadeOutDurationSpinBox_ = nullptr;
  QToolButton *fadeOutDurationIncreaseButton_ = nullptr;
  QToolButton *fadeOutDurationDecreaseButton_ = nullptr;
  QCheckBox *endCrossfadeCheckBox_ = nullptr;
  QWidget *endCrossfadeDurationControl_ = nullptr;
  QDoubleSpinBox *endCrossfadeDurationSpinBox_ = nullptr;
  QToolButton *endCrossfadeDurationIncreaseButton_ = nullptr;
  QToolButton *endCrossfadeDurationDecreaseButton_ = nullptr;
  QLabel *gotoTargetLabel_ = nullptr;
  QComboBox *gotoTargetComboBox_ = nullptr;
  QLabel *repeatOptionLabel_ = nullptr;
  QLabel *repeatCountLabel_ = nullptr;
  QSpinBox *repeatCountSpinBox_ = nullptr;
  QWidget *repeatCountControl_ = nullptr;
  QToolButton *repeatCountIncreaseButton_ = nullptr;
  QToolButton *repeatCountDecreaseButton_ = nullptr;
  QLabel *repeatEndModeLabel_ = nullptr;
  QComboBox *repeatEndModeComboBox_ = nullptr;
  QLabel *aspectModeLabel_ = nullptr;
  QComboBox *aspectModeComboBox_ = nullptr;
  QWidget *rowTimingPanel_ = nullptr;
  QPushButton *rowOnceButton_ = nullptr;
  QPushButton *rowRepeatButton_ = nullptr;
  QLabel *rowStartLabel_ = nullptr;
  QLineEdit *rowStartEdit_ = nullptr;
  QLabel *rowInfoLabel_ = nullptr;
  std::optional<RowContext> rowContext_;
  QWidget *rowLengthRow_ = nullptr;
  QLabel *rowLengthLabel_ = nullptr;
  QPushButton *rowLengthLongestButton_ = nullptr;
  QPushButton *rowLengthOut1Button_ = nullptr;
  bool rowTimingEditable_ = false;
  QList<PlaylistItemState> gotoTargets_;
  QSet<quint64> offlineGotoTargets_;
  std::optional<PlaylistItemSettings> displayedSettings_ = std::nullopt;
  qint64 timelineDurationMs_ = -1;
  double audioLeftPeakDb_ = -60.0;
  double audioRightPeakDb_ = -60.0;
  double audioLeftRmsDb_ = -60.0;
  double audioRightRmsDb_ = -60.0;
  bool audioClipped_ = false;
  bool inputSignalActive_ = false;
  bool inputSignalClipped_ = false;
  int wheelAngleRemainder_ = 0;
};
