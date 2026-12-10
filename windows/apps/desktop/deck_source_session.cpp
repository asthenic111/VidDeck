#include "audio_channel_map.h"
#include "deck_source_session.h"
#include "gpu_configuration.h"
#include "video_crop_caps.h"
#include <mutex>
#include <atomic>
#include "program_audio_bridge.h"
#include "program_gpu_compositor.h"
#include <gst/app/gstappsink.h>
#include <QDebug>
#include <QUrl>
#include <gst/video/videooverlay.h>
#include <algorithm>
#include <cmath>

namespace {
constexpr GstClockTime kShutdownStateTimeout = 2 * GST_SECOND;


bool hasElementFactory(const char *name)
{
    GstElementFactory *factory = gst_element_factory_find(name);
    if (!factory) {
        return false;
    }
    gst_object_unref(factory);
    return true;
}

bool canUseD3d11VideoPath()
{
    return hasElementFactory("d3d11convert")
        && hasElementFactory("d3d11upload")
        && hasElementFactory("videoconvert")
        && hasElementFactory("appsink");
}

void setBooleanPropertyIfAvailable(GstElement *element, const char *name,
                                   gboolean value)
{
    if (element
        && g_object_class_find_property(G_OBJECT_GET_CLASS(element), name)) {
        g_object_set(element, name, value, nullptr);
    }
}

} // namespace

struct DeckSourceSession::BusCallbacks {
    std::mutex mutex;
    GstBusSyncHandler callback = nullptr;
    gpointer data = nullptr;
    // VidDeck 1.23.1: set when a GPU decoder of this graph posts an error,
    // before the preparation worker or the player consumes the message.
    std::atomic_bool hardwareDecodeFailed{false};
};

GstBusSyncReply DeckSourceSession::handleFileBusSync(
    GstBus *bus, GstMessage *message, gpointer data)
{
    auto &callbacks = **static_cast<std::shared_ptr<BusCallbacks> *>(data);
    if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR
        && vtrpon::isHardwareVideoDecoderObject(GST_MESSAGE_SRC(message)))
        callbacks.hardwareDecodeFailed.store(true);
    std::lock_guard lock(callbacks.mutex);
    return callbacks.callback ? callbacks.callback(bus, message, callbacks.data) : GST_BUS_PASS;
}

DeckSourceSession::~DeckSourceSession()
{
    // The coordinator retains the entire backend after an unconfirmed global
    // shutdown. Standalone callers must follow that same ownership contract.
    if (playbin_) {
        detachCallbacks();
        if (pipelinesStopped_) {
            releaseResourcesAfterConfirmedShutdown();
        } else {
            qWarning() << "Retaining deck resources without confirmed shutdown" << index_;
        }
    }
}

void DeckSourceSession::attachCompositor(ProgramGpuCompositor *compositor)
{
    programGpuCompositor_ = compositor;
}


