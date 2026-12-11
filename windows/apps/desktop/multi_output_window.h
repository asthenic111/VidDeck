#pragma once

#include "aux_output_deck.h"
#include "multi_output_settings.h"
#include "multi_row_timeline.h"

#include <QPointer>
#include <QWidget>

#include <array>
#include <functional>

class AudioOutputDeviceMonitor;
class PlaylistModel;
class QCheckBox;
class QComboBox;
class QLabel;
class QGridLayout;
class QGroupBox;
class QLineEdit;
class QMenu;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTimer;

namespace vtrpon {

struct MultiOutputHooks {
  struct Row { quint64 itemId = 0; QString name; };
  std::function<QList<Row>()> mainRows;            // active playlist, in order
  std::function<quint64()> onAirItemId;
  std::function<bool()> onAirPlaying;
  std::function<qint64()> onAirPositionMs;         // media position
  std::function<qint64(quint64)> itemInPointMs;
  std::function<void(const std::array<float, 9> &, bool)> setMainKeystone;
  std::function<void(bool)> setMainCrosshatch;     // crosshatch on output 1
  // VidDeck 1.26: output 1's NDI output (index 1; 0 was DeckLink).
  std::function<void(int, const std::array<float, 9> &, bool)> setProgramOutputKeystone;
  std::function<void(int, bool)> setProgramOutputCrosshatch;
  std::function<QString()> programScreenName;      // screen of output 1
  std::function<QString()> projectPath;
  std::function<quint64()> selectedItemId;         // main playlist selection
  std::function<QString(quint64)> itemFilePath;    // main row's file
  std::function<void()> assignmentsChanged;        // repaint row badges
  // VidDeck 1.24: the clips of output columns 2/3 are playlist clips in
  // hidden playlists of this model (linked to their row by rowItemId).
  PlaylistModel *model = nullptr;
  // Adds a media file to a playlist (async media probe); returns the clip id.
  // interactive = false: no image-duration dialog (default duration).
  std::function<quint64(const QString &, int, bool)> importFile;
  std::function<bool(quint64)> removeItem;
  std::function<void(bool)> multiModeChanged;       // MULTI / SINGLE switched
  // VidDeck 1.25: IN -> OUT length of a clip (-1 = not known yet), the time
  // of the ON AIR row since its start (-1 = nothing ON AIR) and whether the
  // row is running (also while OUT 1 waits in black).
  std::function<qint64(quint64)> clipDurationMs;
  std::function<qint64()> onAirRowTimeMs;
  std::function<bool()> onAirRowPlaying;
  // VidDeck 1.26: the row the next TAKE (or END MODE NEXT / GOTO) puts ON
  // AIR, 0 = not known. Its OUT 2 / OUT 3 clips are prepared in advance.
  std::function<quint64()> upcomingItemId;
};

// Multi-output: output 1 (ON AIR fullscreen) keystone, outputs 2/3 targets,
// keystones and their own decks whose rows line up with the ON AIR playlist.
// Synced decks follow ON AIR TAKE / PLAY / PAUSE / OFF AIR.
class MultiOutputWindow final : public QWidget {
  Q_OBJECT
public:
  explicit MultiOutputWindow(MultiOutputHooks hooks, QWidget *parent = nullptr);
  ~MultiOutputWindow() override;
  void retranslateUi();
  void projectChanged();          // reloads the deck rows of the project
  void projectSaved(const QString &path); // keeps the rows (Save / Save As)
  void clearRows();               // new project
  AuxOutputDeck *deck(int index) const { return decks_[size_t(index)]; }
  // VidDeck 1.1: assignment from the main window (bar under the playlist,
  // row context menu, row badges).
  QWidget *createAssignBar(QWidget *parent);
  void populateContextMenu(QMenu *menu, quint64 itemId);
  QStringList assignmentBadges(quint64 itemId) const;
  bool multiModeActive() const;
  // VidDeck 1.24: MULTI / SINGLE (the 3-column playlist and quad monitor).
  bool multiDeckMode() const { return config_.multiDeckMode; }
  void setMultiDeckMode(bool on);
  // VidDeck 1.29: also off while multi-output is not in use.
  bool deckEnabled(int deck) const { return config_.enabled && config_.aux[size_t(deck)].enabled; }
  bool multiOutputEnabled() const { return config_.enabled; }
  const MultiOutputConfig &config() const { return config_; }
  // VidDeck 1.29: View > Fullscreen changes a Monitor output (saved like
  // the Multi-Output settings; choosing a display shows the window again).
  void setAuxScreen(int deck, const QString &screen);
  void setAuxFitAspect(int deck, bool fit);
  // VidDeck 1.39.0: Settings > NDI changed (destinations or assignments).
  void reloadNdiDestinations();
  QString deckTargetLabel(int deck) const;  // e.g. "DISPLAY2", "NDI"
  // The clip of aux deck `deck` (0 = OUT2, 1 = OUT3) in the row of main
  // clip `rowItem` (0 = empty cell).
  quint64 auxItem(int deck, quint64 rowItem) const;
  // VidDeck 1.25: the clips of a row on the enabled, synced outputs.
  RowTimeline rowTimeline(quint64 rowItem) const;
  void assignFile(int deck, quint64 itemId, const QString &path); // empty = black
  void chooseFile(int deck, quint64 itemId);
  // SOLO: play one cell on its own output; it leaves the synced TAKE /
  // PLAY / PAUSE until the next TAKE or soloStop().
  void soloPlay(int deck, quint64 rowItem);
  void soloStop(int deck);
  quint64 soloRow(int deck) const { return soloRows_[size_t(deck)]; }
  // SOLO of an OUT1 clip: the next TAKE leaves OUT2 / OUT3 as they are.
  void holdAuxOnNextTake() { holdAuxTake_ = true; }
  // VidDeck 1.26: follow a TAKE at once (not at the next 40 ms tick).
  void syncNow();
  // VidDeck 1.23.0 (Audio Only projects): outputs 2/3 stop (their saved
  // configuration and rows are not changed) and the window is hidden.
  void setExternalVideoSuppressed(bool suppressed);
  // VidDeck 1.2: Tools > Keystone (per-screen and NDI keystones).
  void showKeystoneWindow();
  // VidDeck 1.29: the keystone list, refreshed, for Settings > Keystone.
  QWidget *keystoneWidget();

protected:
  void showEvent(QShowEvent *event) override;

private:
  struct OutputUi {
    QCheckBox *enabled = nullptr;
    QComboBox *target = nullptr;
    QStackedWidget *targetPages = nullptr;
    QComboBox *screen = nullptr;
    QLabel *scalingLabel = nullptr; // VidDeck 1.29: Monitor target aspect
    QComboBox *scaling = nullptr;
    QLineEdit *ndiName = nullptr;        // unused since 1.39.0
    QLabel *ndiLabel = nullptr;          // VidDeck 1.39.0
    QComboBox *ndiDestination = nullptr; // Settings > NDI list
    QCheckBox *audioEnabled = nullptr;
    QComboBox *audioDevice = nullptr;
    QCheckBox *sync = nullptr;
    QTableWidget *rows = nullptr;
    QPushButton *assign = nullptr;
    QPushButton *clear = nullptr;
    QPushButton *take = nullptr;
    QPushButton *play = nullptr;
    QPushButton *pause = nullptr;
    QPushButton *stop = nullptr;
    QLabel *status = nullptr;
    QLabel *title = nullptr;
    QLabel *targetLabel = nullptr;
    QLabel *audioLabel = nullptr;
    QWidget *box = nullptr; // VidDeck 1.29: disabled while multi-output is off
  };

