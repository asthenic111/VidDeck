#pragma once

#include "switcher_control.h"

class QLineEdit;

#include <QDialog>
#include <QColor>
#include <QPointer>

class AudioOutputDeviceMonitor;
class QCheckBox;
class QComboBox;
class QEvent;
class QGroupBox;
class QFontComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSettings;
class QShowEvent;
class QSpinBox;
class QSlider;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QTableWidget;
class TestPatternSettingsPage;
class NetworkVideoSettingsPage;
class QVBoxLayout;
enum class PlaylistEditActivationMode : int;

namespace vtrpon {
class MidiControlInput;
class MidiControlSettingsPage;
class StreamDeckController;
class StreamDeckSettingsPage;
struct SwitcherControlSettings;
class SwitcherController;
class UiLanguageManager;
PlaylistEditActivationMode
loadPlaylistEditActivationMode(const QSettings &settings);
bool loadAutoSelectNextItemAfterOnAir(const QSettings &settings);
bool loadPreferAudioAlbumArt(const QSettings &settings);
bool savePlaylistSettings(QSettings &settings,
                          PlaylistEditActivationMode editActivationMode,
                          bool autoSelectNextItemAfterOnAir,
                          bool preferAudioAlbumArt);
bool loadAllowSameItemOnAirRetake(const QSettings &settings);
bool loadOnAirToggleMode(const QSettings &settings);
bool loadShowPlaybackRateControls(const QSettings &settings);
bool loadDisableFtbButton(const QSettings &settings);
bool saveOnAirSettings(QSettings &settings,
                       bool allowSameItemOnAirRetake,
                       bool showPlaybackRateControls, bool disableFtbButton,
                       bool toggleMode = false);
}

class AddonManagementPage;

class SyncSettingsPage;
class ControllerSettingsDialog final : public QDialog {
  Q_OBJECT

public:
  ControllerSettingsDialog(vtrpon::SwitcherController *switcherController,
                           vtrpon::UiLanguageManager *languageManager,
                           QWidget *parent = nullptr);

  static PlaylistEditActivationMode savedPlaylistEditActivationMode();
  static bool savedAutoSelectNextItemAfterOnAir();
  static bool savedPreferAudioAlbumArt();
  static bool savedAllowSameItemOnAirRetake();
  static bool savedOnAirToggleMode();
  bool onAirToggleMode() const;
  static bool savedShowPlaybackRateControls();
  static bool savedDisableFtbButton();
  static QColor savedPlayerBackgroundColor();
  static vtrpon::SwitcherControlSettings savedSwitcherControlSettings();
  PlaylistEditActivationMode playlistEditActivationMode() const;
  bool autoSelectNextItemAfterOnAir() const;
  bool preferAudioAlbumArt() const;
  bool allowSameItemOnAirRetake() const;
  bool showPlaybackRateControls() const;
  bool disableFtbButton() const;
  void setProgramOutputState(const QString &appliedId, const QString &statusKey);
  void showAudioOutputPage();
  // VidDeck 1.29: a page whose content belongs to the caller (Audio
  // Channels, Keystone, Multi-Output; formerly windows of the Tools menu),
  // listed after the page afterId. The caller takes it back with
  // releaseHostedPages() before the dialog is destroyed.
  void addHostedPage(const QString &id, const char *textId, QWidget *content,
                     const QString &afterId);
  void releaseHostedPages();
  bool showPage(const QString &id);
  void setTimeSynchronizationState(bool busy, const QString &status = {});
  QWidget *videoOutputPage() const;
  void addVideoOutputControls(QWidget *controls);
  // VidDeck 1.23.0: the open project is Audio Only. The external video
  // output pages stay listed but are disabled, with a note above them.
  void setAudioOnlyProject(bool audioOnly);
  void reloadSavedSettings();
  void setSettingsFileStatus(const QString &text);
  void refreshSavedAudioOutputs();
  void setMidiInput(vtrpon::MidiControlInput *input);
  void setStreamDeck(vtrpon::StreamDeckController *controller);
  vtrpon::SwitcherControlSettings switcherControlSettings() const;

