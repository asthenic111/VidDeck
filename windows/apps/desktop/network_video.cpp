#include "network_video.h"
#include "media_timecode.h"
#include "network_video_addon_api.h"
#include "controller_settings.h"
#include <QCoreApplication>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QDateTime>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QSysInfo>
#include <gst/gst.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <system_error>

namespace vtrpon {
namespace {
using Clock = std::chrono::steady_clock;
struct Video {
    QByteArray composite, alpha;
    qint64 timecode = 0;
    int width = 0, height = 0;
    quint64 generation = 0;
    Clock::time_point captured;
};
struct Audio { QByteArray pcm; quint64 generation; Clock::time_point captured; qint64 timecode; int channels = 2; };
struct Publication {
    Video video;
    std::deque<Audio> audio;
    size_t audioBytes = 0;
};
constexpr std::array<unsigned, 3> groupMasks{1u, 6u, 8u};
struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    NetworkVideoSettings settings;   // in effect
    NetworkVideoSettings requested;  // the user's (saved) settings
    NetworkVideoState state;
    std::array<Publication, 3> publications;
    qint64 nextAudioTimecode = 0;
    std::atomic<unsigned> outputMask{0};
    std::atomic_bool stopping{false};
    std::atomic<quint64> generation{1}, publishing{0};
};
Shared &shared() { static auto *value = new Shared; return *value; }
QStringList localNetworkVideoHostNames() {
    QStringList names{QSysInfo::machineHostName()};
    // NDI Access Manager can advertise a machine name different from Windows.
    // Read its documented shared configuration without changing it.
    const auto programData = qEnvironmentVariable("ProgramData");
    if (!programData.isEmpty()) {
        QFile file(QDir(programData).filePath(QStringLiteral("NDI/ndi-config.v1.json")));
        if (file.open(QIODevice::ReadOnly) && file.size() <= 1024 * 1024) {
            const auto alias = QJsonDocument::fromJson(file.readAll()).object()
                .value(QStringLiteral("ndi")).toObject().value(QStringLiteral("machinename")).toString();
            if (!alias.isEmpty()) names.append(alias);
        }
    }
    names.removeAll(QString{}); names.removeDuplicates();
    return names;
}
class Addon {
public:
    QLibrary library{networkVideoAddonPath()};
    const VtrPonNetworkVideoApi *api = nullptr;
    void *context = nullptr;
    QString error;
    Addon() {
        const auto get = reinterpret_cast<VtrPonGetNetworkVideoApi>(library.resolve("vtrpon_network_video_get_api"));
        api = get ? get(VTRPON_NETWORK_VIDEO_ABI) : nullptr;
        if (!api || api->abiVersion != VTRPON_NETWORK_VIDEO_ABI || api->structSize < sizeof(*api)
            || !api->addonId || std::strcmp(api->addonId, "viddeck-network-video-addon") != 0
            || !api->create || !api->destroy || !api->findSources || !api->createSender
            || !api->destroySender || !api->senderName || !api->sendVideo || !api->sendAudio
            || !api->createReceiver || !api->destroyReceiver || !api->receive) {
            api = nullptr;
            error = QStringLiteral("NDI add-on ABI 2 is required. Update VidDeck and viddeck-network-video-addon together. %1").arg(library.errorString());
            return;
        }
        char message[1024]{};
        context = api->create(message, sizeof(message));
        if (!context) error = QString::fromUtf8(message);
    }
    ~Addon() { if (context) api->destroy(context); }
};
void report(const QString &error) {
    auto &data = shared();
    std::lock_guard lock(data.mutex); data.state.error = error;
}
}
qint64 networkVideoTimecode() {
    return mediaTimecode100ns();
}
QString networkVideoOutputName(const NetworkVideoSettings &settings, NetworkVideoKind kind) {
    auto name = settings.outputName.trimmed();
    if (name.isEmpty()) name = defaultNetworkVideoOutputName();
    name.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|\x00])")), QStringLiteral(" "));
    // Reserve space for the host, delimiters and SDK collision suffix. Preserve
    // existing ordinary names; trim only unusually long host/name combinations.
    static const auto hosts = localNetworkVideoHostNames();
    qsizetype hostLength = 0;
    for (const auto &host : hosts) hostLength = std::max(hostLength, host.size());
    const qsizetype limit = std::clamp<qsizetype>(253 - hostLength - 24, 16, 200);
    name = name.left(limit);
    static const std::array<QString, 4> suffixes{QString{}, QStringLiteral(" Fill"), QStringLiteral(" Key"), QStringLiteral(" Alpha")};
    return name + suffixes[size_t(kind)];
}
QString networkVideoAddonPath() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(
        QStringLiteral("network-video-addons/viddeck-network-video-addon.dll"));
}
bool networkVideoAddonInstalled() {
    // Add-ons are installed/removed while VTR-PON is closed; never poll for them.
    static const bool installed = QFileInfo(networkVideoAddonPath()).isFile();
    return installed;
}
bool ndiOutputEnabledSetting() {
    const auto settings = makeControllerSettings();
    return QJsonDocument::fromJson(settings.value("ndiOutputs/config").toByteArray())
        .object().value(QStringLiteral("enabled")).toBool(true);
}
NetworkVideoSettings savedNetworkVideoSettings() {
    auto settings = makeControllerSettings();
    return {settings.value("networkVideo/outputEnabled", false).toBool(),
        settings.value("networkVideo/outputName").toString(),
        settings.value("networkVideo/compositeEnabled", true).toBool(),
        settings.value("networkVideo/fillEnabled", false).toBool(),
        settings.value("networkVideo/keyEnabled", false).toBool(),
        settings.value("networkVideo/alphaEnabled", false).toBool(),
        settings.value("networkVideo/fillFormat", "straight").toString() == QLatin1StringView("premultiplied")};
}
namespace {
// VidDeck 1.23.0: an Audio Only project suppresses every NDI output without
// changing (or saving) the user's settings.
std::atomic_bool g_outputSuppressed{false};
void applyEffectiveSettingsLocked(Shared &data) {
    const auto settings = effectiveNetworkVideoSettings(data.requested, g_outputSuppressed.load());
    if (data.settings == settings) return;
    data.settings = settings;
    data.generation.fetch_add(1);
    data.publishing.store(0);
    data.publications = {}; data.nextAudioTimecode = 0; data.outputMask.store(0);
    data.state.outputs = {};
    data.state.outputRunning = false;
    data.state.error.clear();
    data.wake.notify_all();
}
}
NetworkVideoSettings effectiveNetworkVideoSettings(const NetworkVideoSettings &settings, bool suppressed) {
    auto effective = settings;
    if (suppressed) effective.outputEnabled = false;
    return effective;
}
void applyNetworkVideoSettings(const NetworkVideoSettings &settings) {
    if (!networkVideoAddonInstalled()) return;
    auto &data = shared();
    std::lock_guard lock(data.mutex);
    data.requested = settings;
    applyEffectiveSettingsLocked(data);
}
void setNetworkVideoOutputSuppressed(bool suppressed) {
    if (g_outputSuppressed.exchange(suppressed) == suppressed) return;
    if (!networkVideoAddonInstalled()) return;
    auto &data = shared();
    std::lock_guard lock(data.mutex);
    applyEffectiveSettingsLocked(data);
}
bool networkVideoOutputSuppressed() { return g_outputSuppressed.load(); }
void saveNetworkVideoSettings(const NetworkVideoSettings &settings) {
    auto store = makeControllerSettings();
    store.setValue("networkVideo/outputEnabled", settings.outputEnabled);
    store.setValue("networkVideo/outputName", settings.outputName);
    store.setValue("networkVideo/compositeEnabled", settings.compositeEnabled);
    store.setValue("networkVideo/fillEnabled", settings.fillEnabled);
    store.setValue("networkVideo/keyEnabled", settings.keyEnabled);
    store.setValue("networkVideo/alphaEnabled", settings.alphaEnabled);
    store.setValue("networkVideo/fillFormat", settings.premultipliedFill ? "premultiplied" : "straight");
    store.sync();
    if (store.status() == QSettings::NoError) applyNetworkVideoSettings(settings);
}
NetworkVideoState networkVideoState() {
    auto &data = shared(); std::lock_guard lock(data.mutex); return data.state;
}
namespace {
struct SenderWorker {
    std::atomic_bool stop{false}, done{false};
    quint64 generation = 0;
    unsigned group = 0, mask = 0;
    NetworkVideoSettings settings;
};
void setOutputError(const SenderWorker &worker, const QString &error) {
    auto &data = shared(); std::lock_guard lock(data.mutex);
    if (worker.generation != data.generation.load()) return;
    for (unsigned i = 0; i < 4; ++i) if (worker.mask & (1u << i)) {
        auto &output = data.state.outputs[i];
        output.error = error; output.running = false; output.ready = false;
    }
    data.outputMask.fetch_and(~worker.mask);
    if (!data.outputMask.load()) data.publishing.store(0);
    data.state.outputRunning = std::any_of(data.state.outputs.begin(), data.state.outputs.end(),
        [](const auto &output) { return output.running; });
}
QByteArray outputPixels(const Video &video, NetworkVideoKind kind, bool premultiplied) {
    if (kind == NetworkVideoKind::Composite) return video.composite;
    QByteArray pixels = video.alpha;
    auto *bytes = reinterpret_cast<unsigned char *>(pixels.data());
    for (qsizetype i = 0; i < pixels.size(); i += 4) {
        const unsigned alpha = bytes[i + 3];
        for (int c = 0; c < 3; ++c) {
            if (kind == NetworkVideoKind::Key) bytes[i + c] = static_cast<unsigned char>(alpha);
            else if (!alpha) bytes[i + c] = 0;
            else if (kind == NetworkVideoKind::Alpha || !premultiplied)
                bytes[i + c] = static_cast<unsigned char>(std::min(255u, (unsigned(bytes[i + c]) * 255u + alpha / 2u) / alpha));
        }
        if (kind != NetworkVideoKind::Alpha) bytes[i + 3] = 255;
    }
    return pixels;
}
void runSender(const std::shared_ptr<SenderWorker> &worker) {
    auto &data = shared();
    auto active = [&] { return !worker->stop.load() && !data.stopping.load()
        && worker->generation == data.generation.load(); };
    while (active()) {
        Addon addon;
        std::array<void *, 4> senders{};
        struct Cleanup {
            Addon &addon; std::array<void *, 4> &senders;
            ~Cleanup() { for (auto *sender : senders) if (sender) addon.api->destroySender(addon.context, sender); }
        } cleanup{addon, senders};
        QString error = addon.error;
        if (addon.context) {
            for (unsigned i = 0; i < 4 && error.isEmpty() && active(); ++i) if (worker->mask & (1u << i)) {
                const auto name = networkVideoOutputName(worker->settings, NetworkVideoKind(i)).toUtf8();
                senders[i] = addon.api->createSender(addon.context, name.constData());
                if (!senders[i]) { error = QStringLiteral("NDI output could not be started."); break; }
                const auto ownName = QString::fromUtf8(addon.api->senderName(addon.context, senders[i]));
                std::lock_guard lock(data.mutex);
                if (worker->generation == data.generation.load()) {
                    data.state.outputs[i].name = ownName;
                }
            }
        }
        if (!active()) break;
        if (!error.isEmpty()) {
            setOutputError(*worker, error);
            std::unique_lock lock(data.mutex);
            data.wake.wait_for(lock, std::chrono::seconds(3), [&] { return !active(); });
            continue;
        }
        {
            std::lock_guard lock(data.mutex);
            if (!active()) break;
            for (unsigned i = 0; i < 4; ++i) if (worker->mask & (1u << i)) {
                data.state.outputs[i].ready = true; data.state.outputs[i].error.clear();
            }
            data.outputMask.fetch_or(worker->mask);
            data.publishing.store(worker->generation);
        }
        while (active()) {
            Publication batch;
            {
                std::unique_lock lock(data.mutex);
                auto &queue = data.publications[worker->group];
                data.wake.wait_for(lock, std::chrono::milliseconds(50), [&] {
                    return !active() || queue.video.generation || !queue.audio.empty();
                });
                if (!active()) break;
                std::swap(batch, queue);
            }
            const auto &video = batch.video;
            if (video.generation == worker->generation && Clock::now() - video.captured < std::chrono::milliseconds(200)) {
                // Prepare the entire Fill/Key pair before submitting either.
                // One queue and one drop decision guarantee a common source frame.
                std::array<QByteArray, 4> pixels;
                for (unsigned i = 0; i < 4; ++i) if (senders[i])
                    pixels[i] = outputPixels(video, NetworkVideoKind(i), worker->settings.premultipliedFill);
                if (!active()) break;
                for (unsigned i = 0; i < 4; ++i) if (senders[i] && !pixels[i].isEmpty()) {
                    const VtrPonNetworkVideoFrame frame{reinterpret_cast<const uint8_t *>(pixels[i].constData()),
                        video.width, video.height, video.width * 4, 60, 1, i == 3, video.timecode};
                    addon.api->sendVideo(addon.context, senders[i], &frame);
                    std::lock_guard lock(data.mutex);
                    if (worker->generation == data.generation.load()) {
                        auto &output = data.state.outputs[i];
                        output.running = true; ++output.sentFrames;
                        data.state.outputRunning = true; ++data.state.sentFrames;
                    }
                }
            }
            for (const auto &audio : batch.audio) {
                if (!active()) break;
                if (audio.generation != worker->generation || Clock::now() - audio.captured >= std::chrono::milliseconds(200)) continue;
                const VtrPonNetworkAudioFrame frame{reinterpret_cast<const float *>(audio.pcm.constData()),
                    48000, audio.channels, int(audio.pcm.size() / (size_t(audio.channels) * sizeof(float))),
                    audio.timecode};
                for (unsigned i = 0; i < 4; ++i)
                    if (senders[i] && i != 2) addon.api->sendAudio(addon.context, senders[i], &frame);
            }
        }
    }
}
}
// VidDeck 1.38.0: the preview output's NDI source. One worker thread per
// enable; a changed name or a disable ends it (generation) and starts anew.
namespace {
struct PreviewShared {
    std::mutex mutex;
    std::condition_variable wake;
    bool enabled = false;
    QString name;
    std::atomic<quint64> generation{1}, publishing{0};
    std::atomic_bool stopping{false};
    Video video;
    PreviewNetworkVideoState state;
};
PreviewShared &previewShared() { static auto *value = new PreviewShared; return *value; }
void runPreviewSender(quint64 generation, QString name) {
    auto &data = previewShared();
    const auto active = [&] { return !data.stopping.load() && data.generation.load() == generation; };
    while (active()) {
        Addon addon;
        void *sender = nullptr;
        QString error = addon.error;
        if (addon.context) {
            NetworkVideoSettings naming;
            naming.outputName = name;
            const auto utf8 = networkVideoOutputName(naming, NetworkVideoKind::Composite).toUtf8();
            sender = addon.api->createSender(addon.context, utf8.constData());
            if (!sender) error = QStringLiteral("NDI output could not be started.");
        }
        if (!error.isEmpty() || !sender) {
            {
                std::lock_guard lock(data.mutex);
                if (data.generation.load() == generation) { data.state.error = error; data.state.running = false; }
            }
            qWarning().noquote() << "PREVIEW_NDI could not start:" << error;
            std::unique_lock lock(data.mutex);
            data.wake.wait_for(lock, std::chrono::seconds(3), [&] { return !active(); });
            continue;
        }
        {
            std::lock_guard lock(data.mutex);
            if (data.generation.load() == generation) {
                data.state.name = QString::fromUtf8(addon.api->senderName(addon.context, sender));
                data.state.error.clear();
                data.publishing.store(generation);
                qInfo().noquote() << "PREVIEW_NDI started:" << data.state.name;
            }
        }
        while (active()) {
            Video video;
            {
                std::unique_lock lock(data.mutex);
                data.wake.wait_for(lock, std::chrono::milliseconds(50),
                                   [&] { return !active() || data.video.generation; });
                if (!active()) break;
                std::swap(video, data.video);
            }
            if (video.generation != generation || video.composite.isEmpty()
                || Clock::now() - video.captured >= std::chrono::milliseconds(200)) continue;
            const VtrPonNetworkVideoFrame frame{reinterpret_cast<const uint8_t *>(video.composite.constData()),
                video.width, video.height, video.width * 4, 60, 1, false, video.timecode};
            addon.api->sendVideo(addon.context, sender, &frame);
            std::lock_guard lock(data.mutex);
            if (data.generation.load() == generation) {
                data.state.running = true;
                if (++data.state.sentFrames == 1)
                    qInfo().noquote() << "PREVIEW_NDI first frame" << video.width << "x" << video.height;
            }
        }
        addon.api->destroySender(addon.context, sender);
        qInfo() << "PREVIEW_NDI stopped";
    }
}
}
void setPreviewNetworkVideoOutput(bool enabled, const QString &name) {
    auto &data = previewShared();
    std::unique_lock lock(data.mutex);
    if (data.enabled == enabled && (!enabled || data.name == name)) return;
    data.enabled = enabled; data.name = name;
    const quint64 generation = data.generation.fetch_add(1) + 1;
    data.publishing.store(0);
    data.video = {};
    data.state = {};
    data.wake.notify_all();
    lock.unlock();
    if (!enabled || data.stopping.load()) return;
    if (!networkVideoAddonInstalled()) {
        std::lock_guard relock(data.mutex);
        data.state.error = QStringLiteral("The NDI add-on is not installed.");
        return;
    }
    try {
        std::thread([generation, name] {
            try { runPreviewSender(generation, name); }
            catch (...) { std::lock_guard lock(previewShared().mutex); previewShared().state.error = QStringLiteral("NDI output worker failed."); }
        }).detach();
    } catch (const std::system_error &error) {
        std::lock_guard relock(data.mutex);
        data.state.error = QStringLiteral("NDI output worker could not start: %1").arg(QString::fromLocal8Bit(error.what()));
    }
}
quint64 previewNetworkVideoGeneration() { return previewShared().publishing.load(); }
void publishPreviewNetworkVideo(QByteArray pixels, int width, int height, quint64 generation, qint64 timecode) {
    if (!generation || width <= 0 || height <= 0 || width > 8192 || height > 4320
        || pixels.size() != qsizetype(width) * height * 4) return;
    auto &data = previewShared();
    std::unique_lock lock(data.mutex, std::try_to_lock);
    if (!lock || generation != data.publishing.load()) return;
    data.video = {pixels, {}, timecode, width, height, generation, Clock::now()};
    data.wake.notify_all();
}
void reportPreviewNetworkVideoError(const QString &message) {
    auto &data = previewShared(); std::unique_lock lock(data.mutex, std::try_to_lock);
    if (lock) data.state.error = message;
}
PreviewNetworkVideoState previewNetworkVideoState() {
    auto &data = previewShared(); std::lock_guard lock(data.mutex); return data.state;
}
class NetworkVideoRuntime::Impl {
public:
    struct Worker { std::atomic_bool stop{false}, done{false}; };
    std::shared_ptr<Worker> worker = std::make_shared<Worker>();
    Impl() {
        if (!networkVideoAddonInstalled()) { worker->done.store(true); return; }
        shared().stopping.store(false);
        applyNetworkVideoSettings(savedNetworkVideoSettings());
        auto state = worker;
        try {
        std::thread([state] {
            try { run(state); } catch (...) { report(QStringLiteral("Network video worker failed.")); }
            shared().publishing.store(0); shared().outputMask.store(0);
            { std::lock_guard lock(shared().mutex); shared().state.outputRunning = false;
              shared().state.outputs = {}; }
            state->done.store(true);
        }).detach();
        } catch (const std::system_error &error) {
            report(QStringLiteral("NDI runtime worker could not start: %1")
                       .arg(QString::fromLocal8Bit(error.what())));
            state->done.store(true);
        }
    }
    static void run(const std::shared_ptr<Worker> &worker) {
        auto &data = shared();
        std::array<std::shared_ptr<SenderWorker>, 4> senders;
        struct StopOnExit {
            std::array<std::shared_ptr<SenderWorker>, 4> &senders;
            ~StopOnExit() { for (auto &sender : senders) if (sender) sender->stop.store(true); shared().wake.notify_all(); }
        } stopOnExit{senders};
        quint64 applied = 0;
        for (;;) {
            NetworkVideoSettings settings;
            quint64 generation;
            { std::lock_guard lock(data.mutex); settings = data.settings; generation = data.generation.load(); }
            const bool stopping = worker->stop.load();
            if (generation != applied || stopping) {
                for (auto &sender : senders) if (sender) sender->stop.store(true);
                applied = generation;
                data.wake.notify_all();
            }
            bool pending = false;
            for (unsigned group = 0; group < senders.size(); ++group) {
                auto &sender = senders[group];
                if (sender && sender->done.load()) sender.reset();
                const auto mask = groupMasks[group] & settings.outputMask();
                if (!sender && !stopping && settings.outputEnabled && mask) {
                    sender = std::make_shared<SenderWorker>();
                    sender->generation = generation; sender->group = group; sender->mask = mask; sender->settings = settings;
                    try {
                    std::thread([state = sender] {
                        try { runSender(state); }
                        catch (...) { setOutputError(*state, QStringLiteral("NDI output worker failed.")); }
                        state->done.store(true); shared().wake.notify_all();
                    }).detach();
                    } catch (const std::system_error &error) {
                        setOutputError(*sender, QStringLiteral("NDI output worker could not start: %1")
                                                    .arg(QString::fromLocal8Bit(error.what())));
                        sender->done.store(true);
                        worker->stop.store(true);
                    }
                }
                pending = pending || bool(sender);
            }
            if (stopping && !pending) break;
            // VidDeck 1.39.4: with nothing sending (NDI output off) this
            // only waits; a settings change or shutdown wakes it at once.
            std::unique_lock lock(data.mutex);
            data.wake.wait_for(lock, std::chrono::milliseconds(pending ? 25 : 1000));
        }
    }
};
NetworkVideoRuntime::NetworkVideoRuntime() : impl_(std::make_unique<Impl>()) {}
NetworkVideoRuntime::~NetworkVideoRuntime() { requestShutdown(); }
void NetworkVideoRuntime::requestShutdown() {
    previewShared().stopping.store(true); previewShared().publishing.store(0);
    previewShared().wake.notify_all();
    impl_->worker->stop.store(true); shared().stopping.store(true);
    shared().publishing.store(0); shared().outputMask.store(0); shared().wake.notify_all();
}
bool NetworkVideoRuntime::shutdownComplete() const { return impl_->worker->done.load(); }
quint64 networkVideoOutputGeneration() { return shared().publishing.load(); }
unsigned networkVideoOutputMask() { return shared().outputMask.load(); }
void reportNetworkVideoOutputError(const QString &message) {
    auto &data = shared(); std::unique_lock lock(data.mutex, std::try_to_lock);
    if (lock) data.state.error = message;
}
void publishNetworkVideo(QByteArray composite, QByteArray alpha, int width, int height, quint64 generation, qint64 timecode) {
    if (!generation || generation != networkVideoOutputGeneration() || width <= 0 || height <= 0 || width > 8192 || height > 4320) return;
    const qsizetype bytes = qsizetype(width) * height * 4;
    if ((!composite.isEmpty() && composite.size() != bytes) || (!alpha.isEmpty() && alpha.size() != bytes)) return;
    auto &data = shared(); std::unique_lock lock(data.mutex, std::try_to_lock);
    if (!lock || generation != data.publishing.load()) return;
    const auto mask = data.outputMask.load();
    for (unsigned group = 0; group < groupMasks.size(); ++group) if (mask & groupMasks[group] & 15u)
        data.publications[group].video = {composite, alpha, timecode, width, height, generation, Clock::now()};
    data.wake.notify_all();
}
namespace {
std::atomic<int> g_audioSource{int(NetworkAudioSource::Program)};
}
void setNetworkAudioSource(NetworkAudioSource source) { g_audioSource.store(int(source)); }
void publishNetworkAudio(GstBuffer *buffer, qint64 timecode, int channels, NetworkAudioSource source) {
    if (int(source) != g_audioSource.load() || channels < 1 || channels > 16) return;
    const auto generation = networkVideoOutputGeneration();
    if (!generation || !buffer) return;
    const auto size = gst_buffer_get_size(buffer);
    const size_t frameBytes = size_t(channels) * sizeof(float);
    const size_t maxBytes = 48000 * frameBytes / 5;
    if (!size || size > maxBytes || size % frameBytes) return;
    // VidDeck 1.14.2: wait for the lock (held only briefly) instead of
    // dropping the buffer, which made audible gaps on NDI.
    auto &data = shared(); std::unique_lock lock(data.mutex);
    if (generation != data.publishing.load()) return;
    const auto now = timecode ? timecode : networkVideoTimecode();
    if (!data.nextAudioTimecode || GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT)
        || std::abs(now - data.nextAudioTimecode) > 1000000) data.nextAudioTimecode = now;
    const auto stamp = data.nextAudioTimecode;
    data.nextAudioTimecode += qint64(size / frameBytes) * 10000000 / 48000;
    QByteArray pcm(qsizetype(size), '\0');
    if (!GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_GAP)) gst_buffer_extract(buffer, 0, pcm.data(), size);
    const auto mask = data.outputMask.load();
    for (unsigned group = 0; group < groupMasks.size(); ++group) if (mask & groupMasks[group] & ~4u) {
        auto &queue = data.publications[group];
        // A channel-count change empties the queue (frames must not mix).
        if (!queue.audio.empty() && queue.audio.back().channels != channels) {
            queue.audio.clear(); queue.audioBytes = 0;
        }
        while (!queue.audio.empty() && queue.audioBytes + size > maxBytes) {
            queue.audioBytes -= queue.audio.front().pcm.size(); queue.audio.pop_front();
        }
        queue.audioBytes += size; queue.audio.push_back({pcm, generation, Clock::now(), stamp, channels});
    }
    data.wake.notify_all();
}

}
