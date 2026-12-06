#include "controller_settings_io.h"
#include "controller_shortcut_settings.h"
#include "midi_control_settings.h"
#include "streamdeck_settings.h"
#include "roland_switcher_profiles.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QStringList>
#include <QTimeZone>

namespace {
const QJsonObject &defaults() {
  static const QJsonObject values{
      {"shortcuts/bindings", QJsonObject{}},
      {"midi/control", vtrpon::midiControl::defaults()},
      {"streamDeck/control", vtrpon::streamDeckSettings::defaults()},
      {"appearance/controllerSkin", "viddeck-flat"},
      {"accessibility/textSize", 0},
      {"ui/language", "en"},
      {"time/timeZone", "Asia/Tokyo"},
      {"time/remainingTotal", false},
      {"time/fontFamily", ""},
      {"time/fontSize", 12},
      {"video/gpuAdapterId", ""},
      {"video/softwareDecoding", false},
      {"video/programOutput4k", false},
      {"video/programFullscreenScaling", "stretch"},
      {"testPatterns/entries", QJsonValue(QJsonValue::Null)},
      {"networkVideo/outputEnabled", false},
      {"networkVideo/outputName", ""},
      {"networkVideo/compositeEnabled", true},
      {"networkVideo/fillEnabled", false},
      {"networkVideo/keyEnabled", false},
      {"networkVideo/alphaEnabled", false},
      {"networkVideo/fillFormat", "straight"},
      {"player/backgroundColor", "#000000"},
      {"playlist/editActivationMode", 0},
      {"playlist/autoSelectNextItemAfterOnAir", false},
      {"playlist/preferAudioAlbumArt", false},
      {"onAir/allowSameItemRetake", false},
      {"onAir/toggleMode", false},
      {"onAir/showPlaybackRateControls", true},
      {"onAir/disableFtbButton", false},
      {"audio/programOutputDeviceId", ""},
      {"audio/editPflOutputDeviceId", ""},
      {"audio/useDefaultWhenMissing", false},
      {"audio/followDefaultDevice", true},
      {"switcher/rolandV8Hd/enabled", false},
      {"switcher/roland/model", "v8hd"},
      {"switcher/roland/profiles", QJsonObject{}},
      {"switcher/rolandVr50Hd/host", ""},
      {"switcher/rolandVr50Hd/port", 8023},
      {"switcher/rolandVr50Hd/sourceNumber", 1},
      {"switcher/rolandVr50Hd/takeProgramWhenOnAir", false},
      {"switcher/rolandVr50Hd/takeOnAirWhenProgramSelected", false},
      {"switcher/rolandVr50Hd/ftbFollowsProgram", false},
      {"switcher/rolandV8Hd/sourceNumber", 1},
      {"switcher/rolandV8Hd/takeProgramWhenOnAir", false},
      {"switcher/rolandV8Hd/takeOnAirWhenProgramSelected", false},
      {"switcher/rolandV8Hd/ftbFollowsProgram", false}};
  return values;
}

// VidDeck 1.13 removed live inputs. Their old keys are accepted in imports
// and cleared on replace, but never exported or applied.
bool isRetiredLiveInputKey(const QString &key) {
  static const QRegularExpression pattern(
      QStringLiteral("^audio/uvcMappings/[0-9a-f]{64}$"));
  return pattern.match(key).hasMatch() ||
         key == QLatin1StringView("networkVideo/inputEnabled") ||
         // VidDeck 1.14.4 removed PDF / PowerPoint material.
         key == QLatin1StringView("files/documentConversionDirectory") ||
         // VidDeck 1.28.0 removed the return monitor, the return timer and
         // still capture.
         key.startsWith(QLatin1StringView("operatorMonitor/")) ||
         key == QLatin1StringView("networkVideo/returnMonitorEnabled") ||
         key == QLatin1StringView("files/stillCaptureDirectory") ||
         // VidDeck 1.28.0 removed the BGM player.
         key == QLatin1StringView("audio/showBgmPlayerControls") ||
         // VidDeck 1.29.0 removed ATEM, DeckLink and the virtual camera.
         key.startsWith(QLatin1StringView("switcher/atem/")) ||
         key.startsWith(QLatin1StringView("deckLink/")) ||
         key.startsWith(QLatin1StringView("virtualCamera/")) ||
         // VidDeck 1.29.0 removed the (never used) update check and usage notice.
         key.startsWith(QLatin1StringView("updates/")) ||
         key.startsWith(QLatin1StringView("privacy/"));
}

bool validTestPatternEntries(const QJsonValue &value) {
  if (value.isNull()) return true; // No override: use the bundled catalog.
  if (!value.isArray() || value.toArray().size() > 512) return false;
  QSet<QString> seen;
  for (const auto &entryValue : value.toArray()) {
    if (!entryValue.isString()) return false;
    const QString entry = entryValue.toString();
    if (entry.isEmpty() || entry.size() > 4096 || entry.contains(QChar::Null)) return false;
    const bool builtin = entry.startsWith(QLatin1StringView("builtin:"));
    const QString name = builtin ? entry.mid(8) : entry;
    if (builtin ? (name.isEmpty() || QFileInfo(name).fileName() != name)
                : !QDir::isAbsolutePath(name)) return false;
    const QString identity = entry.toCaseFolded();
    if (seen.contains(identity)) return false;
    seen.insert(identity);
  }
  return true;
}

bool valid(const QJsonObject &values) {
  for (auto it = values.begin(); it != values.end(); ++it) {
    const auto expected = defaults().value(it.key());
    if (expected.isUndefined()) return false;
    else if (it.key() == QLatin1StringView("testPatterns/entries")) {
      if (!validTestPatternEntries(it.value())) return false;
    } else if (expected.type() != it.value().type()) return false;
    if (it.key() == vtrpon::shortcutSettings::key() &&
        !vtrpon::shortcutSettings::validationError(it.value().toObject()).isEmpty()) return false;
    if (it.key() == vtrpon::midiControl::settingsKey() &&
        !vtrpon::midiControl::validationError(it.value().toObject()).isEmpty()) return false;
    if (it.key() == vtrpon::streamDeckSettings::settingsKey() &&
        !vtrpon::streamDeckSettings::validationError(it.value().toObject()).isEmpty()) return false;
    if (it.value().isString() && it.value().toString().size() > 32768) return false;
    if (it.key().startsWith(QLatin1StringView("files/")) &&
        !it.value().toString().isEmpty() &&
        (!QDir::isAbsolutePath(it.value().toString()) || it.value().toString().contains(QChar::Null))) return false;
    if (it.key() == QLatin1StringView("networkVideo/outputName") &&
        (it.value().toString().size() > 200 || it.value().toString().contains(QChar::Null))) return false;
    if (it.key() == QLatin1StringView("networkVideo/fillFormat") &&
        !QStringList{"straight", "premultiplied"}.contains(it.value().toString())) return false;
    // Skins removed in 1.29.0 still import (VidDeck always starts with its flat skin).
    if (it.key() == QLatin1StringView("appearance/controllerSkin") &&
        !QStringList{"viddeck-flat", "hardware", "material-dark", "vtr-pon-clasic"}.contains(it.value().toString())) return false;
    if (it.key() == QLatin1StringView("video/programFullscreenScaling") &&
        !QStringList{"stretch", "fit"}.contains(it.value().toString())) return false;
    if (it.key() == QLatin1StringView("ui/language") &&
        !QStringList{"en", "ja"}.contains(it.value().toString())) return false;
    if (it.key() == QLatin1StringView("switcher/roland/model") &&
        !vtrpon::isRolandSwitcherModel(it.value().toString())) return false;
    if (it.key() == QLatin1StringView("switcher/roland/profiles") &&
        !vtrpon::validRolandProfilesJson(it.value().toObject())) return false;
    if (it.key() == QLatin1StringView("switcher/rolandVr50Hd/host") &&
        !it.value().toString().isEmpty() &&
        !QRegularExpression(QStringLiteral(
            "^(?:(?:25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9])\\.){3}"
            "(?:25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9])$"))
             .match(it.value().toString()).hasMatch()) return false;
    if (it.key() == QLatin1StringView("player/backgroundColor") &&
        !QRegularExpression(QStringLiteral("^#[0-9a-fA-F]{6}$")).match(it.value().toString()).hasMatch()) return false;
    if (it.key() == QLatin1StringView("time/timeZone") && !it.value().toString().isEmpty()
        && !QTimeZone(it.value().toString().toUtf8()).isValid()) return false;
    if (it.value().isDouble()) {
      const double number = it.value().toDouble();
      const int maximum = it.key() == QLatin1StringView("accessibility/textSize") ? 2 : it.key() == QLatin1StringView("time/fontSize") ? 48 : it.key().startsWith(QLatin1StringView("playlist/")) ? 1
          : it.key() == QLatin1StringView("switcher/rolandVr50Hd/port") ? 65535
          : it.key() == QLatin1StringView("switcher/rolandVr50Hd/sourceNumber") ? 4 : 8;
      const int minimum = it.key() == QLatin1StringView("accessibility/textSize") ? 0 : it.key() == QLatin1StringView("time/fontSize") ? 8 : it.key().startsWith(QLatin1StringView("playlist/")) ? 0 : 1;
      if (number < minimum || number > maximum || number != static_cast<int>(number)) return false;
    }
  }
  return true;
}
}

