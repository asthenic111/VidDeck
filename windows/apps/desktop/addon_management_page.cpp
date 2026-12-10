#include "addon_management_page.h"

#include "addon_package.h"
#include "addon_runtime_guidance.h"
#include "controller_scaling.h"
#include "language_text.h"
#include "ndi_notice.h"
#include "settings_style.h"
#include "skins/controller_skin.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCheckBox>
#include <QDebug>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QShowEvent>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>

namespace {
// VidDeck: the installer puts the VidDeck builds of the add-ons here
// (<id>-<version>-windows-x64.viddeckaddon). Nothing is downloaded.
QString bundledDirectory() {
  return QCoreApplication::applicationDirPath() + QStringLiteral("/addon-packages");
}
} // namespace

AddonManagementPage::AddonManagementPage(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("addonManagementPage"));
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
  auto *catalogRow = new QHBoxLayout;
  catalogStatus_ = new QLabel(this);
  catalogStatus_->setWordWrap(true);
  vtrpon::setSettingsRole(catalogStatus_, "status");
  catalogRow->addWidget(catalogStatus_, 1);
  refreshButton_ = new QPushButton(this);
  refreshButton_->setObjectName(QStringLiteral("addonCatalogRefresh"));
  catalogRow->addWidget(refreshButton_);
  layout->addLayout(catalogRow);
  const auto ids = vtrpon::addons::ids();
  const auto runtimeTargets = vtrpon::addonRuntimeTargets();
  for (int i = 0; i < int(rows_.size()); ++i) {
    auto &row = rows_[i];
    row.id = ids.at(i);
    auto *group = new QGroupBox(this);
    group->setObjectName(QStringLiteral("addonRow%1").arg(i));
    auto *groupLayout = new QVBoxLayout(group);
    row.title = new QLabel(group);
    vtrpon::setSettingsRole(row.title, "fieldLabel");
    groupLayout->addWidget(row.title);
    row.description = new QLabel(group);
    row.description->setWordWrap(true);
    vtrpon::setSettingsRole(row.description, "description");
    groupLayout->addWidget(row.description);
    if (row.id == QLatin1String("viddeck-network-video-addon"))
      groupLayout->addWidget(vtrpon::createNdiNotice(group));
    row.status = new QLabel(group);
    row.status->setWordWrap(true);
    vtrpon::setSettingsRole(row.status, "status");
    groupLayout->addWidget(row.status);
    for (const auto &target : runtimeTargets) {
      if (target.id != row.id) continue;
      row.runtime = new vtrpon::AddonRuntimeStatusWidget(target.file, group);
      groupLayout->addWidget(row.runtime);
      {
        auto *operation = new QLabel(group);
        operation->setObjectName(QStringLiteral("addonOperationalStatus%1").arg(i));
        operation->setWordWrap(true); operation->setTextFormat(Qt::PlainText);
        vtrpon::setSettingsRole(operation, "status"); groupLayout->addWidget(operation);
        auto *timer = new QTimer(operation);
        const auto update = [operation, runtime = row.runtime, id = row.id] {
          operation->setVisible(!runtime->isHidden());
          operation->setText(vtrpon::addonOperationalStatus(id));
        };
        connect(timer, &QTimer::timeout, operation, update); timer->start(500); update();
      }
      break;
    }
    auto *actions = new QHBoxLayout;
    row.install = new QPushButton(group);
    row.install->setObjectName(QStringLiteral("addonInstall%1").arg(i));
    row.uninstall = new QPushButton(group);
    row.uninstall->setObjectName(QStringLiteral("addonUninstall%1").arg(i));
    actions->addWidget(row.install);
    actions->addWidget(row.uninstall);
    actions->addStretch();
    groupLayout->addLayout(actions);
    layout->addWidget(group);
    connect(row.install, &QPushButton::clicked, this, [this, i] { installBundled(i); });
    connect(row.uninstall, &QPushButton::clicked, this, [this, i] {
      const QString root = QCoreApplication::applicationDirPath();
      const bool manual = vtrpon::addons::installed(root, rows_[i].id).isEmpty();
      if (QMessageBox::question(
              this, vtrpon::uiText("settings.addons.title"),
              vtrpon::uiText(manual ? "settings.addons.confirm_manual_uninstall" :
                                       "settings.addons.confirm_uninstall")
                  .arg(rows_[i].title->text()),
              QMessageBox::Cancel | QMessageBox::Yes,
              QMessageBox::Cancel) != QMessageBox::Yes) return;
      QString error;
      if (vtrpon::addons::queueUninstall(root, rows_[i].id, &error)) {
        setMessage(vtrpon::uiText("settings.addons.pending"));
      } else {
        setMessage(vtrpon::uiText("settings.addons.operation_failed").arg(error));
      }
      reload();
    });
  }
  auto *localRow = new QHBoxLayout;
  localButton_ = new QPushButton(this);
  localButton_->setObjectName(QStringLiteral("addonInstallLocal"));
  localRow->addWidget(localButton_);
  localRow->addStretch();
  layout->addLayout(localRow);
  message_ = new QLabel(this);
  message_->setObjectName(QStringLiteral("addonOperationStatus"));
  message_->setWordWrap(true);
  vtrpon::setSettingsRole(message_, "status");
  layout->addWidget(message_);
  layout->addStretch();
  connect(refreshButton_, &QPushButton::clicked, this,
          &AddonManagementPage::scanBundled);
  connect(localButton_, &QPushButton::clicked, this, [this] {
    const QString path = QFileDialog::getOpenFileName(
        this, vtrpon::uiText("settings.addons.local"), {},
        QStringLiteral("VidDeck add-on (*.viddeckaddon)"));
    if (path.isEmpty()) return;
    QString error;
    busy_ = true;
    reload();
    const bool success = reviewAndQueue(path, {}, {}, {}, &error);
    if (success)
      setMessage(vtrpon::uiText("settings.addons.pending"));
    else if (!error.isEmpty())
      setMessage(vtrpon::uiText("settings.addons.operation_failed").arg(error));
    else setMessage({});
    busy_ = false;
    reload();
    if (success) promptRestart();
  });
  retranslate();
  reload();
}

