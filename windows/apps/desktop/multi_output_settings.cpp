#include "multi_output_settings.h"

#include "controller_settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace vtrpon {
namespace {
constexpr auto kKey = "multiOutput/config";
}

MultiOutputConfig savedMultiOutputConfig() {
  MultiOutputConfig config;
  const QJsonObject root = QJsonDocument::fromJson(
      makeControllerSettings().value(QString::fromLatin1(kKey)).toByteArray()).object();
  if (root.isEmpty()) return config;
  config.multiDeckMode = root.value(QStringLiteral("multiDeckMode")).toBool(false);
  config.mainKeystone = keystoneFromText(root.value(QStringLiteral("mainKeystone")).toString());
  const QJsonObject screens = root.value(QStringLiteral("screenKeystones")).toObject();
  for (auto it = screens.begin(); it != screens.end(); ++it) {
    const KeystoneCorners corners = keystoneFromText(it.value().toString());
    if (!it.key().isEmpty() && !corners.isIdentity()) config.screenKeystones.insert(it.key(), corners);
  }
  const QJsonObject program = root.value(QStringLiteral("programOutputKeystones")).toObject();
  config.programOutputKeystones[1] = keystoneFromText(program.value(QStringLiteral("ndi")).toString());
  const QJsonArray outputs = root.value(QStringLiteral("aux")).toArray();
  for (int i = 0; i < outputs.size() && i < kAuxOutputCount; ++i) {
    const QJsonObject o = outputs.at(i).toObject();
    AuxOutputConfig &a = config.aux[size_t(i)];
    a.enabled = o.value(QStringLiteral("enabled")).toBool(false);
    const int target = o.value(QStringLiteral("target")).toInt();
    a.target = target == int(AuxOutputTarget::Ndi) ? AuxOutputTarget::Ndi : AuxOutputTarget::Monitor;
    a.screenName = o.value(QStringLiteral("screen")).toString();
    a.ndiName = o.value(QStringLiteral("ndiName")).toString();
    a.audioDeviceId = o.value(QStringLiteral("audioDeviceId")).toString();
    a.audioEnabled = o.value(QStringLiteral("audioEnabled")).toBool(false);
    a.keystone = keystoneFromText(o.value(QStringLiteral("keystone")).toString());
    a.syncWithMain = o.value(QStringLiteral("sync")).toBool(true);
    a.fitAspect = o.value(QStringLiteral("scaling")).toString() == QLatin1String("fit");
    if (target == 1) a.enabled = false; // was DeckLink (removed in 1.29)
    // VidDeck 1.39.0: NDI is a destination of its own (ndi_outputs.h); an
    // output that sent only NDI has no display.
    if (target == int(AuxOutputTarget::Ndi)) {
      a.target = AuxOutputTarget::Monitor;
      a.screenName = auxScreenNone();
    }
  }
  // Before 1.29 there was no switch: multi-output was in use when an output
  // was enabled.
  if (root.contains(QStringLiteral("enabled"))) {
    config.enabled = root.value(QStringLiteral("enabled")).toBool(false);
  } else {
    config.enabled = config.multiDeckMode;
    for (const AuxOutputConfig &a : config.aux) config.enabled = config.enabled || a.enabled;
  }
  if (!config.enabled) config.multiDeckMode = false;
  return config;
}

void saveMultiOutputConfig(const MultiOutputConfig &config) {
  QJsonObject root;
  root.insert(QStringLiteral("enabled"), config.enabled);
  root.insert(QStringLiteral("multiDeckMode"), config.multiDeckMode);
  root.insert(QStringLiteral("mainKeystone"), keystoneToText(config.mainKeystone));
  QJsonArray outputs;
  for (const AuxOutputConfig &a : config.aux) {
    QJsonObject o;
    o.insert(QStringLiteral("enabled"), a.enabled);
    o.insert(QStringLiteral("target"), int(a.target));
    o.insert(QStringLiteral("screen"), a.screenName);
    o.insert(QStringLiteral("ndiName"), a.ndiName);
    o.insert(QStringLiteral("audioDeviceId"), a.audioDeviceId);
    o.insert(QStringLiteral("audioEnabled"), a.audioEnabled);
    o.insert(QStringLiteral("keystone"), keystoneToText(a.keystone));
    o.insert(QStringLiteral("sync"), a.syncWithMain);
    o.insert(QStringLiteral("scaling"), a.fitAspect ? QStringLiteral("fit") : QStringLiteral("stretch"));
    outputs.append(o);
  }
  root.insert(QStringLiteral("aux"), outputs);
  QJsonObject screens;
  for (auto it = config.screenKeystones.begin(); it != config.screenKeystones.end(); ++it)
    if (!it.value().isIdentity()) screens.insert(it.key(), keystoneToText(it.value()));
  root.insert(QStringLiteral("screenKeystones"), screens);
  QJsonObject program;
  if (!config.programOutputKeystones[1].isIdentity())
    program.insert(QStringLiteral("ndi"), keystoneToText(config.programOutputKeystones[1]));
  root.insert(QStringLiteral("programOutputKeystones"), program);
  auto settings = makeControllerSettings();
  settings.setValue(QString::fromLatin1(kKey), QJsonDocument(root).toJson(QJsonDocument::Compact));
  settings.sync();
}

QString auxDeckSidecarPath(const QString &projectPath) {
  if (projectPath.isEmpty()) return {};
  const QFileInfo info(projectPath);
  return info.dir().filePath(info.completeBaseName() + QStringLiteral(".multiout.json"));
}

AuxDeckRows loadAuxDeckRows(const QString &projectPath) {
  AuxDeckRows rows;
  QFile file(auxDeckSidecarPath(projectPath));
  if (projectPath.isEmpty() || !file.open(QIODevice::ReadOnly)) return rows;
  const QJsonArray decks = QJsonDocument::fromJson(file.readAll()).object()
                               .value(QStringLiteral("decks")).toArray();
  for (int d = 0; d < decks.size() && d < kAuxOutputCount; ++d) {
    const QJsonObject map = decks.at(d).toObject();
    for (auto it = map.begin(); it != map.end(); ++it) {
      bool ok = false;
      const quint64 id = it.key().toULongLong(&ok);
      if (ok && id != 0 && !it.value().toString().isEmpty()) rows[size_t(d)].insert(id, it.value().toString());
    }
  }
  return rows;
}

bool saveAuxDeckRows(const QString &projectPath, const AuxDeckRows &rows) {
  if (projectPath.isEmpty()) return false;
  QJsonArray decks;
  bool any = false;
  for (const auto &deck : rows) {
    QJsonObject map;
    for (auto it = deck.begin(); it != deck.end(); ++it) {
      map.insert(QString::number(it.key()), it.value());
      any = true;
    }
    decks.append(map);
  }
  const QString path = auxDeckSidecarPath(projectPath);
  if (!any) {
    QFile::remove(path);
    return true;
  }
  QJsonObject root;
  root.insert(QStringLiteral("format"), QStringLiteral("viddeck-multi-output"));
  root.insert(QStringLiteral("version"), 1);
  root.insert(QStringLiteral("decks"), decks);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return false;
  file.write(QJsonDocument(root).toJson());
  return file.commit();
}

} // namespace vtrpon
