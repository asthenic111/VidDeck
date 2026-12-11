// VidDeck 1.39.0: NDI destinations in one list (ndi_outputs.h): moving the
// 1.38 settings into it, one output per destination, the keys ON AIR and
// Preview Output read, and the destination combos following each other.
#include "ndi_outputs.h"
#include "multi_output_settings.h"
#include "controller_settings.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}
} // namespace

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QTemporaryDir dir;
  app.setProperty("vtrpon.settingsFile", dir.filePath(QStringLiteral("user.ini")));
  using namespace vtrpon;
  {
    // 1.38: ON AIR on with a name, preview off (default name), OUT 2 sent
    // NDI only, OUT 3 on a screen with a name typed but not used.
    auto settings = makeControllerSettings();
    settings.setValue("networkVideo/outputEnabled", true);
    settings.setValue("networkVideo/outputName", "Stage");
    settings.setValue("previewOutput/ndiEnabled", false);
    QJsonArray aux;
    aux.append(QJsonObject{{"enabled", true}, {"target", 2}, {"screen", ""}, {"ndiName", "Side"}});
    aux.append(QJsonObject{{"enabled", true}, {"target", 0}, {"screen", "DISPLAY3"}, {"ndiName", ""},
                           {"keystone", "0.1,0,1,0,1,1,0,1"}});
    settings.setValue("multiOutput/config",
                      QJsonDocument(QJsonObject{{"enabled", true}, {"multiDeckMode", true}, {"aux", aux}})
                          .toJson(QJsonDocument::Compact));
    settings.sync();
  }
  NdiOutputsConfig config = savedNdiOutputs();
  check(config.entries.size() == 4, "four destinations moved in");
  check(config.assignedName(NdiSource::OnAir) == QLatin1String("Stage"), "ON AIR keeps its name and stays on");
  check(config.assignedName(NdiSource::Preview).isEmpty(), "preview stays off");
  check(config.entry(QString()) == nullptr, "no entry without id");
  check(config.assignedName(NdiSource::Out2) == QLatin1String("Side"), "OUT 2 keeps sending NDI");
  check(config.assignedName(NdiSource::Out3).isEmpty(), "OUT 3 does not start sending");
  const MultiOutputConfig multi = savedMultiOutputConfig();
  check(multi.aux[0].target == AuxOutputTarget::Monitor && multi.aux[0].screenName == auxScreenNone(),
        "OUT 2 (NDI only) has display None");
  check(multi.aux[1].screenName == QLatin1String("DISPLAY3"), "OUT 3 keeps its screen");
  check(savedNdiOutputs() == config, "read again: the same");

  {
    // The 1.0.0 display keystone left in OUT 3 moved to its screen; OUT 2's
    // (NDI) stays as the NDI picture's.
    auto settings = makeControllerSettings();
    QJsonObject multiRoot = QJsonDocument::fromJson(settings.value("multiOutput/config").toByteArray()).object();
    check(multiRoot.value("aux").toArray().at(1).toObject().value("keystone").toString().isEmpty(),
          "no display keystone left in OUT 3");
  }
  {
    // Reset / import: ON AIR off in the 1.38 keys -> the list follows.
    auto settings = makeControllerSettings();
    settings.setValue("networkVideo/outputEnabled", false);
    settings.sync();
    reconcileNdiOnAirWithSettings();
    check(savedNdiOutputs().assignedName(NdiSource::OnAir).isEmpty(), "reset: ON AIR off in the list");
    settings.setValue("networkVideo/outputEnabled", true);
    settings.setValue("networkVideo/outputName", "Imported");
    settings.sync();
    reconcileNdiOnAirWithSettings();
    check(savedNdiOutputs().assignedName(NdiSource::OnAir) == QLatin1String("Imported"), "import: ON AIR name");
    NdiOutputsConfig back = savedNdiOutputs();
    back.assign(NdiSource::OnAir, config.assigned[size_t(NdiSource::OnAir)]);
    saveNdiOutputs(back);
    config = savedNdiOutputs();
  }
  // One output per destination.
  const QString stage = config.assigned[size_t(NdiSource::OnAir)];
  config.assign(NdiSource::Preview, stage);
  check(config.assignedName(NdiSource::Preview) == QLatin1String("Stage"), "preview takes Stage");
  check(config.assignedName(NdiSource::OnAir).isEmpty(), "ON AIR lets go of Stage");
  config.assign(NdiSource::OnAir, QStringLiteral("missing"));
  check(config.assignedName(NdiSource::OnAir).isEmpty(), "unknown id is None");
  const QString added = config.addEntry(uniqueNdiOutputName(config, QStringLiteral("stage")));
  check(config.entry(added) && config.entry(added)->name == QLatin1String("stage 2"), "unique name");
  config.assign(NdiSource::OnAir, added);
  config.removeEntry(stage);
  check(config.assignedName(NdiSource::Preview).isEmpty(), "removed destination: preview None");
  saveNdiOutputs(config);
  {
    const auto settings = makeControllerSettings();
    check(settings.value("networkVideo/outputEnabled").toBool(), "ON AIR key on");
    check(settings.value("networkVideo/outputName").toString() == QLatin1String("stage 2"), "ON AIR key name");
    check(!settings.value("previewOutput/ndiEnabled").toBool(), "preview key off");
  }

  // Combos: choosing in one moves it in the other.
  NdiDestinationCombo onAir(NdiSource::OnAir), preview(NdiSource::Preview);
  check(onAir.currentData().toString() == added, "ON AIR combo shows its destination");
  preview.setCurrentIndex(preview.findData(added));
  check(savedNdiOutputs().assignedName(NdiSource::Preview) == QLatin1String("stage 2"), "preview combo saved");
  check(onAir.currentIndex() == 0, "ON AIR combo follows (None)");

  if (failures == 0) std::printf("ndi-outputs: all passed\n");
  return failures == 0 ? 0 : 1;
}