  SyncSettingsPage *syncSettingsPage() const { return syncPage_; }

signals:
  void addonRestartRequested();
  void timeSettingsChanged(bool remainingDefaultChanged);
  void timeSynchronizationRequested();
  void shortcutsChanged();
  void midiSettingsChanged();
  void streamDeckSettingsChanged();
  void testPatternsChanged();
  void settingsReplaced();
  void exportSettingsRequested();
  void importSettingsRequested();
  void audioThumbnailPreferenceChanged(bool preferAudioAlbumArt);
  void programOutputDeviceChanged(const QString &id);
  void editPflOutputDeviceChanged(const QString &id);
  void switcherControlSettingsChanged(
      const vtrpon::SwitcherControlSettings &settings);

protected:
  void showEvent(QShowEvent *event) override;
  void fitToScreen();
  void hideEvent(QHideEvent *event) override;
  QSize pagesPreferredSize() const;
  void changeEvent(QEvent *event) override;

private:
  SyncSettingsPage *syncPage_ = nullptr;
  AddonManagementPage *addonManagementPage_ = nullptr;
  void reloadTimeSettings();
  void saveTimeSettings();
  void reloadShortcutEditors();
  void saveShortcutSettings();
  void refreshGpuSettings();
  void saveGpuSettings();
  void applySelectedSkin();
  void applySelectedLanguage();
  void savePlaylistSettings();
  void saveOnAirSettings();
  void saveSwitcherControlSettings();
  void updateRolandModelControls(const vtrpon::SwitcherControlSettings &settings);
  void refreshRolandModelText();
  void updateSwitcherConnectionState(bool ready, const QString &detail);
  void refreshSwitcherConnectionIndicators(bool ready,
                                            const QString &detail);
  void retranslateUi();
  void setStatusText(const QString &text, bool error);
  void refreshAudioOutputs();
  void updateAudioOutputWarning();
  void saveAudioOutputSelection(bool program);
  void showCurrentNavigationPage();
  int navigationRow(const QString &id) const;
  void applyAudioOnlyProject();
  bool audioOnlyProject_ = false;
  QLabel *audioOnlyNote_ = nullptr;

