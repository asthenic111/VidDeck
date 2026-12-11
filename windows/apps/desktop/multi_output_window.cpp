#include "ndi_notice.h"
#include "multi_output_window.h"
#include "screen_display_name.h"

#include "audio_output_settings.h"
#include "audio_routing_settings.h"
#include "audio_channel_map.h"
#include "controller_scaling.h"
#include "language_text.h"
#include "playlist_model.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include "ndi_outputs.h"
#include "network_video.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFrame>
#include <QMenu>
#include <QMimeData>
#include <QUrl>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace vtrpon {

namespace {
// VidDeck 1.26: keystone target of output 1's NDI output (editKeystoneTarget's
// auxOwn; 0/1 are the aux decks). 100 + 1 = NDI (100 + 0 was DeckLink).
constexpr int kProgramKeystoneTarget = 100;
constexpr int kProgramNdiOutput = 1;
// VidDeck 1.29: the target combo lists Display and NDI (DeckLink removed).
int targetIndex(AuxOutputTarget target) { return target == AuxOutputTarget::Ndi ? 1 : 0; }
} // namespace

namespace {

// Draggable four-corner preview for the keystone dialog.
class KeystoneCanvas final : public QWidget {
public:
  std::function<void(const KeystoneCorners &)> changed;
  explicit KeystoneCanvas(QWidget *parent) : QWidget(parent) {
    setMinimumSize(scaleSize(384, 216));
    setMouseTracking(true);
  }
  void setCorners(const KeystoneCorners &corners) { corners_ = corners; update(); }
  KeystoneCorners corners() const { return corners_; }

protected:
  QRectF area() const {
    const double margin = 24;
    QRectF r(margin, margin, width() - 2 * margin, height() - 2 * margin);
    const double aspect = 16.0 / 9.0;
    if (r.width() / r.height() > aspect) {
      const double w = r.height() * aspect;
      r = QRectF(r.center().x() - w / 2, r.top(), w, r.height());
    } else {
      const double h = r.width() / aspect;
      r = QRectF(r.left(), r.center().y() - h / 2, r.width(), h);
    }
    return r;
  }
  QPointF toWidget(const QPointF &p) const {
    const QRectF a = area();
    return {a.left() + p.x() * a.width(), a.top() + p.y() * a.height()};
  }
  QPointF fromWidget(const QPointF &p) const {
    const QRectF a = area();
    return {std::clamp((p.x() - a.left()) / a.width(), -0.25, 1.25),
            std::clamp((p.y() - a.top()) / a.height(), -0.25, 1.25)};
  }
  QPointF *corner(int i) {
    switch (i) {
    case 0: return &corners_.topLeft;
    case 1: return &corners_.topRight;
    case 2: return &corners_.bottomRight;
    default: return &corners_.bottomLeft;
    }
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(QStringLiteral("#0E1013")));
    p.setPen(QPen(QColor(QStringLiteral("#3A3F47")), 1, Qt::DashLine));
    p.drawRect(area());
    QPolygonF quad;
    for (int i = 0; i < 4; ++i) quad << toWidget(*corner(i));
    p.setPen(QPen(QColor(QStringLiteral("#2BD1BE")), 2));
    p.setBrush(QColor(43, 209, 190, 40));
    p.drawPolygon(quad);
    for (int i = 0; i < 4; ++i) {
      p.setBrush(i == dragging_ ? QColor(QStringLiteral("#FFFFFF")) : QColor(QStringLiteral("#2BD1BE")));
      p.drawEllipse(quad.at(i), 6, 6);
    }
  }
  void mousePressEvent(QMouseEvent *event) override {
    dragging_ = -1;
    double best = 18;
    for (int i = 0; i < 4; ++i) {
      const double d = QLineF(toWidget(*corner(i)), event->position()).length();
      if (d < best) { best = d; dragging_ = i; }
    }
    update();
  }
  void mouseMoveEvent(QMouseEvent *event) override {
    if (dragging_ < 0 || !(event->buttons() & Qt::LeftButton)) return;
    *corner(dragging_) = fromWidget(event->position());
    update();
    if (changed) changed(corners_);
  }
  void mouseReleaseEvent(QMouseEvent *) override { dragging_ = -1; update(); }

private:
  KeystoneCorners corners_;
  int dragging_ = -1;
};

QString fileLabel(const QString &path) { return path.isEmpty() ? QStringLiteral("—") : QFileInfo(path).fileName(); }

// One output slot of the assignment bar: accepts a file dropped from the
// file manager.
class DropSlot final : public QFrame {
public:
  std::function<void(const QString &)> dropped;
  explicit DropSlot(QWidget *parent) : QFrame(parent) { setAcceptDrops(true); }

protected:
  static QString localFile(const QMimeData *mime) {
    if (!mime || !mime->hasUrls() || mime->urls().isEmpty()) return {};
    const QUrl url = mime->urls().constFirst();
    return url.isLocalFile() ? url.toLocalFile() : QString();
  }
  void dragEnterEvent(QDragEnterEvent *event) override {
    if (isEnabled() && !localFile(event->mimeData()).isEmpty()) event->acceptProposedAction();
  }
  void dropEvent(QDropEvent *event) override {
    const QString path = localFile(event->mimeData());
    if (path.isEmpty() || !dropped) return;
    event->acceptProposedAction();
    dropped(path);
  }
};

QString stateTextFor(const AuxOutputDeck *deck) {
  const char *id = "multi_output.state.idle";
  switch (deck->state()) {
  case AuxOutputDeck::State::Idle: id = "multi_output.state.idle"; break;
  case AuxOutputDeck::State::Loading: id = "multi_output.state.loading"; break;
  case AuxOutputDeck::State::Paused: id = "multi_output.state.paused"; break;
  case AuxOutputDeck::State::Playing: id = "multi_output.state.playing"; break;
  case AuxOutputDeck::State::Ended: id = "multi_output.state.ended"; break;
  case AuxOutputDeck::State::Error: id = "multi_output.state.error"; break;
  }
  QString text = uiText(id);
  const qint64 duration = deck->durationMs();
  const qint64 position = deck->positionMs();
  if (duration > 0 && position >= 0)
    text += QStringLiteral("  -%1 s").arg((duration - position) / 1000.0, 0, 'f', 1);
  return text;
}

} // namespace

MultiOutputWindow::MultiOutputWindow(MultiOutputHooks hooks, QWidget *parent)
    : QWidget(parent, Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint), hooks_(std::move(hooks)), config_(savedMultiOutputConfig()) {
  setObjectName(QStringLiteral("multiOutputWindow"));
  setAttribute(Qt::WA_StyledBackground, true);
  {
    const NdiOutputsConfig ndi = savedNdiOutputs();
    ndiNames_ = {ndi.sendingName(NdiSource::Out2), ndi.sendingName(NdiSource::Out3)};
    ndiEnabled_ = ndi.enabled;
  }
  for (int i = 0; i < kAuxOutputCount; ++i) {
    decks_[size_t(i)] = new AuxOutputDeck(i, this);
    connect(decks_[size_t(i)], &AuxOutputDeck::stateChanged, this, [this] { refreshStatus(); });
  }
  audioDevices_ = new AudioOutputDeviceMonitor(this);
  audioDevices_->setRefreshInterval(0);
  if (PlaylistModel *model = hooks_.model) {
    // VidDeck 1.24: the OUT2 / OUT3 cells follow the model (EDIT, undo,
    // project load, redundancy updates).
    const auto rebuild = [this] { scheduleRowsRebuild(); };
    connect(model, &PlaylistModel::itemAdded, this, rebuild);
    connect(model, &PlaylistModel::itemRemoved, this, rebuild);
    connect(model, &PlaylistModel::itemChanged, this, rebuild);
    connect(model, &PlaylistModel::itemMovedToPlaylist, this, rebuild);
    connect(model, &PlaylistModel::modelReset, this, rebuild);
    connect(model, &PlaylistModel::itemSettingsChanged, this, rebuild);
    rebuildRowsFromModel();
  }

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(scalePx(12), scalePx(12), scalePx(12), scalePx(12));
  layout->setSpacing(scalePx(10));
  multiMode_ = new QCheckBox(this);
  multiMode_->setObjectName(QStringLiteral("multiOutputMode"));
  QFont bold = multiMode_->font();
  bold.setBold(true);
  multiMode_->setFont(bold);
  layout->addWidget(multiMode_);

  auto *mainBox = new QGroupBox(this);
  auto *mainLayout = new QHBoxLayout(mainBox);
  mainTitle_ = new QLabel(mainBox);
  mainTitle_->setFont(bold);
  mainHint_ = new QLabel(mainBox);
  mainHint_->setWordWrap(true);
  auto *mainText = new QVBoxLayout;
  mainText->addWidget(mainTitle_);
  mainText->addWidget(mainHint_);
  mainLayout->addLayout(mainText, 1);
  layout->addWidget(mainBox);

  // VidDeck 1.2: the keystone has its own window (Tools > Keystone), for
  // single and multi-output setups alike.
  keystoneWindow_ = new QWidget(parent, Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
  keystoneWindow_->setObjectName(QStringLiteral("keystoneWindow"));
  keystoneWindow_->setAttribute(Qt::WA_StyledBackground, true);
  auto *keystoneLayout = new QVBoxLayout(keystoneWindow_);
  keystoneLayout->setContentsMargins(scalePx(12), scalePx(12), scalePx(12), scalePx(12));
  screensBox_ = new QGroupBox(keystoneWindow_);
  screensBox_->setObjectName(QStringLiteral("multiOutputScreens"));
  auto *screensLayout = new QVBoxLayout(screensBox_);
  screensHint_ = new QLabel(screensBox_);
  screensHint_->setWordWrap(true);
  screensLayout->addWidget(screensHint_);
  screensGrid_ = new QGridLayout;
  screensGrid_->setColumnStretch(0, 1);
  screensLayout->addLayout(screensGrid_);
  keystoneLayout->addWidget(screensBox_);
  keystoneLayout->addStretch(1);
  keystoneWindow_->resize(scaleSize(720, 320));
  connect(qGuiApp, &QGuiApplication::screenAdded, this, [this] { rebuildScreenList(); });
  connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { QTimer::singleShot(0, this, [this] { rebuildScreenList(); }); });

  // VidDeck 1.29: a page of Settings: outputs 2 and 3 one above the other.
  auto *columns = new QVBoxLayout;
  columns->setSpacing(scalePx(10));
  for (int i = 0; i < kAuxOutputCount; ++i) columns->addWidget(buildOutputColumn(i));
  layout->addLayout(columns);
  layout->addStretch(1);
  // The output targets offer NDI (NDI SDK licensing: link and trademark).
  layout->addWidget(vtrpon::createNdiNotice(this));

  connect(multiMode_, &QCheckBox::toggled, this, [this] {
    if (loading_) return;
    saveFromUi();
  });
  connect(audioDevices_, &AudioOutputDeviceMonitor::devicesChanged, this, [this] { loadUi(); });

  syncTimer_ = new QTimer(this);
  syncTimer_->setInterval(40);
  connect(syncTimer_, &QTimer::timeout, this, [this] { syncTick(); });
  syncTimer_->start();
  uiTimer_ = new QTimer(this);
  uiTimer_->setInterval(500);
  connect(uiTimer_, &QTimer::timeout, this, [this] {
    checkProgramScreen();
    refreshAssignBar();
    if (!isVisible()) return;
    refreshRows();
    refreshStatus();
  });
  uiTimer_->start();

  // 1.0.0 kept one keystone per aux output; a display's one was moved to
  // its screen here. VidDeck 1.39.0: `keystone` is now the NDI picture's,
  // and the move is done once with the NDI list (ndi_outputs.cpp).
  projectChanged();
  retranslateUi(); // fills the target combos before loadUi selects them
  loadUi();
  checkProgramScreen();
  applyMainKeystone();
  applyDeckConfigs();
  rebuildScreenList();
  resize(scaleSize(1100, 860));
}

