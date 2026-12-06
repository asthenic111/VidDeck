#pragma once

#include <QDateTime>
#include <QDialog>
#include <QList>
#include <QString>

#include <optional>

class QLabel;
class QListWidget;
class QPushButton;

namespace vtrpon {

// VidDeck projects: a project is a playlist document saved as
// "<name>.viddeck" in the project folder chosen in advance.
struct ProjectEntry {
  QString name;
  QString path;
  QDateTime modified;
};

QString projectFileSuffix();
QString defaultProjectFolder();
QString projectFolder();
bool setProjectFolder(const QString &folder);
QString lastProjectPath();
void setLastProjectPath(const QString &path);
QList<ProjectEntry> listProjects(const QString &folder);
QString projectNameFromPath(const QString &path);
// Path for a new project name inside the project folder, or empty when the
// name cannot be used as a file name.
QString projectPathForName(const QString &folder, const QString &name);
// Asks for a project name; empty when cancelled.
QString askProjectName(QWidget *parent, const QString &title,
                       const QString &initialName);
// VidDeck 1.23.0: a new project's name and its Audio Only option (chosen
// only here; it cannot be changed after the project is created).
struct NewProjectRequest {
  QString name;
  bool audioOnly = false;
};
// Asks for a new project's name and options; nullopt when cancelled. The
// name is valid as a file name (it may already exist).
std::optional<NewProjectRequest> askNewProject(QWidget *parent, const QString &title);
// Lets the user choose the project folder; returns true when it changed.
bool chooseProjectFolder(QWidget *parent);

// VidDeck 1.23.2: what to open when VidDeck starts.
//  - a project given on the command line (restart after sleep) opens first;
//  - without redundancy the launcher is shown (as before);
//  - with redundancy the launcher is not shown: VidDeck waits up to
//    `maxWaitMs` for the other PC. When the other PC leads (for example it
//    took over while this PC restarted) this PC takes its project and ON AIR
//    state through the sync session; otherwise (no peer, or this PC leads)
//    the last project opens; only when there is none the launcher is shown.
enum class StartupProjectAction { OpenStartupProject, WaitForPeer, FollowPeer, OpenLastProject, ShowLauncher };
struct StartupProjectInputs {
  bool startupProjectExists = false;
  bool syncEnabled = false;
  bool peerDecided = false;  // the session decided who leads
  bool peerLeads = false;    // ... and it is the other PC
  qint64 waitedMs = 0;
  qint64 maxWaitMs = 3000;
  bool lastProjectExists = false;
};
StartupProjectAction decideStartupProject(const StartupProjectInputs &inputs);
const char *startupProjectActionName(StartupProjectAction action);

// Shown at startup and from File > Open Project: lists the projects in the
// project folder, newest first, with the last used project selected.
class ProjectLauncherDialog final : public QDialog {
public:
  enum class Choice { Open, New, Empty };

  explicit ProjectLauncherDialog(QWidget *parent, bool startup);

  Choice choice() const { return choice_; }
  QString selectedPath() const { return selectedPath_; }
  QString newProjectName() const { return newProjectName_; }
  bool newProjectAudioOnly() const { return newProjectAudioOnly_; }

private:
  void reload();
  void openSelected();

  QLabel *folderLabel_ = nullptr;
  QListWidget *list_ = nullptr;
  QPushButton *openButton_ = nullptr;
  Choice choice_ = Choice::Empty;
  QString selectedPath_;
  QString newProjectName_;
  bool newProjectAudioOnly_ = false;
};

} // namespace vtrpon