void AddonManagementPage::setMessage(const QString &text) {
  message_->setText(text);
}

void AddonManagementPage::reload() {
  const QString root = QCoreApplication::applicationDirPath();
  for (auto &row : rows_) {
    const auto record = vtrpon::addons::installed(root, row.id);
    const bool pending = QFileInfo::exists(
        vtrpon::addons::stateDirectory(root) + QLatin1Char('/') + row.id +
        QStringLiteral(".job.json"));
    const bool present = QFileInfo::exists(root + QLatin1Char('/') +
                                            vtrpon::addons::entryPath(row.id));
    const QString current = record.value(QStringLiteral("manifest")).toObject()
                                .value(QStringLiteral("version")).toString();
    const bool missing = vtrpon::addons::installedFilesMissing(root, row.id);
    QString status;
    if (pending) status = vtrpon::uiText("settings.addons.waiting");
    else if (missing)
      status = vtrpon::uiText("settings.addons.files_missing").arg(current);
    else if (!record.isEmpty())
      status = vtrpon::uiText("settings.addons.installed").arg(current);
    else if (present) status = vtrpon::uiText("settings.addons.manual");
    else status = vtrpon::uiText("settings.addons.not_installed");
    QFile failure(vtrpon::addons::stateDirectory(root) + QLatin1Char('/') +
                  row.id + QStringLiteral(".error.txt"));
    if (!pending && failure.open(QIODevice::ReadOnly))
      status += QStringLiteral("\n") +
                vtrpon::uiText("settings.addons.last_error")
                    .arg(QString::fromUtf8(failure.readAll()).trimmed());
    if (!row.availableVersion.isEmpty())
      status += QStringLiteral("  ·  ") +
                vtrpon::uiText("settings.addons.available").arg(row.availableVersion);
    row.status->setText(status);
    const bool newer = record.isEmpty() || missing ||
        vtrpon::addons::compareVersions(current, row.availableVersion) < 0;
    row.install->setEnabled(!busy_ && !pending && !row.bundledPath.isEmpty() &&
                            (!present || !record.isEmpty()) && newer);
    row.install->setText(vtrpon::uiText((record.isEmpty() || missing) ?
                           "settings.addons.install" : "settings.addons.update"));
    row.uninstall->setEnabled(!busy_ && !pending &&
                               (!record.isEmpty() || present));
  }
  localButton_->setEnabled(!busy_);
  refreshButton_->setEnabled(!busy_ && !catalogBusy_);
}

