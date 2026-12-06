#include "deck_source_session.h"
#include "async_shutdown_test_utils.h"
#include "program_gpu_compositor.h"
#include <QTimer>

#include <QApplication>
#include <QImage>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>
#include <gst/gst.h>
#include <atomic>
#include <cmath>
#include <iostream>
#include <memory>

namespace {
bool require(bool condition, const char *message)
{
    if (!condition) std::cerr << "FAIL: " << message << '\n';
    return condition;
}

void pump(int milliseconds)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < milliseconds) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
}

std::atomic_bool slowStopEntered = false;
struct SlowStopElement { GstElement parent; };
struct SlowStopElementClass { GstElementClass parent; };
G_DEFINE_TYPE(SlowStopElement, slow_stop_element, GST_TYPE_ELEMENT)
GstStateChangeReturn slowStopChangeState(GstElement *element, GstStateChange transition)
{
    if (transition == GST_STATE_CHANGE_READY_TO_NULL) {
        slowStopEntered.store(true);
        QThread::msleep(300);
    }
    return GST_ELEMENT_CLASS(slow_stop_element_parent_class)->change_state(element, transition);
}
void slow_stop_element_class_init(SlowStopElementClass *klass)
{
    GST_ELEMENT_CLASS(klass)->change_state = slowStopChangeState;
}
void slow_stop_element_init(SlowStopElement *) {}

bool testAsyncStop()
{
    auto *pipeline = gst_pipeline_new("delayed-retirement");
    auto *slow = GST_ELEMENT(g_object_new(slow_stop_element_get_type(), nullptr));
    gst_bin_add(GST_BIN(pipeline), slow);
    gst_element_set_state(pipeline, GST_STATE_READY);
    auto released = std::make_shared<std::atomic_bool>(false);
    auto cleaned = std::make_shared<std::atomic_bool>(false);
    g_object_weak_ref(G_OBJECT(pipeline), [](gpointer data, GObject *) {
        std::unique_ptr<std::shared_ptr<std::atomic_bool>> retained(
            static_cast<std::shared_ptr<std::atomic_bool> *>(data));
        (*retained)->store(true);
    }, new std::shared_ptr<std::atomic_bool>(released));
    QElapsedTimer elapsed;
    elapsed.start();
    auto job = AsyncPipelineStop::start(pipeline, [cleaned] { cleaned->store(true); });
    gst_object_unref(pipeline); // The caller can relinquish ownership immediately.
    bool ok = require(elapsed.elapsed() < 100, "slow NULL transition never blocks the requesting thread");
    int ticks = 0;
    QTimer timer;
    timer.setInterval(10);
    QObject::connect(&timer, &QTimer::timeout, [&] { ++ticks; });
    timer.start();
    pump(100);
    ok &= require(slowStopEntered.load() && !job->done() && !released->load() && ticks >= 3,
                  "event loop continues while the worker retains a stopping backend");
    pump(300);
    ok &= require(job->succeeded() && cleaned->load() && released->load(),
                  "completion is published only after confirmed stop, cleanup, and final release");
    return ok;
}