bool DeckSourceSession::initialize(int deckIndex, int width, int height,
    GstBusSyncHandler callback, gpointer userData,
    guintptr videoWindow, guintptr monitorWindow)
{
    if (playbin_ || deckIndex < 0 || deckIndex > 1) return false;
    if (!vtrpon::registerProgramAudioBridge() || !vtrpon::registerAudioChannelMap()) return false;
    index_ = deckIndex;
    outputWidth_ = width;
    outputHeight_ = height;
    callback_ = callback;
    callbackData_ = userData;
    videoWindowHandle_ = videoWindow;
    monitorWindowHandle_ = monitorWindow;
    if (!hasElementFactory("scaletempo")) {
        qWarning() << "Required playback-rate audio element scaletempo is unavailable";
        return false;
    }
    const QString deckName = index_ == 0
        ? QStringLiteral("deck-a") : QStringLiteral("deck-b");
    const QByteArray playbinName =
        (deckName + QStringLiteral("-player")).toUtf8();
    playbin_ = gst_element_factory_make("playbin",
                                            playbinName.constData());
    if (!playbin_) {
        return false;
    }
    vtrpon::guardInterlacedDecoding(playbin_);

    GstElement *videoOutput = makeVideoOutput(deckName);

    GError *audioError = nullptr;
    // PROGRAM consumes timestamped PCM at a fixed 48 kHz.
    // Normalize each playback segment's tempo before crossing that
    // pipeline boundary so non-1x rates neither repeat nor drop samples.
    // VidDeck: keep every media channel (up to 16) on a 16 ch bus; PROGRAM
    // makes the stereo mix and any multichannel output routing.
    const QString audioDescription = QStringLiteral(
        "audioconvert ! audioresample ! "
        "audio/x-raw,format=F32LE,rate=48000,layout=interleaved ! "
        "vtrponchannelmap name=%1-channel-trim pad-mode=true out-channels=16 ! "
        "scaletempo name=%1-playback-tempo ! "
        "level name=%1-input-audio-level post-messages=true "
        "interval=5000000 ! "
        "volume name=%1-item-audio-volume ! "
        // (VidDeck 1.36.3 tried lead-time=50 ms here: handing each block to
        // PROGRAM early. The field logs showed no late blocks, so 1.36.4 is
        // back to the original timing; the property stays for diagnosis.)
        // Before 1.36.3: blocks came just in time;
        // the lead is room for a late wake-up of this deck's threads. Before,
        // a block came just in time and PROGRAM dropped it when it was more
        // than 10 ms late (crackling on slower PCs).
        "vtrponaudiosink name=%1-audio-output channel=%1-audio "
        "sync=true qos=false")
        .arg(deckName);
    GstElement *audioOutput = gst_parse_bin_from_description(
        audioDescription.toUtf8().constData(), TRUE, &audioError);
    if (audioError) {
        qWarning() << "Failed to create deck audio output:"
                   << audioError->message;
        g_error_free(audioError);
    }
    if (!videoOutput || !audioOutput) {
        if (videoOutput) {
            gst_object_unref(videoOutput);
        }
        if (audioOutput) {
            gst_object_unref(audioOutput);
        }
        return false;
    }

    const QByteArray inputLevelName =
        (deckName + QStringLiteral("-input-audio-level")).toUtf8();
    const QByteArray itemVolumeName =
        (deckName + QStringLiteral("-item-audio-volume")).toUtf8();
    inputAudioLevel_ = gst_bin_get_by_name(
        GST_BIN(audioOutput), inputLevelName.constData());
    itemAudioVolume_ = gst_bin_get_by_name(
        GST_BIN(audioOutput), itemVolumeName.constData());
    if (!inputAudioLevel_ || !itemAudioVolume_) {
        gst_object_unref(videoOutput);
        gst_object_unref(audioOutput);
        return false;
    }

    g_object_set(playbin_,
                 "video-sink", videoOutput,
                 "audio-sink", audioOutput,
                 nullptr);
    bus_ = gst_element_get_bus(playbin_);
    if (!bus_) {
        return false;
    }
    fileBusCallbacks_ = std::make_shared<BusCallbacks>();
    fileBusCallbacks_->callback = callback_;
    fileBusCallbacks_->data = callbackData_;
    gst_bus_set_sync_handler(bus_, &DeckSourceSession::handleFileBusSync,
        new std::shared_ptr<BusCallbacks>(fileBusCallbacks_), [](gpointer data) {
            delete static_cast<std::shared_ptr<BusCallbacks> *>(data);
        });
    return true;
}

GstElement *DeckSourceSession::makeVideoOutput(const QString &deckName)
{
    if (!canUseD3d11VideoPath()) {
        qWarning() << "Required D3D11 appsink elements are unavailable";
        return nullptr;
    }

    const QString inputName = deckName
        + QStringLiteral("-video-input");
    const QString appSinkName = deckName
        + QStringLiteral("-video-appsink");
    // aspect-crop is a passthrough (0/1) except for Fill items; scale-convert
    // keeps borders except for Stretch items. See applyFileAspectMode().
    const QString description = QStringLiteral(
        "queue name=%1 max-size-buffers=2 max-size-bytes=0 "
        "max-size-time=0 ! videoconvert ! "
        VTRPON_VIDEO_CROP_CAPS // 1.23.1: see video_crop_caps.h
        "aspectratiocrop name=%5-aspect-crop aspect-ratio=0/1 ! "
        "d3d11upload ! "
        "video/x-raw(memory:D3D11Memory) ! "
        "d3d11convert name=%5-scale-convert add-borders=true border-color=0 ! "
        "video/x-raw(memory:D3D11Memory),format=RGBA,"
        "width=%3,height=%4,pixel-aspect-ratio=1/1 ! "
        "appsink name=%2 max-buffers=2 leaky-type=downstream "
        "wait-on-eos=false sync=true qos=false "
        "enable-last-sample=false")
        .arg(inputName, appSinkName)
        .arg(outputWidth_)
        .arg(outputHeight_)
        .arg(deckName);

    GError *parseError = nullptr;
    GstElement *videoOutput = gst_parse_bin_from_description(
        description.toUtf8().constData(), FALSE, &parseError);
    if (parseError) {
        qWarning() << "Failed to create deck D3D11 appsink output:"
                   << parseError->message;
        g_error_free(parseError);
    }
    if (!videoOutput) {
        return nullptr;
    }

    GstElement *inputQueue = gst_bin_get_by_name(
        GST_BIN(videoOutput), inputName.toUtf8().constData());
    appSink_ = gst_bin_get_by_name(
        GST_BIN(videoOutput), appSinkName.toUtf8().constData());
    const auto releaseTemporary = [&] {
        if (inputQueue) {
            gst_object_unref(inputQueue);
        }
    };
    if (!inputQueue || !appSink_
        || !GST_IS_APP_SINK(appSink_)) {
        releaseTemporary();
        if (appSink_) {
            gst_object_unref(appSink_);
            appSink_ = nullptr;
        }
        gst_object_unref(videoOutput);
        return nullptr;
    }

    GstPad *inputPad = gst_element_get_static_pad(inputQueue, "sink");
    if (!inputPad) {
        releaseTemporary();
        gst_object_unref(appSink_);
        appSink_ = nullptr;
        gst_object_unref(videoOutput);
        return nullptr;
    }
    GstPad *ghostPad = gst_ghost_pad_new("sink", inputPad);
    gst_object_unref(inputPad);
    if (!ghostPad || !gst_element_add_pad(videoOutput, ghostPad)) {
        if (ghostPad) {
            gst_object_unref(ghostPad);
        }
        releaseTemporary();
        gst_object_unref(appSink_);
        appSink_ = nullptr;
        gst_object_unref(videoOutput);
        return nullptr;
    }

    releaseTemporary();
    return videoOutput;
}


