#pragma once

#include <gst/gst.h>

namespace vtrpon {
// VidDeck audio clip limit: "vtrponaudiolimiter" (properties enabled,
// ceiling in dBFS, read-only gain-reduction in dB). EQ and VST were removed.
bool registerAudioLimiter();
} // namespace vtrpon
