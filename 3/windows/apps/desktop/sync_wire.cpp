#include "sync_wire.h"

#include <QDir>
#include <QFileInfo>
#include <QMetaType>
#include <QStringList>

namespace vtrpon::sync {

QString roleId(Role role) {
  return role == Role::Primary ? QStringLiteral("primary") : QStringLiteral("secondary");
}

Role otherRole(Role role) { return role == Role::Primary ? Role::Secondary : Role::Primary; }

std::optional<QJsonArray> encodeArguments(const QVariantList &arguments) {
  QJsonArray encoded;
  for (const QVariant &argument : arguments) {
    const QMetaType type = argument.metaType();
    QJsonObject item{{QStringLiteral("t"), QString::fromLatin1(type.name())}};
    switch (type.id()) {
    case QMetaType::Bool: item.insert(QStringLiteral("v"), argument.toBool()); break;
    case QMetaType::Int: item.insert(QStringLiteral("v"), argument.toInt()); break;
    case QMetaType::UInt: item.insert(QStringLiteral("v"), double(argument.toUInt())); break;
    case QMetaType::Double: item.insert(QStringLiteral("v"), argument.toDouble()); break;
    case QMetaType::LongLong:
      item.insert(QStringLiteral("v"), QString::number(argument.toLongLong()));
      break;
    case QMetaType::ULongLong:
      item.insert(QStringLiteral("v"), QString::number(argument.toULongLong()));
      break;
    case QMetaType::QString: item.insert(QStringLiteral("v"), argument.toString()); break;
    case QMetaType::QStringList:
      item.insert(QStringLiteral("v"), QJsonArray::fromStringList(argument.toStringList()));
      break;
    default:
      if (!(type.flags() & QMetaType::IsEnumeration) || type.sizeOf() != int(sizeof(int)))
        return std::nullopt;
      int value = 0;
      memcpy(&value, argument.constData(), sizeof(int));
      item.insert(QStringLiteral("v"), value);
      break;
    }
    encoded.append(item);
  }
  return encoded;
}

std::optional<QVariantList> decodeArguments(const QJsonArray &encoded) {
  QVariantList arguments;
  for (const QJsonValue &value : encoded) {
    const QJsonObject item = value.toObject();
    const QByteArray name = item.value(QStringLiteral("t")).toString().toLatin1();
    const QJsonValue v = item.value(QStringLiteral("v"));
    const QMetaType type = QMetaType::fromName(name);
    if (!type.isValid()) return std::nullopt;
    bool ok = true;
    switch (type.id()) {
    case QMetaType::Bool: arguments.append(v.toBool()); break;
    case QMetaType::Int: arguments.append(v.toInt()); break;
    case QMetaType::UInt: arguments.append(uint(v.toDouble())); break;
    case QMetaType::Double: arguments.append(v.toDouble()); break;
    case QMetaType::LongLong: arguments.append(v.toString().toLongLong(&ok)); break;
    case QMetaType::ULongLong: arguments.append(v.toString().toULongLong(&ok)); break;
    case QMetaType::QString: arguments.append(v.toString()); break;
    case QMetaType::QStringList: {
      QStringList list;
      for (const QJsonValue &entry : v.toArray()) list.append(entry.toString());
      arguments.append(list);
      break;
    }
    default: {
      if (!(type.flags() & QMetaType::IsEnumeration) || type.sizeOf() != int(sizeof(int)))
        return std::nullopt;
      const int raw = v.toInt();
      arguments.append(QVariant(type, &raw));
      break;
    }
    }
    if (!ok) return std::nullopt;
  }
  return arguments;
}

QJsonObject PlayoutState::toJson() const {
  QJsonObject object{
      {QStringLiteral("item"), QString::number(onAirItemId)},
      {QStringLiteral("pos"), double(positionMs)},
      {QStringLiteral("play"), playing},
      {QStringLiteral("rate"), rate},
      {QStringLiteral("ftb"), ftb},
      {QStringLiteral("rev"), QString::number(projectRevision)},
      {QStringLiteral("sel"), QString::number(selectedItemId)},
      {QStringLiteral("cue"), cueReady},
      {QStringLiteral("xfer"), pendingMedia},
      {QStringLiteral("xferPct"), mediaPercent},
  };
  // VidDeck 1.23.2: optional health / readiness fields.
  if (timelineEpoch) object.insert(QStringLiteral("epoch"), QString::number(*timelineEpoch));
  const auto flag = [&object](const char *key, const std::optional<bool> &value) {
    if (value) object.insert(QLatin1String(key), *value);
  };
  flag("timed", mediaTimed);
  flag("stall", outputStalled);
  flag("render", renderAlive);
  flag("audio", audioReady);
  flag("switcher", switcherReady);
  flag("demoted", demoted);
  flag("rowClk", rowClock);
  if (seekAgeMs) object.insert(QStringLiteral("seekAge"), double(*seekAgeMs));
  return object;
}

PlayoutState PlayoutState::fromJson(const QJsonObject &object) {
  PlayoutState state;
  state.onAirItemId = object.value(QStringLiteral("item")).toString().toULongLong();
  state.positionMs = qint64(object.value(QStringLiteral("pos")).toDouble(-1));
  state.playing = object.value(QStringLiteral("play")).toBool();
  state.rate = object.value(QStringLiteral("rate")).toDouble(1.0);
  state.ftb = object.value(QStringLiteral("ftb")).toBool();
  state.projectRevision = object.value(QStringLiteral("rev")).toString().toULongLong();
  state.selectedItemId = object.value(QStringLiteral("sel")).toString().toULongLong();
  state.cueReady = object.value(QStringLiteral("cue")).toBool();
  state.pendingMedia = object.value(QStringLiteral("xfer")).toInt();
  state.mediaPercent = object.value(QStringLiteral("xferPct")).toInt(-1);
  const QJsonValue epoch = object.value(QStringLiteral("epoch"));
  if (epoch.isString()) {
    bool ok = false;
    const quint64 value = epoch.toString().toULongLong(&ok);
    if (ok) state.timelineEpoch = value;
  }
  const auto flag = [&object](const char *key) -> std::optional<bool> {
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isBool() ? std::optional<bool>(value.toBool()) : std::nullopt;
  };
  state.mediaTimed = flag("timed");
  state.outputStalled = flag("stall");
  state.renderAlive = flag("render");
  state.audioReady = flag("audio");
  state.switcherReady = flag("switcher");
  state.demoted = flag("demoted");
  state.rowClock = flag("rowClk");
  if (const QJsonValue age = object.value(QStringLiteral("seekAge")); age.isDouble())
    state.seekAgeMs = qint64(age.toDouble());
  return state;
}

namespace {
QString cleanRoot(const QString &syncRoot) {
  return QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(syncRoot).absoluteFilePath()));
}

