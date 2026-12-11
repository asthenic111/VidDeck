#include "project_store.h"

#include "controller_scaling.h"
#include "controller_settings.h"
#include "language_text.h"
#include "large_dialog.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>

#include <algorithm>

namespace vtrpon {
namespace {

constexpr auto kFolderKey = "project/folder";
constexpr auto kLastPathKey = "project/lastPath";

} // namespace

QString projectFileSuffix() { return QStringLiteral("viddeck"); }

QString defaultProjectFolder() {
  const QString documents =
      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  return QDir(documents.isEmpty() ? QDir::homePath() : documents)
      .filePath(QStringLiteral("VidDeck Projects"));
}

QString projectFolder() {
  const QString folder = makeControllerSettings()
      .value(QString::fromLatin1(kFolderKey)).toString();
  return folder.isEmpty() ? defaultProjectFolder() : folder;
}

bool setProjectFolder(const QString &folder) {
  if (folder.isEmpty() || !QDir().mkpath(folder)) return false;
  auto settings = makeControllerSettings();
  settings.setValue(QString::fromLatin1(kFolderKey), QDir::cleanPath(folder));
  settings.sync();
  return settings.status() == QSettings::NoError;
}

StartupProjectAction decideStartupProject(const StartupProjectInputs &in) {
  if (in.startupProjectExists) return StartupProjectAction::OpenStartupProject;
  if (!in.syncEnabled) return StartupProjectAction::ShowLauncher;
  if (in.peerDecided && in.peerLeads) return StartupProjectAction::FollowPeer;
  if (!in.peerDecided && in.waitedMs < in.maxWaitMs) return StartupProjectAction::WaitForPeer;
  return in.lastProjectExists ? StartupProjectAction::OpenLastProject
                              : StartupProjectAction::ShowLauncher;
}

const char *startupProjectActionName(StartupProjectAction action) {
  switch (action) {
  case StartupProjectAction::OpenStartupProject: return "open the given project";
  case StartupProjectAction::WaitForPeer: return "wait for the other PC";
  case StartupProjectAction::FollowPeer: return "take the leading PC's project";
  case StartupProjectAction::OpenLastProject: return "open the last project";
  case StartupProjectAction::ShowLauncher: return "show the project list";
  }
  return "";
}

QString lastProjectPath() {
  return makeControllerSettings().value(QString::fromLatin1(kLastPathKey)).toString();
}

void setLastProjectPath(const QString &path) {
  auto settings = makeControllerSettings();
  settings.setValue(QString::fromLatin1(kLastPathKey), path);
  settings.sync();
}

QList<ProjectEntry> listProjects(const QString &folder) {
  QList<ProjectEntry> projects;
  const QDir directory(folder);
  for (const QFileInfo &info : directory.entryInfoList(
           {QStringLiteral("*.") + projectFileSuffix()}, QDir::Files)) {
    projects.append({info.completeBaseName(), info.absoluteFilePath(),
                     info.lastModified()});
  }
  std::sort(projects.begin(), projects.end(),
            [](const ProjectEntry &a, const ProjectEntry &b) {
              return a.modified > b.modified;
            });
  return projects;
}

QString projectNameFromPath(const QString &path) {
  return path.isEmpty() ? QString() : QFileInfo(path).completeBaseName();
}

QString projectPathForName(const QString &folder, const QString &name) {
  const QString trimmed = name.trimmed();
  static const QString forbidden = QStringLiteral("<>:\"/\\|?*");
  if (trimmed.isEmpty() || trimmed == QStringLiteral(".") ||
      trimmed == QStringLiteral("..") ||
      std::any_of(trimmed.cbegin(), trimmed.cend(), [](QChar c) {
        return c.unicode() < 32 || forbidden.contains(c);
      }))
    return {};
  return QDir(folder).filePath(trimmed + QLatin1Char('.') + projectFileSuffix());
}

QString askProjectName(QWidget *parent, const QString &title,
                       const QString &initialName) {
  QString name = initialName;
  while (true) {
    QInputDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setLabelText(uiText("project.name_prompt"));
    dialog.setTextValue(name);
    dialog.setCancelButtonText(uiText("common.cancel"));
    // Wide enough for typical project names (the default was ~200 px).
    dialog.setMinimumWidth(scalePx(520));
    makeLargeDialog(&dialog);
    if (dialog.exec() != QDialog::Accepted) return {};
    name = dialog.textValue();
    if (!projectPathForName(projectFolder(), name).isEmpty()) return name.trimmed();
    largeMessageBox(parent, QMessageBox::Warning, title, uiText("project.name_invalid"));
  }
}

std::optional<NewProjectRequest> askNewProject(QWidget *parent, const QString &title) {
  NewProjectRequest request;
  while (true) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("newProjectDialog"));
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(scalePx(560));
    makeLargeDialog(&dialog);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setSpacing(scalePx(8));
    auto *nameLabel = new QLabel(uiText("project.name_prompt"), &dialog);
    auto *name = new QLineEdit(request.name, &dialog);
    name->setObjectName(QStringLiteral("newProjectName"));
    nameLabel->setBuddy(name);
    auto *audioOnly = new QCheckBox(uiText("project.audio_only"), &dialog);
    audioOnly->setObjectName(QStringLiteral("newProjectAudioOnly"));
    audioOnly->setChecked(request.audioOnly);
    auto *description = new QLabel(uiText("project.audio_only_description"), &dialog);
    description->setObjectName(QStringLiteral("newProjectAudioOnlyDescription"));
    description->setWordWrap(true);
    description->setProperty("largeDialogNote", true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Cancel)->setText(uiText("common.cancel"));
    layout->addWidget(nameLabel);
    layout->addWidget(name);
    layout->addSpacing(scalePx(6));
    layout->addWidget(audioOnly);
    layout->addWidget(description);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    name->setFocus();
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    request.name = name->text();
    request.audioOnly = audioOnly->isChecked();
    if (!projectPathForName(projectFolder(), request.name).isEmpty()) {
      request.name = request.name.trimmed();
      return request;
    }
    largeMessageBox(parent, QMessageBox::Warning, title, uiText("project.name_invalid"));
  }
}

