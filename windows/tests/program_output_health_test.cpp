// VidDeck 1.23.2: Program output health.
//  * stall rules (program_output_health.h),
//  * the compositor frame slot never drops a sample under its mutex, and the
//    draw thread's release worker (program_frame_slot.h),
//  * with a real compositor and deck: render/frame ages and the media
//    position of the frame actually drawn (stops when the deck stops).
#include "deck_source_session.h"
#include "async_shutdown_test_utils.h"
#include "program_frame_slot.h"
#include "program_gpu_compositor.h"
#include "program_output_health.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QWidget>
#include <gst/gst.h>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <thread>

namespace {

bool require(bool condition, const char *message)
{
    std::cout << (condition ? "PASS: " : "FAIL: ") << message << '\n';
    return condition;
}

void pump(int milliseconds)
{
    QElapsedTimer elapsed;
    elapsed.start();
    do {
        QCoreApplication::processEvents();
        QThread::msleep(2);
    } while (elapsed.elapsed() < milliseconds);
}

template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs = 5000)
{
    QElapsedTimer elapsed;
    elapsed.start();
    do {
        if (predicate()) return true;
        pump(5);
    } while (elapsed.elapsed() < timeoutMs);
    return predicate();
}

// ---------------------------------------------------------------- rules
bool stallRules()
{
    using vtrpon::ProgramStall;
    using vtrpon::evaluateProgramStall;
    vtrpon::ProgramStallInputs playing;
    playing.compositorRunning = true;
    playing.renderAgeMs = 16;
    playing.onAir = true;
    playing.playing = true;
    playing.hasVideo = true;
    playing.timelineChangeAgeMs = 5000;
    playing.frameAgeMs = 40;
    playing.frameIntervalMs = 33;

    bool ok = require(evaluateProgramStall(playing) == ProgramStall::None,
                      "steady ON AIR playback is not a stall");
    auto frozen = playing;
    frozen.frameAgeMs = 1000;
    ok &= require(evaluateProgramStall(frozen) == ProgramStall::OnAirFrames,
                  "no new ON AIR frame for 1 s while playing is a stall");
    frozen.frameAgeMs = 999;
    ok &= require(evaluateProgramStall(frozen) == ProgramStall::None,
                  "999 ms without a frame is still tolerated");

    auto render = playing;
    render.renderAgeMs = 1000;
    ok &= require(evaluateProgramStall(render) == ProgramStall::Render,
                  "a compositor that rendered nothing for 1 s is a stall");
    render.onAir = false;
    render.playing = false;
    ok &= require(evaluateProgramStall(render) == ProgramStall::Render,
                  "a render stall is reported OFF AIR too (black is rendered at 60 fps)");
    render.compositorRunning = false;
    ok &= require(evaluateProgramStall(render) == ProgramStall::None,
                  "a compositor that is not running is not reported as stalled");

    auto grace = frozen;
    grace.frameAgeMs = 1200; // a new frame 300 ms after the change, then none
    grace.timelineChangeAgeMs = 1499;
    ok &= require(evaluateProgramStall(grace) == ProgramStall::None,
                  "the first 1.5 s after TAKE/seek are ignored");
    grace.timelineChangeAgeMs = 1500;
    ok &= require(evaluateProgramStall(grace) == ProgramStall::OnAirFrames,
                  "after the grace period a frozen deck is reported");

    // VidDeck 1.23.2: the last frame before the change (preroll minutes ago)
    // does not count; the first new frame gets kProgramFirstFrameMs.
    auto first = playing;
    first.frameAgeMs = 180000;
    first.timelineChangeAgeMs = 1600;
    ok &= require(evaluateProgramStall(first) == ProgramStall::None,
                  "an old preroll frame is not a stall right after the grace period");
    first.timelineChangeAgeMs = 4999;
    ok &= require(evaluateProgramStall(first) == ProgramStall::None,
                  "a slow first frame after TAKE/seek is tolerated up to 5 s");
    first.timelineChangeAgeMs = 5000;
    ok &= require(evaluateProgramStall(first) == ProgramStall::OnAirFrames,
                  "no first frame 5 s after TAKE/seek is a stall");
    first.frameAgeMs = 1000;
    first.timelineChangeAgeMs = 1700; // first frame arrived, then 1 s nothing
    ok &= require(evaluateProgramStall(first) == ProgramStall::OnAirFrames,
                  "after the first new frame the normal 1 s rule applies");

    const auto excluded = [&](auto change, const char *message) {
        auto in = playing;
        in.frameAgeMs = 60000;
        change(in);
        return require(evaluateProgramStall(in) == ProgramStall::None, message);
    };
    ok &= excluded([](auto &in) { in.playing = false; }, "paused ON AIR is not a stall");
    ok &= excluded([](auto &in) { in.onAir = false; }, "OFF AIR deck frames are not checked");
    ok &= excluded([](auto &in) { in.hasVideo = false; }, "audio-only clips have no frames to check");
    ok &= excluded([](auto &in) { in.stillImage = true; }, "still images are not checked");
    ok &= excluded([](auto &in) { in.ended = true; }, "end-hold is not a stall");
    ok &= excluded([](auto &in) { in.reopening = true; }, "a decoder retry reopening the clip is not a stall");
    ok &= excluded([](auto &in) { in.ftbCovered = true; }, "FTB-only output is not checked");
    ok &= excluded([](auto &in) { in.rate = 0.0; }, "rate 0 is not checked");
    ok &= excluded([](auto &in) { in.frameAgeMs = -1; }, "missing frame bookkeeping is not a stall");

    auto slow = playing;
    slow.frameIntervalMs = 2000; // 0.5 fps material
    slow.frameAgeMs = 3000;
    ok &= require(evaluateProgramStall(slow) == ProgramStall::None,
                  "very low frame rates get three frame intervals");
    slow.frameAgeMs = 6000;
    slow.timelineChangeAgeMs = 60000;
    ok &= require(evaluateProgramStall(slow) == ProgramStall::OnAirFrames,
                  "a low frame rate clip is still reported after three intervals");

    ok &= require(vtrpon::programRenderAliveFor(true, 0) && vtrpon::programRenderAliveFor(true, 999)
                      && !vtrpon::programRenderAliveFor(true, 1000)
                      && !vtrpon::programRenderAliveFor(true, -1)
                      && !vtrpon::programRenderAliveFor(false, 10),
                  "render alive means a frame within the last second");
    return ok;
}

