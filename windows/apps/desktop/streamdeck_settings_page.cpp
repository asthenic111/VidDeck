#include "streamdeck_settings_page.h"

#include "controller_settings.h"
#include "controller_settings_io.h"
#include "settings_style.h"
#include "streamdeck_controller.h"
#include "streamdeck_device.h"
#include "streamdeck_render.h"
#include "streamdeck_settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace vtrpon {
using namespace streamDeck;

namespace {
QString modelName(ModelKind kind) { return QString::fromLatin1(modelInfo(kind).name); }

streamDeck::DeckState sampleState() {
  // Without a running controller, preview an idle deck with a cued item.
  streamDeck::DeckState state;
  state.selectedName = QStringLiteral("Opening.mp4");
  state.standbyReady = true;
  return state;
}
} // namespace

StreamDeckSettingsPage::StreamDeckSettingsPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("streamDeckSettingsPage"));
  setSettingsRole(this, "page");
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(scalePx(20), scalePx(20), scalePx(20), scalePx(20));
  layout->setSpacing(scalePx(10));
  title_ = new QLabel(this); setSettingsRole(title_, "pageTitle"); layout->addWidget(title_);
  description_ = new QLabel(this); description_->setWordWrap(true);
  setSettingsRole(description_, "description"); layout->addWidget(description_);

  auto *deviceGroup = createSettingsGroup(this, "streamdeck.group.device");
  auto *deviceLayout = new QVBoxLayout(deviceGroup);
  deviceLayout->setContentsMargins(scalePx(16), scalePx(16), scalePx(16), scalePx(16));
  deviceLayout->setSpacing(scalePx(10));
  enabled_ = new QCheckBox(deviceGroup);
  enabled_->setObjectName(QStringLiteral("streamDeckEnabled"));
  deviceLayout->addWidget(enabled_);
  auto *brightnessRow = new QHBoxLayout;
  brightnessLabel_ = new QLabel(deviceGroup);
  brightness_ = new QSpinBox(deviceGroup);
  brightness_->setObjectName(QStringLiteral("streamDeckBrightness"));
  brightness_->setRange(0, 100);
  brightness_->setSingleStep(10);
  brightness_->setSuffix(QStringLiteral(" %"));
  brightnessLabel_->setBuddy(brightness_);
  brightnessRow->addWidget(brightnessLabel_);
  brightnessRow->addWidget(brightness_);
  brightnessRow->addStretch();
  deviceLayout->addLayout(brightnessRow);
  status_ = new QLabel(deviceGroup);
  status_->setObjectName(QStringLiteral("streamDeckStatus"));
  status_->setWordWrap(true);
  setSettingsRole(status_, "connection");
  deviceLayout->addWidget(status_);
  warning_ = new QLabel(deviceGroup);
  warning_->setObjectName(QStringLiteral("streamDeckElgatoWarning"));
  warning_->setWordWrap(true);
  setSettingsRole(warning_, "warning");
  warning_->hide();
  deviceLayout->addWidget(warning_);
  layout->addWidget(deviceGroup);

  auto *layoutGroup = createSettingsGroup(this, "streamdeck.group.layout");
  auto *editor = new QVBoxLayout(layoutGroup);
  editor->setContentsMargins(scalePx(16), scalePx(16), scalePx(16), scalePx(16));
  editor->setSpacing(scalePx(10));
  auto *modelRow = new QHBoxLayout;
  modelLabel_ = new QLabel(layoutGroup);
  model_ = new QComboBox(layoutGroup);
  model_->setObjectName(QStringLiteral("streamDeckModel"));
  for (const auto kind : allModels()) model_->addItem(modelName(kind), QString::fromLatin1(modelInfo(kind).id));
  modelLabel_->setBuddy(model_);
  modelRow->addWidget(modelLabel_);
  modelRow->addWidget(model_, 1);
  pageLabel_ = new QLabel(layoutGroup);
  page_ = new QComboBox(layoutGroup);
  page_->setObjectName(QStringLiteral("streamDeckPage"));
  pageLabel_->setBuddy(page_);
  modelRow->addSpacing(scalePx(12));
  modelRow->addWidget(pageLabel_);
  modelRow->addWidget(page_);
  addPage_ = new QPushButton(layoutGroup);
  addPage_->setObjectName(QStringLiteral("streamDeckAddPage"));
  removePage_ = new QPushButton(layoutGroup);
  removePage_->setObjectName(QStringLiteral("streamDeckRemovePage"));
  modelRow->addWidget(addPage_);
  modelRow->addWidget(removePage_);
  editor->addLayout(modelRow);

  gridHost_ = new QWidget(layoutGroup);
  gridHost_->setObjectName(QStringLiteral("streamDeckKeyGrid"));
  grid_ = new QGridLayout(gridHost_);
  grid_->setContentsMargins(0, 0, 0, 0);
  grid_->setSpacing(scalePx(8));
  auto *gridRow = new QHBoxLayout;
  gridRow->addWidget(gridHost_);
  gridRow->addStretch();
  editor->addLayout(gridRow);
  screenPreview_ = new QLabel(layoutGroup);
  screenPreview_->setObjectName(QStringLiteral("streamDeckScreenPreview"));
  editor->addWidget(screenPreview_);

  auto *actionRow = new QHBoxLayout;
  keyLabel_ = new QLabel(layoutGroup);
  action_ = new QComboBox(layoutGroup);
  action_->setObjectName(QStringLiteral("streamDeckKeyAction"));
  keyLabel_->setBuddy(action_);
  actionRow->addWidget(keyLabel_);
  actionRow->addWidget(action_, 1);
  editor->addLayout(actionRow);

  dialsHost_ = new QWidget(layoutGroup);
  auto *dialsLayout = new QGridLayout(dialsHost_);
  dialsLayout->setContentsMargins(0, 0, 0, 0);
  dialsLabel_ = new QLabel(dialsHost_);
  setSettingsRole(dialsLabel_, "fieldLabel");
  dialsLayout->addWidget(dialsLabel_, 0, 0, 1, 4);
  for (int dial = 0; dial < 4; ++dial) {
    auto *label = new QLabel(dialsHost_);
    auto *combo = new QComboBox(dialsHost_);
    combo->setObjectName(QStringLiteral("streamDeckDial%1").arg(dial + 1));
    for (const auto &id : streamDeckSettings::dialIds()) combo->addItem(QString{}, id);
    label->setBuddy(combo);
    dialsLayout->addWidget(label, 1, dial);
    dialsLayout->addWidget(combo, 2, dial);
    dialLabels_.append(label);
    dials_.append(combo);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, dial] {
      if (updating_) return;
      auto current = currentLayout();
      auto ids = current.value("dials").toArray();
      while (ids.size() < 4) ids.append(streamDeckSettings::noneId());
      ids[dial] = dials_.at(dial)->currentData().toString();
      current.insert("dials", ids);
      setCurrentLayout(current);
      setPending();
      refreshPreview();
    });
  }
  editor->addWidget(dialsHost_);
  help_ = new QLabel(layoutGroup);
  help_->setWordWrap(true);
  setSettingsRole(help_, "description");
  editor->addWidget(help_);
  layout->addWidget(layoutGroup);

  saveStatus_ = new QLabel(this);
  saveStatus_->setObjectName(QStringLiteral("streamDeckSaveStatus"));
  setSettingsRole(saveStatus_, "status");
  layout->addWidget(saveStatus_);
  auto *buttons = new QHBoxLayout;
  reset_ = new QPushButton(this);
  reset_->setObjectName(QStringLiteral("streamDeckResetLayout"));
  buttons->addWidget(reset_);
  buttons->addStretch();
  save_ = new QPushButton(this);
  save_->setObjectName(QStringLiteral("streamDeckSaveButton"));
  setSettingsRole(save_, "primaryButton");
  buttons->addWidget(save_);
  layout->addLayout(buttons);
  layout->addStretch();

  previewTimer_ = new QTimer(this);
  previewTimer_->setInterval(500);
  connect(previewTimer_, &QTimer::timeout, this, [this] { refreshPreview(); updateStatus(); });

  connect(enabled_, &QCheckBox::toggled, this, [this](bool checked) {
    if (updating_) return;
    config_.insert("enabled", checked);
    setPending();
  });
  connect(brightness_, &QSpinBox::valueChanged, this, [this](int value) {
    if (updating_) return;
    config_.insert("brightness", value);
    setPending();
  });
  connect(model_, &QComboBox::currentIndexChanged, this, [this] {
    if (updating_) return;
    selectedKey_ = 0;
    rebuildModel();
  });
  connect(page_, &QComboBox::currentIndexChanged, this, [this] {
    if (updating_) return;
    refreshPreview();
    updateActionCombo();
  });
  connect(addPage_, &QPushButton::clicked, this, [this] {
    auto current = currentLayout();
    auto pages = current.value("pages").toArray();
    if (pages.size() >= streamDeckSettings::kMaximumPages) return;
    QJsonArray blank;
    const int keys = modelInfo(currentModel()).keyCount;
    for (int key = 0; key < keys; ++key) blank.append(streamDeckSettings::noneId());
    pages.append(blank);
    current.insert("pages", pages);
    setCurrentLayout(current);
    rebuildPages();
    page_->setCurrentIndex(page_->count() - 1);
    setPending();
  });
  connect(removePage_, &QPushButton::clicked, this, [this] {
    auto current = currentLayout();
    auto pages = current.value("pages").toArray();
    if (pages.size() <= 1) return;
    pages.removeAt(std::clamp(page_->currentIndex(), 0, int(pages.size()) - 1));
    current.insert("pages", pages);
    setCurrentLayout(current);
    rebuildPages();
    setPending();
  });
  connect(action_, &QComboBox::currentIndexChanged, this, [this] {
    if (updating_) return;
    auto current = currentLayout();
    auto pages = current.value("pages").toArray();
    const int pageIndex = currentPage();
    if (pageIndex < 0 || pageIndex >= pages.size()) return;
    auto keys = pages.at(pageIndex).toArray();
    if (selectedKey_ < 0 || selectedKey_ >= keys.size()) return;
    keys[selectedKey_] = action_->currentData().toString();
    pages[pageIndex] = keys;
    current.insert("pages", pages);
    setCurrentLayout(current);
    setPending();
    refreshPreview();
  });
  connect(reset_, &QPushButton::clicked, this, [this] {
    auto layouts = config_.value("layouts").toObject();
    layouts.remove(QString::fromLatin1(modelInfo(currentModel()).id));
    config_.insert("layouts", layouts);
    selectedKey_ = 0;
    rebuildModel();
    setPending();
  });
  connect(save_, &QPushButton::clicked, this, &StreamDeckSettingsPage::save);
  reload();
  retranslate();
}