bool testPreparationTimeout()
{
    auto *pipeline = gst_pipeline_new("blocked-preparation");
    auto entered = std::make_shared<std::atomic_bool>(false);
    auto release = std::make_shared<std::atomic_bool>(false);
    auto stopped = std::make_shared<std::atomic_bool>(false);
    auto job = AsyncFilePreparation::startWithWork(pipeline,
        [entered, release](GstElement *, const auto &) {
            entered->store(true);
            while (!release->load()) QThread::msleep(2);
            AsyncFilePreparation::Result result;
            result.state = AsyncFilePreparation::State::Ready;
            return result;
        }, 40);
    int ticks = 0;
    QTimer timer;
    timer.setInterval(5);
    QObject::connect(&timer, &QTimer::timeout, [&] { ++ticks; });
    timer.start();
    pump(100);
    bool ok = require(entered->load() && !job->done() && ticks >= 3
        && job->state() == AsyncFilePreparation::State::Offline,
        "an unresponsive file becomes offline while the GUI timer continues");
    // VidDeck 1.23.2: ... but only as a timeout, not as a missing file.
    ok &= require(job->timedOut(), "an expired deadline is reported as a timeout");
    // A late success must remain offline, even before cancellation.
    release->store(true);
    pump(30);
    ok &= require(job->done() && job->state() == AsyncFilePreparation::State::Offline,
        "late preparation success cannot revive a timed-out source");
    ok &= require(job->timedOut(), "a late success is still a timeout, not a missing file");
    // A worker that proves the file missing in time is not a timeout.
    auto missing = AsyncFilePreparation::startWithWork(pipeline,
        [](GstElement *, const auto &) {
            AsyncFilePreparation::Result result;
            result.state = AsyncFilePreparation::State::Offline;
            return result;
        });
    pump(30);
    ok &= require(missing->done() && missing->state() == AsyncFilePreparation::State::Offline
        && !missing->timedOut(), "a proven missing file is offline, not a timeout");
    ok &= require(AsyncFilePreparation::timeoutError()
            == QStringLiteral("The player did not respond in time (the file itself may be fine).")
        && !AsyncFilePreparation::timeoutError().contains(QStringLiteral("offline"), Qt::CaseInsensitive),
        "the timeout wording does not claim the media is offline");
    entered->store(false); release->store(false);
    auto active = AsyncFilePreparation::startWithWork(pipeline,
        [entered, release](GstElement *, const auto &) {
            entered->store(true);
            while (!release->load()) QThread::msleep(2);
            return AsyncFilePreparation::Result{};
        });
    auto stop = AsyncPipelineStop::start(pipeline, [stopped] { stopped->store(true); },
        AsyncFilePreparation::retire(active));
    pump(30);
    ok &= require(!stop->done() && !stopped->load(),
        "retirement waits for the old file worker without stopping the GUI");
    release->store(true);
    pump(50);
    ok &= require(active->state() == AsyncFilePreparation::State::Cancelled
        && stop->succeeded() && stopped->load(),
        "cancelled preparation retires only after the worker releases the pipeline");
    gst_object_unref(pipeline);
    return ok;
}

QString createTone(const QString &directory)
{
    const auto path = directory + QStringLiteral("/deck-source-tone.wav");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    constexpr quint32 samples = 48000 * 2;
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + samples * 4);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000)
           << quint32(192000) << quint16(4) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(samples * 4);
    for (quint32 index = 0; index < samples; ++index) {
        const auto sample = static_cast<qint16>(std::sin(index * 2.0 * 3.141592653589793
                                                       * 440.0 / 48000.0) * 4096.0);
        stream << sample << sample;
    }
    return stream.status() == QDataStream::Ok ? path : QString{};
}

// File audio is sent only to the PCM bridge. There is deliberately no PROGRAM
// audio output here, so none of these tests can open a physical output device.
class Fixture {
public:
    ~Fixture() { (void)shutdown(); }

    bool initialize()
    {
        video.resize(320, 180);
        monitor.resize(320, 180);
        video.setAttribute(Qt::WA_NativeWindow);
        monitor.setAttribute(Qt::WA_NativeWindow);
        compositor = std::make_unique<ProgramGpuCompositor>(
            static_cast<std::uintptr_t>(video.winId()),
            static_cast<std::uintptr_t>(monitor.winId()),
            ProgramGpuCompositor::OutputGeometry{320, 180});
        if (!compositor->start() || !deck.initialize(0, 320, 180)) return false;
        deck.attachCompositor(compositor.get());
        clock = gst_system_clock_obtain();
        gst_pipeline_use_clock(GST_PIPELINE(deck.pipeline()), clock);
        return compositor->configureDeckInput(0, deck.pipeline(), deck.appSink());
    }