MultiOutputWindow::~MultiOutputWindow() {
  if (audioDevices_) audioDevices_->requestShutdown();
}

QWidget *MultiOutputWindow::buildOutputColumn(int index) {
  OutputUi &ui = ui_[size_t(index)];
  auto *box = new QGroupBox(this);
  box->setObjectName(QStringLiteral("multiOutputColumn%1").arg(index + 2));
  ui.box = box;
  auto *v = new QVBoxLayout(box);
  auto *header = new QHBoxLayout;
  ui.title = new QLabel(box);
  QFont bold = ui.title->font();
  bold.setBold(true);
  ui.title->setFont(bold);
  ui.enabled = new QCheckBox(box);
  header->addWidget(ui.title);
  header->addStretch(1);
  header->addWidget(ui.enabled);
  v->addLayout(header);

  auto *form = new QFormLayout;
  ui.target = new QComboBox(box);
  // VidDeck 1.39.0: the display only; NDI is chosen below, from the list
  // of Settings > NDI, and runs alongside the display.
  ui.target->hide();
  ui.targetPages = new QStackedWidget(box);
  ui.screen = new QComboBox;
  // VidDeck 1.29: a display output keeps 16:9 or fills the display.
  auto *monitorPage = new QWidget;
  auto *monitorLayout = new QHBoxLayout(monitorPage);
  monitorLayout->setContentsMargins(0, 0, 0, 0);
  ui.scalingLabel = new QLabel;
  ui.scaling = new QComboBox;
  ui.scaling->setObjectName(QStringLiteral("multiOutputScaling%1").arg(index + 2));
  ui.scaling->addItem(QString(), false);
  ui.scaling->addItem(QString(), true);
  monitorLayout->addWidget(ui.screen, 1);
  monitorLayout->addWidget(ui.scalingLabel);
  monitorLayout->addWidget(ui.scaling);
  ui.targetPages->addWidget(monitorPage);
  ui.targetLabel = new QLabel(box);
  form->addRow(ui.targetLabel, ui.targetPages);
  ui.ndiLabel = new QLabel(box);
  ui.ndiDestination = new NdiDestinationCombo(index == 0 ? NdiSource::Out2 : NdiSource::Out3, box);
  // Enabled without the add-on too (OUT 2 / OUT 3 use GStreamer's NDI
  // sink), so a destination can always be taken off.
  form->addRow(ui.ndiLabel, ui.ndiDestination);
  auto *audioRow = new QHBoxLayout;
  ui.audioEnabled = new QCheckBox(box);
  ui.audioDevice = new QComboBox(box);
  audioRow->addWidget(ui.audioEnabled);
  audioRow->addWidget(ui.audioDevice, 1);
  ui.audioLabel = new QLabel(box);
  form->addRow(ui.audioLabel, audioRow);
  v->addLayout(form);
  auto *options = new QHBoxLayout;
  ui.sync = new QCheckBox(box);
  options->addStretch(1);
  options->addWidget(ui.sync);
  v->addLayout(options);

  ui.rows = new QTableWidget(0, 3, box);
  ui.rows->setObjectName(QStringLiteral("multiOutputRows%1").arg(index + 2));
  ui.rows->verticalHeader()->setVisible(false);
  ui.rows->setSelectionBehavior(QAbstractItemView::SelectRows);
  ui.rows->setSelectionMode(QAbstractItemView::SingleSelection);
  ui.rows->setEditTriggers(QAbstractItemView::NoEditTriggers);
  ui.rows->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  ui.rows->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  ui.rows->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  v->addWidget(ui.rows, 1);
  auto *rowButtons = new QHBoxLayout;
  ui.assign = new QPushButton(box);
  ui.clear = new QPushButton(box);
  rowButtons->addWidget(ui.assign);
  rowButtons->addWidget(ui.clear);
  rowButtons->addStretch(1);
  v->addLayout(rowButtons);
  auto *transport = new QHBoxLayout;
  ui.take = new QPushButton(box);
  ui.play = new QPushButton(box);
  ui.pause = new QPushButton(box);
  ui.stop = new QPushButton(box);
  for (QPushButton *b : {ui.take, ui.play, ui.pause, ui.stop}) transport->addWidget(b);
  v->addLayout(transport);
  // VidDeck 1.29: the window is a page of Settings. Clips of OUT 2 / OUT 3
  // are set and played in the 3-column playlist (MULTI), so the row table
  // and transport of this page are not shown.
  for (QWidget *operational : std::initializer_list<QWidget *>{ui.rows, ui.assign, ui.clear, ui.take,
                                                                ui.play, ui.pause, ui.stop})
    operational->hide();
  ui.status = new QLabel(box);
  ui.status->setObjectName(QStringLiteral("multiOutputStatus%1").arg(index + 2));
  ui.status->setWordWrap(true);
  v->addWidget(ui.status);

  const auto changed = [this] { if (!loading_) saveFromUi(); };
  connect(ui.enabled, &QCheckBox::toggled, this, changed);
  connect(ui.target, &QComboBox::currentIndexChanged, this, [this, index, changed](int page) {
    ui_[size_t(index)].targetPages->setCurrentIndex(std::max(0, page));
    changed();
  });
  connect(ui.screen, &QComboBox::currentIndexChanged, this, changed);
  connect(ui.scaling, &QComboBox::currentIndexChanged, this, changed);
  connect(ui.audioEnabled, &QCheckBox::toggled, this, changed);
  connect(ui.audioDevice, &QComboBox::currentIndexChanged, this, changed);
  connect(ui.sync, &QCheckBox::toggled, this, changed);
  const auto selectedItem = [this, index]() -> quint64 {
    const int row = ui_[size_t(index)].rows->currentRow();
    return row >= 0 && row < shownRows_.size() ? shownRows_.at(row).itemId : 0;
  };
  connect(ui.assign, &QPushButton::clicked, this, [this, index, selectedItem] {
    const quint64 item = selectedItem();
    if (!item) return;
    const QString path = QFileDialog::getOpenFileName(this, uiText("multi_output.assign"),
        QFileInfo(rows_[size_t(index)].value(item)).absolutePath());
    if (!path.isEmpty()) assignFile(index, item, path);
  });
  connect(ui.clear, &QPushButton::clicked, this, [this, index, selectedItem] {
    if (const quint64 item = selectedItem()) assignFile(index, item, {});
  });
  connect(ui.rows, &QTableWidget::cellDoubleClicked, this, [this, index](int row, int) {
    if (row >= 0 && row < shownRows_.size()) takeRow(index, shownRows_.at(row).itemId, false);
  });
  connect(ui.take, &QPushButton::clicked, this, [this, index, selectedItem] {
    if (const quint64 item = selectedItem()) takeRow(index, item, true);
  });
  connect(ui.play, &QPushButton::clicked, this, [this, index] { decks_[size_t(index)]->play(); });
  connect(ui.pause, &QPushButton::clicked, this, [this, index] { decks_[size_t(index)]->pause(); });
  connect(ui.stop, &QPushButton::clicked, this, [this, index] { decks_[size_t(index)]->stop(); });
  return box;
}