void StreamDeckSettingsPage::setController(StreamDeckController *controller) {
  if (controller_) disconnect(controller_, nullptr, this, nullptr);
  controller_ = controller;
  if (controller_)
    connect(controller_, &StreamDeckController::statusChanged, this, &StreamDeckSettingsPage::updateStatus);
  // Default the editor to the connected model.
  if (controller_) {
    if (const auto connected = controller_->connectedModel()) {
      const int index = model_->findData(QString::fromLatin1(modelInfo(*connected).id));
      if (index >= 0 && index != model_->currentIndex()) model_->setCurrentIndex(index);
    }
  }
  updateStatus();
  refreshPreview();
}

ModelKind StreamDeckSettingsPage::currentModel() const {
  return modelFromId(model_->currentData().toString()).value_or(ModelKind::Mini);
}

int StreamDeckSettingsPage::currentPage() const { return std::max(0, page_->currentIndex()); }

QJsonObject StreamDeckSettingsPage::currentLayout() const {
  return streamDeckSettings::layoutFor(config_, currentModel());
}

void StreamDeckSettingsPage::setCurrentLayout(const QJsonObject &value) {
  auto layouts = config_.value("layouts").toObject();
  const QString id = QString::fromLatin1(modelInfo(currentModel()).id);
  // Keep the saved file small: defaults are implicit.
  if (value == streamDeckSettings::layoutFor(streamDeckSettings::defaults(), currentModel()))
    layouts.remove(id);
  else
    layouts.insert(id, value);
  config_.insert("layouts", layouts);
}

