#include "ndi_notice.h"
#include "audio_channel_window.h"
#include "ndi_outputs.h"

#include "audio_output_settings.h"
#include "controller_scaling.h"
#include "language_text.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vtrpon {

// A thin vertical peak meter (-60 .. 0 dBFS).
class ChannelMeterBar final : public QWidget {
public:
  explicit ChannelMeterBar(QWidget *parent = nullptr) : QWidget(parent) {
    setFixedWidth(scalePx(6));
    setMinimumHeight(scalePx(120));
  }
  void setLevel(double db, bool active) {
    const double clamped = std::clamp(db, -60.0, 0.0);
    if (std::abs(clamped - db_) < 0.05 && active == active_) return;
    db_ = clamped;
    active_ = active;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.fillRect(rect(), QColor(QStringLiteral("#0E1013")));
    if (!active_) return;
    const double ratio = (db_ + 60.0) / 60.0;
    const int h = int(std::round(height() * ratio));
    const QColor color = db_ > -6.0 ? QColor(QStringLiteral("#FF4A40"))
                       : db_ > -18.0 ? QColor(QStringLiteral("#F2C94C"))
                                     : QColor(QStringLiteral("#2BD1BE"));
    p.fillRect(QRect(0, height() - h, width(), h), color);
  }

private:
  double db_ = -60.0;
  bool active_ = false;
};

namespace {

constexpr int kRoutingSourceRows = kAudioBusChannels + 2; // media 1-16, PGM L/R

QString trimText(int tenthsDb) {
  if (tenthsDb <= -600) return uiText("audio_channels.off");
  return QStringLiteral("%1%2").arg(tenthsDb > 0 ? QStringLiteral("+") : QString())
      .arg(tenthsDb / 10.0, 0, 'f', 1);
}

QString sourceRowLabel(int row) {
  if (row < kAudioBusChannels) return uiText("routing.source.deck").arg(row + 1);
  switch (row - kAudioBusChannels) {
  case 0: return uiText("routing.source.mix_l");
  default: return uiText("routing.source.mix_r");
  }
}

// Row -> (source matrix index, input channel).
std::pair<int, int> sourceOfRow(int row) {
  if (row < kAudioBusChannels) return {int(AudioRouteSource::Deck), row};
  const int extra = row - kAudioBusChannels;
  return {int(AudioRouteSource::ProgramMix), extra % 2};
}

} // namespace

AudioChannelWindow::AudioChannelWindow(AudioChannelHooks hooks, QWidget *parent)
    : QWidget(parent, Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint), hooks_(std::move(hooks)), config_(savedAudioRoutingConfig()) {
  setObjectName(QStringLiteral("audioChannelWindow"));
  setAttribute(Qt::WA_StyledBackground, true);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(scalePx(12), scalePx(12), scalePx(12), scalePx(12));
  tabs_ = new QTabWidget(this);
  tabs_->setObjectName(QStringLiteral("audioChannelTabs"));
  tabs_->addTab(buildMixerPage(), QString());
  tabs_->addTab(buildRoutingPage(), QString());
  layout->addWidget(tabs_);
  meterTimer_ = new QTimer(this);
  meterTimer_->setInterval(50);
  connect(meterTimer_, &QTimer::timeout, this, [this] { refreshMeters(); });
  devices_ = new AudioOutputDeviceMonitor(this);
  devices_->setRefreshInterval(0);
  connect(devices_, &AudioOutputDeviceMonitor::devicesChanged, this, [this] {
    retranslateUi();
    refreshDeviceLists();
  });
  retranslateUi();
  resize(scaleSize(980, 720));
}

AudioChannelWindow::~AudioChannelWindow() {
  if (devices_) devices_->requestShutdown();
}

