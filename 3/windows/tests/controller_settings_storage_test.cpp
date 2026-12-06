#include "controller_settings.h"
#include "video_output_settings.h"

#include <QJsonObject>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <cstdio>
#include <optional>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  vtrpon::initializeProductIdentity();
  if (app.arguments().size() == 5 && app.arguments()[1] == "--output-resolution") {
    app.setProperty("vtrpon.settingsFile", app.arguments()[2]);
    const bool active = vtrpon::initializeProgramOutputResolution(app.arguments()[4] == "1");
    return active == (app.arguments()[3] == "1") ? 0 : 1;
  }
  if (app.arguments().size() == 4 && app.arguments()[1] == "--read-child") {
    app.setProperty("vtrpon.settingsFile", app.arguments()[2]);
    auto settings = vtrpon::makeControllerSettings();
    return settings.format() == QSettings::IniFormat &&
                   settings.value("ui/language").toString() == app.arguments()[3]
               ? 0 : 1;
  }
  QTemporaryDir directory;
  if (!directory.isValid()) return 1;
  bool ok = true;
  const auto check = [&](bool result, const char *message) {
    if (!result) { std::fprintf(stderr, "%s\n", message); ok = false; }
  };
  const QString target = directory.filePath("config/user.ini");
  QDir().mkpath(QFileInfo(target).absolutePath());
  app.setProperty("vtrpon.settingsFile", target);
  {
    auto settings = vtrpon::makeControllerSettings();
    check(settings.format() == QSettings::IniFormat, "Storage is not INI");
    settings.setValue("ui/language", "en");
    settings.setValue("fileDialog/lastMediaDirectory", QString::fromUtf8("G:/素材"));
    settings.sync();
    check(settings.status() == QSettings::NoError, "Save failed");
  }
  QProcess child;
  child.setWorkingDirectory(directory.path());
  child.start(QCoreApplication::applicationFilePath(), {"--read-child", target, "en"});
  const bool finished = child.waitForFinished(10000);
  check(finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
        "A separate process did not read the saved INI");
  if (!finished) { child.kill(); child.waitForFinished(); }
  const QString normal = directory.filePath("normal");
  check(vtrpon::resolveControllerSettingsFile(normal) ==
            QDir(normal).absoluteFilePath("user.ini"), "Settings path is incorrect");
  check(vtrpon::resolveControllerSettingsFile(QString()).isEmpty(), "Empty folder gave a path");
  check(vtrpon::defaultControllerConfigDirectory().endsWith("VidDeck-Dev"),
        "Development settings are not isolated");
  {
    const QString executable = directory.filePath("application");
    QDir().mkpath(executable);
    QFile marker(QDir(executable).filePath(QString::fromLatin1(vtrpon::kDistributionMarker)));
    check(marker.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
              marker.write("VidDeck\n") == 8,
          "Could not create distribution marker");
    marker.close();
    check(vtrpon::productStorageName(executable) == QStringLiteral("VidDeck"),
          "Distribution identity is incorrect");
  }
  {
    auto settings = vtrpon::makeControllerSettings();
    check(!vtrpon::load4kProgramOutput(settings), "Output must default to 1080p");
    check(!vtrpon::initializeProgramOutputResolution(), "Default startup must use 1080p");
    check(vtrpon::save4kProgramOutput(settings, true), "4K preference save failed");
    check(!vtrpon::initializeProgramOutputResolution(), "Saving 4K changed the live output");
    const auto verifyStartup = [&](bool expected, bool force4k) {
      QProcess outputChild;
      outputChild.start(QCoreApplication::applicationFilePath(),
          {"--output-resolution", target, expected ? "1" : "0", force4k ? "1" : "0"});
      const bool ended = outputChild.waitForFinished(10000);
      check(ended && outputChild.exitStatus() == QProcess::NormalExit && outputChild.exitCode() == 0,
            "Restart did not apply the saved resolution or command-line override");
      if (!ended) { outputChild.kill(); outputChild.waitForFinished(); }
    };
    verifyStartup(true, false);
    check(vtrpon::save4kProgramOutput(settings, false), "1080p preference save failed");
    verifyStartup(false, false);
    verifyStartup(true, true);
    check(!vtrpon::load4kProgramOutput(settings), "Command-line override changed the saved preference");
  }
  {
    using vtrpon::ProgramFullscreenScaling;
    auto settings = vtrpon::makeControllerSettings();
    check(vtrpon::loadProgramFullscreenScaling(settings) == ProgramFullscreenScaling::Stretch,
          "Fullscreen scaling must default to stretch");
    std::optional<ProgramFullscreenScaling> notified;
    const int listener = vtrpon::addProgramFullscreenScalingListener(
        [&](ProgramFullscreenScaling scaling) { notified = scaling; });
    check(vtrpon::saveProgramFullscreenScaling(settings, ProgramFullscreenScaling::Fit),
          "Fit preference save failed");
    check(notified == ProgramFullscreenScaling::Fit, "Fit preference was not announced");
    check(vtrpon::currentProgramFullscreenScaling() == ProgramFullscreenScaling::Fit,
          "Saved fit preference was not read back");
    vtrpon::removeProgramFullscreenScalingListener(listener);
    notified.reset();
    check(vtrpon::saveProgramFullscreenScaling(settings, ProgramFullscreenScaling::Stretch),
          "Stretch preference save failed");
    check(!notified, "Removed listener was still called");
    settings.setValue("video/programFullscreenScaling", "unknown");
    settings.sync();
    check(vtrpon::loadProgramFullscreenScaling(settings) == ProgramFullscreenScaling::Stretch,
          "Unknown scaling value must fall back to stretch");
  }
  return ok ? 0 : 1;
}