// ----------------------------------------------------------- frame slot
GstSample *makeSample()
{
    GstBuffer *buffer = gst_buffer_new_allocate(nullptr, 16, nullptr);
    GstSample *sample = gst_sample_new(buffer, nullptr, nullptr, nullptr);
    gst_buffer_unref(buffer);
    return sample;
}

struct ReleaseProbe {
    vtrpon::LatestFrame *slot = nullptr;
    std::atomic_bool released{false};
    std::atomic_bool slotLockFree{false};
    std::atomic<std::thread::id> thread{};
};

void watchRelease(GstSample *sample, ReleaseProbe *probe)
{
    // The buffer is finalized when the last sample reference goes.
    gst_mini_object_weak_ref(GST_MINI_OBJECT(gst_sample_get_buffer(sample)),
        [](gpointer data, GstMiniObject *) {
            auto *p = static_cast<ReleaseProbe *>(data);
            p->slotLockFree = p->slot ? p->slot->lockIsFree() : true;
            p->thread = std::this_thread::get_id();
            p->released = true;
        }, probe);
}

bool frameSlot()
{
    bool ok = true;
    vtrpon::LatestFrame slot;
    ReleaseProbe first;
    first.slot = &slot;
    GstSample *a = makeSample();
    watchRelease(a, &first);
    slot.replace(a);
    const std::uint64_t generation = slot.generation();
    std::uint64_t seen = 99;
    GstSample *snapshot = slot.snapshot(&seen);
    ok &= require(snapshot == a && seen == generation && slot.ready(),
                  "snapshot returns the stored sample and its generation");
    gst_sample_unref(snapshot);

    slot.replace(makeSample());
    ok &= require(first.released && first.slotLockFree,
                  "replace() drops the previous sample after unlocking the slot");
    ok &= require(slot.generation() == generation,
                  "replacing a frame keeps the source generation");

    ReleaseProbe second;
    second.slot = &slot;
    GstSample *b = makeSample();
    watchRelease(b, &second);
    slot.replace(b);
    slot.clear();
    ok &= require(second.released && second.slotLockFree && !slot.ready(),
                  "clear() drops the sample after unlocking the slot");
    ok &= require(slot.generation() == generation + 1,
                  "clear() starts a new source generation");

    // take(): the caller (the compositor's release worker) drops it.
    ReleaseProbe taken;
    taken.slot = &slot;
    GstSample *t = makeSample();
    watchRelease(t, &taken);
    slot.replace(t);
    GstSample *handedOver = slot.take();
    ok &= require(handedOver == t && !taken.released && !slot.ready()
                      && slot.generation() == generation + 2,
                  "take() empties the slot and hands the sample over unreleased");
    gst_sample_unref(handedOver);
    ok &= require(taken.released.load(), "the taker releases the sample");

    // Draw-thread release worker.
    vtrpon::SampleReleaseQueue queue;
    ReleaseProbe inlineProbe;
    GstSample *c = makeSample();
    watchRelease(c, &inlineProbe);
    queue.push(c, static_cast<GstSample *>(nullptr));
    ok &= require(inlineProbe.released && inlineProbe.thread.load() == std::this_thread::get_id(),
                  "without a worker, push() releases inline (previous behaviour)");

    ok &= require(queue.start(), "release worker starts");
    ReleaseProbe workerProbe;
    GstSample *d = makeSample();
    watchRelease(d, &workerProbe);
    GstSample *extra = makeSample();
    queue.push(d, extra, static_cast<GstSample *>(nullptr));
    ok &= require(waitFor([&] { return workerProbe.released.load(); }, 2000)
                      && workerProbe.thread.load() != std::this_thread::get_id(),
                  "with a worker, the last reference is dropped on the worker thread");
    ok &= require(waitFor([&] { return queue.releasedCount() == 2 && queue.pending() == 0; }, 2000),
                  "the worker releases every queued sample");

    // Many pushes while the worker drains; stop() releases the rest.
    std::atomic_int finalized{0};
    for (int index = 0; index < 500; ++index) {
        GstSample *sample = makeSample();
        gst_mini_object_weak_ref(GST_MINI_OBJECT(gst_sample_get_buffer(sample)),
            [](gpointer data, GstMiniObject *) { ++*static_cast<std::atomic_int *>(data); },
            &finalized);
        queue.push(sample);
    }
    queue.stop();
    ok &= require(finalized.load() == 500 && queue.pending() == 0,
                  "stop() drains every queued sample");
    ReleaseProbe afterStop;
    GstSample *e = makeSample();
    watchRelease(e, &afterStop);
    queue.push(e);
    ok &= require(afterStop.released.load(), "after stop() releases are inline again");
    return ok;
}