    bool shutdown()
    {
        if (stopped_) return true;
        const bool detached = awaitShutdown([&] { return !compositor || compositor->prepareShutdown(); });
        if (!detached || !awaitShutdown([&] { return !deck.retirementPending(); })) return false;
        deck.detachCallbacks();
        const bool pipelinesStopped = deck.stopPipelinesForShutdown();
        const bool compositorStopped = !compositor || compositor->stop();
        stopped_ = detached && pipelinesStopped && compositorStopped;
        if (stopped_) deck.releaseResourcesAfterConfirmedShutdown();
        if (clock) {
            gst_object_unref(clock);
            clock = nullptr;
        }
        return stopped_;
    }

    QWidget video;
    QWidget monitor;
    std::unique_ptr<ProgramGpuCompositor> compositor;
    DeckSourceSession deck;
    GstClock *clock = nullptr;

private:
    bool stopped_ = false;
};

bool reachesState(GstElement *pipeline, GstState state)
{
    GstState current = GST_STATE_VOID_PENDING;
    return gst_element_get_state(pipeline, &current, nullptr, 2 * GST_SECOND)
        != GST_STATE_CHANGE_FAILURE && current == state;
}

bool awaitReady(DeckSourceSession &deck, const char *message)
{
    QElapsedTimer elapsed;
    elapsed.start();
    DeckSourceSession::PreparationResult result;
    do {
        pump(10);
        result = deck.refreshPreparation();
    } while (result.state == DeckSourceSession::PreparationState::Loading
             && elapsed.elapsed() < 5000);
    if (result.state != DeckSourceSession::PreparationState::Ready)
        std::cerr << result.errorDetail.toStdString() << '\n';
    return require(result.state == DeckSourceSession::PreparationState::Ready, message);
}

bool awaitFileError(DeckSourceSession &deck, DeckSourceSession::PreparationResult result)
{
    QElapsedTimer elapsed;
    elapsed.start();
    QString busError;
    while (result.state != DeckSourceSession::PreparationState::Error
           && busError.isEmpty() && elapsed.elapsed() < 5000) {
        pump(10);
        // As in DualDeckPlayer, the owner consumes File pipeline errors.
        // A failed asynchronous preroll need not fail set_state immediately.
        while (GstMessage *message = gst_bus_pop(deck.bus())) {
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) {
                GError *error = nullptr;
                gst_message_parse_error(message, &error, nullptr);
                if (error) {
                    busError = QString::fromUtf8(error->message);
                    g_error_free(error);
                }
            }
            gst_message_unref(message);
        }
        result = deck.refreshPreparation();
    }
    return require((result.state == DeckSourceSession::PreparationState::Error
                        && !result.errorDetail.isEmpty()) || !busError.isEmpty(),
                   "a missing File reports an immediate or asynchronous preparation error");
}

