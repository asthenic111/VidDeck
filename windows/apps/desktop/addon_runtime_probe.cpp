#include "addon_runtime_api.h"
#include "addon_runtime_initialization.h"
#include "network_video_addon_api.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <cstdio>
#include <windows.h>

// Disposable check of the NDI add-on and its runtime (VidDeck 1.29: the
// only add-on; ATEM and DeckLink were removed).
namespace {
int report(const char *status, const QString &detail = {}) {
    const auto data = QJsonDocument(QJsonObject{
        {QStringLiteral("status"), QString::fromLatin1(status)},
        {QStringLiteral("detail"), detail}}).toJson(QJsonDocument::Compact);
    std::fwrite(data.constData(), 1, size_t(data.size()), stdout);
    std::fflush(stdout);
    return 0;
}
}

int main(int argc, char **argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 5 || args[1] != QLatin1StringView("--kind")
        || args[2] != QLatin1StringView("network-video")
        || args[3] != QLatin1StringView("--addon-file")) return 1;
    if (!QFileInfo(args[4]).isFile()) return report("addon_missing");
    QLibrary library(args[4]);
    if (!library.load()) return report("addon_error", library.errorString());
    const auto get = reinterpret_cast<VtrPonGetNetworkVideoApi>(library.resolve("vtrpon_network_video_get_api"));
    const auto *api = get ? get(VTRPON_NETWORK_VIDEO_ABI) : nullptr;
    const char *id = api && api->abiVersion == VTRPON_NETWORK_VIDEO_ABI
            && api->structSize >= sizeof(VtrPonNetworkVideoApi) ? api->addonId : nullptr;
    if (!id || QByteArray(id) != "viddeck-network-video-addon")
        return report("addon_error", QStringLiteral("Incompatible add-on interface."));
    const auto check = reinterpret_cast<VtrPonCheckAddonRuntime>(library.resolve("vtrpon_addon_runtime_status_v1"));
    if (!check) return report("check_unavailable", QStringLiteral("Update this add-on to enable runtime diagnostics."));
    char detail[2048]{};
    const int status = check(detail, sizeof(detail));
    detail[sizeof(detail) - 1] = '\0';
    const auto text = QString::fromUtf8(detail);
    switch (status) {
    case VtrPonAddonRuntimeReady: {
        const auto result = vtrpon::checkNetworkVideoInitialization(api);
        QStringList details;
        if (!text.isEmpty()) details << text;
        if (!result.detail.isEmpty()) details << result.detail;
        return report(result.status, details.join(QLatin1Char('\n')).left(2048));
    }
    case VtrPonAddonRuntimeMissing: return report("missing", text);
    case VtrPonAddonRuntimeIncompatible: return report("incompatible", text);
    case VtrPonAddonRuntimeError: return report("initialization_failed", text);
    default: return report("error", text);
    }
}
