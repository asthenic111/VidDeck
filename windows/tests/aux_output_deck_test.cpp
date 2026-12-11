// VidDeck 1.25: OUT 2 / OUT 3 deck pipeline (NDI target, so no window opens):
// preview branch, blank (black + mute), seek, frame step and end of stream.
#include "aux_output_deck.h"
#include "language_text.h"
#include "gui_stall_watchdog.h"
#include "process_exit.h"

#include <QApplication>
#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>

#include <gst/gst.h>

#include <iostream>

namespace {
int failures = 0;
void check(bool condition, const char *message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}

template <typename Predicate>
bool await(Predicate predicate, int timeoutMs = 5000) {
  QElapsedTimer timer;
  timer.start();
  do {
    QCoreApplication::processEvents();
    if (predicate()) return true;
    QThread::msleep(5);
  } while (timer.elapsed() < timeoutMs);
  return false;
}

// 3 s, 30 fps, bright moving pattern, with audio.
bool createClip(const QString &path) {
  const QString description = QStringLiteral(
      "matroskamux name=mux ! filesink name=output "
      "videotestsrc num-buffers=90 pattern=smpte ! video/x-raw,width=320,height=180,framerate=30/1 ! "
      "x264enc tune=zerolatency key-int-max=15 ! queue ! mux. "
      "audiotestsrc num-buffers=150 samplesperbuffer=960 volume=0.3 ! "
      "audio/x-raw,format=S16LE,rate=48000,channels=2 ! queue ! mux.");
  GError *error = nullptr;
  GstElement *pipeline = gst_parse_launch(description.toUtf8().constData(), &error);
  if (error || !pipeline) {
    if (error) { std::cerr << error->message << '\n'; g_error_free(error); }
    return false;
  }
  GstElement *output = gst_bin_get_by_name(GST_BIN(pipeline), "output");
  g_object_set(output, "location", path.toUtf8().constData(), nullptr);
  gst_object_unref(output);
  GstBus *bus = gst_element_get_bus(pipeline);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  GstMessage *message = gst_bus_timed_pop_filtered(bus, 20 * GST_SECOND,
      static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
  const bool ok = message && GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS;
  if (message) gst_message_unref(message);
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(bus);
  gst_object_unref(pipeline);
  return ok && QFileInfo(path).size() > 0;
}

double meanLevel(const QImage &image) {
  if (image.isNull()) return -1;
  double sum = 0;
  int count = 0;
  for (int y = 0; y < image.height(); y += 9)
    for (int x = 0; x < image.width(); x += 9) {
      const QRgb p = image.pixel(x, y);
      sum += qRed(p) + qGreen(p) + qBlue(p);
      ++count;
    }
  return count ? sum / (3.0 * count) : -1;
}
} // namespace

static int runAuxOutputDeckTest(int argc, char **argv) {
  QApplication app(argc, argv);
  gst_init(&argc, &argv);
  if (!gst_element_factory_find("ndisink")) {
    std::cout << "SKIP: ndisink not available\n";
    return 0;
  }
  QTemporaryDir dir;
  const QString clip = dir.filePath(QStringLiteral("aux.mkv"));
  if (!createClip(clip)) {
    std::cerr << "FAIL: could not create the test clip\n";
    return 1;
  }
  vtrpon::AuxOutputDeck deck(0);
  vtrpon::AuxOutputConfig config;
  config.enabled = true;
  // VidDeck 1.39.0: NDI is a destination beside the display; here the
  // display is "None", as an output that sent only NDI is moved to.
  config.target = vtrpon::AuxOutputTarget::Monitor;
  config.screenName = vtrpon::auxScreenNone();
  config.ndiName = QStringLiteral("VidDeck selftest");
  deck.applyConfig(config);
  check(deck.targetDescription() != vtrpon::uiText("settings.video_output.display_none"),
        "target is the NDI destination, not None");

  check(deck.take(clip, false, 1000), "take");
  if (!await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Paused
                          || deck.state() == vtrpon::AuxOutputDeck::State::Error; })
      || deck.state() == vtrpon::AuxOutputDeck::State::Error) {
    std::cout << "SKIP: NDI output could not start (" << deck.errorText().toStdString() << ")\n";
    return 0;
  }
  check(await([&] { return std::llabs(deck.positionMs() - 1000) < 100; }, 2000), "prerolled at the start position");
  if (std::llabs(deck.positionMs() - 1000) >= 100) std::cerr << "position=" << deck.positionMs() << std::endl;
  check(deck.durationMs() > 2800 && deck.durationMs() < 3200, "duration about 3 s");

  deck.play();
  check(await([&] { return deck.positionMs() > 1400; }), "position advances while playing");
  QImage frame;
  check(await([&] { frame = deck.previewFrame(); return !frame.isNull(); }), "preview frame arrives");
  check(frame.width() == 320 && frame.height() == 180, "preview is 320x180");
  check(meanLevel(frame) > 40, "preview shows the picture");
  // VidDeck 1.26: frames reach the (always open) output pipeline.
  check(await([&] { return deck.outputRunning(); }), "output pipeline running");
  {
    const quint64 sent = deck.framesSent();
    check(await([&] { return deck.framesSent() > sent + 10; }), "frames sent to the output while playing");
  }

  deck.setBlank(true);
  check(meanLevel(deck.previewFrame()) == 0, "blank: preview black");
  check(deck.blank(), "blank state");
  deck.setBlank(false);
  check(await([&] { return meanLevel(deck.previewFrame()) > 40; }), "unblank: picture again");

  // VidDeck 1.32.0: OUT 1's FTB and MUTE reach this output; frames keep flowing.
  deck.setFtbCoverage(1.0);
  deck.setMasterMuted(true);
  check(deck.ftbCoverage() == 1.0 && deck.masterMuted(), "FTB / MUTE state");
  {
    const quint64 sent = deck.framesSent();
    check(await([&] { return deck.framesSent() > sent + 5; }), "frames keep flowing under FTB");
  }
  deck.setFtbCoverage(0.0);
  deck.setMasterMuted(false);
  check(deck.ftbCoverage() == 0.0 && !deck.masterMuted(), "FTB / MUTE released");

  // VidDeck 1.34.3: the clip's AUDIO CH selection follows EDIT while playing.
  deck.setChannelGains(QStringLiteral("1,0"));
  check(deck.channelGains() == QStringLiteral("1,0"), "AUDIO CH selection applied");
  {
    const quint64 sent = deck.framesSent();
    check(await([&] { return deck.framesSent() > sent + 5; }), "frames keep flowing after AUDIO CH change");
  }
  deck.setChannelGains({});

  deck.pause();
  check(await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Paused; }), "pause");
  deck.seek(500);
  check(await([&] { return std::llabs(deck.positionMs() - 500) < 60; }), "seek while paused");
  const qint64 before = deck.positionMs();
  deck.stepFrames(3);
  check(await([&] { return deck.positionMs() > before + 60 && deck.positionMs() < before + 160; }),
        "three frame steps forward (about 100 ms)");

  // Blank before take keeps the new pipeline black and muted.
  deck.setBlank(true);
  check(deck.take(clip, true, 2500, {}, QStringLiteral("0,1")), "retake blank");
  check(deck.channelGains() == QStringLiteral("0,1"), "AUDIO CH selection given with the take");
  check(await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Playing
                          || deck.state() == vtrpon::AuxOutputDeck::State::Ended; }), "retake plays");
  check(deck.blank() && meanLevel(deck.previewFrame()) == 0, "blank survives a take");
  deck.setBlank(false);
  const bool ended = await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Ended; }, 6000);
  if (!ended) std::cerr << "state=" << int(deck.state()) << " position=" << deck.positionMs()
                        << " duration=" << deck.durationMs() << std::endl;
  check(ended, "end of stream");
  // Loop restart the way the row sync does it: seek, then play.
  deck.seek(0);
  deck.play();
  check(await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Playing
                          && deck.positionMs() >= 0 && deck.positionMs() < 1500; }), "restart after end");

  deck.stop();
  check(!deck.blank() && deck.previewFrame().isNull(), "stop clears");
  check(deck.outputOpen(), "output stays open after stop (sender / port kept)");

  // VidDeck 1.26: a prepared clip starts at once on TAKE.
  deck.prepare(clip, 500);
  check(await([&] { return deck.prepared(clip); }), "prepared");
  QElapsedTimer started;
  started.start();
  check(deck.take(clip, true, 500), "prepared take");
  check(deck.state() == vtrpon::AuxOutputDeck::State::Playing, "prepared take plays at once");
  qint64 movedAt = -1;
  check(await([&] {
          if (movedAt < 0 && deck.positionMs() > 510) movedAt = started.elapsed();
          return deck.positionMs() > 600;
        }, 2000), "prepared take runs");
  std::cout << "prepared take: moving after " << movedAt << " ms" << std::endl;
  std::cout << "prepared take: running after " << started.elapsed() << " ms (position "
            << deck.positionMs() << ", output latency " << deck.outputLatencyMs() << " ms)" << std::endl;
  // A cold TAKE (new pipeline) takes 800 ms or more.
  check(started.elapsed() < 500, "prepared take within 500 ms");

  // Rapid TAKEs: the output is never reopened, nothing fails.
  for (int i = 0; i < 30; ++i) {
    if (i % 3 == 0) deck.prepare(clip, 0);
    deck.take(clip, i % 2 == 0, (i * 70) % 2500);
    QCoreApplication::processEvents();
    QThread::msleep(i % 5 == 0 ? 60 : 15);
  }
  check(await([&] { return deck.state() == vtrpon::AuxOutputDeck::State::Playing
                          || deck.state() == vtrpon::AuxOutputDeck::State::Paused; }), "rapid takes settle");
  check(deck.state() != vtrpon::AuxOutputDeck::State::Error, "rapid takes: no error");
  check(deck.outputOpen(), "rapid takes: output open");

  // Seamless loop (REPEAT): 1.0 s - 2.0 s, wraps without ending.
  check(deck.take(clip, true, 1500, {1000, 2000}), "loop take");
  check(deck.looping(), "looping");
  qint64 highest = 0;
  bool wrapped = false;
  QElapsedTimer loopTimer;
  loopTimer.start();
  while (loopTimer.elapsed() < 3500) {
    QCoreApplication::processEvents();
    const qint64 p = deck.positionMs();
    if (p > highest) highest = p;
    if (highest > 1800 && p >= 1000 && p < 1400) wrapped = true;
    QThread::msleep(10);
  }
  check(wrapped, "loop wrapped back to 1.0 s");
  check(deck.state() == vtrpon::AuxOutputDeck::State::Playing, "loop still playing (no end)");
  check(highest < 2100, "loop stays inside 1.0 s - 2.0 s");
  deck.stop();

  // VidDeck 1.26: the audio device is gone (HDMI unplugged): the picture
  // runs on and the sound moves to the Windows default device.
  {
    vtrpon::AuxOutputDeck lost(1);
    vtrpon::AuxOutputConfig withAudio = config;
    withAudio.ndiName = QStringLiteral("VidDeck selftest audio");
    withAudio.audioEnabled = true;
    withAudio.audioDeviceId = QStringLiteral("{0.0.0.00000000}.{00000000-dead-beef-0000-000000000000}");
    lost.applyConfig(withAudio);
    check(lost.take(clip, true, 0), "take with a missing audio device");
    check(await([&] { return lost.outputRunning(); }), "missing audio device: output running");
    const int builds = lost.outputBuilds();
    const bool moved = await([&] { return lost.audioOnDefaultFallback() && lost.audioOpen(); }, 8000);
    check(moved, "missing audio device: sound moved to the default device");
    check(lost.outputBuilds() == builds, "missing audio device: picture output not reopened");
    check(lost.state() != vtrpon::AuxOutputDeck::State::Error, "missing audio device: no error");
    if (moved) {
      const quint64 sent = lost.framesSent();
      check(await([&] { return lost.framesSent() > sent + 10; }), "missing audio device: picture runs");
    }
    std::cout << "audio fallback: " << lost.audioOnDefaultFallback() << " state " << int(lost.state()) << std::endl;
    lost.stop();
  }
  // Following off: the sound stays silent, the picture runs.
  {
    vtrpon::AuxOutputDeck silent(1);
    silent.setFollowDefaultAudioProvider([] { return false; });
    vtrpon::AuxOutputConfig withAudio = config;
    withAudio.ndiName = QStringLiteral("VidDeck selftest silent");
    withAudio.audioEnabled = true;
    withAudio.audioDeviceId = QStringLiteral("{0.0.0.00000000}.{00000000-dead-beef-0000-000000000001}");
    silent.applyConfig(withAudio);
    check(silent.take(clip, true, 0), "take, following off");
    check(await([&] { return silent.outputRunning(); }), "following off: output running");
    const quint64 sent = silent.framesSent();
    check(await([&] { return silent.framesSent() > sent + 30; }), "following off: picture runs");
    check(!silent.audioOnDefaultFallback(), "following off: not moved to the default device");
    check(silent.state() != vtrpon::AuxOutputDeck::State::Error, "following off: no error");
    silent.stop();
  }
  {
    // VidDeck 1.30.0: display "None" plays (quad monitor) without a window.
    vtrpon::AuxOutputDeck headless(1);
    vtrpon::AuxOutputConfig none;
    none.enabled = true;
    none.target = vtrpon::AuxOutputTarget::Monitor;
    none.screenName = vtrpon::auxScreenNone();
    headless.applyConfig(none);
    check(headless.take(clip, true, 0), "None: take");
    check(await([&] { return headless.outputRunning(); }), "None: output running");
    const quint64 sent = headless.framesSent();
    check(await([&] { return headless.framesSent() > sent + 10; }), "None: picture runs");
    QImage shown;
    check(await([&] { shown = headless.previewFrame(); return !shown.isNull() && meanLevel(shown) > 40; }),
          "None: preview shows the picture");
    check(!headless.outputWindow() || !headless.outputWindow()->isVisible(), "None: no window");
    check(headless.state() != vtrpon::AuxOutputDeck::State::Error, "None: no error");
    headless.stop();
  }
  if (qEnvironmentVariableIsSet("VIDDECK_TEST_STALL")) {
    // VidDeck 1.31.0 (opt-in): the freeze recorder sees a blocked GUI thread.
    vtrpon::startGuiStallWatchdog(QDir::tempPath(), 2000);
    await([] { return false; }, 600);
    QThread::msleep(4500);  // the GUI thread does not run its event loop
    await([] { return false; }, 600);
    vtrpon::stopGuiStallWatchdog();
  }
  if (qEnvironmentVariableIsSet("VIDDECK_TEST_MONITOR_SWITCH")) {
    // VidDeck 1.31.0 (opt-in: opens fullscreen windows on the main display):
    // display "None" -> a display -> TAKE, many times, polling the preview
    // like the 4-split view. A frozen GUI thread is reported by the watchdog.
    vtrpon::startGuiStallWatchdog(QDir::tempPath(), 4000);
    const QString screen = QGuiApplication::primaryScreen()->name();
    const int rounds = qEnvironmentVariableIntValue("VIDDECK_TEST_MONITOR_SWITCH") > 1
        ? qEnvironmentVariableIntValue("VIDDECK_TEST_MONITOR_SWITCH") : 20;
    for (int round = 0; round < rounds; ++round) {
      // Outputs 2 and 3 together, as in MULTI.
      vtrpon::AuxOutputDeck out2(0), out3(1);
      vtrpon::AuxOutputDeck *decks[] = {&out2, &out3};
      vtrpon::AuxOutputConfig c;
      c.enabled = true;
      c.target = vtrpon::AuxOutputTarget::Monitor;
      c.screenName = vtrpon::auxScreenNone();
      for (auto *d : decks) { d->applyConfig(c); check(d->take(clip, true, 0), "switch: take on None"); }
      check(await([&] { bool all = true; for (auto *d : decks) { (void)d->previewFrame(); all = all && d->outputRunning(); } return all; }),
            "switch: None running");
      c.screenName = screen;
      for (auto *d : decks) d->applyConfig(c);
      await([] { return false; }, 100);
      quint64 sent[2];
      for (int i = 0; i < 2; ++i) { check(decks[i]->take(clip, true, 500), "switch: take on the display"); sent[i] = decks[i]->framesSent(); }
      const bool running = await([&] {
        bool all = true;
        for (int i = 0; i < 2; ++i) {
          (void)decks[i]->previewFrame();
          all = all && decks[i]->outputRunning() && decks[i]->framesSent() > sent[i] + 10;
        }
        return all;
      }, 8000);
      check(running, "switch: display outputs run");
      std::cout << "switch round " << round + 1 << (running ? " ok" : " FAILED") << std::endl;
      c.screenName = vtrpon::auxScreenNone();
      for (auto *d : decks) { d->applyConfig(c); d->stop(); }
      await([] { return false; }, 200);
    }
    vtrpon::stopGuiStallWatchdog();
  }
  if (failures == 0) std::cout << "aux-output-deck: all passed\n";
  return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  // VidDeck 1.36.9: the AMD OpenGL driver could crash while Windows unloads
  // it after all checks had passed (process_exit.h).
  vtrpon::endProcessWithoutDriverTeardown(runAuxOutputDeckTest(argc, argv));
}