// ------------------------------------------------- compositor + deck
bool liveProgram(const QString &videoPath)
{
    QWidget video, monitor;
    video.resize(320, 180);
    monitor.resize(320, 180);
    video.setAttribute(Qt::WA_NativeWindow);
    monitor.setAttribute(Qt::WA_NativeWindow);
    auto compositor = std::make_unique<ProgramGpuCompositor>(
        static_cast<std::uintptr_t>(video.winId()),
        static_cast<std::uintptr_t>(monitor.winId()),
        ProgramGpuCompositor::OutputGeometry{320, 180});
    DeckSourceSession deck;
    if (!require(compositor->start() && deck.initialize(0, 320, 180),
                 "compositor and deck initialize")) {
        return false;
    }
    deck.attachCompositor(compositor.get());
    GstClock *clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(deck.pipeline()), clock);
    bool ok = require(compositor->configureDeckInput(0, deck.pipeline(), deck.appSink()),
                      "deck input binds to the compositor");

    pump(200);
    auto health = compositor->health();
    ok &= require(health.running && health.renderCount > 0
                      && health.renderAgeMs >= 0 && health.renderAgeMs < 500,
                  "the compositor renders continuously while nothing is ON AIR");
    ok &= require(health.drawThreadId != 0, "the draw thread is identified for stall reports");
    ok &= require(compositor->deckPresentedPositionMs(0) == -1,
                  "no presented position before the deck is drawn");

    DualDeckPlayer::DeckSource source{DualDeckPlayer::DeckSource::Type::File, videoPath};
    source.inPointMs = 2000;
    deck.prepare(source, 1.0, clock);
    DeckSourceSession::PreparationResult result;
    waitFor([&] {
        result = deck.refreshPreparation();
        return result.state != DeckSourceSession::PreparationState::Loading;
    }, 8000);
    ok &= require(result.state == DeckSourceSession::PreparationState::Ready,
                  "a video clip is CUEd with an In point");
    ok &= require(compositor->deckPresentedPositionMs(0) == -1,
                  "a CUEd deck that is not on a Program layer has no presented position");

    compositor->setDeckLayers(0, 1.0F, -1, 0.0F);
    ok &= require(waitFor([&] { return compositor->deckPresentedPositionMs(0) >= 0; }, 2000),
                  "the deck frame is drawn on Program");
    const std::int64_t prerolled = compositor->deckPresentedPositionMs(0);
    std::cout << "presented after preroll: " << prerolled << " ms\n";
    ok &= require(prerolled >= 1900 && prerolled <= 2200,
                  "the presented position is the media time of the In-point frame");

    ok &= require(deck.setFileState(GST_STATE_PLAYING), "the deck plays");
    pump(1200);
    const std::int64_t playing = compositor->deckPresentedPositionMs(0);
    health = compositor->health();
    std::cout << "presented while playing: " << playing << " ms, frame age "
              << health.deckFrameAgeMs[0] << " ms, interval " << health.deckFrameIntervalMs[0]
              << " ms\n";
    ok &= require(playing >= prerolled + 600 && playing <= prerolled + 1600,
                  "the presented position follows playback");
    ok &= require(health.deckFrameAgeMs[0] >= 0 && health.deckFrameAgeMs[0] < 300
                      && health.deckFrameIntervalMs[0] > 0 && health.deckFrames[0] >= 10,
                  "deck frame age and interval are tracked while playing");

    ok &= require(deck.setFileState(GST_STATE_PAUSED), "the deck pauses");
    pump(300);
    const std::int64_t paused = compositor->deckPresentedPositionMs(0);
    pump(700);
    health = compositor->health();
    ok &= require(compositor->deckPresentedPositionMs(0) == paused,
                  "the presented position stops when the deck stops delivering frames");
    ok &= require(health.deckFrameAgeMs[0] >= 600,
                  "the frame age grows while no frame arrives");
    ok &= require(health.renderAgeMs >= 0 && health.renderAgeMs < 500,
                  "Program keeps rendering the held frame");

    // VidDeck 1.23.2: the video branch reaching EOS is reported (a clip
    // whose video ends before its audio is not a stall).
    ok &= require(!compositor->health().deckVideoEos[0], "no video EOS while frames flow");
    ok &= require(deck.seek(19700) && deck.setFileState(GST_STATE_PLAYING),
                  "the deck plays the last frames");
    ok &= require(waitFor([&] { return compositor->health().deckVideoEos[0]; }, 5000),
                  "the end of the video branch is reported as video EOS");
    ok &= require(deck.setFileState(GST_STATE_PAUSED) && deck.seek(1000)
                      && waitFor([&] { return !compositor->health().deckVideoEos[0]; }, 3000),
                  "a seek back (new preroll frame) clears video EOS");

    compositor->clearDeckFrame(0);
    pump(100);
    ok &= require(compositor->deckPresentedPositionMs(0) == -1,
                  "clearing the deck frame invalidates the presented position");
    compositor->setDeckLayers(-1, 0.0F, -1, 0.0F);

    // Shutdown in the same order as the production owners.
    const bool detached = awaitShutdown([&] { return compositor->prepareShutdown(); });
    deck.detachCallbacks();
    const bool pipelinesStopped = deck.stopPipelinesForShutdown();
    const bool compositorStopped = compositor->stop();
    ok &= require(detached && pipelinesStopped && compositorStopped,
                  "deck and compositor shut down (release worker drained)");
    if (detached && pipelinesStopped && compositorStopped) {
        deck.releaseResourcesAfterConfirmedShutdown();
    } else {
        (void)compositor.release(); // never free a backend with live threads
    }
    gst_object_unref(clock);
    return ok;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    gst_init(nullptr, nullptr);
    bool ok = stallRules();
    ok &= frameSlot();
    if (argc > 1) {
        ok &= liveProgram(QString::fromLocal8Bit(argv[1]));
    } else {
        std::cout << "Live Program checks skipped: no video file argument\n";
    }
    std::cout << "Program output health: " << (ok ? "PASS" : "FAIL") << '\n';
    return ok ? 0 : 1;
}
