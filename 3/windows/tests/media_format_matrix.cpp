// Manual robustness check for media formats (not part of ctest).
//
//   media-format-matrix <folder> [--software] [--seconds N] [--switch]
//
// Plays every file of <folder> through the same video path as an ON AIR
// deck (playbin with the interlaced decoder guard and its deinterlacer,
// videoconvert, D3D11 upload and scaling to 1920x1080 RGBA, appsink at
// real time) and reports, per file: the decoder used, frames delivered
// against the expected count, errors and decoder warnings, and process CPU
// time. --switch reuses one playbin for all files (like a deck taking
// item after item) instead of a new pipeline per file.

#include "audio_channel_map.h"
#include "gpu_configuration.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QStringList>
#include <QUrl>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace {
struct Probe {
  std::atomic<int> frames{0};
  std::mutex mutex;
  QStringList decoders;
  QStringList deinterlacers;
  QString outputCaps;
  std::atomic<qint64> audioSamples{0};
  std::atomic<int> audioGaps{0};
  std::atomic<int> audioChannelsIn{0};
  GstClockTime audioNext = GST_CLOCK_TIME_NONE;
  int warnings = 0;
  QString firstWarning;
};

Probe *g_probe = nullptr;

void elementAdded(GstBin *, GstBin *, GstElement *element, gpointer) {
  GstElementFactory *factory = gst_element_get_factory(element);
  if (!factory || !g_probe) return;
  const QString name = QString::fromUtf8(gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)));
  std::lock_guard lock(g_probe->mutex);
  if (gst_element_factory_list_is_type(factory, GST_ELEMENT_FACTORY_TYPE_DECODER |
                                                    GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO))
    g_probe->decoders << name;
  if (name == QLatin1StringView("deinterlace")) g_probe->deinterlacers << name;
}

GstFlowReturn newSample(GstAppSink *sink, gpointer) {
  GstSample *sample = gst_app_sink_pull_sample(sink);
  if (sample) {
    if (g_probe && g_probe->outputCaps.isEmpty()) {
      if (GstCaps *caps = gst_sample_get_caps(sample)) {
        gchar *text = gst_caps_to_string(caps);
        std::lock_guard lock(g_probe->mutex);
        g_probe->outputCaps = QString::fromUtf8(text).left(120);
        g_free(text);
      }
    }
    gst_sample_unref(sample);
  }
  if (g_probe) ++g_probe->frames;
  return GST_FLOW_OK;
}

void logHandler(GstDebugCategory *category, GstDebugLevel level, const gchar *, const gchar *,
                gint, GObject *, GstDebugMessage *message, gpointer) {
  if (level > GST_LEVEL_WARNING || !g_probe) return;
  const QString text = QString::fromUtf8(gst_debug_message_get(message));
  const QString cat = QString::fromUtf8(gst_debug_category_get_name(category));
  if (cat.contains(QLatin1StringView("xmp")) || text.contains(QLatin1StringView("videobalance")) ||
      text.contains(QLatin1StringView("clock skew")) || cat == QLatin1StringView("d3d11device"))
    return;
  std::lock_guard lock(g_probe->mutex);
  ++g_probe->warnings;
  if (g_probe->firstWarning.isEmpty()) g_probe->firstWarning = cat + QStringLiteral(": ") + text.left(110);
}

// Audio at the end of the deck chain: count samples and timestamp gaps.
GstFlowReturn newAudio(GstAppSink *sink, gpointer) {
  GstSample *sample = gst_app_sink_pull_sample(sink);
  if (!sample) return GST_FLOW_OK;
  if (g_probe) {
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    const gsize bytes = gst_buffer_get_size(buffer);
    const qint64 samples = qint64(bytes / (16 * sizeof(float)));
    g_probe->audioSamples += samples;
    const GstClockTime pts = GST_BUFFER_PTS(buffer);
    if (GST_CLOCK_TIME_IS_VALID(g_probe->audioNext) && GST_CLOCK_TIME_IS_VALID(pts)) {
      const GstClockTimeDiff diff = GstClockTimeDiff(pts) - GstClockTimeDiff(g_probe->audioNext);
      if (diff > 5 * GST_MSECOND || diff < -5 * GST_MSECOND) ++g_probe->audioGaps;
    }
    if (GST_CLOCK_TIME_IS_VALID(pts))
      g_probe->audioNext = pts + gst_util_uint64_scale(samples, GST_SECOND, 48000);
  }
  gst_sample_unref(sample);
  return GST_FLOW_OK;
}

GstPadProbeReturn audioInputCaps(GstPad *, GstPadProbeInfo *info, gpointer) {
  GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
  if (g_probe && GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
    GstCaps *caps = nullptr;
    gst_event_parse_caps(event, &caps);
    gint channels = 0;
    if (caps && gst_structure_get_int(gst_caps_get_structure(caps, 0), "channels", &channels))
      g_probe->audioChannelsIn = channels;
  }
  return GST_PAD_PROBE_OK;
}