bool DeckSourceSession::stopPipeline(GstElement *pipeline, const char *description)
{
    if (!pipeline) {
        return true;
    }
    if (gst_element_set_state(pipeline, GST_STATE_NULL)
        == GST_STATE_CHANGE_FAILURE) {
        qWarning() << description << "rejected GST_STATE_NULL";
        return false;
    }
    GstState current = GST_STATE_VOID_PENDING;
    GstState pending = GST_STATE_VOID_PENDING;
    const GstStateChangeReturn result = gst_element_get_state(
        pipeline, &current, &pending, kShutdownStateTimeout);
    if (result == GST_STATE_CHANGE_FAILURE || current != GST_STATE_NULL) {
        qWarning() << description << "did not reach GST_STATE_NULL; current="
                   << gst_element_state_get_name(current) << "pending="
                   << gst_element_state_get_name(pending);
        return false;
    }
    return true;
}

void DeckSourceSession::drainBus(GstBus *bus)
{
    if (!bus) {
        return;
    }
    while (GstMessage *message = gst_bus_pop(bus)) {
        gst_message_unref(message);
    }
}

void DeckSourceSession::applyWindowHandle(GstObject *object, guintptr windowHandle)
{
    if (object && windowHandle != 0 && GST_IS_VIDEO_OVERLAY(object)) {
        gst_video_overlay_set_window_handle(
            GST_VIDEO_OVERLAY(object), windowHandle);
    }
}

void DeckSourceSession::releaseResourcesAfterConfirmedShutdown()
{
    if (!pipelinesStopped_) return;
    if (bus_) {
        gst_object_unref(bus_);
        bus_ = nullptr;
    }
    if (inputAudioLevel_) {
        gst_object_unref(inputAudioLevel_);
        inputAudioLevel_ = nullptr;
    }
    if (itemAudioVolume_) {
        gst_object_unref(itemAudioVolume_);
        itemAudioVolume_ = nullptr;
    }
    if (playbin_) {
        gst_object_unref(playbin_);
        playbin_ = nullptr;
    }
    if (appSink_) {
        gst_object_unref(appSink_);
        appSink_ = nullptr;
    }
}

void DeckSourceSession::detachCallbacks()
{
    if (fileBusCallbacks_) {
        std::lock_guard lock(fileBusCallbacks_->mutex);
        fileBusCallbacks_->callback = nullptr;
        fileBusCallbacks_->data = nullptr;
    }
    if (bus_) gst_bus_set_sync_handler(bus_, nullptr, nullptr, nullptr);
}

bool DeckSourceSession::stopPipelinesForShutdown()
{
    fileRequest_.reset();
    if (auto wait = AsyncFilePreparation::retire(filePreparation_)) wait();
    bool confirmed = stopPipeline(playbin_, "dual-deck playbin");
    pipelinesStopped_ = confirmed;
    return confirmed;
}

bool DeckSourceSession::retirementPending() const
{
    return false;
}