  QWidget *buildOutputColumn(int index);
  void loadUi();
  void saveFromUi();
  void refreshRows(bool force = false);
  void refreshStatus();
  void syncTick();
  // Screen keystone (screen non-empty) or the own keystone of an
  // NDI output (auxOwn = 0/1).
  void editKeystoneTarget(const QString &screen, int auxOwn);
  void setCrosshatchFor(const QString &screen, int auxOwn, bool enabled);
  AuxOutputConfig effectiveAuxConfig(int index) const;
  void applyDeckConfigs();
  void checkProgramScreen();
  void rebuildScreenList();
  QString outputsOnScreen(const QString &screen) const;
  void refreshAssignBar();
  void scheduleRowsRebuild();
  void rebuildRowsFromModel();
  void migrateSidecarRows(const QString &project);
  qint64 auxInPointMs(int deck, quint64 rowItem) const;
  // VidDeck 1.34.3: the OUT 2 / OUT 3 clip's AUDIO CH selection and trims.
  QString auxChannelGains(int deck, quint64 rowItem) const;
  bool anyAuxEnabled() const;
  void takeRow(int deck, quint64 itemId, bool play);
  AuxOutputDeck::Loop rowLoop(const RowTimeline &timeline, int deck, qint64 auxIn);
  void prepareUpcoming(quint64 onAirItem);
  void applyMainKeystone();

