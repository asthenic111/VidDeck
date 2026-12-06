#pragma once

#include <QString>

namespace vtrpon {

// VidDeck 1.31.0: freeze recorder. When the GUI thread has not run its event
// loop for stallMs, the call stacks of every thread (function, file, line)
// are written to the log ("GUI_STALL ...") and a minidump is saved next to
// the logs (viddeck-stall-*.dmp, the newest 5 are kept). Once per freeze; it
// re-arms when the GUI thread runs again. Nothing leaves the computer.
// Call on the GUI thread after QApplication exists; stop before it exits.
void startGuiStallWatchdog(const QString &dumpDirectory, int stallMs = 8000);
void stopGuiStallWatchdog();

} // namespace vtrpon