QString DeckSourceSession::diagnostics() const
{
    QString state = QStringLiteral("none");
    if (playbin_) {
        GST_OBJECT_LOCK(playbin_);
        const GstState current = GST_STATE(playbin_);
        const GstState pending = GST_STATE_PENDING(playbin_);
        const GstState target = GST_STATE_TARGET(playbin_);
        GST_OBJECT_UNLOCK(playbin_);
        state = QStringLiteral("%1/%2/%3")
            .arg(QLatin1String(gst_element_state_get_name(current)),
                 QLatin1String(gst_element_state_get_name(pending)),
                 QLatin1String(gst_element_state_get_name(target)));
    }
    const auto stopping = std::count_if(retiredFiles_.begin(), retiredFiles_.end(),
        [](const auto &job) { return job && !job->done(); });
    static const char *const kPreparation[] = {"empty", "loading", "ready", "error"};
    return QStringLiteral("type=%1 video=%2 audio=%3 state=%4 prep=%5 preparing=%6 retiredStopping=%7 swOnly=%8 offline=%9")
        .arg(sourceType_ == Type::File ? QStringLiteral("file") : QStringLiteral("none"))
        .arg(hasVideo_ ? 1 : 0).arg(hasAudio_ ? 1 : 0).arg(state)
        .arg(QLatin1String(kPreparation[std::clamp(int(preparationState_), 0, 3)]))
        .arg(filePreparationPending() ? 1 : 0).arg(qlonglong(stopping))
        .arg(softwareDecodeOnly_ ? 1 : 0).arg(mediaOffline_ ? 1 : 0);
}

bool DeckSourceSession::fileStopConfirmed() const
{
    if (!playbin_) return true;
    if (filePreparationPending()) return false;
    GstState state = GST_STATE_VOID_PENDING;
    return gst_element_get_state(playbin_, &state, nullptr, 0) != GST_STATE_CHANGE_FAILURE
        && state == GST_STATE_NULL;
}

void DeckSourceSession::setNativeWindowHandles(guintptr videoWindow, guintptr monitorWindow)
{
    videoWindowHandle_ = videoWindow;
    monitorWindowHandle_ = monitorWindow;
}

GstElement *DeckSourceSession::appSink() const
{
    return appSink_;
}
GstElement *DeckSourceSession::videoSink() const
{
    return nullptr;
}
GstElement *DeckSourceSession::monitorSink() const
{
    return nullptr;
}
void DeckSourceSession::setChannelTrimGains(const QString &gainsText)
{
    if (!playbin_) return;
    const QByteArray name = ((index_ == 0 ? QStringLiteral("deck-a") : QStringLiteral("deck-b"))
                             + QStringLiteral("-channel-trim")).toUtf8();
    if (GstElement *map = gst_bin_get_by_name(GST_BIN(playbin_), name.constData())) {
        g_object_set(map, "input-gains", gainsText.toUtf8().constData(), nullptr);
        gst_object_unref(map);
    }
}

qint64 DeckSourceSession::pipelineLatencyMs() const
{
    if (!playbin_) return -1;
    GstQuery *query = gst_query_new_latency();
    qint64 result = -1;
    if (gst_element_query(playbin_, query)) {
        gboolean live = FALSE;
        GstClockTime minimum = 0;
        gst_query_parse_latency(query, &live, &minimum, nullptr);
        if (GST_CLOCK_TIME_IS_VALID(minimum)) result = qint64(minimum / GST_MSECOND);
    }
    gst_query_unref(query);
    return result;
}

int DeckSourceSession::sourceChannels() const
{
    if (!playbin_ || sourceType_ != Type::File) return 0;
    const QByteArray name = ((index_ == 0 ? QStringLiteral("deck-a") : QStringLiteral("deck-b"))
                             + QStringLiteral("-channel-trim")).toUtf8();
    guint channels = 0;
    if (GstElement *map = gst_bin_get_by_name(GST_BIN(playbin_), name.constData())) {
        g_object_get(map, "in-channels", &channels, nullptr);
        gst_object_unref(map);
    }
    return int(channels);
}

GstElement *DeckSourceSession::inputAudioLevel() const
{
    return sourceType_ == Type::File ? inputAudioLevel_ : nullptr;
}
GstElement *DeckSourceSession::audioPipeline() const
{
    return playbin_;
}


void DeckSourceSession::applyFileAspectMode()
{
    if (!playbin_) return;
    GstElement *videoBin = nullptr;
    g_object_get(playbin_, "video-sink", &videoBin, nullptr);
    if (!videoBin) return;
    const QString deckName = index_ == 0 ? QStringLiteral("deck-a")
                                         : QStringLiteral("deck-b");
    GstElement *crop = gst_bin_get_by_name(
        GST_BIN(videoBin), (deckName + QStringLiteral("-aspect-crop")).toUtf8().constData());
    GstElement *convert = gst_bin_get_by_name(
        GST_BIN(videoBin), (deckName + QStringLiteral("-scale-convert")).toUtf8().constData());
    using AspectMode = DualDeckPlayer::DeckSource::AspectMode;
    if (crop) {
        // Fill crops to the canvas ratio before upload; 0/1 disables cropping.
        const bool fill = aspectMode_ == AspectMode::Fill;
        g_object_set(crop, "aspect-ratio",
                     fill ? outputWidth_ : 0, fill ? outputHeight_ : 1, nullptr);
        gst_object_unref(crop);
    }
    if (convert) {
        g_object_set(convert, "add-borders",
                     aspectMode_ == AspectMode::Stretch ? FALSE : TRUE, nullptr);
        gst_object_unref(convert);
    }
    gst_object_unref(videoBin);
}