void StreamDeckSettingsPage::reload() {
  auto settings = makeControllerSettings();
  config_ = streamDeckSettings::load(settings);
  updating_ = true;
  enabled_->setChecked(config_.value("enabled").toBool());
  brightness_->setValue(config_.value("brightness").toInt(streamDeckSettings::kDefaultBrightness));
  updating_ = false;
  elgatoRunning_ = elgatoSoftwareRunning();
  rebuildModel();
  saveStatus_->clear();
  updateStatus();
}

void StreamDeckSettingsPage::rebuildModel() {
  const ModelInfo &model = modelInfo(currentModel());
  qDeleteAll(keys_);
  keys_.clear();
  for (int key = 0; key < model.keyCount; ++key) {
    auto *button = new QToolButton(gridHost_);
    button->setObjectName(QStringLiteral("streamDeckKey%1").arg(key + 1));
    setSettingsRole(button, "deckKey");
    button->setCheckable(true);
    button->setAutoExclusive(false);
    // Show the keys at their real pixel size (72-120 px).
    button->setIconSize(QSize(model.keyPixels, model.keyPixels));
    button->setFixedSize(model.keyPixels + scalePx(10), model.keyPixels + scalePx(10));
    grid_->addWidget(button, key / model.columns, key % model.columns);
    connect(button, &QToolButton::clicked, this, [this, key] { selectKey(key); });
    keys_.append(button);
  }
  dialsHost_->setVisible(model.dialCount > 0);
  screenPreview_->setVisible(!model.screenSize.isEmpty());
  const auto dialIds = currentLayout().value("dials").toArray();
  updating_ = true;
  for (int dial = 0; dial < dials_.size(); ++dial)
    dials_[dial]->setCurrentIndex(std::max(0, dials_[dial]->findData(dialIds.at(dial).toString())));
  updating_ = false;
  rebuildPages();
  retranslate();
}

