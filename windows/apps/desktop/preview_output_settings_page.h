#pragma once
// VidDeck 1.38.0: Settings > Preview Output.
#include "language_text.h"
#include "ndi_outputs.h"
#include "network_video.h"
#include "preview_output.h"
#include "screen_display_name.h"
#include "settings_style.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

namespace vtrpon {

class PreviewOutputSettingsPage final : public QWidget {
public:
  PreviewOutputSettingsPage(PreviewOutputController *controller, QWidget *parent = nullptr)
      : QWidget(parent), controller_(controller) {
    setObjectName(QStringLiteral("previewOutputSettingsPage"));
    setSettingsRole(this, "page");
    auto *layout = new QVBoxLayout(this);
    auto *title = new QLabel(uiText("settings.navigation.preview_output"), this);
    setSettingsRole(title, "pageTitle");
    layout->addWidget(title);
    auto *description = new QLabel(uiText("settings.preview_output.description"), this);
    description->setWordWrap(true);
    setSettingsRole(description, "description");
    layout->addWidget(description);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(content);
    content->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    layout->addWidget(scroll, 1);

    const PreviewOutputSettings saved = savedPreviewOutputSettings();
    // Screens.
    auto *screensGroup = createSettingsGroup(content, "settings.preview_output.screens");
    auto *screensLayout = new QVBoxLayout(screensGroup);
    screensLayout->setContentsMargins(scalePx(16), scalePx(16), scalePx(16), scalePx(16));
    screensLayout->setSpacing(scalePx(10));
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(scalePx(24));
    const QStringList blocked = controller_ ? controller_->blockedScreenNames() : QStringList();
    int row = 0;
    for (QScreen *screen : QGuiApplication::screens()) {
      const bool isBlocked = blocked.contains(screen->name());
      auto *show = new QCheckBox(screenDisplayLabel(screen) +
                                     (isBlocked ? uiText("settings.preview_output.screen_in_use")
                                                : QString()),
                                 screensGroup);
      show->setObjectName(QStringLiteral("previewOutputScreen%1").arg(row));
      auto *guides = new QCheckBox(uiText("settings.preview_output.guides"), screensGroup);
      guides->setObjectName(QStringLiteral("previewOutputScreenGuides%1").arg(row));
      for (const PreviewOutputScreen &entry : saved.screens) {
        if (entry.screenName != screen->name()) continue;
        show->setChecked(true);
        guides->setChecked(entry.guides);
      }
      show->setEnabled(!isBlocked);
      guides->setEnabled(!isBlocked && show->isChecked());
      grid->addWidget(show, row, 0);
      grid->addWidget(guides, row, 1);
      screenRows_.append({screen->name(), show, guides});
      connect(show, &QCheckBox::toggled, this, [this, guides](bool on) {
        guides->setEnabled(on);
        save();
      });
      connect(guides, &QCheckBox::toggled, this, [this] { save(); });
      ++row;
    }
    // Screens that are configured but not connected now stay saved.
    for (const PreviewOutputScreen &entry : saved.screens) {
      bool present = false;
      for (QScreen *screen : QGuiApplication::screens()) present |= screen->name() == entry.screenName;
      if (!present) absentScreens_.append(entry);
    }
    grid->setColumnStretch(2, 1);
    screensLayout->addLayout(grid);
    auto *screenNote = new QLabel(uiText("settings.preview_output.screen_note"), screensGroup);
    screenNote->setWordWrap(true);
    setSettingsRole(screenNote, "status");
    screensLayout->addWidget(screenNote);
    contentLayout->addWidget(screensGroup);

    // NDI.
    auto *ndiGroup = createSettingsGroup(content, "settings.preview_output.ndi");
    auto *ndiLayout = new QVBoxLayout(ndiGroup);
    ndiLayout->setContentsMargins(scalePx(16), scalePx(16), scalePx(16), scalePx(16));
    ndiLayout->setSpacing(scalePx(10));
    // VidDeck 1.39.0: one of the destinations of Settings > NDI.
    auto *form = new QFormLayout;
    auto *nameLabel = new QLabel(uiText("ndi_outputs.destination"), ndiGroup);
    setSettingsRole(nameLabel, "fieldLabel");
    ndiDestination_ = new NdiDestinationCombo(NdiSource::Preview, ndiGroup);
    nameLabel->setBuddy(ndiDestination_);
    form->addRow(nameLabel, ndiDestination_);
    ndiLayout->addLayout(form);
    auto *ndiNote = new QLabel(uiText("ndi_outputs.managed_note"), ndiGroup);
    ndiNote->setWordWrap(true);
    setSettingsRole(ndiNote, "status");
    ndiLayout->addWidget(ndiNote);
    ndiGuides_ = new QCheckBox(uiText("settings.preview_output.guides"), ndiGroup);
    ndiGuides_->setObjectName(QStringLiteral("previewOutputNdiGuides"));
    ndiGuides_->setChecked(saved.ndiGuides);
    ndiLayout->addWidget(ndiGuides_);
    ndiStatus_ = new QLabel(ndiGroup);
    ndiStatus_->setWordWrap(true);
    setSettingsRole(ndiStatus_, "status");
    ndiLayout->addWidget(ndiStatus_);
    const bool addon = networkVideoAddonInstalled();
    // VidDeck 1.39.4: the combo follows "Enable NDI output" itself; the
    // guides follow it here.
    const auto followNdi = [this, addon] {
      ndiGuides_->setEnabled(addon && savedNdiOutputs().enabled);
      if (!addon) ndiDestination_->setEnabled(false);
    };
    followNdi();
    connect(NdiOutputsNotifier::instance(), &NdiOutputsNotifier::changed, this, followNdi);
    contentLayout->addWidget(ndiGroup);
    contentLayout->addStretch(1);
    connect(ndiGuides_, &QCheckBox::toggled, this, [this] { save(); });
    auto *timer = new QTimer(this);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, this, [this, addon] { updateStatus(addon); });
    timer->start();
    updateStatus(addon);
  }

private:
  struct ScreenRow {
    QString name;
    QCheckBox *show = nullptr;
    QCheckBox *guides = nullptr;
  };