  MultiOutputHooks hooks_;
  MultiOutputConfig config_;
  std::array<QString, kAuxOutputCount> ndiNames_; // VidDeck 1.39.0: in use
  bool ndiEnabled_ = true; // VidDeck 1.39.4: Settings > NDI "Enable NDI output"
  AuxDeckRows rows_;   // derived from the model: row clip -> file
  std::array<QHash<quint64, quint64>, kAuxOutputCount> auxItems_{}; // row clip -> aux clip
  std::array<quint64, kAuxOutputCount> soloRows_{};
  bool rowsRebuildPending_ = false;
  bool holdAuxTake_ = false;
  QString rowsProject_;
  std::array<AuxOutputDeck *, kAuxOutputCount> decks_{};
  std::array<OutputUi, kAuxOutputCount> ui_{};
  QCheckBox *multiMode_ = nullptr;
  QLabel *mainTitle_ = nullptr;
  QLabel *mainHint_ = nullptr;
  QWidget *keystoneWindow_ = nullptr;
  QGroupBox *screensBox_ = nullptr;
  QLabel *screensHint_ = nullptr;
  QGridLayout *screensGrid_ = nullptr;
  QString programScreen_;
  struct AssignBarUi {
    QPointer<QWidget> bar;
    QLabel *title = nullptr;
    std::array<QWidget *, kAuxOutputCount> slotWidgets{};
    std::array<QLabel *, kAuxOutputCount> slotTitle{};
    std::array<QPushButton *, kAuxOutputCount> file{};
    std::array<QPushButton *, kAuxOutputCount> same{};
    std::array<QPushButton *, kAuxOutputCount> black{};
    std::array<QLabel *, kAuxOutputCount> state{};
    quint64 shownItem = ~quint64(0);
  } assignBar_;
  QTimer *syncTimer_ = nullptr;
  QTimer *uiTimer_ = nullptr;
  AudioOutputDeviceMonitor *audioDevices_ = nullptr;
  QList<MultiOutputHooks::Row> shownRows_;
  quint64 lastOnAirItem_ = 0;
  bool lastOnAirPlaying_ = false;
  qint64 lastMainPosition_ = -1;
  int driftTicks_ = 0;
  qint64 lastRowTime_ = -1;
  std::array<bool, kAuxOutputCount> lastVisible_{};
  std::array<qint64, kAuxOutputCount> lastOffset_{};
  // VidDeck 1.25: drift correction. A seek lands late by the time the deck
  // needs to show the new position; that lead is learned per deck.
  std::array<qint64, kAuxOutputCount> seekLeadMs_{};
  std::array<qint64, kAuxOutputCount> loopLengthMs_{}; // ON AIR row's REPEAT loop
  std::array<qint64, kAuxOutputCount> takeLeadMs_{}; // a TAKE rebuilds the pipeline
  enum class LeadCheck { None, Seek, Take, Start };
  // VidDeck 1.26: a prepared / paused deck that starts shows its frame this
  // much after ON AIR (output latency): it waits that much ahead.
  std::array<qint64, kAuxOutputCount> startLeadMs_{};
  qint64 startLead(int deck) const;
  std::array<LeadCheck, kAuxOutputCount> leadCheck_{};
  std::array<qint64, kAuxOutputCount> leadUsedMs_{};
  std::array<int, kAuxOutputCount> checkInTicks_{};
  bool loading_ = false;
  bool externalVideoSuppressed_ = false;
};

} // namespace vtrpon