void StreamDeckSettingsPage::rebuildPages() {
  const int pages = int(currentLayout().value("pages").toArray().size());
  const int previous = page_->currentIndex();
  updating_ = true;
  page_->clear();
  for (int index = 0; index < pages; ++index)
    page_->addItem(uiText("streamdeck.page_number").arg(index + 1));
  page_->setCurrentIndex(std::clamp(previous, 0, pages - 1));
  updating_ = false;
  removePage_->setEnabled(pages > 1);
  addPage_->setEnabled(pages < streamDeckSettings::kMaximumPages);
  selectKey(std::clamp(selectedKey_, 0, int(keys_.size()) - 1));
  refreshPreview();
}

void StreamDeckSettingsPage::refreshPreview() {
  const ModelInfo &model = modelInfo(currentModel());
  const auto pages = currentLayout().value("pages").toArray();
  const int pageIndex = std::clamp(currentPage(), 0, int(pages.size()) - 1);
  const auto ids = pages.at(pageIndex).toArray();
  const DeckState state = controller_ && controller_->status().enabled ? controller_->currentState() : sampleState();
  const PageInfo page{pageIndex, int(pages.size())};
  for (int key = 0; key < keys_.size(); ++key) {
    const QString id = ids.at(key).toString(streamDeckSettings::noneId());
    keys_[key]->setIcon(QPixmap::fromImage(renderKey(id, state, page, model.keyPixels)));
    keys_[key]->setToolTip(streamDeckSettings::actionLabel(id));
    keys_[key]->setAccessibleName(uiText("streamdeck.key_number").arg(key + 1) +
                                  QStringLiteral(": ") + streamDeckSettings::actionLabel(id));
  }
  if (!model.screenSize.isEmpty()) {
    QStringList dialIds;
    for (const auto &id : currentLayout().value("dials").toArray()) dialIds.append(id.toString());
    const QImage screen = model.kind == ModelKind::Plus ? renderTouchStrip(dialIds, state, model.screenSize)
                                                        : renderInfoScreen(state, model.screenSize);
    screenPreview_->setPixmap(QPixmap::fromImage(screen));
  }
}

void StreamDeckSettingsPage::selectKey(int key) {
  selectedKey_ = key;
  for (int index = 0; index < keys_.size(); ++index) keys_[index]->setChecked(index == key);
  keyLabel_->setText(uiText("streamdeck.key_action").arg(key + 1));
  updateActionCombo();
}

void StreamDeckSettingsPage::updateActionCombo() {
  const auto pages = currentLayout().value("pages").toArray();
  const auto ids = pages.at(std::clamp(currentPage(), 0, int(pages.size()) - 1)).toArray();
  const QString id = ids.at(selectedKey_).toString(streamDeckSettings::noneId());
  updating_ = true;
  if (action_->count() == 0) {
    for (const auto &actionId : streamDeckSettings::keyActionIds())
      action_->addItem(streamDeckSettings::actionLabel(actionId), actionId);
  }
  action_->setCurrentIndex(std::max(0, action_->findData(id)));
  updating_ = false;
}

void StreamDeckSettingsPage::setPending() {
  saveStatus_->setText(uiText("streamdeck.pending"));
}

void StreamDeckSettingsPage::save() {
  const auto error = streamDeckSettings::validationError(config_);
  if (!error.isEmpty()) {
    saveStatus_->setText(uiText("settings.manage.failed"));
    return;
  }
  auto settings = makeControllerSettings();
  auto values = controllerSettingsSnapshot(settings);
  values.insert(streamDeckSettings::settingsKey(), config_);
  if (!replaceControllerSettings(settings, values)) {
    saveStatus_->setText(uiText("settings.manage.failed"));
    return;
  }
  saveStatus_->setText(uiText("streamdeck.saved"));
  emit saved();
  updateStatus();
}