void MultiOutputWindow::loadUi() {
  loading_ = true;
  multiMode_->setChecked(config_.enabled);
  for (const OutputUi &ui : ui_) if (ui.box) ui.box->setEnabled(config_.enabled);
  for (int i = 0; i < kAuxOutputCount; ++i) {
    OutputUi &ui = ui_[size_t(i)];
    const AuxOutputConfig &c = config_.aux[size_t(i)];
    ui.enabled->setChecked(c.enabled);
    ui.target->setCurrentIndex(targetIndex(c.target));
    ui.targetPages->setCurrentIndex(targetIndex(c.target));
    ui.screen->clear();
    for (QScreen *screen : QGuiApplication::screens()) {
      ui.screen->addItem(screenDisplayLabel(screen), screen->name());
    }
    // VidDeck 1.30.0: "None" — no window (the clips still play in MULTI).
    ui.screen->addItem(uiText("settings.video_output.display_none"), auxScreenNone());
    if (ui.screen->findData(c.screenName) < 0 && !c.screenName.isEmpty())
      ui.screen->addItem(c.screenName, c.screenName);
    ui.screen->setCurrentIndex(std::max(0, ui.screen->findData(c.screenName)));
    ui.scaling->setCurrentIndex(c.fitAspect ? 1 : 0);
    ui.audioEnabled->setChecked(c.audioEnabled);
    ui.audioDevice->clear();
    ui.audioDevice->addItem(uiText("routing.system_default"), QString());
    for (const auto &device : audioDevices_->devices()) ui.audioDevice->addItem(device.name, device.id);
    ui.audioDevice->setCurrentIndex(std::max(0, ui.audioDevice->findData(c.audioDeviceId)));
    ui.sync->setChecked(c.syncWithMain);
  }
  loading_ = false;
}

void MultiOutputWindow::saveFromUi() {
  // VidDeck 1.29: the top check box turns multi-output on (MULTI view) or
  // off (outputs 2 / 3 off, SINGLE view).
  const bool wasMulti = config_.multiDeckMode;
  if (config_.enabled != multiMode_->isChecked()) {
    config_.enabled = multiMode_->isChecked();
    config_.multiDeckMode = config_.enabled;
  }
  const bool modeChanged = wasMulti != config_.multiDeckMode;
  for (const OutputUi &ui : ui_) if (ui.box) ui.box->setEnabled(config_.enabled);
  for (int i = 0; i < kAuxOutputCount; ++i) {
    const OutputUi &ui = ui_[size_t(i)];
    AuxOutputConfig &c = config_.aux[size_t(i)];
    c.enabled = ui.enabled->isChecked();
    c.target = AuxOutputTarget::Monitor;
    c.screenName = ui.screen->currentData().toString();
    c.fitAspect = ui.scaling->currentIndex() == 1;
    c.audioEnabled = ui.audioEnabled->isChecked();
    c.audioDeviceId = ui.audioDevice->currentData().toString();
    c.syncWithMain = ui.sync->isChecked();
  }
  saveMultiOutputConfig(config_);
  applyDeckConfigs();
  lastOnAirItem_ = 0; // re-evaluate synced decks
  refreshStatus();
  rebuildScreenList();
  refreshAssignBar();
  if (modeChanged && hooks_.multiModeChanged) hooks_.multiModeChanged(config_.multiDeckMode);
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

void MultiOutputWindow::setAuxScreen(int deck, const QString &screen) {
  if (deck < 0 || deck >= kAuxOutputCount) return;
  config_.aux[size_t(deck)].screenName = screen;
  loadUi();
  saveFromUi();
}

void MultiOutputWindow::setAuxFitAspect(int deck, bool fit) {
  if (deck < 0 || deck >= kAuxOutputCount) return;
  config_.aux[size_t(deck)].fitAspect = fit;
  loadUi();
  saveFromUi();
}

void MultiOutputWindow::reloadNdiDestinations() {
  const NdiOutputsConfig ndi = savedNdiOutputs();
  const std::array<QString, kAuxOutputCount> names{ndi.sendingName(NdiSource::Out2),
                                                   ndi.sendingName(NdiSource::Out3)};
  if (names == ndiNames_ && ndi.enabled == ndiEnabled_) return;
  ndiNames_ = names;
  ndiEnabled_ = ndi.enabled;
  applyDeckConfigs();
  refreshStatus();
  rebuildScreenList();
  refreshAssignBar();
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

AuxOutputConfig MultiOutputWindow::effectiveAuxConfig(int index) const {
  if (!config_.enabled || !config_.multiDeckMode || externalVideoSuppressed_) return {};
  AuxOutputConfig c = config_.aux[size_t(index)];
  c.ndiName = ndiNames_[size_t(index)];
  c.ndiKeystone = c.keystone;  // the saved keystone is the NDI picture's
  c.keystone = config_.screenKeystone(c.screenName);
  return c;
}

void MultiOutputWindow::applyDeckConfigs() {
  for (int i = 0; i < kAuxOutputCount; ++i) {
    decks_[size_t(i)]->setFollowDefaultAudioProvider([] { return savedFollowDefaultAudioDevice(); });
    decks_[size_t(i)]->applyConfig(effectiveAuxConfig(i));
  }
}

void MultiOutputWindow::applyMainKeystone() {
  const KeystoneCorners corners = config_.screenKeystone(programScreen_);
  if (hooks_.setMainKeystone)
    hooks_.setMainKeystone(keystoneOutputToSource(corners), !corners.isIdentity());
  if (hooks_.setProgramOutputKeystone) {
    const KeystoneCorners &own = config_.programOutputKeystones[size_t(kProgramNdiOutput)];
    hooks_.setProgramOutputKeystone(kProgramNdiOutput, keystoneOutputToSource(own), !own.isIdentity());
  }
}

void MultiOutputWindow::checkProgramScreen() {
  const QString screen = hooks_.programScreenName ? hooks_.programScreenName() : QString();
  if (screen == programScreen_) return;
  programScreen_ = screen;
  if (!screen.isEmpty() && !config_.mainKeystone.isIdentity() && !config_.screenKeystones.contains(screen)) {
    // 1.0.0 had one keystone for output 1: it belongs to this screen.
    config_.screenKeystones.insert(screen, config_.mainKeystone);
    config_.mainKeystone = KeystoneCorners{};
    saveMultiOutputConfig(config_);
  }
  applyMainKeystone();
  if (mainHint_) retranslateUi();
  rebuildScreenList();
}

QString MultiOutputWindow::outputsOnScreen(const QString &screen) const {
  QStringList outputs;
  if (!screen.isEmpty() && screen == programScreen_) outputs << uiText("multi_output.output_title").arg(1);
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    if (config_.multiDeckMode && c.enabled && c.target == AuxOutputTarget::Monitor && c.screenName == screen)
      outputs << uiText("multi_output.output_title").arg(d + 2);
  }
  return outputs.join(QStringLiteral(", "));
}

void MultiOutputWindow::rebuildScreenList() {
  if (!screensGrid_) return;
  while (QLayoutItem *item = screensGrid_->takeAt(0)) {
    // Hidden at once: a deferred delete waits while Settings (a nested
    // event loop) is open.
    if (QWidget *w = item->widget()) { w->hide(); w->deleteLater(); }
    delete item;
  }
  int row = 0;
  for (QScreen *screen : QGuiApplication::screens()) {
    const QString name = screen->name();
    auto *label = new QLabel(screenDisplayLabel(screen), screensBox_);
    QFont bold = label->font();
    bold.setBold(true);
    label->setFont(bold);
    const QString users = outputsOnScreen(name);
    auto *used = new QLabel(users.isEmpty() ? uiText("multi_output.screen_unused")
                                            : uiText("multi_output.screen_used_by").arg(users), screensBox_);
    const bool corrected = !config_.screenKeystone(name).isIdentity();
    auto *state = new QLabel(uiText(corrected ? "multi_output.keystone_on" : "multi_output.keystone_off"), screensBox_);
    if (corrected) state->setStyleSheet(QStringLiteral("color: #2BD1BE;"));
    auto *button = new QPushButton(uiText("multi_output.keystone"), screensBox_);
    button->setObjectName(QStringLiteral("multiOutputScreenKeystone%1").arg(row));
    connect(button, &QPushButton::clicked, this, [this, name] { editKeystoneTarget(name, -1); });
    screensGrid_->addWidget(label, row, 0);
    screensGrid_->addWidget(used, row, 1);
    screensGrid_->addWidget(state, row, 2);
    screensGrid_->addWidget(button, row, 3);
    ++row;
  }
  // VidDeck 1.26: output 1's NDI output keeps its own keystone.
  // VidDeck 1.39.4: not listed while NDI output is off.
  if (ndiEnabled_) {
    const int output = kProgramNdiOutput;
    const QString kind = QStringLiteral("NDI");
    auto *label = new QLabel(kind, screensBox_);
    QFont bold = label->font();
    bold.setBold(true);
    label->setFont(bold);
    auto *used = new QLabel(uiText("multi_output.screen_used_by").arg(uiText("multi_output.program_output").arg(kind)),
                            screensBox_);
    const bool corrected = !config_.programOutputKeystones[size_t(output)].isIdentity();
    auto *state = new QLabel(uiText(corrected ? "multi_output.keystone_on" : "multi_output.keystone_off"), screensBox_);
    if (corrected) state->setStyleSheet(QStringLiteral("color: #2BD1BE;"));
    auto *button = new QPushButton(uiText("multi_output.keystone"), screensBox_);
    button->setObjectName(QStringLiteral("multiOutputProgramKeystone%1").arg(kind));
    connect(button, &QPushButton::clicked, this, [this, output] { editKeystoneTarget({}, kProgramKeystoneTarget + output); });
    screensGrid_->addWidget(label, row, 0);
    screensGrid_->addWidget(used, row, 1);
    screensGrid_->addWidget(state, row, 2);
    screensGrid_->addWidget(button, row, 3);
    ++row;
  }
  // NDI outputs keep their own keystone.
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    if (ndiNames_[size_t(d)].isEmpty()) continue;
    const QString target = QStringLiteral("NDI %1").arg(ndiNames_[size_t(d)]);
    auto *label = new QLabel(target, screensBox_);
    QFont bold = label->font();
    bold.setBold(true);
    label->setFont(bold);
    auto *used = new QLabel(uiText("multi_output.screen_used_by").arg(uiText("multi_output.output_title").arg(d + 2)),
                            screensBox_);
    const bool corrected = !c.keystone.isIdentity();
    auto *state = new QLabel(uiText(corrected ? "multi_output.keystone_on" : "multi_output.keystone_off"), screensBox_);
    if (corrected) state->setStyleSheet(QStringLiteral("color: #2BD1BE;"));
    auto *button = new QPushButton(uiText("multi_output.keystone"), screensBox_);
    button->setObjectName(QStringLiteral("multiOutputAuxKeystone%1").arg(d + 2));
    connect(button, &QPushButton::clicked, this, [this, d] { editKeystoneTarget({}, d); });
    screensGrid_->addWidget(label, row, 0);
    screensGrid_->addWidget(used, row, 1);
    screensGrid_->addWidget(state, row, 2);
    screensGrid_->addWidget(button, row, 3);
    ++row;
  }
}

