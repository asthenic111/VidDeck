// VidDeck 1.28.0: the Program GPU compositor in isolation (the return
// monitor checks this test held went with the return monitor).
#include "program_gpu_compositor.h"
#include "network_video.h"
#include "network_video_addon_api.h"
#include <windows.h>
#include <QLibrary>
#include <array>
#include <cmath>
#include <QTemporaryDir>
#include <QApplication>
#include <QElapsedTimer>
#include <QScreen>
#include <QThread>
#include <QWidget>
#include <gst/gst.h>
#include <functional>
#include <iostream>
namespace {
bool waitFor(const std::function<bool()> &predicate, int timeout = 5000) {
  QElapsedTimer timer;
  timer.start();
  do {
    QApplication::processEvents();
    if (predicate()) return true;
    QThread::msleep(10);
  } while (timer.elapsed() < timeout);
  return false;
}
void pump(int duration) {
  QElapsedTimer timer;
  timer.start();
  waitFor([&] { return timer.elapsed() >= duration; }, duration + 100);
}
COLORREF centerPixel(HWND window) {
  RECT r{};
  GetClientRect(window, &r);
  POINT point{r.right / 2, r.bottom / 2};
  ClientToScreen(window, &point);
  HDC dc = GetDC(nullptr);
  const auto pixel = GetPixel(dc, point.x, point.y);
  ReleaseDC(nullptr, dc);
  return pixel;
}
bool green(COLORREF value) {
  return value != CLR_INVALID && GetGValue(value) > 200 && GetRValue(value) < 40;
}
bool red(COLORREF value) {
  return value != CLR_INVALID && GetRValue(value) > 200 && GetGValue(value) < 40;
}
}

#define CHECK(condition, message) do { if (!(condition)) {   std::cerr << "FAIL: " << message << '\n'; return 1; } else std::cout << "PASS: " << message << std::endl; } while (false)