void StreamDeckSettingsPage::updateStatus() {
  QString text;
  bool ready = false;
  bool enabled = true;
  if (!controller_) {
    text = uiText("streamdeck.status.unavailable");
    enabled = false;
  } else {
    const auto status = controller_->status();
    if (status.enabled) elgatoRunning_ = status.elgatoSoftwareRunning;
    if (!status.enabled) {
      text = uiText("streamdeck.status.disabled");
      enabled = false;
    } else if (!status.connected.isEmpty()) {
      QStringList names;
      for (const auto &device : status.connected) names.append(device.productName);
      text = uiText("streamdeck.status.connected").arg(names.join(QStringLiteral(", ")));
      ready = true;
    } else {
      text = uiText("streamdeck.status.none");
    }
    for (const auto &failure : status.failures)
      text += QLatin1Char('\n') + uiText("streamdeck.status.open_failed").arg(failure);
    // Mark the connected model in the selector.
    QSet<ModelKind> connected;
    for (const auto &device : status.connected) connected.insert(device.kind);
    for (int index = 0; index < model_->count(); ++index) {
      const auto kind = modelFromId(model_->itemData(index).toString()).value_or(ModelKind::Mini);
      model_->setItemText(index, connected.contains(kind)
          ? uiText("streamdeck.model_connected").arg(modelName(kind)) : modelName(kind));
    }
  }
  if (status_->text() != text) status_->setText(text);
  if (status_->property("ready").toBool() != ready || status_->property("enabled").toBool() != enabled) {
    status_->setProperty("ready", ready);
    status_->setProperty("enabled", enabled);
    setSettingsRole(status_, "connection");
  }
  warning_->setVisible(elgatoRunning_);
}

void StreamDeckSettingsPage::retranslate() {
  title_->setText(uiText("streamdeck.title"));
  description_->setText(uiText("streamdeck.description"));
  enabled_->setText(uiText("streamdeck.enable"));
  brightnessLabel_->setText(uiText("streamdeck.brightness"));
  warning_->setText(uiText("streamdeck.elgato_running"));
  modelLabel_->setText(uiText("streamdeck.model"));
  pageLabel_->setText(uiText("streamdeck.page"));
  addPage_->setText(uiText("streamdeck.add_page"));
  removePage_->setText(uiText("streamdeck.remove_page"));
  dialsLabel_->setText(uiText("streamdeck.dials"));
  for (int dial = 0; dial < dials_.size(); ++dial) {
    dialLabels_[dial]->setText(uiText("streamdeck.dial_number").arg(dial + 1));
    for (int index = 0; index < dials_[dial]->count(); ++index)
      dials_[dial]->setItemText(index, streamDeckSettings::dialLabel(dials_[dial]->itemData(index).toString()));
  }
  const auto kind = currentModel();
  help_->setText(kind == ModelKind::Neo ? uiText("streamdeck.help.neo")
                 : kind == ModelKind::Plus ? uiText("streamdeck.help.plus")
                 : uiText("streamdeck.help.keys"));
  reset_->setText(uiText("streamdeck.reset_layout"));
  save_->setText(uiText("settings.shortcuts.save"));
  for (int index = 0; index < action_->count(); ++index)
    action_->setItemText(index, streamDeckSettings::actionLabel(action_->itemData(index).toString()));
  {
    updating_ = true;
    for (int index = 0; index < page_->count(); ++index)
      page_->setItemText(index, uiText("streamdeck.page_number").arg(index + 1));
    updating_ = false;
  }
  retranslateSettingsGroups(this);
  keyLabel_->setText(uiText("streamdeck.key_action").arg(selectedKey_ + 1));
  updateStatus();
  refreshPreview();
}

void StreamDeckSettingsPage::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::LanguageChange) retranslate();
}

void StreamDeckSettingsPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  if (!controller_ || !controller_->status().enabled) elgatoRunning_ = elgatoSoftwareRunning();
  updateStatus();
  refreshPreview();
  previewTimer_->start();
}

void StreamDeckSettingsPage::hideEvent(QHideEvent *event) {
  previewTimer_->stop();
  QWidget::hideEvent(event);
}
} // namespace vtrpon