  vtrpon::SwitcherController *switcherController_ = nullptr;
  vtrpon::UiLanguageManager *languageManager_ = nullptr;
  QLabel *timePageTitle_ = nullptr;
  QLabel *timeDescription_ = nullptr;
  QLabel *timeZoneLabel_ = nullptr;
  QLabel *timeRemainingLabel_ = nullptr;
  QLabel *timeFontLabel_ = nullptr;
  QLabel *timeSizeLabel_ = nullptr;
  QLabel *timeStatus_ = nullptr;
  QComboBox *timeZoneCombo_ = nullptr;
  QComboBox *timeRemainingCombo_ = nullptr;
  QFontComboBox *timeFontCombo_ = nullptr;
  QSpinBox *timeSizeSpin_ = nullptr;
  QPushButton *timeSyncButton_ = nullptr;
  QListWidget *navigationList_ = nullptr;
  QStackedWidget *pageStack_ = nullptr;
  QList<QPointer<QScrollArea>> hostedPages_;
  QList<QPointer<QWidget>> hostedContents_;
  QList<QPointer<QLabel>> hostedTitles_;
  QSize fittedSize_;
  NetworkVideoSettingsPage *networkVideoPage_ = nullptr;
  vtrpon::MidiControlSettingsPage *midiPage_ = nullptr;
  QWidget *midiPageContainer_ = nullptr;
  QPointer<vtrpon::MidiControlInput> midiInput_;
  vtrpon::StreamDeckSettingsPage *streamDeckPage_ = nullptr;
  TestPatternSettingsPage *testPatternPage_ = nullptr;
  QLabel *settingsTitle_ = nullptr;
  QLabel *shortcutsPageTitle_ = nullptr;
  QLabel *shortcutsDescription_ = nullptr;
  QLabel *shortcutsStatus_ = nullptr;
  QTableWidget *shortcutsTable_ = nullptr;
  QPushButton *saveShortcutsButton_ = nullptr;
  QPushButton *resetShortcutsButton_ = nullptr;
  void applyTextSize(int size);
  QLabel *accessibilityDescription_ = nullptr;
  QLabel *textSizeLabel_ = nullptr;
  QLabel *textSizePreview_ = nullptr;
  QLabel *textSizeStatus_ = nullptr;
  QSlider *textSizeSlider_ = nullptr;
  QTimer *textSizeApplyTimer_ = nullptr;
  QLabel *textSizeSteps_[3]{};
  QLabel *controllerScaleLabel_ = nullptr;
  QComboBox *controllerScaleCombo_ = nullptr;
  QLabel *controllerScaleNote_ = nullptr;
  QLabel *appearancePageTitle_ = nullptr;
  QLabel *appearancePageDescription_ = nullptr;
  QLabel *skinFieldLabel_ = nullptr;
  QComboBox *skinComboBox_ = nullptr;
  QCheckBox *controllerFullscreenCheckBox_ = nullptr;  // VidDeck 1.36.5
  QPushButton *applySkinButton_ = nullptr;
  QLabel *appliedSkinLabel_ = nullptr;
  AudioOutputDeviceMonitor *outputDeviceMonitor_ = nullptr;
  QLabel *outputPageTitle_ = nullptr;
  QLabel *outputPageDescription_ = nullptr;
  QLabel *programOutputLabel_ = nullptr;
  QLabel *pflOutputLabel_ = nullptr;
  QComboBox *programOutputComboBox_ = nullptr;
  QComboBox *pflOutputComboBox_ = nullptr;
  QCheckBox *defaultAudioFallbackCheckBox_ = nullptr;
  QCheckBox *followDefaultDeviceCheckBox_ = nullptr;
  QLabel *followDefaultDeviceDescription_ = nullptr;
  QLabel *outputWarningLabel_ = nullptr;
  QLabel *programOutputStateLabel_ = nullptr;
  QLabel *outputSaveStatusLabel_ = nullptr;
  QString selectedProgramOutputId_;
  QString selectedPflOutputId_;
  QString appliedProgramOutputId_;
  QString programOutputStatusKey_;
  QLabel *switcherPageTitle_ = nullptr;
  QLabel *switcherPageDescription_ = nullptr;
  QCheckBox *rolandV8HdEnabledCheckBox_ = nullptr;
  vtrpon::SwitcherControlSettings rolandModelSettings_;
  QLabel *rolandModelLabel_ = nullptr;
  QComboBox *rolandModelComboBox_ = nullptr;
  QWidget *rolandTransportSettings_ = nullptr;
  QLabel *rolandTransportLabel_ = nullptr;
  QComboBox *rolandTransportComboBox_ = nullptr;
  QWidget *rolandLanSettings_ = nullptr;
  QLabel *rolandHostLabel_ = nullptr;
  QLineEdit *rolandHostEdit_ = nullptr;
  QLabel *rolandPortLabel_ = nullptr;
  QSpinBox *rolandPortSpinBox_ = nullptr;
  QLabel *rolandModelHelp_ = nullptr;
  QLabel *rolandPasswordLabel_ = nullptr;
  QLineEdit *rolandPasswordEdit_ = nullptr;
  QWidget *rolandSerialSettings_ = nullptr;
  QLabel *rolandSerialLabel_ = nullptr;
  QLineEdit *rolandSerialEdit_ = nullptr;
  QLabel *rolandBaudLabel_ = nullptr;
  QComboBox *rolandBaudCombo_ = nullptr;
  QWidget *rolandMidiSettings_ = nullptr;
  QLabel *rolandMidiIdLabel_ = nullptr;
  QSpinBox *rolandMidiIdSpin_ = nullptr;
  QPushButton *rolandCheckButton_ = nullptr;
  QLabel *rolandV8HdSourceLabel_ = nullptr;
  QSpinBox *rolandV8HdSourceSpinBox_ = nullptr;
  QCheckBox *rolandTakeProgramWhenOnAirCheckBox_ = nullptr;
  QCheckBox *rolandTakeOnAirWhenProgramSelectedCheckBox_ = nullptr;
  QCheckBox *rolandFtbFollowsProgramCheckBox_ = nullptr;
  QLabel *rolandConnectionLabel_ = nullptr;
  QLabel *switcherStatusLabel_ = nullptr;
  QLabel *languagePageDescription_ = nullptr;
  QLabel *languageFieldLabel_ = nullptr;
  QComboBox *languageComboBox_ = nullptr;
  QLabel *languageStatusLabel_ = nullptr;
  QLabel *playlistPageTitle_ = nullptr;
  QLabel *playlistPageDescription_ = nullptr;
  QLabel *playlistEditModeFieldLabel_ = nullptr;
  QComboBox *playlistEditModeComboBox_ = nullptr;
  QCheckBox *autoSelectNextItemCheckBox_ = nullptr;
  QLabel *playlistAudioThumbnailFieldLabel_ = nullptr;
  QComboBox *playlistAudioThumbnailComboBox_ = nullptr;
  QLabel *playlistStatusLabel_ = nullptr;
  QLabel *onAirPageTitle_ = nullptr;
  QLabel *onAirPageDescription_ = nullptr;
  QCheckBox *onAirToggleModeCheckBox_ = nullptr;
  QCheckBox *allowSameItemOnAirRetakeCheckBox_ = nullptr;
  QCheckBox *showPlaybackRateControlsCheckBox_ = nullptr;
  QCheckBox *disableFtbButtonCheckBox_ = nullptr;
  QLabel *onAirStatusLabel_ = nullptr;
  QWidget *videoOutputPage_ = nullptr;
  QVBoxLayout *videoOutputPageLayout_ = nullptr;
  QLabel *videoOutputPageTitle_ = nullptr;
  QLabel *videoOutputPageDescription_ = nullptr;
  QGroupBox *gpuGroupBox_ = nullptr;
  QLabel *gpuFieldLabel_ = nullptr;
  QComboBox *gpuComboBox_ = nullptr;
  QCheckBox *softwareDecodingCheckBox_ = nullptr;
  QCheckBox *prioritizePlayoutCheckBox_ = nullptr;
  QLabel *prioritizePlayoutNote_ = nullptr;
  QLabel *gpuRuntimeLabel_ = nullptr;
  QLabel *gpuRestartLabel_ = nullptr;
  QLabel *gpuSaveStatusLabel_ = nullptr;
  QLabel *resetPageTitle_ = nullptr;
  QLabel *resetPageDescription_ = nullptr;
  QLabel *resetStatusLabel_ = nullptr;
  QPushButton *resetButton_ = nullptr;
  QPushButton *exportSettingsButton_ = nullptr;
  QPushButton *importSettingsButton_ = nullptr;
  QPushButton *closeButton_ = nullptr;
};
