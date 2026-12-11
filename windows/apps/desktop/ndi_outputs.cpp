#include "ndi_outputs.h"

#include "controller_settings.h"
#include "language_text.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalBlocker>
#include <QWheelEvent>

#include <algorithm>

namespace vtrpon {
namespace {
constexpr auto kKey = "ndiOutputs/config";
constexpr std::array<const char *, kNdiSourceCount> kSourceKeys{"onAir", "preview", "out2", "out3"};

QString nextId(const NdiOutputsConfig &config) {
  int highest = 0;
  for (const NdiOutputEntry &entry : config.entries)
    if (entry.id.startsWith(QLatin1Char('o'))) highest = std::max(highest, entry.id.mid(1).toInt());
  return QStringLiteral("o%1").arg(highest + 1);
}

QString findByName(const NdiOutputsConfig &config, const QString &name) {
  for (const NdiOutputEntry &entry : config.entries)
    if (entry.name.compare(name, Qt::CaseInsensitive) == 0) return entry.id;
  return {};
}

// 1.38 and earlier: OUT 1 / Preview Output / OUT 2 / OUT 3 each had their
// own name and switch. An OUT 2 / OUT 3 that sent NDI instead of a screen
// keeps sending, with display "None" (it can now do both).
NdiOutputsConfig migrate(QSettings &settings) {
  NdiOutputsConfig config;
  const auto take = [&](NdiSource source, QString name, bool on) {
    name = name.trimmed();
    QString id = findByName(config, name);
    // Two outputs that used the same name both keep sending: the later
    // one gets a destination of its own ("name 2").
    bool taken = false;
    for (const QString &other : config.assigned) taken = taken || (!id.isEmpty() && other == id);
    if (id.isEmpty() || (on && taken)) id = config.addEntry(uniqueNdiOutputName(config, name));
    if (on && config.assigned[size_t(source)].isEmpty()) config.assign(source, id);
  };
  take(NdiSource::OnAir,
       settings.value("networkVideo/outputName").toString().trimmed().isEmpty()
           ? QStringLiteral("VidDeck-NDI-OUTPUT") : settings.value("networkVideo/outputName").toString(),
       settings.value("networkVideo/outputEnabled", false).toBool());
  take(NdiSource::Preview,
       settings.value("previewOutput/ndiName").toString().trimmed().isEmpty()
           ? QStringLiteral("VidDeck-NDI-PREVIEW") : settings.value("previewOutput/ndiName").toString(),
       settings.value("previewOutput/ndiEnabled", false).toBool());
  QJsonObject multi = QJsonDocument::fromJson(settings.value("multiOutput/config").toByteArray()).object();
  QJsonArray aux = multi.value(QStringLiteral("aux")).toArray();
  QJsonObject screenKeystones = multi.value(QStringLiteral("screenKeystones")).toObject();
  bool multiChanged = false;
  for (int i = 0; i < 2; ++i) {
    QJsonObject o = i < aux.size() ? aux.at(i).toObject() : QJsonObject();
    const QString saved = o.value(QStringLiteral("ndiName")).toString().trimmed();
    const bool ndi = o.value(QStringLiteral("target")).toInt() == 2;
    take(i == 0 ? NdiSource::Out2 : NdiSource::Out3,
         saved.isEmpty() ? QStringLiteral("VidDeck Output %1").arg(i + 2) : saved, ndi);
    if (ndi) {
      o.insert(QStringLiteral("target"), 0);
      o.insert(QStringLiteral("screen"), QStringLiteral("*none*"));
      aux.replace(i, o);
      multiChanged = true;
    } else {
      // 1.0.0 kept a display output's keystone here; 1.1 moved it to its
      // screen at start. From 1.39.0 this keystone is the NDI picture's,
      // so a display's one left over is moved now, once.
      const QString screen = o.value(QStringLiteral("screen")).toString();
      const QString keystone = o.value(QStringLiteral("keystone")).toString();
      if (!keystone.isEmpty() && !screen.isEmpty() && screen != QLatin1String("*none*")) {
        if (!screenKeystones.contains(screen)) screenKeystones.insert(screen, keystone);
        o.insert(QStringLiteral("keystone"), QString());
        aux.replace(i, o);
        multiChanged = true;
      }
    }
  }
  if (multiChanged) {
    multi.insert(QStringLiteral("screenKeystones"), screenKeystones);
    multi.insert(QStringLiteral("aux"), aux);
    settings.setValue("multiOutput/config", QJsonDocument(multi).toJson(QJsonDocument::Compact));
  }
  return config;
}

void write(QSettings &settings, const NdiOutputsConfig &config) {
  QJsonArray entries;
  for (const NdiOutputEntry &entry : config.entries)
    entries.append(QJsonObject{{QStringLiteral("id"), entry.id}, {QStringLiteral("name"), entry.name}});
  QJsonObject assigned;
  for (int i = 0; i < kNdiSourceCount; ++i)
    assigned.insert(QString::fromLatin1(kSourceKeys[size_t(i)]), config.assigned[size_t(i)]);
  const QJsonObject root{{QStringLiteral("version"), 1}, {QStringLiteral("entries"), entries},
                         {QStringLiteral("assigned"), assigned}, {QStringLiteral("enabled"), config.enabled}};
  settings.setValue(QString::fromLatin1(kKey), QJsonDocument(root).toJson(QJsonDocument::Compact));
  // ON AIR and Preview Output read these (as in 1.38); kept in step here.
  settings.setValue("networkVideo/outputEnabled", !config.sendingName(NdiSource::OnAir).isEmpty());
  settings.setValue("networkVideo/outputName", config.assignedName(NdiSource::OnAir));
  settings.setValue("previewOutput/ndiEnabled", !config.sendingName(NdiSource::Preview).isEmpty());
  settings.setValue("previewOutput/ndiName", config.assignedName(NdiSource::Preview));
  // VidDeck 1.39.4: ON AIR's output kinds follow its destination. Without
  // one none is ticked; given one again, Composite is ticked when none was.
  // "Enable NDI output" off changes nothing here: on again, every NDI
  // setting is as it was.
  const std::array<const char *, 4> kinds{"networkVideo/compositeEnabled", "networkVideo/fillEnabled",
                                          "networkVideo/keyEnabled", "networkVideo/alphaEnabled"};
  if (config.assignedName(NdiSource::OnAir).isEmpty()) {
    for (const char *kind : kinds) settings.setValue(kind, false);
  } else {
    bool any = settings.value(kinds[0], true).toBool();
    for (size_t i = 1; i < kinds.size(); ++i) any = any || settings.value(kinds[i], false).toBool();
    if (!any) settings.setValue(kinds[0], true);
  }
  settings.sync();
}
} // namespace

const NdiOutputEntry *NdiOutputsConfig::entry(const QString &id) const {
  if (id.isEmpty()) return nullptr;
  for (const NdiOutputEntry &e : entries)
    if (e.id == id) return &e;
  return nullptr;
}

QString NdiOutputsConfig::assignedName(NdiSource source) const {
  const NdiOutputEntry *e = entry(assigned[size_t(source)]);
  return e ? e->name : QString();
}

QString NdiOutputsConfig::sendingName(NdiSource source) const {
  return enabled ? assignedName(source) : QString();
}

void NdiOutputsConfig::assign(NdiSource source, const QString &id) {
  const QString target = entry(id) ? id : QString();
  if (!target.isEmpty())
    for (QString &other : assigned)
      if (other == target) other.clear();
  assigned[size_t(source)] = target;
}

QString NdiOutputsConfig::addEntry(const QString &name) {
  const QString id = nextId(*this);
  entries.append({id, name});
  return id;
}

void NdiOutputsConfig::removeEntry(const QString &id) {
  entries.removeIf([&](const NdiOutputEntry &e) { return e.id == id; });
  for (QString &other : assigned)
    if (other == id) other.clear();
}

NdiOutputsConfig savedNdiOutputs() {
  auto settings = makeControllerSettings();
  // Only a first start moves the 1.38 settings in; a damaged saved list
  // starts empty instead (moving again would lose OUT 2 / OUT 3).
  const QJsonObject root = QJsonDocument::fromJson(settings.value(QString::fromLatin1(kKey)).toByteArray()).object();
  if (!settings.contains(QString::fromLatin1(kKey))) {
    NdiOutputsConfig config = migrate(settings);
    write(settings, config);
    return config;
  }
  NdiOutputsConfig config;
  for (const QJsonValue &value : root.value(QStringLiteral("entries")).toArray()) {
    const QJsonObject o = value.toObject();
    const QString id = o.value(QStringLiteral("id")).toString();
    const QString name = o.value(QStringLiteral("name")).toString().trimmed();
    if (id.isEmpty() || name.isEmpty() || config.entry(id) || !findByName(config, name).isEmpty()) continue;
    config.entries.append({id, name});
  }
  const QJsonObject assigned = root.value(QStringLiteral("assigned")).toObject();
  for (int i = 0; i < kNdiSourceCount; ++i)
    config.assign(NdiSource(i), assigned.value(QString::fromLatin1(kSourceKeys[size_t(i)])).toString());
  config.enabled = root.value(QStringLiteral("enabled")).toBool(true);  // 1.39.0-1.39.3: always on
  return config;
}

void saveNdiOutputs(const NdiOutputsConfig &config) {
  auto settings = makeControllerSettings();
  write(settings, config);
  emit NdiOutputsNotifier::instance()->changed();
}

void reconcileNdiOnAirWithSettings() {
  NdiOutputsConfig config = savedNdiOutputs();
  const auto settings = makeControllerSettings();
  const bool on = settings.value("networkVideo/outputEnabled", false).toBool();
  QString name = settings.value("networkVideo/outputName").toString().trimmed();
  if (name.isEmpty()) name = QStringLiteral("VidDeck-NDI-OUTPUT");
  // While NDI output is off, ON AIR's 1.38 switch reads off too: that is
  // not a request to drop ON AIR's destination.
  const QString current = config.sendingName(NdiSource::OnAir);
  if (on ? current == name : current.isEmpty()) return;
  if (on) config.enabled = true;
  if (!on) {
    config.assign(NdiSource::OnAir, QString());
  } else {
    QString id = findByName(config, name);
    if (id.isEmpty()) id = config.addEntry(name);
    config.assign(NdiSource::OnAir, id);
  }
  saveNdiOutputs(config);
}

QString uniqueNdiOutputName(const NdiOutputsConfig &config, const QString &base) {
  const QString trimmed = base.trimmed().isEmpty() ? QStringLiteral("VidDeck-NDI") : base.trimmed();
  if (findByName(config, trimmed).isEmpty()) return trimmed;
  for (int n = 2;; ++n) {
    const QString candidate = QStringLiteral("%1 %2").arg(trimmed).arg(n);
    if (findByName(config, candidate).isEmpty()) return candidate;
  }
}

NdiOutputsNotifier *NdiOutputsNotifier::instance() {
  static NdiOutputsNotifier *notifier = new NdiOutputsNotifier;
  return notifier;
}

QString ndiSourceLabel(NdiSource source) {
  switch (source) {
  case NdiSource::OnAir: return uiText("ndi_outputs.source.on_air");
  case NdiSource::Preview: return uiText("ndi_outputs.source.preview");
  case NdiSource::Out2: return uiText("multi_output.output_title").arg(2);
  case NdiSource::Out3: return uiText("multi_output.output_title").arg(3);
  }
  return {};
}

NdiDestinationCombo::NdiDestinationCombo(NdiSource source, QWidget *parent)
    : QComboBox(parent), source_(source) {
  setObjectName(QStringLiteral("ndiDestination%1").arg(int(source)));
  setSizeAdjustPolicy(QComboBox::AdjustToContents);
  setFocusPolicy(Qt::StrongFocus);
  reload();
  connect(this, &QComboBox::currentIndexChanged, this, [this] {
    if (loading_) return;
    NdiOutputsConfig config = savedNdiOutputs();
    config.assign(source_, currentData().toString());
    saveNdiOutputs(config);  // every combo reloads
  });
  connect(NdiOutputsNotifier::instance(), &NdiOutputsNotifier::changed, this, [this] { reload(); });
}

void NdiDestinationCombo::wheelEvent(QWheelEvent *event) {
  if (!hasFocus()) {
    event->ignore();  // the page scrolls instead
    return;
  }
  QComboBox::wheelEvent(event);
}

void NdiDestinationCombo::reload() {
  loading_ = true;
  const NdiOutputsConfig config = savedNdiOutputs();
  const QSignalBlocker block(this);
  clear();
  addItem(uiText("ndi_outputs.none"), QString());
  for (const NdiOutputEntry &entry : config.entries) {
    QString label = entry.name;
    for (int i = 0; i < kNdiSourceCount; ++i)
      if (i != int(source_) && config.assigned[size_t(i)] == entry.id)
        label = uiText("ndi_outputs.used_by").arg(entry.name, ndiSourceLabel(NdiSource(i)));
    addItem(label, entry.id);
  }
  setCurrentIndex(std::max(0, findData(config.assigned[size_t(source_)])));
  // VidDeck 1.39.4: with NDI output off (Settings > NDI) no destination
  // can be chosen; the choice is kept for when it is on again.
  setEnabled(config.enabled);
  setToolTip(config.enabled ? QString() : uiText("network_video.output_disabled"));
  loading_ = false;
}

} // namespace vtrpon