bool DeckSourceSession::prepareFile(const QString &filePath, qint64 inPointMs,
             qint64 outPointMs, double playbackRate,
             DualDeckPlayer::DeckSource::AspectMode aspectMode)
{
    if (filePath.isEmpty() || inPointMs < 0 || !std::isfinite(playbackRate)
        || playbackRate <= 0.0
        || (outPointMs >= 0 && outPointMs <= inPointMs)) {
        return false;
    }

    if (!beginSource(Type::File)) {
        return false;
    }
    drainBus(bus_);
    programGpuCompositor_->clearDeckFrame(index_);


    g_object_set(itemAudioVolume_, "volume", 1.0, nullptr);
    hasVideo_ = false;
    hasAudio_ = false;
    inPointMs_ = inPointMs;
    outPointMs_ = outPointMs;
    playbackRate_ = playbackRate;
    aspectMode_ = aspectMode;
    lastFile_ = FileSource{filePath, inPointMs, outPointMs, playbackRate, aspectMode};

    preparationState_ = PreparationState::Loading;
    preparationError_.clear();
    rangeSeekIssued_ = false;
    preparationDeadline_.setRemainingTime(10000);

    mediaOffline_ = false;
    // Start on the next readiness poll. Rapid selection changes replace this
    // value before opening any file or allocating another retired pipeline.
    fileRequest_ = AsyncFilePreparation::Request{filePath, inPointMs, outPointMs, playbackRate};
    return true;
}

DeckSourceSession::PreparationResult DeckSourceSession::prepare(
    const DualDeckPlayer::DeckSource &source, double itemVolume, GstClock *audioClock)
{
    if (!playbin_) return {PreparationState::Error, QStringLiteral("No standby player is available.")};
    pipelinesStopped_ = false;
    fileStateChangeFailed_ = false;
    // A new CUE may use the GPU decoders again (see retryFileInSoftware).
    softwareDecodeOnly_ = false;
    softwareResume_.reset();
    bool succeeded = false;
    switch (source.type) {
    case DualDeckPlayer::DeckSource::Type::File:
        succeeded = prepareFile(source.locator, source.inPointMs, source.outPointMs,
                                source.playbackRate, source.aspectMode); break;
    }
    if (!succeeded) preparationState_ = PreparationState::Error;
    return {preparationState_, preparationError_, fileStateChangeFailed_};
}


bool DeckSourceSession::beginSource(Type sourceType)
{
    if (!clearForReplacement().succeeded) {
        preparationState_ = PreparationState::Error;
        preparationError_ = QStringLiteral("Could not stop the previous input on the standby player.");
        return false;
    }
    if (sourceType != Type::File) {
        preparationState_ = PreparationState::Error;
        preparationError_ = QStringLiteral("This input type is unavailable.");
        return false;
    }
    sourceType_ = sourceType;
    return true;
}

