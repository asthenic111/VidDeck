// VidDeck: project names map to "<name>.viddeck" in the project folder and
// the launcher lists projects newest first.
#include "project_store.h"

#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>

#define CHECK(condition)                                                     \
  do {                                                                       \
    if (!(condition)) {                                                      \
      std::fprintf(stderr, "line %d: check failed: %s\n", __LINE__, #condition); \
      return 1;                                                              \
    }                                                                        \
  } while (false)

int main(int argc, char *argv[]) {
  QApplication application(argc, argv);
  QTemporaryDir folder;
  CHECK(folder.isValid());

  CHECK(vtrpon::projectPathForName(folder.path(), QStringLiteral("本番 2026")) ==
        folder.filePath(QStringLiteral("本番 2026.viddeck")));
  CHECK(vtrpon::projectPathForName(folder.path(), QStringLiteral("  trimmed  ")) ==
        folder.filePath(QStringLiteral("trimmed.viddeck")));
  for (const char *bad : {"", "   ", "a/b", "a\\b", "a:b", "a*b", "a?b", "a\"b",
                          "a<b", "a>b", "a|b", ".", ".."})
    CHECK(vtrpon::projectPathForName(folder.path(), QString::fromUtf8(bad)).isEmpty());

  const auto write = [&](const QString &name, qint64 secondsAgo) {
    QFile file(folder.filePath(name));
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write("{}");
    file.flush();
    // setFileTime() needs the file to be open.
    const bool timed = file.setFileTime(
        QDateTime::currentDateTime().addSecs(-secondsAgo),
        QFileDevice::FileModificationTime);
    file.close();
    return timed;
  };
  CHECK(write(QStringLiteral("old.viddeck"), 3600));
  CHECK(write(QStringLiteral("new.viddeck"), 10));
  CHECK(write(QStringLiteral("middle.viddeck"), 600));
  CHECK(write(QStringLiteral("ignored.json"), 1));
  const auto projects = vtrpon::listProjects(folder.path());
  CHECK(projects.size() == 3);
  CHECK(projects[0].name == QStringLiteral("new"));
  CHECK(projects[1].name == QStringLiteral("middle"));
  CHECK(projects[2].name == QStringLiteral("old"));
  CHECK(vtrpon::projectNameFromPath(projects[0].path) == QStringLiteral("new"));
  std::printf("PASS\n");
  // VidDeck 1.23.2: what opens at startup.
  {
    using vtrpon::StartupProjectAction;
    using vtrpon::decideStartupProject;
    vtrpon::StartupProjectInputs in;
    in.lastProjectExists = true;
    CHECK(decideStartupProject(in) == StartupProjectAction::ShowLauncher);  // no redundancy
    in.startupProjectExists = true;
    CHECK(decideStartupProject(in) == StartupProjectAction::OpenStartupProject);
    in.syncEnabled = true;
    CHECK(decideStartupProject(in) == StartupProjectAction::OpenStartupProject);
    in.startupProjectExists = false;
    // Redundancy: wait for the other PC first (no launcher).
    CHECK(decideStartupProject(in) == StartupProjectAction::WaitForPeer);
    in.waitedMs = 2900;
    CHECK(decideStartupProject(in) == StartupProjectAction::WaitForPeer);
    // The other PC leads (it took over while this PC restarted).
    in.peerDecided = in.peerLeads = true;
    CHECK(decideStartupProject(in) == StartupProjectAction::FollowPeer);
    in.lastProjectExists = false;
    CHECK(decideStartupProject(in) == StartupProjectAction::FollowPeer);
    // This PC leads: its last project.
    in.lastProjectExists = true;
    in.peerLeads = false;
    in.waitedMs = 100;
    CHECK(decideStartupProject(in) == StartupProjectAction::OpenLastProject);
    // No peer within the wait.
    in.peerDecided = false;
    in.waitedMs = 3000;
    CHECK(decideStartupProject(in) == StartupProjectAction::OpenLastProject);
    in.lastProjectExists = false;
    CHECK(decideStartupProject(in) == StartupProjectAction::ShowLauncher);
    CHECK(QString::fromLatin1(vtrpon::startupProjectActionName(StartupProjectAction::FollowPeer))
              .contains(QStringLiteral("leading")));
  }
  return 0;
}