QWidget *AudioChannelWindow::buildMixerPage() {
  auto *page = new QWidget(this);
  auto *layout = new QVBoxLayout(page);
  layout->setSpacing(scalePx(10));
  const auto section = [&](QLabel *&title, QLabel *&info, QPushButton *&reset,
                           std::array<Strip, kAudioBusChannels> &strips, bool edit) {
    auto *box = new QWidget(page);
    box->setObjectName(edit ? QStringLiteral("audioChannelEditSection")
                            : QStringLiteral("audioChannelOnAirSection"));
    auto *v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto *header = new QHBoxLayout;
    title = new QLabel(box);
    title->setObjectName(QStringLiteral("audioChannelSectionTitle"));
    QFont font = title->font();
    font.setBold(true);
    title->setFont(font);
    info = new QLabel(box);
    reset = new QPushButton(box);
    header->addWidget(title);
    header->addSpacing(scalePx(12));
    header->addWidget(info, 1);
    header->addWidget(reset);
    v->addLayout(header);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(scalePx(6));
    grid->setVerticalSpacing(scalePx(2));
    buildStrips(grid, strips, edit);
    v->addLayout(grid);
    layout->addWidget(box);
  };
  section(editTitle_, editInfo_, editReset_, editStrips_, true);
  section(onAirTitle_, onAirInfo_, onAirReset_, onAirStrips_, false);
  layout->addStretch(1);
  connect(editReset_, &QPushButton::clicked, this, [this] {
    if (!hooks_.setEditTrim) return;
    for (int channel = 0; channel < kAudioBusChannels; ++channel) hooks_.setEditTrim(channel, 0);
    refreshEditStrips();
  });
  connect(onAirReset_, &QPushButton::clicked, this, [this] {
    config_.masterTrimTenthsDb.fill(0);
    QScopedValueRollback<bool> guard(updatingStrips_, true);
    for (auto &strip : onAirStrips_) setStripValue(strip, 0);
    applyMasterTrims();
  });
  QScopedValueRollback<bool> guard(updatingStrips_, true);
  for (int i = 0; i < kAudioBusChannels; ++i)
    setStripValue(onAirStrips_[size_t(i)], config_.masterTrimTenthsDb[size_t(i)]);
  return page;
}

void AudioChannelWindow::buildStrips(QGridLayout *grid, std::array<Strip, kAudioBusChannels> &strips, bool edit) {
  for (int i = 0; i < kAudioBusChannels; ++i) {
    Strip &strip = strips[size_t(i)];
    auto *column = new QWidget;
    auto *h = new QHBoxLayout(column);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(scalePx(2));
    strip.slider = new QSlider(Qt::Vertical, column);
    strip.slider->setObjectName(QStringLiteral("%1ChannelTrim%2").arg(edit ? QStringLiteral("edit")
                                                                            : QStringLiteral("onAir")).arg(i + 1));
    strip.slider->setRange(-600, 120);
    strip.slider->setSingleStep(5);
    strip.slider->setPageStep(30);
    strip.slider->setMinimumHeight(scalePx(120));
    strip.meter = new ChannelMeterBar(column);
    h->addWidget(strip.slider);
    h->addWidget(strip.meter);
    strip.number = new QLabel(QString::number(i + 1));
    strip.number->setAlignment(Qt::AlignCenter);
    strip.value = new QLabel;
    strip.value->setAlignment(Qt::AlignCenter);
    strip.value->setMinimumWidth(scalePx(40));
    grid->addWidget(strip.number, 0, i, Qt::AlignHCenter);
    grid->addWidget(column, 1, i, Qt::AlignHCenter);
    grid->addWidget(strip.value, 2, i, Qt::AlignHCenter);
    connect(strip.slider, &QSlider::valueChanged, this, [this, i, edit](int value) {
      Strip &s = edit ? editStrips_[size_t(i)] : onAirStrips_[size_t(i)];
      // Snap to 0.5 dB and make the bottom of the travel "off".
      const int snapped = value <= -595 ? -600 : int(std::lround(value / 5.0)) * 5;
      s.value->setText(trimText(snapped));
      if (updatingStrips_) return;
      if (edit) {
        if (hooks_.setEditTrim) hooks_.setEditTrim(i, snapped);
      } else {
        config_.masterTrimTenthsDb[size_t(i)] = snapped;
        applyMasterTrims();
      }
    });
    // Double-click on the value resets the channel to 0 dB.
    strip.value->setToolTip(uiText("audio_channels.reset"));
  }
}

