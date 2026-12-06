#pragma once

#include "controller_settings.h"

#include <functional>
#include <map>

namespace vtrpon {

// How the 16:9 ON AIR canvas is placed on a fullscreen display whose aspect
// ratio differs. Stretch fills the display (previous behavior); Fit keeps
// 16:9 and leaves black bars (letterbox / pillarbox).
enum class ProgramFullscreenScaling { Stretch, Fit };

inline ProgramFullscreenScaling loadProgramFullscreenScaling(const QSettings &settings) {
  return settings.value(QStringLiteral("video/programFullscreenScaling"),
                        QStringLiteral("stretch")).toString() == QLatin1String("fit")
      ? ProgramFullscreenScaling::Fit : ProgramFullscreenScaling::Stretch;
}

namespace detail {
struct ProgramFullscreenScalingListeners {
  int nextId = 1;
  std::map<int, std::function<void(ProgramFullscreenScaling)>> callbacks;
};
inline ProgramFullscreenScalingListeners &programFullscreenScalingListeners() {
  static ProgramFullscreenScalingListeners listeners;
  return listeners;
}
} // namespace detail

// GUI-thread only. Listeners are told after a successful save so that the
// fullscreen layout follows the preference without restarting.
inline int addProgramFullscreenScalingListener(
    std::function<void(ProgramFullscreenScaling)> callback) {
  auto &listeners = detail::programFullscreenScalingListeners();
  const int id = listeners.nextId++;
  listeners.callbacks.emplace(id, std::move(callback));
  return id;
}

inline void removeProgramFullscreenScalingListener(int id) {
  detail::programFullscreenScalingListeners().callbacks.erase(id);
}

inline bool saveProgramFullscreenScaling(QSettings &settings, ProgramFullscreenScaling mode) {
  const auto value = [](ProgramFullscreenScaling scaling) {
    return scaling == ProgramFullscreenScaling::Fit ? QStringLiteral("fit")
                                                    : QStringLiteral("stretch");
  };
  settings.sync();
  if (settings.status() != QSettings::NoError || !settings.isWritable()) return false;
  const auto previous = loadProgramFullscreenScaling(settings);
  settings.setValue(QStringLiteral("video/programFullscreenScaling"), value(mode));
  settings.sync();
  if (settings.status() != QSettings::NoError) {
    settings.setValue(QStringLiteral("video/programFullscreenScaling"), value(previous));
    settings.sync();
    return false;
  }
  const auto callbacks = detail::programFullscreenScalingListeners().callbacks;
  for (const auto &[id, callback] : callbacks) {
    Q_UNUSED(id);
    if (callback) callback(mode);
  }
  return true;
}

inline ProgramFullscreenScaling currentProgramFullscreenScaling() {
  const auto settings = makeControllerSettings();
  return loadProgramFullscreenScaling(settings);
}

// VidDeck 1.30.0: output 1 display "None" (Settings > Video Output). The
// fullscreen ON AIR window is not shown; only the Controller is. For a
// computer without an output display (preparing playlists). Outputs 2 / 3
// and NDI have their own settings and are not affected.
inline constexpr auto kExternalVideoOutputDisabledKey = "video/externalOutputDisabled";

inline bool loadExternalVideoOutputDisabled(const QSettings &settings) {
  return settings.value(QLatin1String(kExternalVideoOutputDisabledKey), false).toBool();
}

namespace detail {
struct ExternalVideoOutputListeners {
  int nextId = 1;
  std::map<int, std::function<void(bool)>> callbacks;
};
inline ExternalVideoOutputListeners &externalVideoOutputListeners() {
  static ExternalVideoOutputListeners listeners;
  return listeners;
}
} // namespace detail

// GUI-thread only. Told after a successful save with the new "disabled" value.
inline int addExternalVideoOutputDisabledListener(std::function<void(bool)> callback) {
  auto &listeners = detail::externalVideoOutputListeners();
  const int id = listeners.nextId++;
  listeners.callbacks.emplace(id, std::move(callback));
  return id;
}

inline void removeExternalVideoOutputDisabledListener(int id) {
  detail::externalVideoOutputListeners().callbacks.erase(id);
}

inline bool saveExternalVideoOutputDisabled(QSettings &settings, bool disabled) {
  settings.sync();
  if (settings.status() != QSettings::NoError || !settings.isWritable()) return false;
  const bool previous = loadExternalVideoOutputDisabled(settings);
  settings.setValue(QLatin1String(kExternalVideoOutputDisabledKey), disabled);
  settings.sync();
  if (settings.status() != QSettings::NoError) {
    settings.setValue(QLatin1String(kExternalVideoOutputDisabledKey), previous);
    settings.sync();
    return false;
  }
  if (previous != disabled) {
    const auto callbacks = detail::externalVideoOutputListeners().callbacks;
    for (const auto &[id, callback] : callbacks) {
      Q_UNUSED(id);
      if (callback) callback(disabled);
    }
  }
  return true;
}

inline bool currentExternalVideoOutputDisabled() {
  const auto settings = makeControllerSettings();
  return loadExternalVideoOutputDisabled(settings);
}

inline bool load4kProgramOutput(const QSettings &settings) {
  return settings.value(QStringLiteral("video/programOutput4k"), false).toBool();
}

inline bool save4kProgramOutput(QSettings &settings, bool enabled) {
  settings.sync();
  if (settings.status() != QSettings::NoError || !settings.isWritable()) return false;
  const bool previous = load4kProgramOutput(settings);
  settings.setValue(QStringLiteral("video/programOutput4k"), enabled);
  settings.sync();
  if (settings.status() == QSettings::NoError) return true;
  settings.setValue(QStringLiteral("video/programOutput4k"), previous);
  settings.sync();
  return false;
}

// Freeze before creating playback/output resources. Saving a preference later
// must not renegotiate live textures or interrupt Program playback.
inline bool initializeProgramOutputResolution(bool commandLine4k = false) {
  auto *app = QCoreApplication::instance();
  if (!app) return false;
  const auto active = app->property("video.startupProgramOutput4k");
  if (active.isValid()) return active.toBool();
  const auto settings = makeControllerSettings();
  const bool enabled = commandLine4k || load4kProgramOutput(settings);
  app->setProperty("video.startupProgramOutput4k", enabled);
  return enabled;
}

} // namespace vtrpon
