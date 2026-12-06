#include "sync_settings_page.h"

#include "controller_scaling.h"
#include "language_text.h"
#include "settings_style.h"
#include "sync_crypto.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

using namespace vtrpon::sync;

SyncSettingsPage::SyncSettingsPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("syncSettingsPage"));
  vtrpon::setSettingsRole(this, "page");
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(vtrpon::scalePx(8));
  title_ = new QLabel(this);
  vtrpon::setSettingsRole(title_, "pageTitle");
  layout->addWidget(title_);
  description_ = new QLabel(this);
  description_->setWordWrap(true);
  vtrpon::setSettingsRole(description_, "description");
  layout->addWidget(description_);

  form_ = new QFormLayout;
  form_->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  const auto addRow = [this](QWidget *field) {
    auto *label = new QLabel(this);
    label->setBuddy(field);
    fieldLabels_.append(label);
    form_->addRow(label, field);
  };
  const auto addLayoutRow = [this](QLayout *fieldLayout, QWidget *buddy) {
    auto *label = new QLabel(this);
    label->setBuddy(buddy);
    fieldLabels_.append(label);
    form_->addRow(label, fieldLayout);
  };

  enabled_ = new QCheckBox(this);
  enabled_->setObjectName(QStringLiteral("syncEnabled"));
  form_->addRow(enabled_);
  role_ = new QComboBox(this);
  role_->setObjectName(QStringLiteral("syncRole"));
  role_->addItem(QString(), int(Role::Primary));
  role_->addItem(QString(), int(Role::Secondary));
  addRow(role_);
  peerHost_ = new QLineEdit(this);
  peerHost_->setObjectName(QStringLiteral("syncPeerHost"));
  peerHost_->setPlaceholderText(QStringLiteral("192.168.1.20"));
  addRow(peerHost_);
  port_ = new QSpinBox(this);
  port_->setObjectName(QStringLiteral("syncPort"));
  port_->setRange(1024, 65530);
  addRow(port_);

  auto *passphraseRow = new QHBoxLayout;
  passphrase_ = new QLineEdit(this);
  passphrase_->setObjectName(QStringLiteral("syncPassphrase"));
  passphrase_->setEchoMode(QLineEdit::Password);
  setPassphrase_ = new QPushButton(this);
  setPassphrase_->setObjectName(QStringLiteral("syncSetPassphrase"));
  fingerprint_ = new QLabel(this);
  fingerprint_->setObjectName(QStringLiteral("syncKeyFingerprint"));
  passphraseRow->addWidget(passphrase_, 1);
  passphraseRow->addWidget(setPassphrase_);
  passphraseRow->addWidget(fingerprint_);
  addLayoutRow(passphraseRow, passphrase_);

  auto *rootRow = new QHBoxLayout;
  syncRoot_ = new QLineEdit(this);
  syncRoot_->setObjectName(QStringLiteral("syncRoot"));
  browseRoot_ = new QPushButton(this);
  rootRow->addWidget(syncRoot_, 1);
  rootRow->addWidget(browseRoot_);
  addLayoutRow(rootRow, syncRoot_);

  autoSwitcher_ = new QCheckBox(this);
  autoSwitcher_->setObjectName(QStringLiteral("syncAutoSwitcher"));
  form_->addRow(autoSwitcher_);
  auto *inputsRow = new QHBoxLayout;
  primaryInput_ = new QSpinBox(this);
  primaryInput_->setObjectName(QStringLiteral("syncPrimaryInput"));
  primaryInput_->setRange(1, 64);
  secondaryInput_ = new QSpinBox(this);
  secondaryInput_->setObjectName(QStringLiteral("syncSecondaryInput"));
  secondaryInput_->setRange(1, 64);
  inputsRow->addWidget(primaryInput_);
  inputsRow->addWidget(secondaryInput_);
  inputsRow->addStretch();
  addLayoutRow(inputsRow, primaryInput_);

  rate_ = new QSpinBox(this);
  rate_->setObjectName(QStringLiteral("syncTransferRate"));
  rate_->setRange(1, 500);
  rate_->setSuffix(QStringLiteral(" MB/s"));
  addRow(rate_);
  duringOnAir_ = new QCheckBox(this);
  duringOnAir_->setObjectName(QStringLiteral("syncTransferDuringOnAir"));
  form_->addRow(duringOnAir_);
  layout->addLayout(form_);

  auto *applyRow = new QHBoxLayout;
  apply_ = new QPushButton(this);
  apply_->setObjectName(QStringLiteral("syncApply"));
  applyRow->addWidget(apply_);
  applyRow->addStretch();
  layout->addLayout(applyRow);
  status_ = new QLabel(this);
  status_->setWordWrap(true);
  layout->addWidget(status_);
  liveStatus_ = new QLabel(this);
  liveStatus_->setObjectName(QStringLiteral("syncLiveStatus"));
  liveStatus_->setWordWrap(true);
  liveStatus_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(liveStatus_);
  layout->addStretch();

  connect(enabled_, &QCheckBox::toggled, this, &SyncSettingsPage::updateEnabledState);
  connect(autoSwitcher_, &QCheckBox::toggled, this, &SyncSettingsPage::updateEnabledState);
  connect(apply_, &QPushButton::clicked, this, &SyncSettingsPage::apply);
  connect(setPassphrase_, &QPushButton::clicked, this, [this] {
    const QString text = passphrase_->text();
    if (!text.isEmpty() && text.size() < 8) {
      status_->setText(vtrpon::uiText("settings.sync.passphrase_short"));
      return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool saved = saveSyncPassphrase(text);
    QApplication::restoreOverrideCursor();
    passphrase_->clear();
    updateFingerprint();
    status_->setText(vtrpon::uiText(saved ? "settings.sync.passphrase_saved"
                                          : "settings.sync.save_failed"));
  });
  connect(browseRoot_, &QPushButton::clicked, this, [this] {
    const QString directory = QFileDialog::getExistingDirectory(this, QString(), syncRoot_->text());
    if (!directory.isEmpty()) syncRoot_->setText(QDir::toNativeSeparators(directory));
  });
  auto *refresh = new QTimer(this);
  refresh->setInterval(500);
  connect(refresh, &QTimer::timeout, this, [this] {
    if (isVisible() && statusProvider_) liveStatus_->setText(statusProvider_());
  });
  refresh->start();
  reload();
  retranslate();
}