void AudioChannelWindow::setStripValue(Strip &strip, int tenthsDb) {
  strip.slider->setValue(tenthsDb);
  strip.value->setText(trimText(tenthsDb));
}

void AudioChannelWindow::refreshEditStrips() {
  const auto trims = hooks_.editTrims ? hooks_.editTrims() : std::nullopt;
  const bool editable = hooks_.editTrimsEditable && hooks_.editTrimsEditable();
  QScopedValueRollback<bool> guard(updatingStrips_, true);
  for (int i = 0; i < kAudioBusChannels; ++i) {
    Strip &strip = editStrips_[size_t(i)];
    if (!strip.slider->isSliderDown()) setStripValue(strip, trims ? (*trims)[size_t(i)] : 0);
    strip.slider->setEnabled(trims.has_value() && editable);
  }
  editReset_->setEnabled(trims.has_value() && editable);
}

void AudioChannelWindow::refreshMeters() {
  const int editChannels = hooks_.editSourceChannels ? hooks_.editSourceChannels() : 0;
  const int onAirChannels = hooks_.onAirSourceChannels ? hooks_.onAirSourceChannels() : 0;
  const auto editPeaks = hooks_.editPeaks ? hooks_.editPeaks() : std::array<double, kAudioBusChannels>{};
  const auto onAirPeaks = hooks_.onAirPeaks ? hooks_.onAirPeaks() : std::array<double, kAudioBusChannels>{};
  for (int i = 0; i < kAudioBusChannels; ++i) {
    editStrips_[size_t(i)].meter->setLevel(editPeaks[size_t(i)], i < editChannels);
    onAirStrips_[size_t(i)].meter->setLevel(onAirPeaks[size_t(i)], i < onAirChannels);
    editStrips_[size_t(i)].number->setEnabled(i < editChannels);
    onAirStrips_[size_t(i)].number->setEnabled(i < onAirChannels);
  }
  editInfo_->setText(editChannels > 0 ? uiText("audio_channels.source_channels").arg(editChannels)
                                      : uiText("audio_channels.no_media"));
  onAirInfo_->setText(onAirChannels > 0 ? uiText("audio_channels.source_channels").arg(onAirChannels)
                                        : uiText("audio_channels.no_media"));
  // EDIT trims follow the item currently in EDIT.
  static int tick = 0;
  if (++tick % 10 == 0) refreshEditStrips();
}

void AudioChannelWindow::applyMasterTrims() {
  saveAudioRoutingConfig(config_);
  if (hooks_.applyRouting) hooks_.applyRouting(config_);
}