  void save() {
    PreviewOutputSettings value;
    for (const ScreenRow &row : std::as_const(screenRows_))
      if (row.show->isChecked()) value.screens.append({row.name, row.guides->isChecked()});
    value.screens.append(absentScreens_);
    const PreviewOutputSettings saved = savedPreviewOutputSettings();
    value.ndiEnabled = saved.ndiEnabled;
    value.ndiName = saved.ndiName;
    value.ndiGuides = ndiGuides_->isChecked();
    savePreviewOutputSettings(value);
    if (controller_) controller_->applySettings(value);
    updateStatus(networkVideoAddonInstalled());
  }

  void updateStatus(bool addon) {
    QString text;
    if (!addon) {
      text = uiText("settings.preview_output.ndi_no_addon");
    } else if (!savedNdiOutputs().enabled) {
      text = uiText("network_video.output_disabled");
    } else if (ndiDestination_->currentData().toString().isEmpty()) {
      text = uiText("settings.preview_output.ndi_off");
    } else {
      const PreviewNetworkVideoState state = previewNetworkVideoState();
      if (!state.error.isEmpty())
        text = uiText("settings.preview_output.ndi_error").arg(state.error);
      else if (state.running)
        text = uiText("settings.preview_output.ndi_running").arg(state.name).arg(state.sentFrames);
      else
        text = uiText("settings.preview_output.ndi_starting");
    }
    if (ndiStatus_->text() != text) ndiStatus_->setText(text);
  }

  QPointer<PreviewOutputController> controller_;
  QList<ScreenRow> screenRows_;
  QList<PreviewOutputScreen> absentScreens_;
  NdiDestinationCombo *ndiDestination_ = nullptr;
  QCheckBox *ndiGuides_ = nullptr;
  QLabel *ndiStatus_ = nullptr;
};

} // namespace vtrpon