bool DeckSourceSession::replaceFilePipeline()
{
    if (sourceType_ != Type::File || !programGpuCompositor_) return false;
    if (fileRequest_ && !filePreparation_) {
        fileRequest_.reset();
        sourceType_ = Type::None;
        hasVideo_ = hasAudio_ = false;
        inPointMs_ = 0;
        outPointMs_ = -1;
        preparationState_ = PreparationState::Empty;
        preparationError_.clear();
        return true;
    }
    softwareResume_.reset();
    std::erase_if(retiredFiles_, [](const auto &job) { return job->succeeded(); });
    // Bound retained driver resources if several independent stops never finish.
    if (retiredFiles_.size() >= 4) {
        // VidDeck 1.23.1: logged so a refused replacement is visible in the log.
        qWarning() << "Deck" << index_ << "refused a new media graph:"
                   << retiredFiles_.size() << "retired graphs are still stopping";
        return false;
    }
    auto retired = std::make_shared<DeckSourceSession>();
    if (!retired->initialize(index_, outputWidth_, outputHeight_, callback_, callbackData_)) {
        retired->detachCallbacks();
        if (retired->stopPipelinesForShutdown()) retired->releaseResourcesAfterConfirmedShutdown();
        return false;
    }
    // Drain old GPU callbacks before their storage/graph can be retired. A failed
    // detach leaves the original graph owned and prevents an unsafe replacement.
    if (!programGpuCompositor_->configureDeckInput(index_, retired->pipeline(), retired->appSink())) {
        retired->detachCallbacks();
        if (retired->stopPipelinesForShutdown()) retired->releaseResourcesAfterConfirmedShutdown();
        return false;
    }
    GstClock *clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(retired->pipeline()), clock);
    gst_object_unref(clock);
    detachCallbacks();
    const char *sinkName = index_ == 0 ? "deck-a-audio-output" : "deck-b-audio-output";
    GstElement *audioBin = nullptr;
    g_object_get(playbin_, "audio-sink", &audioBin, nullptr);
    if (audioBin) {
        auto *sink = gst_bin_get_by_name(GST_BIN(audioBin), sinkName);
        vtrpon::disconnectProgramAudioProducer(sink);
        if (sink) gst_object_unref(sink);
        gst_object_unref(audioBin);
    }
    std::swap(playbin_, retired->playbin_);
    std::swap(bus_, retired->bus_);
    std::swap(fileBusCallbacks_, retired->fileBusCallbacks_);
    std::swap(inputAudioLevel_, retired->inputAudioLevel_);
    std::swap(itemAudioVolume_, retired->itemAudioVolume_);
    std::swap(appSink_, retired->appSink_);
    std::swap(filePreparation_, retired->filePreparation_);
    // The worker captures only the abandoned graph. It cannot call back into
    // this deck, the player, or the compositor, even after application shutdown.
    auto stopJob = AsyncPipelineStop::start(retired->pipeline(), [retired] {
        retired->pipelinesStopped_ = true;
    }, AsyncFilePreparation::retire(retired->filePreparation_));
    const bool stopStarted = !stopJob->done() || stopJob->succeeded();
    retiredFiles_.push_back(std::move(stopJob));
    sourceType_ = Type::None;
    hasVideo_ = hasAudio_ = false;
    inPointMs_ = 0;
    outPointMs_ = -1;
    playbackRate_ = 1.0;
    preparationState_ = PreparationState::Empty;
    preparationError_.clear();
    preparationDeadline_ = QDeadlineTimer(QDeadlineTimer::Forever);
    return stopStarted;
}

DeckSourceSession::ReleaseResult DeckSourceSession::clearForReplacement()
{
    ReleaseResult result;
    if (sourceType_ == Type::File) {
        result.succeeded = replaceFilePipeline();
        result.detached = result.ownershipReleased = result.succeeded;
        return result;
    }
    if (filePreparationPending()) return result;
    filePreparation_.reset();
    if (!playbin_ || gst_element_set_state(playbin_, GST_STATE_NULL) == GST_STATE_CHANGE_FAILURE)
        return result;
    result.stopConfirmed = fileStopConfirmed();
    if (programGpuCompositor_) {
        programGpuCompositor_->setDeckFrameUpdatesEnabled(index_, true);
        programGpuCompositor_->clearDeckFrame(index_);
    }
    g_object_set(playbin_, "uri", nullptr, nullptr);
    sourceType_ = Type::None;
    hasVideo_ = false;
    hasAudio_ = false;
    inPointMs_ = 0;
    outPointMs_ = -1;
    playbackRate_ = 1.0;
    preparationState_ = PreparationState::Empty;
    result.succeeded = true;
    result.detached = true;
    result.ownershipReleased = true;
    return result;
}

DeckSourceSession::ReleaseResult DeckSourceSession::standbyAfterTake()
{
    ReleaseResult result;
    bool succeeded = true;
    switch (sourceType_) {
    case Type::File:
        succeeded = replaceFilePipeline();
        result.detached = result.ownershipReleased = succeeded;
        break;
    case Type::None:
        result.detached = result.ownershipReleased = result.stopConfirmed = true;
        break;
    }
    result.succeeded = succeeded;
    if (succeeded && programGpuCompositor_) programGpuCompositor_->clearDeckFrame(index_);
    return result;
}

DeckSourceSession::ReleaseResult DeckSourceSession::clearAfterOffAir()
{
    ReleaseResult result;
    if (sourceType_ == Type::File) {
        result.succeeded = replaceFilePipeline();
        result.detached = result.ownershipReleased = result.succeeded;
        return result;
    }
    if (filePreparationPending()) return result;
    bool cleanupComplete = true;
    if (gst_element_set_state(playbin_, GST_STATE_NULL) == GST_STATE_CHANGE_FAILURE) {
        cleanupComplete = false;
        qWarning() << "OFF AIR completed, but deck rejected GST_STATE_NULL for deck" << index_;
    }
    result.stopConfirmed = fileStopConfirmed();
    result.detached = sourceType_ == Type::File || sourceType_ == Type::None;
    g_object_set(playbin_, "uri", nullptr, nullptr);
    programGpuCompositor_->clearDeckFrame(index_);
    hasVideo_ = false;
    hasAudio_ = false;
    if (cleanupComplete) {
        sourceType_ = Type::None;
        inPointMs_ = 0;
        outPointMs_ = -1;
        preparationState_ = PreparationState::Empty;
    } else {
        qWarning() << "OFF AIR retained deck ownership for cleanup retry on deck" << index_;
    }
    result.succeeded = cleanupComplete;
    result.ownershipReleased = cleanupComplete;
    return result;
}