QWidget *AudioChannelWindow::buildRoutingPage() {
  auto *scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto *page = new QWidget(scroll);
  page->setObjectName(QStringLiteral("audioRoutingPage"));
  auto *layout = new QVBoxLayout(page);
  layout->setSpacing(scalePx(10));

  stereoMode_ = new QRadioButton(page);
  stereoMode_->setObjectName(QStringLiteral("audioRoutingStereoMode"));
  customMode_ = new QRadioButton(page);
  customMode_->setObjectName(QStringLiteral("audioRoutingCustomMode"));
  auto *modes = new QButtonGroup(page);
  modes->addButton(stereoMode_);
  modes->addButton(customMode_);
  layout->addWidget(stereoMode_);
  layout->addWidget(customMode_);

  // Main ON AIR output: media channels -> L/R.
  auto *mainBox = new QGroupBox(page);
  auto *mainLayout = new QVBoxLayout(mainBox);
  auto *mainHeader = new QHBoxLayout;
  mainTitle_ = new QLabel(mainBox);
  QFont bold = mainTitle_->font();
  bold.setBold(true);
  mainTitle_->setFont(bold);
  mainDelayLabel_ = new QLabel(mainBox);
  mainDelay_ = new QSpinBox(mainBox);
  mainDelay_->setObjectName(QStringLiteral("audioRoutingMainDelay"));
  mainDelay_->setRange(0, kMaximumIoDelayMs);
  mainDelay_->setSuffix(QStringLiteral(" ms"));
  mainHeader->addWidget(mainTitle_, 1);
  mainHeader->addWidget(mainDelayLabel_);
  mainHeader->addWidget(mainDelay_);
  mainLayout->addLayout(mainHeader);
  mainHint_ = new QLabel(mainBox);
  mainHint_->setWordWrap(true);
  mainLayout->addWidget(mainHint_);
  mainMatrixHost_ = new QWidget(mainBox);
  auto *mainGrid = new QGridLayout(mainMatrixHost_);
  mainGrid->setHorizontalSpacing(scalePx(4));
  mainGrid->setVerticalSpacing(scalePx(2));
  mainGrid->addWidget(new QLabel(QStringLiteral("L")), 1, 0);
  mainGrid->addWidget(new QLabel(QStringLiteral("R")), 2, 0);
  for (int channel = 0; channel < kAudioBusChannels; ++channel) {
    auto *label = new QLabel(QString::number(channel + 1));
    label->setAlignment(Qt::AlignCenter);
    mainGrid->addWidget(label, 0, channel + 1, Qt::AlignHCenter);
    for (int side = 0; side < 2; ++side) {
      auto *cell = new QCheckBox;
      cell->setObjectName(QStringLiteral("audioRoutingMain%1%2").arg(channel + 1).arg(side ? 'R' : 'L'));
      mainCells_[size_t(channel)][size_t(side)] = cell;
      mainGrid->addWidget(cell, side + 1, channel + 1, Qt::AlignHCenter);
      connect(cell, &QCheckBox::toggled, this, [this] { updateSyncSummary(); });
    }
  }
  mainLayout->addWidget(mainMatrixHost_);
  layout->addWidget(mainBox);

  // EDIT preview (PFL) channel pair on the PFL device (Settings > Audio OUTPUT).
  auto *pflRow = new QHBoxLayout;
  pflLabel_ = new QLabel(page);
  pflPair_ = new QComboBox(page);
  pflPair_->setObjectName(QStringLiteral("audioRoutingPflPair"));
  for (int offset = 0; offset < kAudioBusChannels; offset += 2)
    pflPair_->addItem(QStringLiteral("%1 / %2").arg(offset + 1).arg(offset + 2), offset);
  pflRow->addWidget(pflLabel_);
  pflRow->addWidget(pflPair_);
  pflRow->addStretch(1);
  layout->addLayout(pflRow);

  matrixHint_ = new QLabel(page);
  matrixHint_->setWordWrap(true);
  layout->addWidget(matrixHint_);
  extraLayout_ = new QVBoxLayout;
  extraLayout_->setSpacing(scalePx(10));
  layout->addLayout(extraLayout_);
  addOutput_ = new QPushButton(page);
  addOutput_->setObjectName(QStringLiteral("audioRoutingAddOutput"));
  layout->addWidget(addOutput_, 0, Qt::AlignLeft);

  auto *syncBox = new QGroupBox(page);
  auto *syncLayout = new QVBoxLayout(syncBox);
  syncTitle_ = new QLabel(syncBox);
  syncTitle_->setFont(bold);
  syncSummary_ = new QLabel(syncBox);
  syncSummary_->setObjectName(QStringLiteral("audioRoutingSyncSummary"));
  syncSummary_->setWordWrap(true);
  syncSummary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  alignButton_ = new QPushButton(syncBox);
  alignButton_->setObjectName(QStringLiteral("audioRoutingAlign"));
  syncLayout->addWidget(syncTitle_);
  syncLayout->addWidget(syncSummary_);
  syncLayout->addWidget(alignButton_, 0, Qt::AlignLeft);
  layout->addWidget(syncBox);

  auto *applyRow = new QHBoxLayout;
  applyStatus_ = new QLabel(page);
  applyStatus_->setObjectName(QStringLiteral("audioRoutingStatus"));
  applyStatus_->setWordWrap(true);
  applyButton_ = new QPushButton(page);
  applyButton_->setObjectName(QStringLiteral("audioRoutingApply"));
  applyButton_->setDefault(true);
  applyRow->addWidget(applyStatus_, 1);
  applyRow->addWidget(applyButton_);
  layout->addLayout(applyRow);
  // The output devices offer the NDI output (NDI SDK licensing: link and trademark).
  layout->addWidget(vtrpon::createNdiNotice(page));
  layout->addStretch(1);
  scroll->setWidget(page);

  connect(stereoMode_, &QRadioButton::toggled, this, [this] { updateRoutingEnabled(); });
  connect(mainDelay_, &QSpinBox::valueChanged, this, [this] { updateSyncSummary(); });
  connect(addOutput_, &QPushButton::clicked, this, [this] {
    if (extras_.size() >= kMaximumExtraAudioOutputs) return;
    AudioIoOutput output;
    output.channels = 2;
    // Start with media 1/2 so a new output is immediately audible.
    output.matrices[0][0 * kAudioBusChannels + 0] = 1.0F;
    output.matrices[0][1 * kAudioBusChannels + 1] = 1.0F;
    addExtraOutputUi(output);
    updateRoutingEnabled();
  });
  connect(alignButton_, &QPushButton::clicked, this, [this] { alignDelays(); });
  connect(applyButton_, &QPushButton::clicked, this, [this] { applyRouting(); });
  loadRoutingUi();
  return scroll;
}

