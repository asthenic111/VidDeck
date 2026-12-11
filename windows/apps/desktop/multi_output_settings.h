#pragma once

#include "keystone.h"

#include <QHash>
#include <QMap>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>

namespace vtrpon {

inline constexpr int kAuxOutputCount = 2; // outputs 2 and 3 (output 1 = ON AIR)

// VidDeck 1.29: 1 was DeckLink (removed); a saved 1 loads as an output
// that is off on a display.
enum class AuxOutputTarget { Monitor = 0, Ndi = 2 };

// VidDeck 1.30.0: display "None" for a Monitor output. The output stays on
// (MULTI view and its clips work, for preparation) but no window is opened.
inline QString auxScreenNone() { return QStringLiteral("*none*"); }

struct AuxOutputConfig {
  bool enabled = false;
  AuxOutputTarget target = AuxOutputTarget::Monitor;
  QString screenName;           // Monitor
  QString ndiName;              // NDI sender name
  QString audioDeviceId;        // WASAPI id; used when audioEnabled
  bool audioEnabled = false;
  KeystoneCorners keystone;
  bool syncWithMain = true;     // TAKE / PLAY / PAUSE follow ON AIR
  // VidDeck 1.29: Monitor target on a display that is not 16:9. false =
  // stretch to the display, true = keep 16:9 with black bars (like
  // Settings > Video Output for output 1).
  bool fitAspect = false;
  // VidDeck 1.39.0: in use, not saved. ndiName is the destination chosen in
  // Settings > NDI (empty = no NDI); it is sent alongside the display. The
  // NDI picture has its own keystone (the saved `keystone`), the display
  // the one of its screen.
  KeystoneCorners ndiKeystone;
  bool operator==(const AuxOutputConfig &) const = default;
};

struct MultiOutputConfig {
  // VidDeck 1.29: Settings > Multi-Output "use multi-output". Off: outputs 2
  // and 3 stay off whatever their own setting, and there is no MULTI view.
  bool enabled = false;
  bool multiDeckMode = false;   // MULTI view: outputs 2/3 play their own decks
  // Legacy (1.0.0): one keystone for output 1. Moved into screenKeystones
  // for the screen the fullscreen output is on the first time it is known.
  KeystoneCorners mainKeystone;
  std::array<AuxOutputConfig, kAuxOutputCount> aux{};
  // VidDeck 1.1: keystone per monitor (Qt screen name), used in single and
  // multi-output mode by whichever output is on that screen. NDI
  // outputs keep AuxOutputConfig::keystone.
  QMap<QString, KeystoneCorners> screenKeystones;
  KeystoneCorners screenKeystone(const QString &screen) const { return screenKeystones.value(screen); }
  // VidDeck 1.26: own keystone of output 1's NDI output (index 1; 0 was
  // DeckLink, removed in 1.29 and always identity).
  std::array<KeystoneCorners, 2> programOutputKeystones{};
  bool operator==(const MultiOutputConfig &) const = default;
};

MultiOutputConfig savedMultiOutputConfig();
void saveMultiOutputConfig(const MultiOutputConfig &config);

// Per aux deck: files aligned with the main playlist rows, keyed by the main
// item id (rows follow when the main playlist is reordered).
using AuxDeckRows = std::array<QHash<quint64, QString>, kAuxOutputCount>;
QString auxDeckSidecarPath(const QString &projectPath);
AuxDeckRows loadAuxDeckRows(const QString &projectPath);
bool saveAuxDeckRows(const QString &projectPath, const AuxDeckRows &rows);

} // namespace vtrpon