void AddonManagementPage::retranslate() {
  title_->setText(vtrpon::uiText("settings.addons.title"));
  description_->setText(vtrpon::uiText("settings.addons.description"));
  refreshButton_->setText(vtrpon::uiText("settings.addons.refresh"));
  localButton_->setText(vtrpon::uiText("settings.addons.local"));
  rows_[0].title->setText(QStringLiteral("NDI\u00AE"));
  rows_[0].description->setText(vtrpon::uiText("settings.addons.ndi"));
  for (auto &row : rows_) {
    row.uninstall->setText(vtrpon::uiText("settings.addons.uninstall"));
    if (row.runtime) row.runtime->retranslate();
  }
  reload();
}

void AddonManagementPage::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::LanguageChange) retranslate();
}

void AddonManagementPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  for (auto &row : rows_) if (row.runtime) row.runtime->check();
  if (!catalogRequested_) {
    catalogRequested_ = true;
    scanBundled();
  }
}

void AddonManagementPage::scanBundled() {
  if (busy_ || catalogBusy_) return;
  catalogBusy_ = true;
  catalogStatus_->setText(vtrpon::uiText("settings.addons.checking"));
  int found = 0;
  const QDir directory(bundledDirectory());
  for (auto &row : rows_) {
    row.availableVersion.clear(); row.bundledPath.clear(); row.sha256.clear();
    const auto files = directory.entryInfoList(
        {row.id + QStringLiteral("-*-windows-x64.viddeckaddon")}, QDir::Files, QDir::Name);
    for (const QFileInfo &file : files) {
      vtrpon::addons::Package package;
      QString error;
      if (!vtrpon::addons::readPackage(file.absoluteFilePath(), &package, &error) ||
          package.manifest.value(QStringLiteral("id")).toString() != row.id) {
        qWarning().noquote() << "ADDON bundled package rejected:" << file.fileName() << error;
        continue;
      }
      const QString version = package.manifest.value(QStringLiteral("version")).toString();
      // readPackage() already accepted the manifest (id, X.Y.Z version, contract).
      if (version.isEmpty() ||
          (!row.availableVersion.isEmpty() &&
           vtrpon::addons::compareVersions(version, row.availableVersion) <= 0))
        continue;
      row.availableVersion = version;
      row.bundledPath = file.absoluteFilePath();
      row.sha256 = package.sha256;
    }
    if (!row.bundledPath.isEmpty()) ++found;
  }
  catalogBusy_ = false;
  catalogStatus_->setText(vtrpon::uiText(found ?
      "settings.addons.catalog_ready" : "settings.addons.catalog_unavailable"));
  reload();
}

void AddonManagementPage::installBundled(int index) {
  if (busy_ || index < 0 || index >= int(rows_.size())) return;
  const auto row = rows_.at(index);
  if (row.bundledPath.isEmpty() || !QFileInfo::exists(row.bundledPath)) {
    scanBundled();
    return;
  }
  busy_ = true;
  setMessage(vtrpon::uiText("settings.addons.downloading").arg(row.title->text()));
  reload();
  QString error;
  const bool success = reviewAndQueue(row.bundledPath, row.id, row.availableVersion,
                                      row.sha256, &error);
  if (success) setMessage(vtrpon::uiText("settings.addons.pending"));
  else if (!error.isEmpty())
    setMessage(vtrpon::uiText("settings.addons.operation_failed").arg(error));
  else setMessage({});
  busy_ = false;
  reload();
  if (success) promptRestart();
}