void AudioChannelWindow::refreshDeviceLists() {
  for (auto &ui : extras_) {
    populateDeviceCombo(ui.device, ui.device->currentData().toString(), ui.device->currentText());
  }
}

void AudioChannelWindow::populateDeviceCombo(QComboBox *combo, const QString &selectedId, const QString &name) {
  const QSignalBlocker blocker(combo);
  combo->clear();
  combo->addItem(uiText("routing.system_default"), QString());
  // VidDeck 1.14.2: the main NDI output carries these channels.
  combo->addItem(uiText("routing.device_ndi"), ndiAudioDeviceId());
  // VidDeck 1.39.4: nor while NDI output is off (Settings > NDI).
  const bool ndiOff = !savedNdiOutputs().enabled;
  if (ndiOff || (hooks_.ndiOutputAvailable && !hooks_.ndiOutputAvailable())) {
    // VidDeck 1.23.0: Audio Only project. Kept in the list (a saved routing
    // stays as it is) but it cannot be chosen; nothing is sent to NDI.
    if (auto *model = qobject_cast<QStandardItemModel *>(combo->model())) {
      if (QStandardItem *item = model->item(combo->count() - 1)) {
        item->setEnabled(false);
        item->setToolTip(uiText(ndiOff ? "network_video.output_disabled" : "project.audio_only_note"));
      }
    }
  }
  bool found = selectedId.isEmpty() || selectedId == ndiAudioDeviceId();
  for (const auto &device : devices_->devices()) {
    combo->addItem(device.name, device.id);
    found = found || device.id == selectedId;
  }
  if (!found) combo->addItem(name.isEmpty() ? selectedId : name, selectedId);
  combo->setCurrentIndex(std::max(0, combo->findData(selectedId)));
}