void SyncSettingsPage::setStatusProvider(std::function<QString()> provider) {
  statusProvider_ = std::move(provider);
}

void SyncSettingsPage::reload() {
  const SyncSettings settings = loadSyncSettings();
  enabled_->setChecked(settings.enabled);
  role_->setCurrentIndex(settings.role == Role::Primary ? 0 : 1);
  peerHost_->setText(settings.peerHost);
  port_->setValue(settings.port);
  syncRoot_->setText(QDir::toNativeSeparators(settings.syncRoot));
  autoSwitcher_->setChecked(settings.autoSwitcher);
  primaryInput_->setValue(settings.primarySwitcherInput);
  secondaryInput_->setValue(settings.secondarySwitcherInput);
  rate_->setValue(settings.transferRateMBps);
  duringOnAir_->setChecked(settings.transferDuringOnAir);
  updateFingerprint();
  updateEnabledState();
}

void SyncSettingsPage::updateFingerprint() {
  const QString fingerprint = keyFingerprint(loadSyncKey());
  fingerprint_->setText(fingerprint.isEmpty() ? vtrpon::uiText("settings.sync.no_key")
                                              : vtrpon::uiText("settings.sync.key_fingerprint")
                                                    .arg(fingerprint));
}

void SyncSettingsPage::updateEnabledState() {
  const bool on = enabled_->isChecked();
  for (QWidget *widget : std::initializer_list<QWidget *>{
           role_, peerHost_, port_, passphrase_, setPassphrase_, syncRoot_, browseRoot_,
           autoSwitcher_, rate_, duringOnAir_})
    widget->setEnabled(on);
  primaryInput_->setEnabled(on && autoSwitcher_->isChecked());
  secondaryInput_->setEnabled(on && autoSwitcher_->isChecked());
}

void SyncSettingsPage::apply() {
  SyncSettings settings;
  settings.enabled = enabled_->isChecked();
  settings.role = role_->currentIndex() == 1 ? Role::Secondary : Role::Primary;
  settings.peerHost = peerHost_->text().trimmed();
  settings.port = quint16(port_->value());
  const QString root = QDir::fromNativeSeparators(syncRoot_->text().trimmed());
  if (!root.isEmpty() && !QDir::isAbsolutePath(root)) {
    status_->setText(vtrpon::uiText("settings.sync.absolute_path"));
    return;
  }
  settings.syncRoot = root.isEmpty() ? defaultSyncRoot() : QDir::cleanPath(root);
  settings.autoSwitcher = autoSwitcher_->isChecked();
  settings.primarySwitcherInput = primaryInput_->value();
  settings.secondarySwitcherInput = secondaryInput_->value();
  settings.transferRateMBps = rate_->value();
  settings.transferDuringOnAir = duringOnAir_->isChecked();
  if (settings.enabled && (settings.peerHost.isEmpty() || loadSyncKey().isEmpty())) {
    status_->setText(vtrpon::uiText("settings.sync.incomplete"));
    return;
  }
  if (!saveSyncSettings(settings)) {
    status_->setText(vtrpon::uiText("settings.sync.save_failed"));
    return;
  }
  status_->setText(vtrpon::uiText(settings.enabled ? "settings.sync.applied"
                                                   : "settings.sync.disabled"));
  emit settingsApplied();
}

void SyncSettingsPage::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::LanguageChange) retranslate();
}

void SyncSettingsPage::retranslate() {
  title_->setText(vtrpon::uiText("settings.sync.title"));
  description_->setText(vtrpon::uiText("settings.sync.description"));
  enabled_->setText(vtrpon::uiText("settings.sync.enabled"));
  role_->setItemText(0, vtrpon::uiText("settings.sync.role.primary"));
  role_->setItemText(1, vtrpon::uiText("settings.sync.role.secondary"));
  const char *labels[] = {"settings.sync.role", "settings.sync.peer", "settings.sync.port",
                          "settings.sync.passphrase", "settings.sync.root",
                          "settings.sync.switcher_inputs", "settings.sync.rate"};
  for (int index = 0; index < fieldLabels_.size() && index < int(std::size(labels)); ++index)
    fieldLabels_[index]->setText(vtrpon::uiText(labels[index]));
  setPassphrase_->setText(vtrpon::uiText("settings.sync.set_passphrase"));
  passphrase_->setPlaceholderText(vtrpon::uiText("settings.sync.passphrase_placeholder"));
  browseRoot_->setText(vtrpon::uiText("settings.files.browse"));
  autoSwitcher_->setText(vtrpon::uiText("settings.sync.auto_switcher"));
  primaryInput_->setPrefix(vtrpon::uiText("settings.sync.primary_input_prefix"));
  secondaryInput_->setPrefix(vtrpon::uiText("settings.sync.secondary_input_prefix"));
  duringOnAir_->setText(vtrpon::uiText("settings.sync.during_on_air"));
  apply_->setText(vtrpon::uiText("common.apply"));
  updateFingerprint();
}
