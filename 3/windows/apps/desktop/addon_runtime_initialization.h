#pragma once
#include "network_video_addon_api.h"
#include <QString>

namespace vtrpon {
struct AddonInitializationResult { const char *status; QString detail; };

// Used only in the disposable probe. No senders, receivers or media channels
// are opened, and NDI source discovery is never started here.
inline AddonInitializationResult checkNetworkVideoInitialization(const VtrPonNetworkVideoApi *api) {
    if (!api || !api->create || !api->destroy) return {"addon_error", {}};
    char detail[2048]{};
    void *context = api->create(detail, sizeof(detail));
    detail[sizeof(detail) - 1] = '\0';
    if (!context) return {"initialization_failed", QString::fromUtf8(detail)};
    api->destroy(context);
    return {"ready", {}};
}
}
