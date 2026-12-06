#pragma once

// VidDeck 1.15: saved Stream Deck configuration ("streamDeck/control").
// {"enabled": bool, "brightness": 0..100,
//  "layouts": {"<model id>": {"pages": [[action id per key], ...],
//                             "dials": [dial id x4]  (Plus only)}}}
// Models without an entry in "layouts" use defaultLayout().

#include "midi_control_settings.h"
#include "streamdeck_protocol.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QStringList>

namespace vtrpon::streamDeckSettings {
inline QString settingsKey() { return QStringLiteral("streamDeck/control"); }
inline constexpr int kMaximumPages = 10;
inline constexpr int kDefaultBrightness = 70;

inline QString pageNextId() { return QStringLiteral("PageNext"); }
inline QString pagePreviousId() { return QStringLiteral("PagePrevious"); }
inline QString noneId() { return QStringLiteral("None"); }

// Key actions: every keyboard/MIDI button action plus page switching.
inline QStringList keyActionIds() {
  QStringList result{noneId(), pagePreviousId(), pageNextId()};
  for (const auto &id : midiControl::actionIds())
    if (!midiControl::isVolume(id)) result.append(id);
  return result;
}

inline QStringList dialIds() {
  return {noneId(), QStringLiteral("ItemVolume"), QStringLiteral("MasterVolume"),
          QStringLiteral("EditVolume")};
}

inline QString actionLabel(const QString &id) {
  if (id == noneId()) return uiText("streamdeck.action.none");
  if (id == pageNextId()) return uiText("streamdeck.action.page_next");
  if (id == pagePreviousId()) return uiText("streamdeck.action.page_previous");
  return midiControl::actionLabel(id);
}

inline QString dialLabel(const QString &id) {
  if (id == QLatin1StringView("ItemVolume")) return uiText("midi.SetItemVolume");
  if (id == QLatin1StringView("MasterVolume")) return uiText("midi.SetMasterVolume");
  if (id == QLatin1StringView("EditVolume")) return uiText("midi.SetEditVolume");
  return uiText("streamdeck.action.none");
}

inline QJsonArray page(std::initializer_list<const char *> ids) {
  QJsonArray result;
  for (const char *id : ids) result.append(QString::fromLatin1(id));
  return result;
}

// Note: QJsonArray{oneArray} copies instead of nesting; always use pageList().
inline QJsonArray pageList(std::initializer_list<QJsonArray> pages) {
  QJsonArray result;
  for (const auto &entry : pages) result.append(entry);
  return result;
}

inline QJsonObject defaultLayout(streamDeck::ModelKind kind) {
  using streamDeck::ModelKind;
  switch (kind) {
  case ModelKind::Mini:
    // The 3x2 layout promised to Mini users. A single page: no page keys.
    return {{"pages", pageList({page({"TakeOnAir", "ToggleOnAirPlayback", "OffAir",
                                       "SelectNextItem", "ToggleFtb", "ToggleItemMute"})})}};
  case ModelKind::Neo:
  case ModelKind::Plus: {
    // There is no operation lock in VidDeck, so the 4th lower key is CLIP F/O.
    QJsonObject layout{{"pages", pageList({
        page({"TakeOnAir", "ToggleOnAirPlayback", "OffAir", "ToggleFtb",
              "SelectPreviousItem", "SelectNextItem", "ToggleItemMute", "ItemFadeOut"}),
        page({"ItemFadeIn", "ItemFadeOut", "MasterFadeIn", "MasterFadeOut",
              "IncreaseMasterVolume", "DecreaseMasterVolume", "TogglePfl", "LoadEdit"})})}};
    if (kind == ModelKind::Plus)
      layout.insert("dials", page({"ItemVolume", "MasterVolume", "EditVolume", "None"}));
    return layout;
  }
  case ModelKind::Mk2:
    return {{"pages", pageList({page({
        "TakeOnAir", "ToggleOnAirPlayback", "OffAir", "ToggleFtb", "ToggleItemMute",
        "SelectPreviousItem", "SelectNextItem", "ItemFadeIn", "ItemFadeOut", "TogglePfl",
        "MasterFadeIn", "MasterFadeOut", "IncreaseMasterVolume", "DecreaseMasterVolume", "LoadEdit"})})}};
  case ModelKind::Xl:
    return {{"pages", pageList({page({
        "TakeOnAir", "ToggleOnAirPlayback", "OffAir", "ToggleFtb",
        "ToggleItemMute", "OnAirFrameBack", "OnAirFrameForward", "None",
        "SelectPreviousItem", "SelectNextItem", "LoadEdit", "TogglePfl",
        "EditPlay", "EditPause", "EditFrameForward", "OpenSettings",
        "ItemFadeIn", "ItemFadeOut", "MasterFadeIn", "MasterFadeOut",
        "IncreaseMasterVolume", "DecreaseMasterVolume", "IncreaseItemVolume", "DecreaseItemVolume",
        "ActivatePlaylist1", "ActivatePlaylist2", "ActivatePlaylist3", "ActivatePlaylist4",
        "PlaylistRepeatAll", "PlaylistPlayOnce", "PlaylistShuffle", "None"})})}};
  }
  return {};
}

inline QJsonObject defaults() {
  return {{"enabled", false}, {"brightness", kDefaultBrightness}, {"layouts", QJsonObject{}}};
}

inline QString layoutError(streamDeck::ModelKind kind, const QJsonValue &value) {
  const auto &model = streamDeck::modelInfo(kind);
  if (!value.isObject()) return QString::fromLatin1(model.id);
  const auto layout = value.toObject();
  for (auto it = layout.begin(); it != layout.end(); ++it)
    if (it.key() != QLatin1StringView("pages") &&
        !(it.key() == QLatin1StringView("dials") && model.dialCount > 0))
      return QString::fromLatin1(model.id);
  const auto pages = layout.value("pages");
  if (!pages.isArray() || pages.toArray().isEmpty() || pages.toArray().size() > kMaximumPages)
    return QString::fromLatin1(model.id);
  const auto keyIds = keyActionIds();
  for (const auto &pageValue : pages.toArray()) {
    if (!pageValue.isArray() || pageValue.toArray().size() != model.keyCount)
      return QString::fromLatin1(model.id);
    for (const auto &id : pageValue.toArray())
      if (!id.isString() || !keyIds.contains(id.toString())) return QString::fromLatin1(model.id);
  }
  if (model.dialCount > 0 && layout.contains("dials")) {
    const auto dials = layout.value("dials");
    if (!dials.isArray() || dials.toArray().size() != model.dialCount)
      return QString::fromLatin1(model.id);
    for (const auto &id : dials.toArray())
      if (!id.isString() || !dialIds().contains(id.toString())) return QString::fromLatin1(model.id);
  }
  return {};
}

inline QString validationError(const QJsonObject &value) {
  if (value.size() != 3 || !value.value("enabled").isBool() ||
      !midiControl::integer(value.value("brightness"), 0, 100) || !value.value("layouts").isObject())
    return QStringLiteral("configuration");
  const auto layouts = value.value("layouts").toObject();
  for (auto it = layouts.begin(); it != layouts.end(); ++it) {
    const auto kind = streamDeck::modelFromId(it.key());
    if (!kind) return it.key();
    const auto error = layoutError(*kind, it.value());
    if (!error.isEmpty()) return error;
  }
  return {};
}

// QSettings returns numbers in a variant map as doubles or strings depending
// on the backend; restore the JSON types before validating.
inline QJsonObject normalized(QJsonObject value) {
  if (value.value("brightness").isString()) {
    bool ok = false;
    const int brightness = value.value("brightness").toString().toInt(&ok);
    if (ok) value.insert("brightness", brightness);
  }
  if (value.value("enabled").isString())
    value.insert("enabled", value.value("enabled").toString() == QLatin1StringView("true"));
  // VidDeck 1.28: keys / dials of removed operations become empty.
  if (value.value("layouts").isObject()) {
    auto layouts = value.value("layouts").toObject();
    const auto retire = [](QJsonValue list) {
      if (!list.isArray()) return list;
      auto ids = list.toArray();
      for (auto id = ids.begin(); id != ids.end(); ++id)
        if (id->isString() && shortcutSettings::retiredIds().contains(id->toString())) *id = noneId();
      return QJsonValue(ids);
    };
    for (auto it = layouts.begin(); it != layouts.end(); ++it) {
      if (!it.value().isObject()) continue;
      auto layout = it.value().toObject();
      if (layout.value("pages").isArray()) {
        auto pages = layout.value("pages").toArray();
        for (auto page = pages.begin(); page != pages.end(); ++page) *page = retire(*page);
        layout.insert("pages", pages);
      }
      if (layout.contains("dials")) layout.insert("dials", retire(layout.value("dials")));
      it.value() = layout;
    }
    value.insert("layouts", layouts);
  }
  return value;
}

inline QJsonObject load(const QSettings &settings) {
  if (!settings.contains(settingsKey())) return defaults();
  const auto value = normalized(QJsonObject::fromVariantMap(settings.value(settingsKey()).toMap()));
  return validationError(value).isEmpty() ? value : defaults();
}

inline QJsonObject layoutFor(const QJsonObject &config, streamDeck::ModelKind kind) {
  const auto saved = config.value("layouts").toObject().value(
      QString::fromLatin1(streamDeck::modelInfo(kind).id));
  auto layout = saved.isObject() && layoutError(kind, saved).isEmpty() ? saved.toObject()
                                                                       : defaultLayout(kind);
  if (streamDeck::modelInfo(kind).dialCount > 0 && !layout.contains("dials"))
    layout.insert("dials", defaultLayout(kind).value("dials"));
  return layout;
}
} // namespace vtrpon::streamDeckSettings