void DeckSourceSession::refreshPreparationState()
{
    if (preparationState_ != PreparationState::Loading) {
        return;
    }
    if (sourceType_ == Type::File && preparationDeadline_.hasExpired()) {
        // VidDeck 1.23.2: only a preparation that proved the file missing
        // or unreadable marks it MEDIA OFFLINE. A plain deadline (worker
        // still busy, or no first frame) is reported as a player timeout:
        // the field case was a stuck GPU pipeline with healthy files.
        const bool provenOffline = filePreparation_ && filePreparation_->done()
            && !filePreparation_->timedOut()
            && filePreparation_->result().state == AsyncFilePreparation::State::Offline;
        mediaOffline_ = provenOffline;
        preparationState_ = PreparationState::Error;
        preparationError_ = provenOffline ? AsyncFilePreparation::offlineError()
                                          : AsyncFilePreparation::timeoutError();
        return;
    }
    if (index_ < 0) {
        preparationState_ = PreparationState::Error;
        preparationError_ = QStringLiteral("No standby player is available.");
        return;
    }

    if (sourceType_ != Type::File) {
        return;
    }
    if (fileRequest_) {
        // The playbin may have been replaced since prepareFile(); configure
        // the graph that is about to open this item.
        applyFileAspectMode();
        vtrpon::setSoftwareDecodingOnly(playbin_, softwareDecodeOnly_);
        filePreparation_ = AsyncFilePreparation::start(playbin_, *fileRequest_,
            static_cast<int>(preparationDeadline_.remainingTime()));
        fileRequest_.reset();
    }
    if (!filePreparation_) return;
    const auto state = filePreparation_->state();
    if (state == AsyncFilePreparation::State::Loading) return;
    if (state != AsyncFilePreparation::State::Ready) {
        // VidDeck 1.23.1: a GPU decoder failed while opening the clip.
        if (state == AsyncFilePreparation::State::Error && hardwareDecodeFailed()
            && retryFileInSoftware()) return;
        // VidDeck 1.23.2: a deadline is not proof of a missing file.
        const bool timedOut = state == AsyncFilePreparation::State::Offline
            && filePreparation_->timedOut();
        mediaOffline_ = state == AsyncFilePreparation::State::Offline && !timedOut;
        preparationState_ = PreparationState::Error;
        preparationError_ = timedOut ? AsyncFilePreparation::timeoutError()
            : mediaOffline_ ? AsyncFilePreparation::offlineError()
            : filePreparation_->done() ? filePreparation_->result().error
                                      : QStringLiteral("Media preparation was cancelled.");
        return;
    }
    hasVideo_ = filePreparation_->result().hasVideo;
    hasAudio_ = filePreparation_->result().hasAudio;
    if (hasVideo_ && !programGpuCompositor_->deckFrameReady(index_)) {
        if (preparationDeadline_.hasExpired()) {
            preparationState_ = PreparationState::Error;
            preparationError_ = QStringLiteral("No video frame arrived before the preparation deadline.");
        }
        return;
    }
    filePreparation_.reset();
    preparationState_ = PreparationState::Ready;
    if (softwareResume_) {
        // Continue an ON AIR clip where its GPU decoder failed.
        const SoftwareResume resume = *softwareResume_;
        softwareResume_.reset();
        if (!seek(resume.positionMs))
            qWarning() << "DECODE software retry could not seek to" << resume.positionMs << "ms";
        if (resume.playing && !setFileState(GST_STATE_PLAYING))
            qWarning() << "DECODE software retry could not resume playback";
    }
}

bool DeckSourceSession::transportTargetPlaying() const
{
    if (softwareResume_) return softwareResume_->playing;
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return false;
    GST_OBJECT_LOCK(playbin_);
    const bool playing = GST_STATE_TARGET(playbin_) == GST_STATE_PLAYING;
    GST_OBJECT_UNLOCK(playbin_);
    return playing;
}

bool DeckSourceSession::hardwareDecodeFailed() const
{
    return fileBusCallbacks_ && fileBusCallbacks_->hardwareDecodeFailed.load();
}

bool DeckSourceSession::retryFileInSoftware(qint64 resumePositionMs, bool resumePlaying)
{
    // One software retry per CUE: a clip that also fails in software reports
    // its error as before.
    if (softwareDecodeOnly_ || !lastFile_ || sourceType_ != Type::File) return false;
    const FileSource file = *lastFile_;
    qWarning().noquote() << "DECODE hardware failed, retrying in software:" << file.path;
    softwareDecodeOnly_ = true;
    if (!prepareFile(file.path, file.inPointMs, file.outPointMs, file.playbackRate,
                     file.aspectMode)) {
        qWarning().noquote() << "DECODE software retry could not reopen" << file.path;
        return false;
    }
    if (resumePositionMs >= 0) softwareResume_ = SoftwareResume{resumePositionMs, resumePlaying};
    return true;
}