bool chooseProjectFolder(QWidget *parent) {
  const QString folder = QFileDialog::getExistingDirectory(
      parent, uiText("project.choose_folder"), projectFolder());
  if (folder.isEmpty()) return false;
  if (!setProjectFolder(folder)) {
    QMessageBox::warning(parent, uiText("project.choose_folder"),
                         uiText("project.folder_failed").arg(QDir::toNativeSeparators(folder)));
    return false;
  }
  return true;
}

ProjectLauncherDialog::ProjectLauncherDialog(QWidget *parent, bool startup)
    : QDialog(parent) {
  setObjectName(QStringLiteral("projectLauncherDialog"));
  setWindowTitle(uiText("project.launcher_title"));
  setMinimumSize(scaleSize(720, 540));
  makeLargeDialog(this);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(scalePx(18), scalePx(16), scalePx(18), scalePx(16));
  layout->setSpacing(scalePx(10));

  auto *heading = new QLabel(uiText(startup ? "project.launcher_heading_startup"
                                            : "project.launcher_heading"), this);
  heading->setProperty("largeDialogHeading", true);
  layout->addWidget(heading);

  auto *folderRow = new QHBoxLayout;
  folderLabel_ = new QLabel(this);
  folderLabel_->setObjectName(QStringLiteral("projectFolderLabel"));
  folderLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  folderLabel_->setWordWrap(true);
  auto *changeFolder = new QPushButton(uiText("project.change_folder"), this);
  changeFolder->setObjectName(QStringLiteral("projectChangeFolderButton"));
  folderRow->addWidget(folderLabel_, 1);
  folderRow->addWidget(changeFolder);
  layout->addLayout(folderRow);

  list_ = new QListWidget(this);
  list_->setObjectName(QStringLiteral("projectList"));
  list_->setAlternatingRowColors(false);
  layout->addWidget(list_, 1);

  auto *buttons = new QHBoxLayout;
  auto *newButton = new QPushButton(uiText("project.new"), this);
  newButton->setObjectName(QStringLiteral("projectNewButton"));
  auto *emptyButton = new QPushButton(uiText(startup ? "project.start_empty"
                                                     : "common.cancel"), this);
  emptyButton->setObjectName(QStringLiteral("projectEmptyButton"));
  openButton_ = new QPushButton(uiText("project.open"), this);
  openButton_->setObjectName(QStringLiteral("projectOpenButton"));
  openButton_->setDefault(true);
  // Enter must open the selected project. A focused auto-default button
  // would take Enter instead (it opened the folder chooser).
  for (QPushButton *button : {changeFolder, newButton, emptyButton})
    button->setAutoDefault(false);
  buttons->addWidget(newButton);
  buttons->addStretch(1);
  buttons->addWidget(emptyButton);
  buttons->addWidget(openButton_);
  layout->addLayout(buttons);

  connect(changeFolder, &QPushButton::clicked, this, [this] {
    if (chooseProjectFolder(this)) reload();
  });
  connect(list_, &QListWidget::itemDoubleClicked, this, [this] { openSelected(); });
  // Enter on the list (QAbstractItemView emits activated for Return/Enter).
  connect(list_, &QListWidget::itemActivated, this, [this] { openSelected(); });
  connect(list_, &QListWidget::currentRowChanged, this,
          [this](int row) { openButton_->setEnabled(row >= 0); });
  connect(openButton_, &QPushButton::clicked, this, [this] { openSelected(); });
  connect(newButton, &QPushButton::clicked, this, [this] {
    const auto request = askNewProject(this, uiText("project.new"));
    if (!request) return;
    const QString path = projectPathForName(projectFolder(), request->name);
    if (QFileInfo::exists(path)) {
      largeMessageBox(this, QMessageBox::Warning, uiText("project.new"),
                      uiText("project.exists").arg(request->name));
      return;
    }
    choice_ = Choice::New;
    newProjectName_ = request->name;
    newProjectAudioOnly_ = request->audioOnly;
    accept();
  });
  connect(emptyButton, &QPushButton::clicked, this, [this] {
    choice_ = Choice::Empty;
    reject();
  });
  reload();
  list_->setFocus();
}