QWidget *MultiOutputWindow::keystoneWidget() {
  checkProgramScreen();
  rebuildScreenList();
  return keystoneWindow_;
}

void MultiOutputWindow::showKeystoneWindow() {
  checkProgramScreen();
  rebuildScreenList();
  keystoneWindow_->show();
  keystoneWindow_->raise();
  keystoneWindow_->activateWindow();
}

void MultiOutputWindow::setCrosshatchFor(const QString &screen, int auxOwn, bool enabled) {
  if (screen.isEmpty() && auxOwn >= kProgramKeystoneTarget) {
    if (hooks_.setProgramOutputCrosshatch) hooks_.setProgramOutputCrosshatch(auxOwn - kProgramKeystoneTarget, enabled);
    return;
  }
  if (screen.isEmpty()) {
    if (auxOwn >= 0 && auxOwn < kAuxOutputCount) decks_[size_t(auxOwn)]->setCrosshatch(enabled, true);
    return;
  }
  if (screen == programScreen_ && hooks_.setMainCrosshatch) hooks_.setMainCrosshatch(enabled);
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    if (config_.multiDeckMode && c.enabled && c.target == AuxOutputTarget::Monitor && c.screenName == screen)
      decks_[size_t(d)]->setCrosshatch(enabled);
  }
}

void MultiOutputWindow::editKeystoneTarget(const QString &screen, int auxOwn) {
  const bool program = screen.isEmpty() && auxOwn == kProgramKeystoneTarget + kProgramNdiOutput;
  const int programOutput = auxOwn - kProgramKeystoneTarget;
  if (screen.isEmpty() && !program && (auxOwn < 0 || auxOwn >= kAuxOutputCount)) return;
  const KeystoneCorners original = program ? config_.programOutputKeystones[size_t(programOutput)]
      : screen.isEmpty() ? config_.aux[size_t(auxOwn)].keystone
                         : config_.screenKeystone(screen);
  QDialog dialog(keystoneWindow_);
  dialog.setWindowTitle(program ? uiText("multi_output.keystone_program_title")
                                      .arg(QStringLiteral("NDI"))
                        : screen.isEmpty() ? uiText("multi_output.keystone_title").arg(auxOwn + 2)
                                           : uiText("multi_output.keystone_screen_title").arg(screen));
  auto *layout = new QVBoxLayout(&dialog);
  auto *hint = new QLabel(uiText("multi_output.keystone_hint"), &dialog);
  hint->setWordWrap(true);
  layout->addWidget(hint);
  auto *canvas = new KeystoneCanvas(&dialog);
  canvas->setCorners(original);
  layout->addWidget(canvas, 1);
  auto *grid = new QGridLayout;
  const QStringList names{uiText("multi_output.corner.top_left"), uiText("multi_output.corner.top_right"),
                          uiText("multi_output.corner.bottom_right"), uiText("multi_output.corner.bottom_left")};
  std::array<QDoubleSpinBox *, 8> spins{};
  for (int i = 0; i < 4; ++i) {
    grid->addWidget(new QLabel(names.at(i)), i, 0);
    for (int axis = 0; axis < 2; ++axis) {
      auto *spin = new QDoubleSpinBox(&dialog);
      spin->setRange(-25.0, 125.0);
      spin->setDecimals(1);
      spin->setSingleStep(0.5);
      spin->setSuffix(axis == 0 ? QStringLiteral(" % X") : QStringLiteral(" % Y"));
      spins[size_t(i * 2 + axis)] = spin;
      grid->addWidget(spin, i, 1 + axis);
    }
  }
  layout->addLayout(grid);
  // Size with the aspect ratio kept: scales all four corners about their
  // centre by the same factor.
  auto *sizeRow = new QHBoxLayout;
  sizeRow->addWidget(new QLabel(uiText("multi_output.keystone_size"), &dialog));
  auto *sizeSlider = new QSlider(Qt::Horizontal, &dialog);
  sizeSlider->setObjectName(QStringLiteral("keystoneSizeSlider"));
  sizeSlider->setRange(200, 1500);
  sizeSlider->setValue(1000);
  auto *sizeSpin = new QDoubleSpinBox(&dialog);
  sizeSpin->setObjectName(QStringLiteral("keystoneSizeSpin"));
  sizeSpin->setRange(20.0, 150.0);
  sizeSpin->setDecimals(1);
  sizeSpin->setSingleStep(0.5);
  sizeSpin->setSuffix(QStringLiteral(" %"));
  sizeSpin->setValue(100.0);
  sizeSpin->setToolTip(uiText("multi_output.keystone_size_tooltip"));
  sizeSlider->setToolTip(sizeSpin->toolTip());
  sizeRow->addWidget(sizeSlider, 1);
  sizeRow->addWidget(sizeSpin);
  layout->addLayout(sizeRow);
  const auto apply = [this, screen, auxOwn, program, programOutput](const KeystoneCorners &corners) {
    if (program) {
      config_.programOutputKeystones[size_t(programOutput)] = corners;
      if (hooks_.setProgramOutputKeystone)
        hooks_.setProgramOutputKeystone(programOutput, keystoneOutputToSource(corners), !corners.isIdentity());
      return;
    }
    if (screen.isEmpty()) {
      config_.aux[size_t(auxOwn)].keystone = corners;
      decks_[size_t(auxOwn)]->setNdiKeystone(corners);
      return;
    }
    if (corners.isIdentity()) config_.screenKeystones.remove(screen);
    else config_.screenKeystones.insert(screen, corners);
    if (screen == programScreen_) applyMainKeystone();
    for (int d = 0; d < kAuxOutputCount; ++d) {
      const AuxOutputConfig &c = config_.aux[size_t(d)];
      if (c.target == AuxOutputTarget::Monitor && c.screenName == screen && config_.multiDeckMode)
        decks_[size_t(d)]->setKeystone(corners);
    }
  };
  bool updating = false;
  const auto showValues = [&](const KeystoneCorners &c) {
    updating = true;
    const QPointF points[4] = {c.topLeft, c.topRight, c.bottomRight, c.bottomLeft};
    for (int i = 0; i < 4; ++i) {
      spins[size_t(i * 2)]->setValue(points[i].x() * 100.0);
      spins[size_t(i * 2 + 1)]->setValue(points[i].y() * 100.0);
    }
    updating = false;
  };
  showValues(original);
  // Size is relative to the shape at the moment the size control was last
  // reset (dialog open, corner edit, Reset).
  KeystoneCorners sizeBase = original;
  bool sizing = false;
  const auto resetSize = [&] {
    sizing = true;
    sizeSlider->setValue(1000);
    sizeSpin->setValue(100.0);
    sizing = false;
  };
  const auto applySize = [&](double percent) {
    const double f = percent / 100.0;
    const QPointF centre = (sizeBase.topLeft + sizeBase.topRight + sizeBase.bottomRight + sizeBase.bottomLeft) / 4.0;
    const auto scaled = [&](const QPointF &p) { return centre + (p - centre) * f; };
    KeystoneCorners c;
    c.topLeft = scaled(sizeBase.topLeft);
    c.topRight = scaled(sizeBase.topRight);
    c.bottomRight = scaled(sizeBase.bottomRight);
    c.bottomLeft = scaled(sizeBase.bottomLeft);
    canvas->setCorners(c);
    showValues(c);
    apply(c);
  };
  connect(sizeSlider, &QSlider::valueChanged, &dialog, [&](int v) {
    if (sizing) return;
    sizing = true;
    sizeSpin->setValue(v / 10.0);
    sizing = false;
    applySize(v / 10.0);
  });
  connect(sizeSpin, &QDoubleSpinBox::valueChanged, &dialog, [&](double v) {
    if (sizing) return;
    sizing = true;
    sizeSlider->setValue(int(std::lround(v * 10.0)));
    sizing = false;
    applySize(v);
  });
  canvas->changed = [&](const KeystoneCorners &c) { showValues(c); apply(c); sizeBase = c; resetSize(); };
  for (QDoubleSpinBox *spin : spins) {
    connect(spin, &QDoubleSpinBox::valueChanged, &dialog, [&] {
      if (updating) return;
      KeystoneCorners c;
      c.topLeft = {spins[0]->value() / 100.0, spins[1]->value() / 100.0};
      c.topRight = {spins[2]->value() / 100.0, spins[3]->value() / 100.0};
      c.bottomRight = {spins[4]->value() / 100.0, spins[5]->value() / 100.0};
      c.bottomLeft = {spins[6]->value() / 100.0, spins[7]->value() / 100.0};
      canvas->setCorners(c);
      apply(c);
      sizeBase = c;
      resetSize();
    });
  }
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, &dialog, [&] {
    canvas->setCorners(KeystoneCorners{});
    showValues(KeystoneCorners{});
    apply(KeystoneCorners{});
    sizeBase = KeystoneCorners{};
    resetSize();
  });
  layout->addWidget(buttons);
  dialog.resize(scaleSize(560, 560));
  // The crosshatch shows the corrected shape on the screen being adjusted.
  setCrosshatchFor(screen, auxOwn, true);
  const bool accepted = dialog.exec() == QDialog::Accepted;
  setCrosshatchFor(screen, auxOwn, false);
  if (accepted) saveMultiOutputConfig(config_);
  else apply(original);
  rebuildScreenList();
}