bool fileContract(Fixture &fixture, const QString &path)
{
    auto &deck = fixture.deck;
    DualDeckPlayer::DeckSource source;
    source.type = DualDeckPlayer::DeckSource::Type::File;
    source.locator = path;
    source.inPointMs = 250;
    source.outPointMs = 1750;
    const auto preparation = deck.prepare(source, 1.0, fixture.clock);
    if (!require(preparation.state == DeckSourceSession::PreparationState::Loading,
                 "File preparation enters asynchronous preroll")
        || !awaitReady(deck, "File preroll and In/Out preparation reach Ready")) return false;
    bool ok = require(deck.sourceType() == DeckSourceSession::Type::File
                          && deck.hasAudio() && !deck.hasVideo()
                          && deck.inPointMs() == 250 && deck.outPointMs() == 1750
                          && std::abs(deck.durationMs() - 2000) <= 50,
                      "prepared File exposes audio-only metadata, duration, and the requested range");
    ok &= require(reachesState(deck.pipeline(), GST_STATE_PAUSED)
                      && std::abs(deck.positionMs() - 250) <= 100,
                  "File CUE stays paused at its In point");
    ok &= require(deck.seek(700) && reachesState(deck.pipeline(), GST_STATE_PAUSED),
                  "seek while paused preserves the paused transport state");
    ok &= require(std::abs(deck.positionMs() - 700) <= 100,
                  "paused File seek reaches the requested source position");
    ok &= require(deck.setFileState(GST_STATE_PLAYING)
                      && reachesState(deck.pipeline(), GST_STATE_PLAYING),
                  "prepared File starts playback through its owned pipeline");
    const auto positionBeforePlayback = deck.positionMs();
    // PLAYING is reached before the first clocked audio buffer is rendered.
    // Allow startup to settle before requiring 50 ms of source clock progress.
    QElapsedTimer playbackProgress;
    playbackProgress.start();
    while (deck.positionMs() < positionBeforePlayback + 50
           && playbackProgress.elapsed() < 1000) pump(10);
    const auto positionAfterPlayback = deck.positionMs();
    const bool clockAdvanced = deck.sourceIsPlaying()
        && positionBeforePlayback >= 0 && positionAfterPlayback >= positionBeforePlayback + 50;
    if (!clockAdvanced) {
        GstState actual = GST_STATE_VOID_PENDING;
        GstState pending = GST_STATE_VOID_PENDING;
        gst_element_get_state(deck.pipeline(), &actual, &pending, 0);
        std::cerr << "File clock: before=" << positionBeforePlayback
                  << " after=" << positionAfterPlayback << " waitMs=" << playbackProgress.elapsed()
                  << " state=" << gst_element_state_get_name(actual)
                  << " pending=" << gst_element_state_get_name(pending) << '\n';
    }
    ok &= require(clockAdvanced,
                  "File clock advances without any physical audio output");
    ok &= require(deck.seek(900) && reachesState(deck.pipeline(), GST_STATE_PLAYING),
                  "seek while playing retains the playing transport state");
    ok &= require(deck.setRate(1.5), "File playback-rate change remains supported");
    ok &= require(deck.setFileState(GST_STATE_PAUSED)
                      && reachesState(deck.pipeline(), GST_STATE_PAUSED),
                  "File can pause after a rate change");
    const auto standby = deck.standbyAfterTake();
    ok &= require(standby.succeeded && standby.ownershipReleased && !standby.stopConfirmed
                      && reachesState(deck.pipeline(), GST_STATE_NULL)
                      && deck.sourceType() == DeckSourceSession::Type::None,
                  "off-air File retires its old graph and leaves a fresh NULL deck");
    const auto cleared = deck.clearForReplacement();
    if (cleared.stopConfirmed) {
        GstState current = GST_STATE_VOID_PENDING;
        const auto stateResult = gst_element_get_state(deck.pipeline(), &current, nullptr, 0);
        ok &= require(stateResult != GST_STATE_CHANGE_FAILURE && current == GST_STATE_NULL,
                      "a reported File stop confirmation already corresponds to NULL");
    }
    ok &= require(cleared.succeeded && cleared.ownershipReleased
                      && reachesState(deck.pipeline(), GST_STATE_NULL)
                      && deck.sourceType() == DeckSourceSession::Type::None,
                  "replacement clear reaches NULL and releases the old File identity");

    source.inPointMs = 0;
    source.outPointMs = -1;
    deck.prepare(source, 1.0, fixture.clock);
    ok &= awaitReady(deck, "the same deck can CUE a File again after replacement clear");
    const auto offAir = deck.clearAfterOffAir();
    ok &= require(offAir.succeeded && offAir.ownershipReleased
                      && deck.sourceType() == DeckSourceSession::Type::None,
                  "explicit off-air clear releases the File source");
    source.locator = QFileInfo(path).absolutePath() + QStringLiteral("/does-not-exist.wav");
    const auto missing = deck.prepare(source, 1.0, fixture.clock);
    ok &= awaitFileError(deck, missing);
    // VidDeck 1.23.2: a really missing file keeps the MEDIA OFFLINE wording.
    const auto missingResult = deck.refreshPreparation();
    ok &= require(deck.mediaOffline()
            && missingResult.errorDetail == AsyncFilePreparation::offlineError(),
        "a missing File is MEDIA OFFLINE with the offline wording");
    return ok;
}