void AddonManagementPage::promptRestart() {
  QMessageBox question(QMessageBox::Question,
      vtrpon::uiText("settings.addons.restart_title"),
      vtrpon::uiText("settings.addons.restart_question"),
      QMessageBox::Yes | QMessageBox::No, this);
  question.setObjectName(QStringLiteral("addonRestartDialog"));
  question.setPalette(vtrpon::controllerSkinPalette(
      *qApp, vtrpon::ControllerSkinPalette::VtrPonClasic));
  question.setStyleSheet(vtrpon::settingsStyleSheet(question.objectName()));
  question.setDefaultButton(QMessageBox::No);
  const bool ja = vtrpon::uiText("runtime.language") == QStringLiteral("ja");
  question.button(QMessageBox::Yes)->setText(ja ? QStringLiteral("はい") : QStringLiteral("Yes"));
  question.button(QMessageBox::No)->setText(ja ? QStringLiteral("いいえ") : QStringLiteral("No"));
  if (question.exec() == QMessageBox::Yes) emit restartRequested();
}

bool AddonManagementPage::reviewAndQueue(const QString &path,
                                          const QString &expectedId,
                                          const QString &expectedVersion,
                                          const QString &expectedSha256,
                                          QString *error) {
  vtrpon::addons::Package package;
  if (!vtrpon::addons::readPackage(path, &package, error)) return false;
  if ((!expectedId.isEmpty() && package.manifest.value(QStringLiteral("id")).toString() != expectedId) ||
      (!expectedVersion.isEmpty() && package.manifest.value(QStringLiteral("version")).toString() != expectedVersion) ||
      (!expectedSha256.isEmpty() && package.sha256 != expectedSha256)) {
    *error = QStringLiteral("The package does not match the catalog.");
    return false;
  }
  if (package.agreements.isEmpty()) {
    *error = vtrpon::uiText("settings.addons.agreement_missing");
    return false;
  }
  if (!confirmAgreement(package)) return false;
  return vtrpon::addons::queueInstall(
      QCoreApplication::applicationDirPath(), path,
      package.manifest.value(QStringLiteral("id")).toString(),
      package.manifest.value(QStringLiteral("version")).toString(),
      package.sha256, vtrpon::addons::consentReceipt(package), error);
}

bool AddonManagementPage::confirmAgreement(const vtrpon::addons::Package &package) {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("addonAgreementDialog"));
  dialog.setAttribute(Qt::WA_StyledBackground, true);
  dialog.setPalette(vtrpon::controllerSkinPalette(
      *qApp, vtrpon::ControllerSkinPalette::VtrPonClasic));
  dialog.setStyleSheet(vtrpon::settingsStyleSheet(dialog.objectName()));
  dialog.setWindowTitle(vtrpon::uiText("settings.addons.agreement_title"));
  dialog.resize(vtrpon::scalePx(760), vtrpon::scalePx(580));
  auto *layout = new QVBoxLayout(&dialog);
  auto *heading = new QLabel(vtrpon::uiText("settings.addons.agreement_intro")
      .arg(package.manifest.value(QStringLiteral("id")).toString(),
           package.manifest.value(QStringLiteral("version")).toString()), &dialog);
  heading->setWordWrap(true);
  layout->addWidget(heading);
  auto *documents = new QTabWidget(&dialog);
  documents->setObjectName(QStringLiteral("addonAgreementDocuments"));
  auto addDocument = [documents](const vtrpon::addons::File &file, const QString &prefix) {
    auto *viewer = new QTextEdit(documents);
    viewer->setReadOnly(true);
    viewer->setAcceptRichText(false);
    viewer->setPlainText(QString::fromUtf8(file.contents));
    documents->addTab(viewer, prefix + file.path.section(QLatin1Char('/'), -1));
  };
  for (const auto &file : package.agreements)
    addDocument(file, vtrpon::uiText("settings.addons.agreement_tab"));
  for (const auto &file : package.notices)
    addDocument(file, vtrpon::uiText("settings.addons.notice_tab"));
  layout->addWidget(documents, 1);
  auto *check = new QCheckBox(vtrpon::uiText("settings.addons.agreement_check"), &dialog);
  check->setObjectName(QStringLiteral("addonAgreementCheck"));
  layout->addWidget(check);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
  auto *agree = buttons->addButton(vtrpon::uiText("settings.addons.agreement_accept"),
                                   QDialogButtonBox::AcceptRole);
  agree->setObjectName(QStringLiteral("addonAgreementAccept"));
  agree->setEnabled(false);
  connect(check, &QCheckBox::toggled, agree, &QWidget::setEnabled);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  return dialog.exec() == QDialog::Accepted && check->isChecked();
}
