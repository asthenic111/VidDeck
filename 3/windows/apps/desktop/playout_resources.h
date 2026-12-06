#pragma once

// VidDeck 1.14.1: ask Windows to keep CPU, GPU and memory for playout
// ("reservation" as far as Windows allows it). Settings key
// performance/prioritizePlayout, on by default; applies at once.
//
//  - CPU: HIGH priority class (not REALTIME), no power throttling (EcoQoS)
//    or timer coarsening when the window is in the background, 1 ms timer.
//  - GPU: process GPU scheduling priority HIGH (covers the compositor and
//    every decoder device of the process).
//  - Memory: a hard minimum working set, so Windows does not page VidDeck
//    out when another application needs memory.
// GPU memory cannot be reserved on Windows; it is not attempted.

#include <QString>

class QSettings;

namespace vtrpon {
bool readPrioritizePlayout(const QSettings &settings);
void savePrioritizePlayout(QSettings &settings, bool enabled);
// Applies (or undoes) the policy. Returns a one-line summary for the log
// and the settings page.
QString applyPlayoutResourcePolicy(bool enabled);
QString playoutResourceStatus();
} // namespace vtrpon