double processCpuSeconds() {
  FILETIME c, e, k, u;
  GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
  const auto toSec = [](FILETIME t) {
    return double((quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7;
  };
  return toSec(k) + toSec(u);
}

GstElement *makePlaybin(GstElement **appsink) {
  GstElement *playbin = gst_element_factory_make("playbin", nullptr);
  vtrpon::guardInterlacedDecoding(playbin);
  GError *error = nullptr;
  GstElement *video = gst_parse_bin_from_description(
      "queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 ! videoconvert ! "
      "aspectratiocrop aspect-ratio=0/1 ! d3d11upload ! video/x-raw(memory:D3D11Memory) ! "
      "d3d11convert add-borders=true border-color=0 ! "
      "video/x-raw(memory:D3D11Memory),format=RGBA,width=1920,height=1080,pixel-aspect-ratio=1/1 ! "
      "appsink name=out max-buffers=2 drop=true sync=true qos=false enable-last-sample=false",
      TRUE, &error);
  if (error) {
    std::fprintf(stderr, "video bin: %s\n", error->message);
    g_error_free(error);
    return nullptr;
  }
  *appsink = gst_bin_get_by_name(GST_BIN(video), "out");
  GstAppSinkCallbacks callbacks{};
  callbacks.new_sample = newSample;
  gst_app_sink_set_callbacks(GST_APP_SINK(*appsink), &callbacks, nullptr, nullptr);
  // The deck's audio chain (deck_source_session.cpp), appsink at the end.
  GstElement *audio = gst_parse_bin_from_description(
      "identity name=ain ! audioconvert ! audioresample ! "
      "audio/x-raw,format=F32LE,rate=48000,layout=interleaved ! "
      "vtrponchannelmap pad-mode=true out-channels=16 ! scaletempo ! "
      "level post-messages=true interval=5000000 ! volume ! "
      "appsink name=aout sync=true qos=false max-buffers=8 enable-last-sample=false",
      TRUE, &error);
  if (error) {
    std::fprintf(stderr, "audio bin: %s\n", error->message);
    g_clear_error(&error);
  }
  if (GstElement *aout = gst_bin_get_by_name(GST_BIN(audio), "aout")) {
    GstAppSinkCallbacks audioCallbacks{};
    audioCallbacks.new_sample = newAudio;
    gst_app_sink_set_callbacks(GST_APP_SINK(aout), &audioCallbacks, nullptr, nullptr);
    gst_object_unref(aout);
  }
  if (GstElement *ain = gst_bin_get_by_name(GST_BIN(audio), "ain")) {
    GstPad *pad = gst_element_get_static_pad(ain, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, audioInputCaps, nullptr, nullptr);
    gst_object_unref(pad);
    gst_object_unref(ain);
  }
  g_object_set(playbin, "video-sink", video, "audio-sink", audio, nullptr);
  g_signal_connect(playbin, "deep-element-added", G_CALLBACK(elementAdded), nullptr);
  return playbin;
}
} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  gst_init(&argc, &argv);
  vtrpon::registerAudioChannelMap();
  const QStringList args = app.arguments();
  if (args.size() < 2) {
    std::fprintf(stderr, "usage: media-format-matrix <folder> [--software] [--seconds N] [--switch]\n");
    return 2;
  }
  const bool software = args.contains(QStringLiteral("--software"));
  const bool reuse = args.contains(QStringLiteral("--switch"));
  int seconds = 6;
  if (const int i = args.indexOf(QStringLiteral("--seconds")); i > 0 && i + 1 < args.size())
    seconds = args.at(i + 1).toInt();
  const auto adapters = vtrpon::availableGpuAdapters();
  // Like the app: the adapter GStreamer's D3D11 elements use by default
  // (the display adapter), else the first one.
  qint64 luid = adapters.isEmpty() ? 0 : adapters.first().luid;
  QString gpuName = adapters.isEmpty() ? QStringLiteral("none") : adapters.first().name;
  if (GstElement *probe = gst_element_factory_make("d3d11h264dec", nullptr)) {
    gint64 defaultLuid = 0;
    g_object_get(probe, "adapter-luid", &defaultLuid, nullptr);
    gst_object_unref(probe);
    for (const auto &adapter : adapters)
      if (adapter.luid == defaultLuid) {
        luid = adapter.luid;
        gpuName = adapter.name;
      }
    std::printf("adapters=%d d3d11 default luid=%lld\n", int(adapters.size()),
                static_cast<long long>(defaultLuid));
  }
  std::printf("GPU %s  decoding=%s  mode=%s\n", qPrintable(gpuName),
              software ? "software" : "gpu", reuse ? "one playbin" : "new playbin per file");
  {
    // configureVideoDecoders logs every rank; keep the report readable.
    QtMessageHandler previous = qInstallMessageHandler([](QtMsgType, const QMessageLogContext &,
                                                          const QString &) {});
    vtrpon::configureVideoDecoders(luid, software);
    qInstallMessageHandler(previous);
  }
  if (qEnvironmentVariableIsEmpty("GST_DEBUG")) {
    gst_debug_remove_log_function(gst_debug_log_default);
    gst_debug_add_log_function(logHandler, nullptr, nullptr);
    gst_debug_set_default_threshold(GST_LEVEL_WARNING);
  }
  if (GstPluginFeature *d3d = gst_registry_lookup_feature(gst_registry_get(), "d3d11h264dec")) {
    std::printf("d3d11h264dec rank=%u\n", gst_plugin_feature_get_rank(d3d));
    gst_object_unref(d3d);
  }

  const QFileInfoList files = QDir(args.at(1)).entryInfoList(QDir::Files, QDir::Name);
  GstElement *shared = nullptr;
  GstElement *sharedSink = nullptr;
  int failures = 0;
  for (const QFileInfo &file : files) {
    Probe probe;
    g_probe = &probe;
    GstElement *sink = nullptr;
    GstElement *playbin = nullptr;
    if (reuse) {
      if (!shared) shared = makePlaybin(&sharedSink);
      playbin = shared;
      gst_element_set_state(playbin, GST_STATE_READY);
    } else {
      playbin = makePlaybin(&sink);
    }
    const QByteArray uri = QUrl::fromLocalFile(file.absoluteFilePath()).toEncoded();
    g_object_set(playbin, "uri", uri.constData(), nullptr);
    const double cpuStart = processCpuSeconds();
    QElapsedTimer clock;
    clock.start();
    gst_element_set_state(playbin, GST_STATE_PLAYING);
    GstBus *bus = gst_element_get_bus(playbin);
    QString error;
    bool eos = false;
    while (clock.elapsed() < seconds * 1000 && error.isEmpty() && !eos) {
      GstMessage *msg = gst_bus_timed_pop_filtered(
          bus, 100 * GST_MSECOND, GstMessageType(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
      if (!msg) continue;
      if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
        GError *e = nullptr;
        gst_message_parse_error(msg, &e, nullptr);
        error = QString::fromUtf8(e ? e->message : "error");
        g_clear_error(&e);
      } else {
        eos = true;
      }
      gst_message_unref(msg);
    }
    const double wall = clock.elapsed() / 1000.0;
    const double cpu = processCpuSeconds() - cpuStart;
    gint64 position = 0;
    gst_element_query_position(playbin, GST_FORMAT_TIME, &position);
    gst_object_unref(bus);
    if (!reuse) {
      gst_element_set_state(playbin, GST_STATE_NULL);
      if (sink) gst_object_unref(sink);
      gst_object_unref(playbin);
    }
    // Expected output frames: the stream's frame rate (or field rate after
    // deinterlacing) over the played time is not known here, so report fps.
    const double fps = probe.frames / wall;
    std::lock_guard lock(probe.mutex);
    const bool bad = !error.isEmpty() || probe.frames == 0;
    failures += bad ? 1 : 0;
    // Audio: seconds delivered against the playback position.
    const double audioSeconds = probe.audioSamples / 48000.0;
    const QString audio = probe.audioChannelsIn == 0 ? QStringLiteral("none")
        : QStringLiteral("%1ch %2s gaps=%3").arg(probe.audioChannelsIn.load())
              .arg(audioSeconds, 0, 'f', 1).arg(probe.audioGaps.load());
    std::printf("%-30s %s fps=%5.1f cpu=%4.0f%% pos=%.1fs dec=%s audio=%s warn=%d %s%s\n",
                qPrintable(file.fileName()), bad ? "FAIL" : "ok  ", fps, 100.0 * cpu / wall,
                position / 1e9, qPrintable(probe.decoders.join(QLatin1Char('+'))),
                qPrintable(audio), probe.warnings,
                qPrintable(error.isEmpty() ? QString() : QStringLiteral("ERROR ") + error),
                qPrintable(probe.firstWarning.isEmpty() ? QString()
                                                        : QStringLiteral(" | ") + probe.firstWarning));
    std::fflush(stdout);
    g_probe = nullptr;
  }
  if (shared) {
    gst_element_set_state(shared, GST_STATE_NULL);
    if (sharedSink) gst_object_unref(sharedSink);
    gst_object_unref(shared);
  }
  std::printf("%d file(s), %d failure(s)\n", int(files.size()), failures);
  return failures == 0 ? 0 : 1;
}