// VidDeck 1.23.1: software-decoded high bit depth sources with alpha (a
// 16-bit RGBA PNG here; ProRes 4444 is the same case) made videoconvert pick
// a format that aspectratiocrop advertises but its videocrop rejects, and the
// clip failed with "Internal data stream error". Fit and Fill must both work.
bool highBitDepthAlphaContract(Fixture &fixture, const QString &directory)
{
    QImage image(400, 300, QImage::Format_RGBA64); // 4:3, so Fill crops
    image.fill(QColor::fromRgba64(40000, 20000, 9000, 50000));
    const QString path = directory + QStringLiteral("/rgba16.png");
    if (!require(image.save(path, "PNG"), "16-bit RGBA PNG fixture is written")) return false;
    auto &deck = fixture.deck;
    bool ok = true;
    for (const auto mode : {DualDeckPlayer::DeckSource::AspectMode::Fit,
                            DualDeckPlayer::DeckSource::AspectMode::Fill}) {
        if (!deck.clearForReplacement().succeeded) return false;
        DualDeckPlayer::DeckSource source;
        source.type = DualDeckPlayer::DeckSource::Type::File;
        source.locator = path;
        source.aspectMode = mode;
        deck.prepare(source, 1.0, fixture.clock);
        ok &= awaitReady(deck, mode == DualDeckPlayer::DeckSource::AspectMode::Fit
                                   ? "16-bit RGBA still reaches Ready (Fit)"
                                   : "16-bit RGBA still reaches Ready (Fill crop)");
        ok &= require(deck.hasVideo() && fixture.compositor->deckFrameReady(0),
                      "16-bit RGBA still delivers a frame to the compositor");
    }
    return ok;
}

// VidDeck 1.23.1: a stand-in GPU decoder. Its factory name ("nv...") and
// class ("Hardware") make VidDeck treat it as a hardware video decoder; it
// decodes with avdec_h264 and posts a decoder error after a set number of
// frames (0: on the first one), as a failing GPU decoder does.
namespace FakeHardwareDecoder {
std::atomic_int failAfterBuffers{0};
std::atomic_int created{0};
struct Element { GstBin parent; int buffers; bool failed; };
struct ElementClass { GstBinClass parent; };
G_DEFINE_TYPE(Element, viddeck_fake_hw_dec, GST_TYPE_BIN)
GstStaticPadTemplate sinkTemplate = GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-h264, alignment=(string)au, stream-format=(string){ avc, byte-stream }"));
GstStaticPadTemplate srcTemplate = GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw"));
void viddeck_fake_hw_dec_class_init(ElementClass *klass)
{
    auto *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_add_static_pad_template(element, &sinkTemplate);
    gst_element_class_add_static_pad_template(element, &srcTemplate);
    gst_element_class_set_static_metadata(element, "Injected failing GPU decoder",
        "Codec/Decoder/Video/Hardware", "Test stand-in for a GPU decoder that fails", "VidDeck");
}
GstPadProbeReturn countBuffer(GstPad *, GstPadProbeInfo *, gpointer data)
{
    auto *self = static_cast<Element *>(data);
    if (self->failed) return GST_PAD_PROBE_DROP;
    if (self->buffers++ < failAfterBuffers.load()) return GST_PAD_PROBE_OK;
    self->failed = true;
    GST_ELEMENT_ERROR(self, STREAM, DECODE, ("Injected hardware decoder failure."), (nullptr));
    return GST_PAD_PROBE_DROP;
}
void viddeck_fake_hw_dec_init(Element *self)
{
    ++created;
    self->buffers = 0;
    self->failed = false;
    GstElement *decoder = gst_element_factory_make("avdec_h264", nullptr);
    gst_bin_add(GST_BIN(self), decoder);
    GstPad *sink = gst_element_get_static_pad(decoder, "sink");
    GstPad *src = gst_element_get_static_pad(decoder, "src");
    gst_pad_add_probe(sink, GST_PAD_PROBE_TYPE_BUFFER, countBuffer, self, nullptr);
    gst_element_add_pad(GST_ELEMENT(self), gst_ghost_pad_new_from_template("sink", sink,
        gst_static_pad_template_get(&sinkTemplate)));
    gst_element_add_pad(GST_ELEMENT(self), gst_ghost_pad_new_from_template("src", src,
        gst_static_pad_template_get(&srcTemplate)));
    gst_object_unref(sink);
    gst_object_unref(src);
}
bool registerElement()
{
    return gst_element_register(nullptr, "nvviddeckfailh264dec", GST_RANK_PRIMARY + 1000,
                                viddeck_fake_hw_dec_get_type());
}
}