#include "fullscreen_cadence_probe.h"

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir testSettings;
  CHECK(testSettings.isValid(), "isolated settings directory");
  app.setProperty("vtrpon.settingsFile", testSettings.filePath("settings.ini"));
  if (app.arguments().contains(QStringLiteral("--measure-fullscreen-cadence")))
    return measureFullscreenCadence(app);
  gst_init(&argc, &argv);
  QWidget primary, existingMonitor;
  const QRect screen = app.primaryScreen()->availableGeometry();
  // Pixel probes read the visible desktop, so keep this test's source above
  // unrelated desktop windows during the short rendering checks.
  primary.setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  primary.setGeometry(screen.x() + 10, screen.y() + 40, 640, 360);
  primary.setWindowTitle(QStringLiteral("Program Out isolation test"));
  primary.show();
  existingMonitor.setWindowFlag(Qt::WindowStaysOnTopHint, true);
  existingMonitor.setGeometry(screen.x() + 10, screen.y() + 430, 320, 180);
  existingMonitor.show();
  const bool fourK = app.arguments().contains(QStringLiteral("--output-4k"));
  ProgramGpuCompositor compositor(primary.winId(), existingMonitor.winId(),
      fourK ? ProgramGpuCompositor::OutputGeometry{3840, 2160}
            : ProgramGpuCompositor::OutputGeometry{});
  CHECK(compositor.start(), "real Program GPU compositor starts");
  if (app.arguments().contains(QStringLiteral("--ndi-alpha-only"))) {
    vtrpon::NetworkVideoRuntime runtime;
    vtrpon::NetworkVideoSettings outputSettings{true, QStringLiteral("VTR-PON GPU alpha test")};
    outputSettings.fillEnabled = outputSettings.keyEnabled = outputSettings.alphaEnabled = true;
    vtrpon::saveNetworkVideoSettings(outputSettings);
    CHECK(waitFor([] { return vtrpon::networkVideoOutputMask() == 15; }, 10000), "all four senders ready");
    QLibrary library(vtrpon::networkVideoAddonPath());
    const auto get = reinterpret_cast<VtrPonGetNetworkVideoApi>(library.resolve("vtrpon_network_video_get_api"));
    CHECK(get, "NDI add-on loads");
    const auto *api = get(VTRPON_NETWORK_VIDEO_ABI);
    CHECK(api, "NDI ABI 2");
    char message[1024]{};
    void *context = api->create(message, sizeof(message));
    CHECK(context, "NDI Runtime available");
    struct NdiCleanup {
      const VtrPonNetworkVideoApi *api; void *context; std::array<void *, 4> receivers{};
      ~NdiCleanup() { for (auto *receiver : receivers) if (receiver) api->destroyReceiver(context, receiver); api->destroy(context); }
    } ndi{api, context};
    for (unsigned i = 0; i < 4; ++i) {
      ndi.receivers[i] = api->createReceiver(context, vtrpon::networkVideoState().outputs[i].name.toUtf8().constData(), false);
      CHECK(ndi.receivers[i], "NDI test receiver");
    }
    struct Pixel {
      int r = -1, g = -1, b = -1, a = -1; qint64 timecode = 0;
      static void receive(void *value, const VtrPonNetworkVideoFrame *frame) {
        auto &pixel = *static_cast<Pixel *>(value);
        const auto *p = frame->data + (frame->height / 2) * frame->stride + (frame->width / 2) * 4;
        pixel = {p[2], p[1], p[0], frame->hasAlpha ? p[3] : 255, frame->timecode};
      }
    };
    const auto checkPixel = [&](unsigned kind, int r, int g, int b, int a) {
      Pixel pixel;
      const auto after = vtrpon::networkVideoTimecode();
      const bool ok = waitFor([&] {
        api->receive(context, ndi.receivers[kind], false, Pixel::receive, nullptr, &pixel, 10);
        return pixel.timecode >= after && std::abs(pixel.r - r) <= 10 && std::abs(pixel.g - g) <= 10
          && std::abs(pixel.b - b) <= 10 && std::abs(pixel.a - a) <= 3;
      }, 10000);
      if (!ok) std::cerr << "NDI kind " << kind << " got RGBA " << pixel.r << ',' << pixel.g << ',' << pixel.b << ',' << pixel.a
        << " expected " << r << ',' << g << ',' << b << ',' << a << std::endl;
      return ok;
    };
    compositor.setBackgroundColor(0x00ff00);
    CHECK(checkPixel(0, 0, 255, 0, 255), "Composite includes background");
    CHECK(checkPixel(3, 0, 0, 0, 0), "empty Program remains transparent");
    struct Sources {
      std::array<GstElement *, 2> pipelines{};
      ~Sources() { for (auto *p : pipelines) if (p) { gst_element_set_state(p, GST_STATE_NULL); gst_object_unref(p); } }
    } sources;
    for (unsigned i = 0; i < 2; ++i) {
      const auto description = QStringLiteral("videotestsrc is-live=true pattern=solid-color foreground-color=%1 ! "
        "video/x-raw,format=BGRA,width=64,height=36,framerate=60/1 ! d3d11upload ! "
        "video/x-raw(memory:D3D11Memory),format=BGRA ! appsink name=alpha-input max-buffers=2 drop=true sync=true")
        .arg(i == 0 ? qulonglong(0x80ff0000u) : qulonglong(0x800000ffu));
      auto *pipeline = gst_parse_launch(description.toUtf8().constData(), nullptr);
      CHECK(pipeline, "alpha source pipeline"); sources.pipelines[i] = pipeline;
      auto *sink = gst_bin_get_by_name(GST_BIN(pipeline), "alpha-input");
      const bool configured = i == 0 ? compositor.configureDeckInput(0, pipeline, sink)
        : compositor.configureDskInput(0, pipeline, sink);
      gst_object_unref(sink);
      CHECK(configured, "alpha source uses Program GPU context");
      CHECK(gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE, "alpha source starts");
    }
    CHECK(waitFor([&] { return compositor.deckFrameReady(0) && compositor.dskFrameReady(0); }), "alpha samples decoded and uploaded");
    compositor.setDeckLayers(0, 1, -1, 0);
    CHECK(checkPixel(3, 255, 0, 0, 128), "straight alpha preserves source coverage");
    CHECK(checkPixel(0, 128, 127, 0, 255), "Composite flattens red over green once");
    CHECK(checkPixel(1, 255, 0, 0, 255), "straight Fill is unassociated color");
    CHECK(checkPixel(2, 128, 128, 128, 255), "Key is linear grayscale coverage");
    compositor.setItemFadeProgress(0.5F);
    CHECK(checkPixel(3, 255, 0, 0, 64), "item fade scales alpha");
    compositor.setDskLayers(0, 1, -1, 0);
    CHECK(checkPixel(3, 51, 0, 204, 160), "DSK alpha-over follows item group fade");
    compositor.setFtbCoverage(0.5F);
    CHECK(checkPixel(3, 51, 0, 204, 80), "FTB scales composed color and alpha together");
    compositor.setFtbCoverage(1);
    CHECK(checkPixel(3, 0, 0, 0, 0), "FTB clears transparent outputs");
    CHECK(checkPixel(0, 0, 255, 0, 255), "FTB preserves Composite selected background");
    compositor.setFtbCoverage(0); compositor.setDeckLayers(-1, 0, -1, 0);
    CHECK(checkPixel(3, 0, 0, 255, 128), "OFF AIR base does not erase remaining DSK");
    compositor.setDskLayers(-1, 0, -1, 0);
    CHECK(checkPixel(3, 0, 0, 0, 0), "cleared layers remain transparent");
    runtime.requestShutdown();
    CHECK(waitFor([&] { return runtime.shutdownComplete(); }), "all NDI workers stop");
    CHECK(waitFor([&] { return compositor.prepareShutdown(); }), "GPU callbacks drained");
    CHECK(compositor.stop(), "GPU stops");
    std::cout << "NDI GPU alpha: composition, Fill/Key, fades, DSK and FTB passed" << std::endl;
    return 0;
  }
  const WId originalHandle = primary.winId();
  std::string error;
  const auto continuous = [&] (const char *label) {
    const auto start = compositor.presentedFrameCount();
    pump(1100);
    const auto delta = compositor.presentedFrameCount() - start;
    std::cout << label << " fullscreen presents=" << delta << std::endl;
    return delta >= 30 && primary.winId() == originalHandle &&
           compositor.isAvailable() && !compositor.takeRuntimeError(error);
  };
  CHECK(continuous("baseline"), "baseline Program presentation continues");
  compositor.setBackgroundColor(0x00ff00);
  CHECK(waitFor([&] { return green(centerPixel(reinterpret_cast<HWND>(primary.winId()))); }),
        "actual Program window displays the green composition");
  CHECK(waitFor([&] { return green(centerPixel(reinterpret_cast<HWND>(existingMonitor.winId()))); }),
        "ON AIR monitor displays the same composition after conversion");
  const auto staysGreen = [&] {
    const auto firstFrame = compositor.presentedFrameCount();
    return waitFor([&] {
      return compositor.presentedFrameCount() >= firstFrame + 4 &&
             green(centerPixel(reinterpret_cast<HWND>(primary.winId())));
    });
  };
  compositor.setFtbCoverage(0.5F);
  CHECK(staysGreen(), "partial FTB preserves the selected background color");
  compositor.setFtbCoverage(1.0F);
  CHECK(staysGreen(), "full FTB ends at the selected background color");
  compositor.setFtbCoverage(0.0F);
  compositor.setItemFadeProgress(0.5F);
  CHECK(staysGreen(), "partial item fade preserves the selected background color");
  compositor.setItemFadeProgress(0.0F);
  CHECK(staysGreen(), "item fade-out ends at the selected background color");
  compositor.setItemFadeProgress(1.0F);
  primary.hide();
  const auto hiddenRenderStart = compositor.renderedFrameCount();
  compositor.setBackgroundColor(0xff0000);
  pump(1100);
  CHECK(compositor.renderedFrameCount() - hiddenRenderStart >= 45 &&
            compositor.isAvailable() && !compositor.takeRuntimeError(error),
        "hidden fullscreen does not block the compositor");
  primary.show();
  CHECK(waitFor([&] { return red(centerPixel(reinterpret_cast<HWND>(primary.winId()))); }),
        "restored fullscreen displays the latest composition");
  CHECK(continuous("fullscreen restored"), "fullscreen cadence recovers after hiding");
  compositor.setBackgroundColor(0x00ff00);
  CHECK(waitFor([&] { return green(centerPixel(reinterpret_cast<HWND>(primary.winId()))); }),
        "restored fullscreen accepts subsequent compositions");
  CHECK(waitFor([&] { return compositor.prepareShutdown(); }), "Program callbacks finish before output stop");
  CHECK(compositor.stop(), "Program shuts down normally");
  return 0;
}