bool validRole(const QString &id) {
  return id == QStringLiteral("primary") || id == QStringLiteral("secondary");
}

// "C:/Media/a.mp4" -> "C/Media/a.mp4", "//server/share/a.mp4" -> "UNC/server/share/a.mp4"
QString relativeForOrigin(const QString &absolutePath) {
  const QString path = QDir::fromNativeSeparators(absolutePath);
  if (path.startsWith(QStringLiteral("//")))
    return QStringLiteral("UNC/") + path.mid(2);
  if (path.size() >= 3 && path.at(1) == QLatin1Char(':') && path.at(2) == QLatin1Char('/') &&
      path.at(0).isLetter())
    return QString(path.at(0).toUpper()) + path.mid(2);
  return {};
}

QString absoluteFromRelative(const QString &relative) {
  if (relative.startsWith(QStringLiteral("UNC/"))) return QStringLiteral("//") + relative.mid(4);
  if (relative.size() >= 2 && relative.at(0).isLetter() && relative.at(1) == QLatin1Char('/'))
    return QString(relative.at(0)) + QStringLiteral(":") + relative.mid(1);
  return {};
}
}  // namespace

bool isInsideSyncRoot(const QString &path, const QString &syncRoot) {
  if (syncRoot.isEmpty()) return false;
  const QString root = cleanRoot(syncRoot) + QLatin1Char('/');
  const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
  return clean.startsWith(root, Qt::CaseInsensitive);
}

QString canonicalMediaPath(const QString &localPath, Role self, const QString &syncRoot) {
  const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(localPath));
  if (isInsideSyncRoot(clean, syncRoot)) {
    // A file received from the other PC: give back its original location.
    const QString relative = clean.mid(cleanRoot(syncRoot).size() + 1);
    const qsizetype slash = relative.indexOf(QLatin1Char('/'));
    const QString origin = relative.left(slash);
    const QString original = absoluteFromRelative(relative.mid(slash + 1));
    if (slash > 0 && validRole(origin) && !original.isEmpty())
      return origin + QLatin1Char('|') + original;
  }
  return roleId(self) + QLatin1Char('|') + clean;
}

QString localMediaPath(const QString &canonicalPath, Role self, const QString &syncRoot) {
  const qsizetype bar = canonicalPath.indexOf(QLatin1Char('|'));
  if (bar <= 0) return {};
  const QString origin = canonicalPath.left(bar);
  const QString original = QDir::cleanPath(QDir::fromNativeSeparators(canonicalPath.mid(bar + 1)));
  if (!validRole(origin) || original.isEmpty()) return {};
  if (origin == roleId(self)) return original;
  if (syncRoot.isEmpty()) return {};
  const QString relative = relativeForOrigin(original);
  if (relative.isEmpty() || relative.split(QLatin1Char('/')).contains(QStringLiteral("..")))
    return {};
  const QString mapped = QDir::cleanPath(cleanRoot(syncRoot) + QLatin1Char('/') + origin +
                                         QLatin1Char('/') + relative);
  return isInsideSyncRoot(mapped, syncRoot) ? mapped : QString();
}

bool projectMessageAudioOnly(const QJsonObject &message) {
  const QJsonValue value = message.value(QStringLiteral("audioOnly"));
  return value.isBool() && value.toBool();
}

void setProjectMessageAudioOnly(QJsonObject &message, bool audioOnly) {
  message.insert(QStringLiteral("audioOnly"), audioOnly);
}

std::optional<bool> projectMessageMulti(const QJsonObject &message) {
  const QJsonValue value = message.value(QStringLiteral("multi"));
  return value.isBool() ? std::optional<bool>(value.toBool()) : std::nullopt;
}

void setProjectMessageMulti(QJsonObject &message, bool multi) {
  message.insert(QStringLiteral("multi"), multi);
}

}  // namespace vtrpon::sync