bool containsFactory(GstElement *bin, const char *factoryName)
{
    bool found = false;
    GstIterator *iterator = gst_bin_iterate_recurse(GST_BIN(bin));
    GValue item = G_VALUE_INIT;
    while (!found && gst_iterator_next(iterator, &item) == GST_ITERATOR_OK) {
        auto *element = GST_ELEMENT(g_value_get_object(&item));
        GstElementFactory *factory = gst_element_get_factory(element);
        found = factory && g_strcmp0(gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)), factoryName) == 0;
        g_value_reset(&item);
    }
    g_value_unset(&item);
    gst_iterator_free(iterator);
    return found;
}

// VidDeck 1.23.1: a GPU decoder that fails while a clip is CUEd or ON AIR
// makes the clip reopen with software decoders only, once.
bool hardwareDecoderFallbackContract(Fixture &fixture, const QString &h264Path)
{
    if (!require(FakeHardwareDecoder::registerElement(), "failing GPU decoder stand-in registers"))
        return false;
    auto &deck = fixture.deck;
    DualDeckPlayer::DeckSource source;
    source.type = DualDeckPlayer::DeckSource::Type::File;
    source.locator = h264Path;

    // 1. The GPU decoder fails while the clip is being CUEd.
    FakeHardwareDecoder::failAfterBuffers = 0;
    FakeHardwareDecoder::created = 0;
    deck.prepare(source, 1.0, fixture.clock);
    bool ok = awaitReady(deck, "a CUE whose GPU decoder fails becomes Ready in software");
    ok &= require(FakeHardwareDecoder::created.load() == 1 && deck.softwareDecodeOnly()
                      && !containsFactory(deck.pipeline(), "nvviddeckfailh264dec")
                      && containsFactory(deck.pipeline(), "avdec_h264"),
                  "the retry skips every GPU decoder and uses the software decoder");
    ok &= require(!deck.retryFileInSoftware(), "a clip is retried in software only once");

    // 2. The GPU decoder fails during playback (ON AIR).
    FakeHardwareDecoder::failAfterBuffers = 45;
    FakeHardwareDecoder::created = 0;
    source.inPointMs = 0;
    deck.prepare(source, 1.0, fixture.clock);
    ok &= awaitReady(deck, "a new CUE uses the GPU decoder again");
    ok &= require(!deck.softwareDecodeOnly() && containsFactory(deck.pipeline(), "nvviddeckfailh264dec"),
                  "software decoding is limited to the clip that failed");
    ok &= require(deck.setFileState(GST_STATE_PLAYING), "the clip plays");
    QElapsedTimer elapsed;
    elapsed.start();
    bool sawError = false;
    qint64 failedAtMs = -1;
    while (!sawError && elapsed.elapsed() < 8000) {
        pump(10);
        while (GstMessage *message = gst_bus_pop(deck.bus())) {
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR && !sawError) {
                sawError = true;
                // What DualDeckPlayer does for the ON AIR deck.
                failedAtMs = deck.positionMs();
                ok &= require(deck.hardwareDecodeFailed(), "the error is attributed to the GPU decoder");
                ok &= require(deck.retryFileInSoftware(failedAtMs, deck.transportTargetPlaying()),
                              "the ON AIR clip reopens in software");
            }
            gst_message_unref(message);
            if (sawError) break;
        }
    }
    ok &= require(sawError && failedAtMs >= 500, "the injected failure happens during playback");
    ok &= require(deck.softwareResumePending() && deck.sourceIsPlaying()
                      && deck.positionMs() == failedAtMs,
                  "while reopening, the clip reports its last position and PLAYING");
    ok &= awaitReady(deck, "the software graph becomes Ready");
    ok &= require(!deck.softwareResumePending() && reachesState(deck.pipeline(), GST_STATE_PLAYING),
                  "playback resumes after the software retry");
    pump(300);
    const qint64 resumedMs = deck.positionMs();
    ok &= require(resumedMs >= failedAtMs - 100 && resumedMs <= failedAtMs + 1500,
                  "playback continues from the position where the GPU decoder failed");
    if (!ok) std::cerr << "failedAt=" << failedAtMs << " resumed=" << resumedMs << '\n';
    FakeHardwareDecoder::failAfterBuffers = 1 << 30;
    return ok;
}