bool MultiOutputWindow::anyAuxEnabled() const {
  for (const AuxOutputConfig &c : config_.aux)
    if (c.enabled) return true;
  return false;
}

bool MultiOutputWindow::multiModeActive() const {
  return config_.enabled && config_.multiDeckMode && !externalVideoSuppressed_ && anyAuxEnabled();
}

void MultiOutputWindow::setExternalVideoSuppressed(bool suppressed) {
  if (externalVideoSuppressed_ == suppressed) return;
  externalVideoSuppressed_ = suppressed;
  if (suppressed) {
    for (AuxOutputDeck *deck : decks_) if (deck) deck->stop();
    if (keystoneWindow_) keystoneWindow_->hide();
    hide();
  }
  applyDeckConfigs();
  lastOnAirItem_ = 0; // re-evaluate synced decks
  refreshStatus();
  refreshAssignBar();
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

QStringList MultiOutputWindow::assignmentBadges(quint64 itemId) const {
  QStringList badges;
  if (!multiModeActive() || itemId == 0) return badges;
  for (int d = 0; d < kAuxOutputCount; ++d)
    if (config_.aux[size_t(d)].enabled && rows_[size_t(d)].contains(itemId))
      badges << QStringLiteral("OUT%1").arg(d + 2);
  return badges;
}

void MultiOutputWindow::assignFile(int deck, quint64 itemId, const QString &path) {
  qInfo() << "MULTI OUTPUT assign deck=" << deck + 2 << "item=" << itemId << "path=" << path;
  if (itemId == 0 || deck < 0 || deck >= kAuxOutputCount || !hooks_.model) return;
  PlaylistModel *model = hooks_.model;
  // VidDeck 1.24: the cell is a clip of the hidden OUT2 / OUT3 playlist.
  if (const quint64 old = model->auxItemForRow(deck + 2, itemId)) {
    if (hooks_.removeItem) (void)hooks_.removeItem(old);
    else (void)model->removeItem(old);
  }
  if (!path.isEmpty() && hooks_.importFile) {
    const int playlist = model->ensureAuxPlaylist(deck + 2);
    if (const quint64 id = playlist ? hooks_.importFile(path, playlist, true) : 0)
      (void)model->setItemRowItemId(id, itemId);
  }
  rebuildRowsFromModel();
  refreshRows(true);
  // The row ON AIR now: synced decks take the new file at the current position.
  if (itemId == lastOnAirItem_) lastOnAirItem_ = 0;
  assignBar_.shownItem = ~quint64(0);
  refreshAssignBar();
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

void MultiOutputWindow::chooseFile(int deck, quint64 itemId) {
  if (itemId == 0) return;
  QWidget *parent = assignBar_.bar ? assignBar_.bar->window() : this;
  const QString current = rows_[size_t(deck)].value(itemId);
  const QString start = !current.isEmpty() ? QFileInfo(current).absolutePath()
      : (hooks_.itemFilePath ? QFileInfo(hooks_.itemFilePath(itemId)).absolutePath() : QString());
  const QString path = QFileDialog::getOpenFileName(parent, uiText("multi_output.assign"), start);
  if (!path.isEmpty()) assignFile(deck, itemId, path);
}

void MultiOutputWindow::populateContextMenu(QMenu *menu, quint64 itemId) {
  if (!menu || itemId == 0 || !multiModeActive()) return;
  menu->addSeparator();
  QMenu *sub = menu->addMenu(uiText("multi_output.context_menu"));
  sub->setObjectName(QStringLiteral("playlistMultiOutputMenu"));
  for (int d = 0; d < kAuxOutputCount; ++d) {
    if (!config_.aux[size_t(d)].enabled) continue;
    if (!sub->isEmpty()) sub->addSeparator();
    sub->addAction(uiText("multi_output.context_assign").arg(d + 2), this,
                   [this, d, itemId] { chooseFile(d, itemId); });
    QAction *same = sub->addAction(uiText("multi_output.context_same").arg(d + 2), this, [this, d, itemId] {
      if (hooks_.itemFilePath) assignFile(d, itemId, hooks_.itemFilePath(itemId));
    });
    same->setEnabled(hooks_.itemFilePath && !hooks_.itemFilePath(itemId).isEmpty());
    QAction *black = sub->addAction(uiText("multi_output.context_clear").arg(d + 2), this,
                                    [this, d, itemId] { assignFile(d, itemId, {}); });
    black->setEnabled(rows_[size_t(d)].contains(itemId));
  }
}

QWidget *MultiOutputWindow::createAssignBar(QWidget *parent) {
  auto *bar = new QFrame(parent);
  bar->setObjectName(QStringLiteral("multiOutputAssignBar"));
  bar->setFrameShape(QFrame::StyledPanel);
  auto *v = new QVBoxLayout(bar);
  v->setContentsMargins(scalePx(8), scalePx(6), scalePx(8), scalePx(6));
  v->setSpacing(scalePx(4));
  assignBar_.bar = bar;
  assignBar_.title = new QLabel(bar);
  QFont bold = assignBar_.title->font();
  bold.setBold(true);
  assignBar_.title->setFont(bold);
  v->addWidget(assignBar_.title);
  for (int d = 0; d < kAuxOutputCount; ++d) {
    auto *slot = new DropSlot(bar);
    slot->setObjectName(QStringLiteral("multiOutputAssignSlot%1").arg(d + 2));
    auto *h = new QHBoxLayout(slot);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(scalePx(4));
    auto *title = new QLabel(QStringLiteral("OUT%1").arg(d + 2), slot);
    title->setFont(bold);
    title->setMinimumWidth(scalePx(38));
    auto *file = new QPushButton(slot);
    file->setObjectName(QStringLiteral("multiOutputAssignFile%1").arg(d + 2));
    file->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto *same = new QPushButton(slot);
    auto *black = new QPushButton(slot);
    auto *state = new QLabel(slot);
    state->setMinimumWidth(scalePx(110));
    h->addWidget(title);
    h->addWidget(file, 1);
    h->addWidget(same);
    h->addWidget(black);
    h->addWidget(state);
    v->addWidget(slot);
    const auto selected = [this] { return hooks_.selectedItemId ? hooks_.selectedItemId() : quint64(0); };
    slot->dropped = [this, d, selected](const QString &path) { assignFile(d, selected(), path); };
    connect(file, &QPushButton::clicked, this, [this, d, selected] { chooseFile(d, selected()); });
    connect(same, &QPushButton::clicked, this, [this, d, selected] {
      const quint64 item = selected();
      if (item && hooks_.itemFilePath) assignFile(d, item, hooks_.itemFilePath(item));
    });
    connect(black, &QPushButton::clicked, this, [this, d, selected] { assignFile(d, selected(), {}); });
    assignBar_.slotWidgets[size_t(d)] = slot;
    assignBar_.slotTitle[size_t(d)] = title;
    assignBar_.file[size_t(d)] = file;
    assignBar_.same[size_t(d)] = same;
    assignBar_.black[size_t(d)] = black;
    assignBar_.state[size_t(d)] = state;
  }
  assignBar_.shownItem = ~quint64(0);
  refreshAssignBar();
  return bar;
}

void MultiOutputWindow::refreshAssignBar() {
  QWidget *bar = assignBar_.bar;
  if (!bar) return;
  const bool active = multiModeActive();
  if (bar->isVisible() != active) bar->setVisible(active);
  if (!active) return;
  const quint64 item = hooks_.selectedItemId ? hooks_.selectedItemId() : 0;
  int rowNumber = 0;
  if (item && hooks_.mainRows) {
    const auto rows = hooks_.mainRows();
    for (int r = 0; r < rows.size(); ++r)
      if (rows.at(r).itemId == item) { rowNumber = r + 1; break; }
  }
  if (item != assignBar_.shownItem) {
    assignBar_.shownItem = item;
    assignBar_.title->setText(rowNumber > 0 ? uiText("multi_output.bar_title").arg(rowNumber)
                                            : uiText("multi_output.bar_no_row"));
    for (int d = 0; d < kAuxOutputCount; ++d) {
      const QString path = item ? rows_[size_t(d)].value(item) : QString();
      QPushButton *file = assignBar_.file[size_t(d)];
      file->setText(path.isEmpty() ? uiText("multi_output.bar_choose") : QFileInfo(path).fileName());
      file->setToolTip(path);
      assignBar_.same[size_t(d)]->setText(uiText("multi_output.bar_same"));
      assignBar_.black[size_t(d)]->setText(uiText("multi_output.bar_black"));
      assignBar_.black[size_t(d)]->setEnabled(!path.isEmpty());
    }
  }
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const bool enabled = config_.aux[size_t(d)].enabled;
    assignBar_.slotWidgets[size_t(d)]->setVisible(enabled);
    assignBar_.slotWidgets[size_t(d)]->setEnabled(item != 0);
    AuxOutputDeck *deck = decks_[size_t(d)];
    assignBar_.state[size_t(d)]->setText(deck->state() == AuxOutputDeck::State::Idle ? QString() : stateTextFor(deck));
  }
}

void MultiOutputWindow::projectChanged() {
  const QString project = hooks_.projectPath ? hooks_.projectPath() : QString();
  if (project == rowsProject_ && !project.isEmpty()) return;
  rowsProject_ = project;
  migrateSidecarRows(project);
  rebuildRowsFromModel();
  refreshRows(true);
}

// VidDeck 1.24: up to 1.23 the OUT2 / OUT3 files were kept beside the
// project (<project>.multiout.json). They become clips of the hidden OUT2 /
// OUT3 playlists the first time the project is opened; the old file is
// renamed (.bak) when the project is saved.
void MultiOutputWindow::migrateSidecarRows(const QString &project) {
  PlaylistModel *model = hooks_.model;
  if (!model || project.isEmpty() || !hooks_.importFile) return;
  if (model->auxPlaylistNumber(2) || model->auxPlaylistNumber(3)) return;
  const AuxDeckRows old = loadAuxDeckRows(project);
  int migrated = 0;
  for (int d = 0; d < kAuxOutputCount; ++d) {
    for (auto it = old[size_t(d)].cbegin(); it != old[size_t(d)].cend(); ++it) {
      if (it.value().isEmpty() || !model->itemState(it.key())) continue;
      const int playlist = model->ensureAuxPlaylist(d + 2);
      if (const quint64 id = playlist ? hooks_.importFile(it.value(), playlist, false) : 0) {
        (void)model->setItemRowItemId(id, it.key());
        ++migrated;
      }
    }
  }
  if (migrated) qInfo() << "MULTI OUTPUT migrated" << migrated << "cells from" << auxDeckSidecarPath(project);
}

void MultiOutputWindow::projectSaved(const QString &path) {
  rowsProject_ = path;
  // The cells are saved in the project now; retire the old side file.
  const QString sidecar = auxDeckSidecarPath(path);
  if (!sidecar.isEmpty() && QFileInfo::exists(sidecar)) {
    QFile::remove(sidecar + QStringLiteral(".bak"));
    (void)QFile::rename(sidecar, sidecar + QStringLiteral(".bak"));
  }
}

void MultiOutputWindow::clearRows() {
  rebuildRowsFromModel();
  refreshRows(true);
}

void MultiOutputWindow::scheduleRowsRebuild() {
  if (rowsRebuildPending_) return;
  rowsRebuildPending_ = true;
  QTimer::singleShot(0, this, [this] {
    rowsRebuildPending_ = false;
    rebuildRowsFromModel();
    refreshRows(true);
    assignBar_.shownItem = ~quint64(0);
    refreshAssignBar();
    if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
  });
}

void MultiOutputWindow::rebuildRowsFromModel() {
  PlaylistModel *model = hooks_.model;
  AuxDeckRows rows;
  std::array<QHash<quint64, quint64>, kAuxOutputCount> items;
  if (model) {
    QList<quint64> orphans;
    for (int d = 0; d < kAuxOutputCount; ++d) {
      const int playlist = model->auxPlaylistNumber(d + 2);
      if (!playlist) continue;
      for (int r = 0; r < model->itemCount(playlist); ++r) {
        const quint64 id = model->itemIdAt(playlist, r);
        const auto state = model->itemState(id);
        if (!state) continue;
        const auto row = model->itemState(state->rowItemId);
        // A cell whose row was deleted (or a second clip for one row).
        if (!row || model->isHiddenPlaylist(row->playlistNumber) || items[size_t(d)].contains(state->rowItemId)) {
          orphans.append(id);
          continue;
        }
        items[size_t(d)].insert(state->rowItemId, id);
        rows[size_t(d)].insert(state->rowItemId, state->filePath);
      }
    }
    if (!orphans.isEmpty()) {
      QTimer::singleShot(0, this, [this, orphans] {
        PlaylistModel *m = hooks_.model;
        if (!m) return;
        for (const quint64 id : orphans) {
          const auto state = m->itemState(id);
          if (!state || !m->isHiddenPlaylist(state->playlistNumber)) continue;
          const auto row = m->itemState(state->rowItemId);
          if (row && !m->isHiddenPlaylist(row->playlistNumber) && m->auxItemForRow(m->auxOutputOfPlaylist(state->playlistNumber), state->rowItemId) == id) continue;
          if (hooks_.removeItem) (void)hooks_.removeItem(id);
          else (void)m->removeItem(id);
        }
      });
    }
  }
  rows_ = std::move(rows);
  auxItems_ = std::move(items);
}

quint64 MultiOutputWindow::auxItem(int deck, quint64 rowItem) const {
  if (deck < 0 || deck >= kAuxOutputCount) return 0;
  return auxItems_[size_t(deck)].value(rowItem);
}

RowTimeline MultiOutputWindow::rowTimeline(quint64 rowItem) const {
  RowTimeline timeline;
  if (!rowItem || !hooks_.model || !config_.multiDeckMode || externalVideoSuppressed_) return timeline;
  const auto fill = [&](int column, quint64 id, const AuxOutputDeck *deck) {
    const auto state = hooks_.model->itemState(id);
    if (!state) return false;
    RowClipTiming &clip = timeline.clips[size_t(column)];
    clip.present = true;
    clip.still = state->mediaType == PlaylistMediaType::StillImage;
    clip.mode = state->settings.rowTiming;
    clip.startMs = state->settings.rowStartMs;
    clip.holdFirst = state->settings.startMode == PlaylistStartMode::Pause;
    clip.holdLast = state->settings.endMode == PlaylistEndMode::Pause;
    clip.durationMs = hooks_.clipDurationMs ? hooks_.clipDurationMs(id) : -1;
    // Not probed yet: the length the output deck found for the same file.
    if (clip.durationMs < 0 && deck && deck->currentPath() == state->filePath && deck->durationMs() > 0) {
      const qint64 out = state->settings.outPointMs.value_or(deck->durationMs());
      clip.durationMs = (std::max)(qint64{0}, out - state->settings.inPointMs);
    }
    return true;
  };
  if (!fill(0, rowItem, nullptr)) return timeline;
  if (const auto main = hooks_.model->itemState(rowItem))
    timeline.out1Length = main->settings.rowLength == PlaylistRowLength::Out1;
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    if (!c.enabled || !c.syncWithMain) continue;
    if (const quint64 id = auxItem(d, rowItem); id && fill(d + 1, id, decks_[size_t(d)]))
      timeline.active = true;
  }
  timeline.finish();
  return timeline;
}