void AudioChannelWindow::addExtraOutputUi(const AudioIoOutput &output) {
  ExtraOutputUi ui;
  ui.box = new QGroupBox;
  ui.box->setObjectName(QStringLiteral("audioRoutingOutput%1").arg(extras_.size() + 1));
  auto *v = new QVBoxLayout(ui.box);
  auto *header = new QHBoxLayout;
  ui.title = new QLabel(ui.box);
  QFont bold = ui.title->font();
  bold.setBold(true);
  ui.title->setFont(bold);
  ui.enabled = new QCheckBox(ui.box);
  ui.enabled->setChecked(output.enabled);
  ui.device = new QComboBox(ui.box);
  ui.device->setMinimumWidth(scalePx(260));
  populateDeviceCombo(ui.device, output.deviceId, output.deviceName);
  ui.channels = new QSpinBox(ui.box);
  ui.channels->setRange(1, kAudioBusChannels);
  ui.channels->setValue(output.channels);
  ui.delay = new QSpinBox(ui.box);
  ui.delay->setRange(0, kMaximumIoDelayMs);
  ui.delay->setSuffix(QStringLiteral(" ms"));
  ui.delay->setValue(output.delayMs);
  ui.remove = new QPushButton(ui.box);
  auto *deviceLabel = new QLabel(uiText("routing.device"), ui.box);
  deviceLabel->setObjectName(QStringLiteral("routingDeviceLabel"));
  auto *channelsLabel = new QLabel(uiText("routing.channels"), ui.box);
  channelsLabel->setObjectName(QStringLiteral("routingChannelsLabel"));
  auto *delayLabel = new QLabel(uiText("routing.delay"), ui.box);
  delayLabel->setObjectName(QStringLiteral("routingDelayLabel"));
  header->addWidget(ui.title);
  header->addWidget(ui.enabled);
  header->addSpacing(scalePx(8));
  header->addWidget(deviceLabel);
  header->addWidget(ui.device, 1);
  header->addWidget(channelsLabel);
  header->addWidget(ui.channels);
  header->addWidget(delayLabel);
  header->addWidget(ui.delay);
  header->addWidget(ui.remove);
  v->addLayout(header);
  ui.matrixHost = new QWidget(ui.box);
  ui.matrixLayout = new QGridLayout(ui.matrixHost);
  ui.matrixLayout->setHorizontalSpacing(scalePx(4));
  ui.matrixLayout->setVerticalSpacing(scalePx(1));
  v->addWidget(ui.matrixHost);
  extraLayout_->addWidget(ui.box);
  extras_.append(ui);
  rebuildMatrix(extras_.last(), output);
  QWidget *box = ui.box;
  connect(ui.channels, &QSpinBox::valueChanged, this, [this, box] {
    for (auto &e : extras_) {
      if (e.box != box) continue;
      // Keep the current routing for the channels that still exist.
      AudioIoOutput current;
      current.channels = e.channels->value();
      for (int row = 0; row < e.cells.size(); ++row)
        for (int col = 0; col < e.cells.at(row).size() && col < current.channels; ++col)
          if (e.cells.at(row).at(col)->isChecked()) {
            const auto [source, in] = sourceOfRow(row);
            current.matrices[size_t(source)][size_t(in * kAudioBusChannels + col)] = 1.0F;
          }
      rebuildMatrix(e, current);
    }
    updateSyncSummary();
  });
  connect(ui.delay, &QSpinBox::valueChanged, this, [this] { updateSyncSummary(); });
  connect(ui.device, &QComboBox::currentIndexChanged, this, [this] { updateSyncSummary(); });
  connect(ui.enabled, &QCheckBox::toggled, this, [this] { updateSyncSummary(); });
  connect(ui.remove, &QPushButton::clicked, this, [this, box] {
    for (int i = 0; i < extras_.size(); ++i) {
      if (extras_.at(i).box != box) continue;
      extras_.removeAt(i);
      box->deleteLater();
      break;
    }
    retranslateUi();
    updateRoutingEnabled();
  });
  retranslateUi();
}