void ProjectLauncherDialog::reload() {
  const QString folder = projectFolder();
  QDir().mkpath(folder);
  folderLabel_->setText(uiText("project.folder_label").arg(QDir::toNativeSeparators(folder)));
  list_->clear();
  const QString last = QDir::cleanPath(lastProjectPath());
  const QLocale locale;
  for (const ProjectEntry &project : listProjects(folder)) {
    auto *item = new QListWidgetItem(
        QStringLiteral("%1\n%2").arg(project.name,
            locale.toString(project.modified, QLocale::ShortFormat)),
        list_);
    item->setData(Qt::UserRole, project.path);
    item->setToolTip(QDir::toNativeSeparators(project.path));
    if (QDir::cleanPath(project.path) == last) list_->setCurrentItem(item);
  }
  if (!list_->currentItem() && list_->count() > 0) list_->setCurrentRow(0);
  if (list_->count() == 0) {
    auto *empty = new QListWidgetItem(uiText("project.none"), list_);
    empty->setFlags(Qt::NoItemFlags);
  }
  openButton_->setEnabled(list_->currentItem() &&
                          list_->currentItem()->flags() != Qt::NoItemFlags);
}

void ProjectLauncherDialog::openSelected() {
  QListWidgetItem *item = list_->currentItem();
  if (!item || item->flags() == Qt::NoItemFlags) return;
  choice_ = Choice::Open;
  selectedPath_ = item->data(Qt::UserRole).toString();
  accept();
}

} // namespace vtrpon