qint64 MultiOutputWindow::auxInPointMs(int deck, quint64 rowItem) const {
  const quint64 id = auxItem(deck, rowItem);
  const auto state = id && hooks_.model ? hooks_.model->itemState(id) : std::nullopt;
  return state ? state->settings.inPointMs : 0;
}

QString MultiOutputWindow::auxChannelGains(int deck, quint64 rowItem) const {
  const quint64 id = auxItem(deck, rowItem);
  const auto state = id && hooks_.model ? hooks_.model->itemState(id) : std::nullopt;
  if (!state) return {};
  return vtrpon::audioGainsText(
      vtrpon::itemChannelGains(state->settings.channelTrimTenthsDb, state->settings.audioChannelMask));
}

QString MultiOutputWindow::deckTargetLabel(int deck) const {
  const AuxOutputConfig &c = config_.aux[size_t(deck)];
  // VidDeck 1.39.0: the display, and "NDI" when it also sends NDI.
  const bool ndi = !ndiNames_[size_t(deck)].isEmpty();
  QString screen;
  if (c.screenName.isEmpty()) {
    screen = QStringLiteral("Monitor");
  } else if (c.screenName == auxScreenNone()) {
    if (ndi) return QStringLiteral("NDI");
    return uiText("settings.video_output.display_none");
  } else {
    screen = c.screenName;
    const auto screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i)
      if (screens.at(i)->name() == c.screenName) screen = QStringLiteral("DISPLAY%1").arg(i + 1);
  }
  return ndi ? screen + QStringLiteral(" + NDI") : screen;
}