void AudioChannelWindow::rebuildMatrix(ExtraOutputUi &ui, const AudioIoOutput &output) {
  while (QLayoutItem *item = ui.matrixLayout->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  ui.cells.clear();
  for (int col = 0; col < output.channels; ++col) {
    auto *label = new QLabel(QString::number(col + 1));
    label->setAlignment(Qt::AlignCenter);
    ui.matrixLayout->addWidget(label, 0, col + 1, Qt::AlignHCenter);
  }
  for (int row = 0; row < kRoutingSourceRows; ++row) {
    auto *label = new QLabel(sourceRowLabel(row));
    ui.matrixLayout->addWidget(label, row + 1, 0);
    QList<QCheckBox *> cells;
    const auto [source, in] = sourceOfRow(row);
    for (int col = 0; col < output.channels; ++col) {
      auto *cell = new QCheckBox;
      cell->setChecked(output.matrices[size_t(source)][size_t(in * kAudioBusChannels + col)] != 0.0F);
      ui.matrixLayout->addWidget(cell, row + 1, col + 1, Qt::AlignHCenter);
      cells.append(cell);
    }
    ui.cells.append(cells);
  }
  // Keep the grid compact (left aligned) instead of spreading the columns.
  for (int col = 0; col <= kAudioBusChannels + 1; ++col) ui.matrixLayout->setColumnStretch(col, 0);
  ui.matrixLayout->setColumnStretch(output.channels + 1, 1);
  for (int col = 1; col <= output.channels; ++col) ui.matrixLayout->setColumnMinimumWidth(col, scalePx(26));
}

void AudioChannelWindow::loadRoutingUi() {
  stereoMode_->setChecked(!config_.multichannel);
  customMode_->setChecked(config_.multichannel);
  mainDelay_->setValue(config_.mainDelayMs);
  pflPair_->setCurrentIndex(std::max(0, pflPair_->findData(config_.pflChannelOffset)));
  for (int channel = 0; channel < kAudioBusChannels; ++channel)
    for (int side = 0; side < 2; ++side)
      mainCells_[size_t(channel)][size_t(side)]->setChecked(
          config_.mainMatrix[size_t(channel * kAudioBusChannels + side)] != 0.0F);
  for (const auto &output : config_.outputs) addExtraOutputUi(output);
  updateRoutingEnabled();
}

AudioRoutingConfig AudioChannelWindow::routingFromUi() const {
  AudioRoutingConfig config = config_;
  config.multichannel = customMode_->isChecked();
  config.mainDelayMs = mainDelay_->value();
  config.pflChannelOffset = pflPair_->currentData().toInt();
  config.mainMatrix = {};
  for (int channel = 0; channel < kAudioBusChannels; ++channel)
    for (int side = 0; side < 2; ++side)
      if (mainCells_[size_t(channel)][size_t(side)]->isChecked())
        config.mainMatrix[size_t(channel * kAudioBusChannels + side)] = 1.0F;
  config.outputs.clear();
  for (const auto &ui : extras_) {
    AudioIoOutput output;
    output.deviceId = ui.device->currentData().toString();
    output.deviceName = ui.device->currentText();
    output.channels = ui.channels->value();
    output.delayMs = ui.delay->value();
    output.enabled = ui.enabled->isChecked();
    for (int row = 0; row < ui.cells.size(); ++row) {
      const auto [source, in] = sourceOfRow(row);
      for (int col = 0; col < ui.cells.at(row).size(); ++col)
        if (ui.cells.at(row).at(col)->isChecked())
          output.matrices[size_t(source)][size_t(in * kAudioBusChannels + col)] = 1.0F;
    }
    config.outputs.append(output);
  }
  return config;
}

void AudioChannelWindow::updateRoutingEnabled() {
  const bool custom = customMode_->isChecked();
  mainMatrixHost_->setEnabled(custom);
  for (auto &ui : extras_) ui.box->setEnabled(custom);
  addOutput_->setEnabled(custom && extras_.size() < kMaximumExtraAudioOutputs);
  matrixHint_->setVisible(custom);
  updateSyncSummary();
}

void AudioChannelWindow::updateSyncSummary() {
  if (!syncSummary_) return;
  const AudioRoutingConfig config = routingFromUi();
  QStringList lines;
  const QString mainName = programOutputLabel();
  lines << uiText("routing.sync_line").arg(uiText("routing.main_short"), mainName)
               .arg(config.mainDelayMs);
  int minimum = config.mainDelayMs;
  int maximum = config.mainDelayMs;
  if (config.multichannel) {
    for (int i = 0; i < config.outputs.size(); ++i) {
      const auto &output = config.outputs.at(i);
      if (!output.enabled) continue;
      lines << uiText("routing.sync_line")
                   .arg(uiText("routing.extra_title").arg(i + 1), output.deviceName)
                   .arg(output.delayMs);
      minimum = std::min(minimum, output.delayMs);
      maximum = std::max(maximum, output.delayMs);
    }
  }
  lines << uiText("routing.sync_spread").arg(maximum - minimum);
  syncSummary_->setText(lines.join(QLatin1Char('\n')));
}

void AudioChannelWindow::alignDelays() {
  // All outputs run on one clock, so the remaining offset between them is
  // the configured delay. Raise every output to the largest delay.
  int maximum = mainDelay_->value();
  if (customMode_->isChecked())
    for (const auto &ui : extras_) if (ui.enabled->isChecked()) maximum = std::max(maximum, ui.delay->value());
  mainDelay_->setValue(maximum);
  for (auto &ui : extras_) if (ui.enabled->isChecked()) ui.delay->setValue(maximum);
  updateSyncSummary();
}

void AudioChannelWindow::applyRouting() {
  const AudioRoutingConfig before = savedAudioRoutingConfig();
  AudioRoutingConfig after = routingFromUi();
  after.masterTrimTenthsDb = config_.masterTrimTenthsDb;
  saveAudioRoutingConfig(after);
  config_ = after;
  if (hooks_.applyRouting) hooks_.applyRouting(after);
  applyStatus_->setText(uiText(audioRoutingNeedsRestart(before, after) ? "routing.restart_needed"
                                                                       : "routing.applied"));
}

QString AudioChannelWindow::programOutputLabel() const {
  const QString id = hooks_.programOutputName ? hooks_.programOutputName() : QString();
  if (id.isEmpty()) return uiText("routing.system_default");
  for (const auto &device : devices_->devices())
    if (device.id == id) return device.name;
  return id;
}

void AudioChannelWindow::showTab(int index) { tabs_->setCurrentIndex(index); }

void AudioChannelWindow::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  devices_->refresh();
  refreshEditStrips();
  meterTimer_->start();
}