DeckSourceSession::PreparationResult DeckSourceSession::refreshPreparation()
{
    refreshPreparationState();
    return {preparationState_, preparationError_};
}

bool DeckSourceSession::setFileState(GstState state)
{
    if (softwareResume_ && sourceType_ == Type::File
        && (state == GST_STATE_PLAYING || state == GST_STATE_PAUSED)) {
        // PLAY / PAUSE while the clip reopens in software: applied when ready.
        softwareResume_->playing = state == GST_STATE_PLAYING;
        return true;
    }
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return false;
    return gst_element_set_state(playbin_, state) != GST_STATE_CHANGE_FAILURE;
}

qint64 DeckSourceSession::positionMs() const
{
    if (softwareResume_) return softwareResume_->positionMs;
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return -1;
    gint64 position = 0;
    return gst_element_query_position(playbin_, GST_FORMAT_TIME, &position)
        ? position / GST_MSECOND : -1;
}
qint64 DeckSourceSession::durationMs() const
{
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return -1;
    gint64 duration = 0;
    return gst_element_query_duration(playbin_, GST_FORMAT_TIME, &duration)
        ? duration / GST_MSECOND : -1;
}

bool DeckSourceSession::seek(qint64 positionMs)
{
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return false;
    const qint64 upperBound = outPointMs_ >= 0 ? outPointMs_ : (std::max)(positionMs, inPointMs_);
    const qint64 target = std::clamp(positionMs, inPointMs_, upperBound);
    return gst_element_seek(playbin_, playbackRate_, GST_FORMAT_TIME,
        static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
        GST_SEEK_TYPE_SET, target * GST_MSECOND,
        outPointMs_ >= 0 ? GST_SEEK_TYPE_SET : GST_SEEK_TYPE_NONE,
        outPointMs_ >= 0 ? outPointMs_ * GST_MSECOND : GST_CLOCK_TIME_NONE);
}

bool DeckSourceSession::sourceIsPlaying() const
{
    if (softwareResume_) return softwareResume_->playing;
    if (sourceType_ != Type::File || !playbin_ || filePreparationActive()) return false;
    // A flushing seek re-prerolls PAUSED while the transport target stays PLAYING.
    GST_OBJECT_LOCK(playbin_);
    const bool playing = GST_STATE_TARGET(playbin_) == GST_STATE_PLAYING
        && GST_STATE_RETURN(playbin_) != GST_STATE_CHANGE_FAILURE;
    GST_OBJECT_UNLOCK(playbin_);
    return playing;
}

void DeckSourceSession::setItemVolume(double volume)
{
    GstElement *volumeElement = itemAudioVolume_;
    if (volumeElement) g_object_set(volumeElement, "volume", volume, nullptr);
}

bool DeckSourceSession::setRate(double rate)
{
    if (!playbin_ || sourceType_ != Type::File || filePreparationActive()
        || rate == 0.0) {
        return false;
    }

    // Changing speed is not a transport command. Apply the new segment
    // rate without changing the deck's current PAUSED/PLAYING state.

    gint64 position = 0;
    if (!gst_element_query_position(playbin_, GST_FORMAT_TIME,
                                    &position)) {
        return false;
    }

    if (rate > 0.0) {
        // scaletempo derives its factor from SEGMENT events. An instant
        // rate change does not send a new segment through this audio
        // branch, leaving scaletempo at 1x while the segment runs at the
        // requested rate. Always issue a flushing seek so video and the
        // time-stretched audio receive the same segment rate.
        const GstSeekFlags flags = static_cast<GstSeekFlags>(
            GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE);
        const bool succeeded = gst_element_seek(
            playbin_, rate, GST_FORMAT_TIME, flags,
            GST_SEEK_TYPE_SET, position,
            outPointMs_ >= 0 ? GST_SEEK_TYPE_SET
                                  : GST_SEEK_TYPE_NONE,
            outPointMs_ >= 0
                ? outPointMs_ * GST_MSECOND
                : GST_CLOCK_TIME_NONE);
        if (succeeded) {
            playbackRate_ = rate;
        }
        return succeeded;
    }

    const GstSeekFlags flags = static_cast<GstSeekFlags>(
        GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE);
    const bool succeeded = gst_element_seek(
        playbin_, rate, GST_FORMAT_TIME, flags,
        GST_SEEK_TYPE_SET, 0,
        GST_SEEK_TYPE_SET, position);
    if (succeeded) {
        // Reverse playback keeps the legacy seek behavior: a later
        // absolute seek resumes in the normal forward direction.
        playbackRate_ = 1.0;
    }
    return succeeded;
}