namespace vtrpon {
QJsonObject controllerSettingsSnapshot(const QSettings &settings) {
  QJsonObject result;
  for (auto it = defaults().begin(); it != defaults().end(); ++it) {
    QVariant value = settings.value(it.key(), it.value().toVariant());
    if (it.key() == QLatin1StringView("testPatterns/entries")) {
      result.insert(it.key(), settings.contains(it.key())
          ? QJsonValue(QJsonArray::fromStringList(value.toStringList()))
          : QJsonValue(QJsonValue::Null));
    } else if (it.key() == midiControl::settingsKey()) result.insert(it.key(), midiControl::normalized(QJsonObject::fromVariantMap(value.toMap())));
    else if (it.key() == streamDeckSettings::settingsKey()) {
      // An invalid saved value would block every later settings save.
      const auto deck = streamDeckSettings::normalized(QJsonObject::fromVariantMap(value.toMap()));
      result.insert(it.key(), streamDeckSettings::validationError(deck).isEmpty() ? deck : streamDeckSettings::defaults());
    }
    else if (it.key() == QLatin1StringView("switcher/roland/profiles")) result.insert(it.key(), publicRolandProfilesJson(QJsonObject::fromVariantMap(value.toMap())));
    else if (it.value().isObject()) result.insert(it.key(), QJsonObject::fromVariantMap(value.toMap()));
    else if (it.value().isBool()) result.insert(it.key(), value.toBool());
    else if (it.value().isDouble()) result.insert(it.key(), value.toInt());
    else result.insert(it.key(), value.toString());
  }
  return result;
}

bool replaceControllerSettings(QSettings &settings, const QJsonObject &values) {
  // Older exports may contain the retired fade toggle. The color is now always used.
  auto currentValues = values;
  currentValues.remove(QStringLiteral("player/fadeToBackground"));
  for (const auto &key : values.keys())
    if (isRetiredLiveInputKey(key)) currentValues.remove(key);
  const auto midi = currentValues.value(midiControl::settingsKey());
  if (midi.isObject()) currentValues.insert(midiControl::settingsKey(), midiControl::normalized(midi.toObject()));
  if (!valid(currentValues)) return false;
  settings.sync();
  if (settings.status() != QSettings::NoError || !settings.isWritable()) return false;
  QVariantMap previous;
  for (const auto &key : settings.allKeys()) {
    if (defaults().contains(key) || isRetiredLiveInputKey(key) || key == QLatin1StringView("player/fadeToBackground")) previous.insert(key, settings.value(key));
  }
  const auto removePreferences = [&] {
    for (const auto &key : settings.allKeys()) {
      if (defaults().contains(key) || isRetiredLiveInputKey(key) || key == QLatin1StringView("player/fadeToBackground")) settings.remove(key);
    }
  };
  removePreferences();
  for (auto it = currentValues.begin(); it != currentValues.end(); ++it) {
    if (it.key() == QLatin1StringView("testPatterns/entries")) {
      if (!it.value().isNull()) {
        QStringList entries;
        for (const auto &entry : it.value().toArray()) entries.append(entry.toString());
        settings.setValue(it.key(), entries);
      }
    } else settings.setValue(it.key(), it.value().toVariant());
  }
  settings.sync();
  if (settings.status() == QSettings::NoError) return true;
  removePreferences();
  for (auto it = previous.begin(); it != previous.end(); ++it) settings.setValue(it.key(), it.value());
  settings.sync();
  return false;
}

bool exportControllerSettings(const QSettings &settings, const QString &path) {
  const auto values = controllerSettingsSnapshot(settings);
  if (!valid(values) || settings.status() != QSettings::NoError) return false;
  const QByteArray data = QJsonDocument(QJsonObject{
      {"format", "vtr-pon-settings"}, {"version", 1}, {"settings", values}}).toJson();
  QSaveFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

bool importControllerSettings(QSettings &settings, const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) return false;
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(file.readAll(), &error);
  if (file.error() != QFileDevice::NoError || error.error != QJsonParseError::NoError || !document.isObject()) return false;
  const auto root = document.object();
  if (root.value("format") != QJsonValue("vtr-pon-settings") ||
      root.value("version") != QJsonValue(1) || !root.value("settings").isObject()) return false;
  return replaceControllerSettings(settings, root.value("settings").toObject());
}
}