void AudioChannelWindow::hideEvent(QHideEvent *event) {
  meterTimer_->stop();
  QWidget::hideEvent(event);
}

void AudioChannelWindow::retranslateUi() {
  setWindowTitle(uiText("audio_channels.window_title"));
  tabs_->setTabText(0, uiText("audio_channels.tab.mixer"));
  tabs_->setTabText(1, uiText("audio_channels.tab.routing"));
  editTitle_->setText(uiText("audio_channels.edit_section"));
  onAirTitle_->setText(uiText("audio_channels.onair_section"));
  editReset_->setText(uiText("audio_channels.reset"));
  onAirReset_->setText(uiText("audio_channels.reset"));
  stereoMode_->setText(uiText("routing.mode.stereo"));
  customMode_->setText(uiText("routing.mode.custom"));
  mainTitle_->setText(uiText("routing.main_title").arg(programOutputLabel()));
  mainHint_->setText(uiText("routing.main_hint"));
  mainDelayLabel_->setText(uiText("routing.delay"));
  matrixHint_->setText(uiText("routing.matrix_hint"));
  pflLabel_->setText(uiText("routing.pfl_pair"));
  pflPair_->setToolTip(uiText("routing.pfl_pair_tooltip"));
  addOutput_->setText(uiText("routing.add"));
  syncTitle_->setText(uiText("routing.sync_title"));
  alignButton_->setText(uiText("routing.align"));
  alignButton_->setToolTip(uiText("routing.align_hint"));
  applyButton_->setText(uiText("routing.apply"));
  for (int i = 0; i < extras_.size(); ++i) {
    auto &ui = extras_[i];
    ui.title->setText(uiText("routing.extra_title").arg(i + 1));
    ui.enabled->setText(uiText("routing.enabled"));
    ui.remove->setText(uiText("routing.remove"));
  }
  updateSyncSummary();
}

} // namespace vtrpon
