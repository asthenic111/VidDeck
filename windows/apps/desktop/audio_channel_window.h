#pragma once

#include "audio_routing_settings.h"

#include <QWidget>

#include <array>
#include <functional>
#include <optional>

class AudioOutputDeviceMonitor;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTimer;
class QVBoxLayout;

namespace vtrpon {

// Connects the window to EDIT / ON AIR without depending on their classes.
struct AudioChannelHooks {
  std::function<std::optional<std::array<int, kAudioBusChannels>>()> editTrims;
  std::function<bool()> editTrimsEditable;
  std::function<bool(int channel, int tenthsDb)> setEditTrim;
  std::function<std::array<double, kAudioBusChannels>()> editPeaks;
  std::function<int()> editSourceChannels;
  std::function<std::array<double, kAudioBusChannels>()> onAirPeaks;
  std::function<int()> onAirSourceChannels;
  // Applies gains, matrices and delays live (PROGRAM and EDIT).
  std::function<void(const AudioRoutingConfig &)> applyRouting;
  // Device id of the main ON AIR output (empty = system default).
  std::function<QString()> programOutputName;
  // VidDeck 1.23.0: false in an Audio Only project (no NDI output, so the
  // "NDI" output device cannot be chosen).
  std::function<bool()> ndiOutputAvailable;
};

class ChannelMeterBar;

// "Audio Channels": 16 ch mixer (EDIT item trims, ON AIR master trims) and
// output routing (default stereo, or custom 16 ch routing to extra devices).
class AudioChannelWindow final : public QWidget {
  Q_OBJECT
public:
  AudioChannelWindow(AudioChannelHooks hooks, QWidget *parent = nullptr);
  ~AudioChannelWindow() override;
  void showTab(int index);
  void retranslateUi();
  // Rebuilds the output device lists (e.g. when NDI becomes (un)available).
  void refreshDeviceLists();
  // For tests and the status bar: the configuration currently saved.
  AudioRoutingConfig config() const { return config_; }

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

private:
  struct Strip {
    QLabel *number = nullptr;
    QSlider *slider = nullptr;
    QLabel *value = nullptr;
    ChannelMeterBar *meter = nullptr;
  };
  struct ExtraOutputUi {
    QWidget *box = nullptr;
    QLabel *title = nullptr;
    QCheckBox *enabled = nullptr;
    QComboBox *device = nullptr;
    QSpinBox *channels = nullptr;
    QSpinBox *delay = nullptr;
    QPushButton *remove = nullptr;
    QWidget *matrixHost = nullptr;
    QGridLayout *matrixLayout = nullptr;
    // [source row][output channel]
    QList<QList<QCheckBox *>> cells;
  };

  QWidget *buildMixerPage();
  QWidget *buildRoutingPage();
  void buildStrips(QGridLayout *grid, std::array<Strip, kAudioBusChannels> &strips, bool edit);
  void refreshMeters();
  void refreshEditStrips();
  void setStripValue(Strip &strip, int tenthsDb);
  void loadRoutingUi();
  void addExtraOutputUi(const AudioIoOutput &output);
  void rebuildMatrix(ExtraOutputUi &ui, const AudioIoOutput &output);
  AudioRoutingConfig routingFromUi() const;
  void updateRoutingEnabled();
  void updateSyncSummary();
  void populateDeviceCombo(QComboBox *combo, const QString &selectedId, const QString &name);
  void applyMasterTrims();
  void applyRouting();
  void alignDelays();
  QString programOutputLabel() const;

  AudioChannelHooks hooks_;
  AudioRoutingConfig config_;
  QTabWidget *tabs_ = nullptr;
  QTimer *meterTimer_ = nullptr;
  AudioOutputDeviceMonitor *devices_ = nullptr;
  // Mixer
  QLabel *editTitle_ = nullptr;
  QLabel *editInfo_ = nullptr;
  QLabel *onAirTitle_ = nullptr;
  QLabel *onAirInfo_ = nullptr;
  QPushButton *editReset_ = nullptr;
  QPushButton *onAirReset_ = nullptr;
  std::array<Strip, kAudioBusChannels> editStrips_{};
  std::array<Strip, kAudioBusChannels> onAirStrips_{};
  bool updatingStrips_ = false;
  // Routing
  QRadioButton *stereoMode_ = nullptr;
  QRadioButton *customMode_ = nullptr;
  QLabel *mainTitle_ = nullptr;
  QLabel *mainHint_ = nullptr;
  QLabel *mainDelayLabel_ = nullptr;
  QSpinBox *mainDelay_ = nullptr;
  QWidget *mainMatrixHost_ = nullptr;
  std::array<std::array<QCheckBox *, 2>, kAudioBusChannels> mainCells_{};
  QVBoxLayout *extraLayout_ = nullptr;
  QList<ExtraOutputUi> extras_;
  QPushButton *addOutput_ = nullptr;
  QLabel *syncTitle_ = nullptr;
  QLabel *syncSummary_ = nullptr;
  QPushButton *alignButton_ = nullptr;
  QPushButton *applyButton_ = nullptr;
  QLabel *applyStatus_ = nullptr;
  QLabel *matrixHint_ = nullptr;
  QLabel *pflLabel_ = nullptr;
  QComboBox *pflPair_ = nullptr;
};

} // namespace vtrpon
