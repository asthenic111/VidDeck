#pragma once

#include <QString>

class QScreen;

namespace vtrpon {

// VidDeck 1.31.0: a readable name for a display in the output selectors,
// e.g. "1: Built-in display (1920x1200)" or "2: DELL E2225HSM (1920x1080)".
// Qt's QScreen::name() (kept as the saved identifier) is \\.\DISPLAY1 for
// displays without a monitor name, such as a laptop's own panel.
QString screenDisplayLabel(const QScreen *screen);

} // namespace vtrpon