void MultiOutputWindow::setMultiDeckMode(bool on) {
  on = on && config_.enabled; // VidDeck 1.29: no MULTI while multi-output is off
  if (config_.multiDeckMode == on) return;
  config_.multiDeckMode = on;
  saveMultiOutputConfig(config_);
  if (!on) for (AuxOutputDeck *deck : decks_) if (deck) deck->stop();
  // Opens (MULTI) or closes (SINGLE) the outputs 2 / 3: the configuration
  // depends on the mode (a PC started in SINGLE had them closed).
  applyDeckConfigs();
  soloRows_ = {};
  lastOnAirItem_ = 0; // re-evaluate synced decks
  refreshStatus();
  refreshAssignBar();
  if (hooks_.multiModeChanged) hooks_.multiModeChanged(on);
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

void MultiOutputWindow::soloPlay(int deck, quint64 rowItem) {
  if (deck < 0 || deck >= kAuxOutputCount || !rowItem) return;
  const QString path = rows_[size_t(deck)].value(rowItem);
  qInfo() << "MULTI OUTPUT SOLO deck=" << deck + 2 << "row=" << rowItem << "path=" << path;
  soloRows_[size_t(deck)] = rowItem;
  decks_[size_t(deck)]->setBlank(false);
  if (path.isEmpty()) decks_[size_t(deck)]->stop();
  else decks_[size_t(deck)]->take(path, true, auxInPointMs(deck, rowItem), {}, auxChannelGains(deck, rowItem));
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

void MultiOutputWindow::soloStop(int deck) {
  if (deck < 0 || deck >= kAuxOutputCount || !soloRows_[size_t(deck)]) return;
  soloRows_[size_t(deck)] = 0;
  decks_[size_t(deck)]->stop();
  lastOnAirItem_ = ~quint64(0); // the next sync tick takes the ON AIR row again
  if (hooks_.assignmentsChanged) hooks_.assignmentsChanged();
}

void MultiOutputWindow::refreshRows(bool force) {
  const QList<MultiOutputHooks::Row> rows = hooks_.mainRows ? hooks_.mainRows() : QList<MultiOutputHooks::Row>{};
  bool same = !force && rows.size() == shownRows_.size();
  for (int i = 0; same && i < rows.size(); ++i)
    same = rows.at(i).itemId == shownRows_.at(i).itemId && rows.at(i).name == shownRows_.at(i).name;
  if (same) return;
  shownRows_ = rows;
  for (int d = 0; d < kAuxOutputCount; ++d) {
    QTableWidget *table = ui_[size_t(d)].rows;
    const int current = table->currentRow();
    table->setRowCount(rows.size());
    for (int r = 0; r < rows.size(); ++r) {
      table->setItem(r, 0, new QTableWidgetItem(QString::number(r + 1)));
      table->setItem(r, 1, new QTableWidgetItem(rows.at(r).name));
      const QString path = rows_[size_t(d)].value(rows.at(r).itemId);
      auto *file = new QTableWidgetItem(fileLabel(path));
      file->setToolTip(path);
      if (path.isEmpty()) file->setForeground(QColor(QStringLiteral("#73757E")));
      table->setItem(r, 2, file);
    }
    if (current >= 0 && current < rows.size()) table->selectRow(current);
  }
}

void MultiOutputWindow::takeRow(int deck, quint64 itemId, bool play) {
  const QString path = rows_[size_t(deck)].value(itemId);
  decks_[size_t(deck)]->setBlank(false);
  if (path.isEmpty()) decks_[size_t(deck)]->stop(); // empty row = black
  else decks_[size_t(deck)]->take(path, play, auxInPointMs(deck, itemId), {}, auxChannelGains(deck, itemId));
}

void MultiOutputWindow::syncNow() { syncTick(); }

void MultiOutputWindow::syncTick() {
  if (assignBar_.bar && hooks_.selectedItemId && hooks_.selectedItemId() != assignBar_.shownItem)
    refreshAssignBar();
  if (!config_.multiDeckMode || externalVideoSuppressed_) return;
  const quint64 item = hooks_.onAirItemId ? hooks_.onAirItemId() : 0;
  const bool playing = hooks_.onAirRowPlaying ? hooks_.onAirRowPlaying()
                                              : hooks_.onAirPlaying && hooks_.onAirPlaying();
  qint64 rowTime = -1;
  if (hooks_.onAirRowTimeMs) {
    rowTime = hooks_.onAirRowTimeMs();
  } else {
    const qint64 position = hooks_.onAirPositionMs ? hooks_.onAirPositionMs() : -1;
    const qint64 inPoint = item && hooks_.itemInPointMs ? hooks_.itemInPointMs(item) : 0;
    rowTime = position >= 0 ? std::max<qint64>(0, position - inPoint) : -1;
  }
  const bool taken = item != lastOnAirItem_;
  const bool hold = taken && holdAuxTake_ && item != 0 && lastOnAirItem_ != ~quint64(0);
  if (taken && item != 0) holdAuxTake_ = false;
  // VidDeck 1.25: each clip follows the row timeline (longest clip from 0,
  // shorter clips once from their start or looping; black outside).
  const RowTimeline timeline = item ? rowTimeline(item) : RowTimeline{};
  const bool rowTimeChanged = rowTime != lastRowTime_;
  const bool driftCheck = playing && ++driftTicks_ >= 25; // about once a second
  if (driftCheck) driftTicks_ = 0;
  // Corrects the deck towards target; checked again a moment later (learns
  // how late a seek lands).
  const auto learn = [](qint64 &lead, qint64 measured, qint64 maximum) {
    measured = std::clamp<qint64>(measured, 0, maximum);
    // Far off (first use, other media): take the measurement; else damped.
    lead = lead <= 0 || std::abs(measured - lead) > 100 ? measured : (lead + measured) / 2;
  };
  const auto seekTo = [this](int d, AuxOutputDeck *deck, qint64 target) {
    leadUsedMs_[size_t(d)] = seekLeadMs_[size_t(d)];
    leadCheck_[size_t(d)] = LeadCheck::Seek;
    deck->seek(target + seekLeadMs_[size_t(d)]);
    checkInTicks_[size_t(d)] = 15; // look again in about 0.6 s
  };
  const auto correct = [this, &learn, &seekTo](int d, AuxOutputDeck *deck, qint64 target) {
    const qint64 actual = deck->positionMs();
    if (actual < 0) return;
    qint64 error = target - actual; // > 0: the deck is behind
    if (deck->looping() && loopLengthMs_[size_t(d)] > 0) {
      // Across the loop point: the short way round.
      const qint64 length = loopLengthMs_[size_t(d)];
      error = ((error % length) + length) % length;
      if (error > length / 2) error -= length;
    }
    // How late the last seek / TAKE landed with the lead it used.
    if (leadCheck_[size_t(d)] == LeadCheck::Seek) learn(seekLeadMs_[size_t(d)], leadUsedMs_[size_t(d)] + error, 400);
    if (leadCheck_[size_t(d)] == LeadCheck::Take) learn(takeLeadMs_[size_t(d)], leadUsedMs_[size_t(d)] + error, 1500);
    if (leadCheck_[size_t(d)] == LeadCheck::Start) learn(startLeadMs_[size_t(d)], leadUsedMs_[size_t(d)] + error, 300);
    leadCheck_[size_t(d)] = LeadCheck::None;
    // VidDeck 1.26: ahead -> wait that long (exact, the frame just stays a
    // moment); behind by more than about 1.5 frames -> seek ahead (where a
    // seek lands varies with the keyframe distance; a landing ahead is then
    // trimmed by a wait).
    if (error < -40) {
      qInfo() << "MULTI SYNC hold deck=" << d + 2 << "aheadMs=" << -error;
      deck->hold(-error);
      checkInTicks_[size_t(d)] = 15;
      return;
    }
    if (error <= 50) return;
    qInfo() << "MULTI SYNC correct deck=" << d + 2 << "errorMs=" << error
            << "seekLeadMs=" << seekLeadMs_[size_t(d)] << "startLeadMs=" << startLeadMs_[size_t(d)];
    seekTo(d, deck, target);
  };
  for (int d = 0; d < kAuxOutputCount && !hold; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    AuxOutputDeck *deck = decks_[size_t(d)];
    if (!c.enabled || !c.syncWithMain) continue;
    // VidDeck 1.24: a SOLO cell runs on its own until the next TAKE.
    if (soloRows_[size_t(d)]) {
      if (!taken || lastOnAirItem_ == ~quint64(0)) continue;
      soloRows_[size_t(d)] = 0;
      if (hooks_.assignmentsChanged) QTimer::singleShot(0, this, [this] { if (hooks_.assignmentsChanged) hooks_.assignmentsChanged(); });
    }
    const qint64 auxIn = item ? auxInPointMs(d, item) : 0;
    const RowClipPlacement place = placeRowClip(timeline, d + 1, std::max<qint64>(0, rowTime));
    const bool still = timeline.clips[size_t(d + 1)].still;
    const qint64 target = auxIn + place.offsetMs;
    // VidDeck 1.26: a REPEAT clip loops inside its deck (no seek at the wrap).
    const AuxOutputDeck::Loop loop = rowLoop(timeline, d, auxIn);
    if (taken) {
      // TAKE (or OFF AIR): same row of this deck, empty row = black.
      const QString path = item ? rows_[size_t(d)].value(item) : QString();
      if (path.isEmpty()) {
        deck->stop();
      } else {
        deck->setBlank(!place.visible && !place.showFrame);
        const bool running = playing && place.visible && !still;
        if (deck->prepared(path, loop)) {
          // VidDeck 1.26: prepared before the TAKE (waiting startLead ahead):
          // it starts at once from the frame it waits on.
          const qint64 lead = running ? startLead(d) : 0;
          deck->take(path, playing && place.visible, target + lead, loop, auxChannelGains(d, item));
          leadUsedMs_[size_t(d)] = lead;
          leadCheck_[size_t(d)] = running ? LeadCheck::Start : LeadCheck::None;
          checkInTicks_[size_t(d)] = 12;
        } else {
          // Not prepared (first TAKE, quick TAKEs): the source is built now;
          // aim as far ahead as that took last time.
          const qint64 lead = running ? std::min(takeLeadMs_[size_t(d)], std::max<qint64>(0, place.spanDurationMs - place.offsetMs - 1)) : 0;
          deck->take(path, playing && place.visible, target + lead, loop, auxChannelGains(d, item));
          leadUsedMs_[size_t(d)] = lead;
          leadCheck_[size_t(d)] = running ? LeadCheck::Take : LeadCheck::None;
          checkInTicks_[size_t(d)] = 20;
        }
      }
      lastVisible_[size_t(d)] = place.visible;
      lastOffset_[size_t(d)] = place.offsetMs;
      continue;
    }
    if (deck->currentPath().isEmpty()) continue;
    // AUDIO CH changed in EDIT while the row plays.
    if (item) deck->setChannelGains(auxChannelGains(d, item));
    deck->setBlank(!place.visible && !place.showFrame);
    if (playing) {
      if (!place.visible) {
        if (deck->state() == AuxOutputDeck::State::Playing) deck->pause();
        // Waits for its start startLead ahead (it shows that much later).
        if (place.beforeStart && !still && deck->state() == AuxOutputDeck::State::Paused) {
          const qint64 wait = auxIn + startLead(d);
          const qint64 actual = deck->positionMs();
          if (actual >= 0 && std::abs(actual - wait) > 20) deck->seek(wait);
        }
        // VidDeck 1.29: END MODE Pause keeps the last frame (an ended file
        // already shows it).
        if (place.afterEnd && place.showFrame && !still && deck->state() == AuxOutputDeck::State::Paused) {
          const qint64 actual = deck->positionMs();
          if (actual < 0 || std::abs(actual - target) > 80) deck->seek(target);
        }
      } else {
        const bool started = !lastVisible_[size_t(d)] || playing != lastOnAirPlaying_;
        const qint64 clipMs = timeline.clips[size_t(d + 1)].durationMs;
        // A deck that loops by itself wraps on its own.
        const bool wrapped = place.loops && !still && !deck->looping() && place.offsetMs + 200 < lastOffset_[size_t(d)];
        // Ended well before the loop point (shorter file than probed): restart
        // now; near the loop point the wrap above restarts it.
        const bool loopEnded = place.loops && !still && deck->state() == AuxOutputDeck::State::Ended &&
                               clipMs > 0 && place.offsetMs + 200 < clipMs;
        // ON AIR was seeked while playing.
        const bool jumped = !still && lastRowTime_ >= 0 && rowTime >= 0 &&
                            (rowTime + 300 < lastRowTime_ || rowTime > lastRowTime_ + 1000);
        if (started || wrapped || loopEnded || jumped) {
          if (!still && (wrapped || loopEnded || jumped)) {
            seekTo(d, deck, target); // the deck runs on: aim ahead
          } else if (!still) {
            // Starts from pause (e.g. after black): it already waits at the
            // right frame (startLead ahead) unless the row moved.
            const qint64 lead = startLead(d);
            const qint64 actual = deck->positionMs();
            if (actual < 0 || std::abs(actual - (target + lead)) > 40) deck->seek(target + lead);
            leadUsedMs_[size_t(d)] = lead;
            leadCheck_[size_t(d)] = LeadCheck::Start;
            checkInTicks_[size_t(d)] = 10; // checked after about 0.4 s
          }
          deck->play();
        } else if (deck->state() == AuxOutputDeck::State::Paused) {
          deck->play();
          checkInTicks_[size_t(d)] = 10;
        } else if (!still && deck->state() == AuxOutputDeck::State::Playing) {
          // After a seek / TAKE only its own check runs (the position settles first).
          if (checkInTicks_[size_t(d)] > 0) {
            if (--checkInTicks_[size_t(d)] == 0) correct(d, deck, target);
          } else if (driftCheck) {
            correct(d, deck, target);
          }
        }
      }
    } else {
      if (playing != lastOnAirPlaying_ && deck->state() == AuxOutputDeck::State::Playing) deck->pause();
      // Seek / frame step while paused, and the position at the pause.
      if (!still && rowTime >= 0 && (rowTimeChanged || playing != lastOnAirPlaying_)) deck->seek(target);
    }
    lastVisible_[size_t(d)] = place.visible;
    lastOffset_[size_t(d)] = place.offsetMs;
  }
  lastOnAirItem_ = item;
  lastOnAirPlaying_ = playing;
  lastRowTime_ = rowTime;
  prepareUpcoming(item);
}

qint64 MultiOutputWindow::startLead(int deck) const {
  if (startLeadMs_[size_t(deck)] > 0) return startLeadMs_[size_t(deck)];
  // Not measured yet: the output latency of the deck (about 60 ms before
  // the output reported it).
  const qint64 latency = decks_[size_t(deck)]->outputLatencyMs();
  return latency > 0 ? std::clamp<qint64>(latency, 0, 200) : 60;
}

AuxOutputDeck::Loop MultiOutputWindow::rowLoop(const RowTimeline &timeline, int deck, qint64 auxIn) {
  const RowClipTiming &clip = timeline.clips[size_t(deck + 1)];
  AuxOutputDeck::Loop loop;
  if (clip.present && !clip.still && clip.durationMs > 0 && !timeline.isLongest(deck + 1) &&
      clip.mode == PlaylistRowTiming::Repeat) {
    loop.inMs = auxIn;
    loop.outMs = auxIn + clip.durationMs;
  }
  loopLengthMs_[size_t(deck)] = loop.on() ? loop.outMs - loop.inMs : 0;
  return loop;
}

// VidDeck 1.26: decodes the OUT 2 / OUT 3 clips of the next row in the
// background (paused at their first frame) so its TAKE starts them at once.
void MultiOutputWindow::prepareUpcoming(quint64 onAirItem) {
  const quint64 upcoming = hooks_.upcomingItemId ? hooks_.upcomingItemId() : 0;
  const RowTimeline timeline = upcoming && upcoming != onAirItem ? rowTimeline(upcoming) : RowTimeline{};
  for (int d = 0; d < kAuxOutputCount; ++d) {
    const AuxOutputConfig &c = config_.aux[size_t(d)];
    AuxOutputDeck *deck = decks_[size_t(d)];
    const QString path = timeline.active ? rows_[size_t(d)].value(upcoming) : QString();
    if (!c.enabled || !c.syncWithMain || path.isEmpty()) {
      deck->cancelPrepare();
      continue;
    }
    const qint64 auxIn = auxInPointMs(d, upcoming);
    const RowClipPlacement first = placeRowClip(timeline, d + 1, 0);
    const qint64 savedLength = loopLengthMs_[size_t(d)];
    const AuxOutputDeck::Loop loop = rowLoop(timeline, d, auxIn);
    loopLengthMs_[size_t(d)] = savedLength; // belongs to the ON AIR row
    // A clip that starts with the row waits startLead ahead (see the TAKE).
    const bool runsAtTake = first.visible && !timeline.clips[size_t(d + 1)].still;
    deck->prepare(path, auxIn + first.offsetMs + (runsAtTake ? startLead(d) : 0), loop, auxChannelGains(d, upcoming));
  }
}

void MultiOutputWindow::refreshStatus() {
  for (int d = 0; d < kAuxOutputCount; ++d) {
    AuxOutputDeck *deck = decks_[size_t(d)];
    QString text = stateTextFor(deck);
    if (!deck->currentPath().isEmpty()) text += QStringLiteral("  ") + fileLabel(deck->currentPath());
    if (deck->state() == AuxOutputDeck::State::Error) text += QStringLiteral("  ") + deck->errorText();
    if (!config_.multiDeckMode) text = uiText("multi_output.mode_off");
    ui_[size_t(d)].status->setText(text);
    const bool active = config_.multiDeckMode && config_.aux[size_t(d)].enabled;
    for (QPushButton *b : {ui_[size_t(d)].take, ui_[size_t(d)].play, ui_[size_t(d)].pause, ui_[size_t(d)].stop})
      b->setEnabled(active);
  }
}

void MultiOutputWindow::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  audioDevices_->refresh();
  projectChanged();
  refreshRows(true);
  refreshStatus();
}

void MultiOutputWindow::retranslateUi() {
  setWindowTitle(uiText("multi_output.window_title"));
  multiMode_->setText(uiText("multi_output.mode"));
  mainTitle_->setText(uiText("multi_output.main_title"));
  mainHint_->setText(uiText("multi_output.main_hint_window") + QStringLiteral("\n")
                     + uiText("multi_output.main_screen").arg(programScreen_.isEmpty() ? QStringLiteral("—") : programScreen_));
  screensBox_->setTitle(uiText("multi_output.screens_title"));
  screensHint_->setText(uiText("multi_output.screens_hint"));
  keystoneWindow_->setWindowTitle(uiText("keystone.window_title"));
  rebuildScreenList();
  for (int i = 0; i < kAuxOutputCount; ++i) {
    OutputUi &ui = ui_[size_t(i)];
    ui.title->setText(uiText("multi_output.output_title").arg(i + 2));
    ui.enabled->setText(uiText("routing.enabled"));
    ui.targetLabel->setText(uiText("multi_output.display"));
    ui.ndiLabel->setText(uiText("ndi_outputs.destination"));
    ui.audioLabel->setText(uiText("multi_output.audio"));
    {
      const QSignalBlocker blocker(ui.target);
      const int current = ui.target->currentIndex();
      ui.target->clear();
      ui.target->addItems({uiText("multi_output.target.monitor"), uiText("multi_output.target.ndi")});
      ui.target->setCurrentIndex(std::max(0, current));
    }
    ui.scalingLabel->setText(uiText("settings.video_output.scaling"));
    ui.scaling->setItemText(0, uiText("settings.video_output.scaling_stretch"));
    ui.scaling->setItemText(1, uiText("settings.video_output.scaling_fit"));
    ui.audioEnabled->setText(uiText("multi_output.audio_enabled"));
    ui.sync->setText(uiText("multi_output.sync"));
    ui.sync->setToolTip(uiText("multi_output.sync_tooltip"));
    ui.rows->setHorizontalHeaderLabels({QStringLiteral("#"), uiText("multi_output.column.on_air"),
                                        uiText("multi_output.column.this_output").arg(i + 2)});
    ui.assign->setText(uiText("multi_output.assign"));
    ui.clear->setText(uiText("multi_output.clear"));
    ui.take->setText(QStringLiteral("TAKE"));
    ui.play->setText(QStringLiteral("PLAY"));
    ui.pause->setText(QStringLiteral("PAUSE"));
    ui.stop->setText(uiText("multi_output.black"));
  }
  refreshStatus();
}

} // namespace vtrpon