bool blockedFileReplacementContract(Fixture &fixture, const QString &path)
{
    auto &deck = fixture.deck;
    if (!deck.clearForReplacement().succeeded) return false;
    struct Gate { std::atomic_bool entered{false}, release{false}; };
    auto gate = std::make_shared<Gate>();
    g_signal_connect_data(deck.pipeline(), "source-setup", G_CALLBACK(+[](GstElement *, GstElement *, gpointer data) {
        const auto &gate = *static_cast<std::shared_ptr<Gate> *>(data);
        gate->entered.store(true);
        while (!gate->release.load()) QThread::msleep(2);
    }), new std::shared_ptr<Gate>(gate), +[](gpointer data, GClosure *) {
        delete static_cast<std::shared_ptr<Gate> *>(data);
    }, GConnectFlags(0));
    DualDeckPlayer::DeckSource source;
    source.type = DualDeckPlayer::DeckSource::Type::File;
    source.locator = path;
    QElapsedTimer elapsed; elapsed.start();
    const auto prepared = deck.prepare(source, 1.0, fixture.clock);
    bool ok = require(elapsed.elapsed() < 100 && prepared.state == DeckSourceSession::PreparationState::Loading,
        "a blocked source open returns control to the GUI immediately");
    for (int i = 0; i < 200 && !gate->entered.load(); ++i) { deck.refreshPreparation(); pump(5); }
    ok &= require(gate->entered.load(), "the real playbin source-setup callback is held in its worker");
    elapsed.restart();
    const auto retired = deck.clearForReplacement();
    ok &= require(retired.succeeded && elapsed.elapsed() < 200,
        "replacing a blocked source never waits for its state lock or NULL transition");
    if (retired.succeeded) {
        const auto next = deck.prepare(source, 1.0, fixture.clock);
        ok &= require(next.state == DeckSourceSession::PreparationState::Loading,
            "replacement graph accepts another file while the old source remains blocked");
        ok &= awaitReady(deck, "replacement file reaches Ready independently of the blocked source");
    }
    gate->release.store(true);
    pump(100);
    ok &= require(deck.refreshPreparation().state == DeckSourceSession::PreparationState::Ready,
        "late completion of the retired source cannot overwrite the new standby state");
    return ok;
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    gst_init(nullptr, nullptr);
    if (!testAsyncStop() || !testPreparationTimeout()) return 1;
    QTemporaryDir directory;
    if (!require(directory.isValid(), "temporary fixture directory is available")) return 1;
    const QString tone = createTone(directory.path());
    if (!require(!tone.isEmpty(), "temporary File fixture is created")) return 1;
    Fixture fixture;
    if (!require(fixture.initialize(), "deck and native compositor initialize")) return 1;
    bool ok = fileContract(fixture, tone);
    ok &= blockedFileReplacementContract(fixture, tone);
    ok &= highBitDepthAlphaContract(fixture, directory.path());
    if (argc > 1) ok &= hardwareDecoderFallbackContract(fixture, QString::fromLocal8Bit(argv[1]));
    else std::cout << "GPU decoder fallback contract skipped: no H.264 file argument\n";
    ok &= require(fixture.shutdown(), "aggregate shutdown releases pipelines");
    std::cout << "Deck source session contract: " << (ok ? "PASS" : "FAIL") << '\n';
    return ok ? 0 : 1;
}
