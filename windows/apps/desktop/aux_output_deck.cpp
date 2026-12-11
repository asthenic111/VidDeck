#include "aux_output_deck.h"
#include "audio_drift_follow.h"
#include "audio_idle_silence.h"
#include "gpu_configuration.h"
#include "audio_channel_map.h"
#include "audio_routing_settings.h"

#include "language_text.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <QDebug>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>
#include <gst/video/videooverlay.h>

#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace vtrpon {

namespace {
// Headroom between a frame leaving the source and the sink showing it (GL
// upload, keystone, UYVY download). Constant, so it is taken off the
// reported position.
constexpr GstClockTime kOutputHeadroom = 40 * GST_MSECOND;

GstClock *systemClock() {
  static GstClock *clock = gst_system_clock_obtain();
  return clock;
}
} // namespace

// Shared with the streaming threads of the sources: where their frames go.
struct AuxOutputLink {
  std::mutex mutex;
  GstElement *pipeline = nullptr; // output pipeline (ref)
  GstElement *videoSrc = nullptr; // appsrc (ref)
  GstElement *audioSrc = nullptr; // appsrc (ref), null = no audio output
  // VidDeck 1.26: WASAPI audio runs in its own pipeline (null: in the
  // output pipeline) so it can be reopened alone.
  GstElement *audioPipeline = nullptr;
  GstCaps *videoCaps = nullptr;
  GstCaps *audioCaps = nullptr;
  GstBuffer *lastVideo = nullptr; // repeated for uniform changes / keep-alive
  GstClockTime lastVideoTs = GST_CLOCK_TIME_NONE;
  GstClockTime lastAudioEnd = GST_CLOCK_TIME_NONE;
  std::atomic<qint64> lastPushMs{0}; // system clock, ms
  std::atomic<bool> black{true};     // the shader paints black
  std::atomic<quint64> framesSent{0};

  ~AuxOutputLink() { detach(); clearLast(); }

  void clearLast() {
    if (lastVideo) gst_buffer_unref(lastVideo);
    lastVideo = nullptr;
    if (videoCaps) gst_caps_unref(videoCaps);
    videoCaps = nullptr;
  }
  void detachAudio() {
    if (audioSrc) gst_object_unref(audioSrc);
    if (audioPipeline) gst_object_unref(audioPipeline);
    if (audioCaps) gst_caps_unref(audioCaps);
    audioSrc = audioPipeline = nullptr;
    audioCaps = nullptr;
    lastAudioEnd = GST_CLOCK_TIME_NONE;
  }
  void detach() {
    detachAudio();
    if (videoSrc) gst_object_unref(videoSrc);
    if (pipeline) gst_object_unref(pipeline);
    videoSrc = pipeline = nullptr;
    lastVideoTs = GST_CLOCK_TIME_NONE;
  }

  // The output has its base time: PLAYING, or going there (a live
  // pipeline's sinks only reach PLAYING with their first buffer).
  // VidDeck 1.32.1: only once the base time is set (PAUSED -> PLAYING has
  // begun). Since 1.31.1 the output starts on a worker; while it was still
  // going NULL -> READY -> PAUSED (pending PLAYING, base time 0) frames got
  // timestamps of the whole clock time, hours ahead: the window stayed on
  // its first frame while the deck played.
  static bool running(GstElement *element) {
    if (!element || GST_STATE_TARGET(element) != GST_STATE_PLAYING) return false;
    const bool playing = GST_STATE(element) == GST_STATE_PLAYING
        || (GST_STATE(element) == GST_STATE_PAUSED && GST_STATE_NEXT(element) == GST_STATE_PLAYING);
    return playing && gst_element_get_base_time(element) != 0;
  }
  bool started() const { return running(pipeline); }
  // Running time of the output now; NONE while it is not running.
  GstClockTime outputNow() const {
    if (!started()) return GST_CLOCK_TIME_NONE;
    const GstClockTime base = gst_element_get_base_time(pipeline);
    const GstClockTime now = gst_clock_get_time(systemClock());
    return now > base ? now - base : 0;
  }

  // Caller holds mutex. sample == null: repeat the last frame.
  void pushVideoLocked(GstSample *sample) {
    if (sample) {
      GstBuffer *buffer = gst_sample_get_buffer(sample);
      GstCaps *caps = gst_sample_get_caps(sample);
      if (!buffer || !caps) return;
      if (lastVideo) gst_buffer_unref(lastVideo);
      lastVideo = gst_buffer_ref(buffer);
      if (!videoCaps || !gst_caps_is_equal(videoCaps, caps)) {
        if (videoCaps) gst_caps_unref(videoCaps);
        videoCaps = gst_caps_ref(caps);
        if (videoSrc) gst_app_src_set_caps(GST_APP_SRC(videoSrc), videoCaps);
      }
    }
    if (!videoSrc || !lastVideo) return;
    const GstClockTime now = outputNow();
    if (!GST_CLOCK_TIME_IS_VALID(now)) return;
    GstClockTime ts = now;
    if (GST_CLOCK_TIME_IS_VALID(lastVideoTs) && ts <= lastVideoTs) ts = lastVideoTs + GST_MSECOND;
    lastVideoTs = ts;
    GstBuffer *out = gst_buffer_copy(lastVideo); // shares the memory
    GST_BUFFER_PTS(out) = ts;
    GST_BUFFER_DTS(out) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DURATION(out) = GST_CLOCK_TIME_NONE; // held until the next one
    lastPushMs.store(qint64(gst_clock_get_time(systemClock()) / GST_MSECOND));
    if (gst_app_src_push_buffer(GST_APP_SRC(videoSrc), out) == GST_FLOW_OK) framesSent.fetch_add(1);
  }
  void pushVideo(GstSample *sample) {
    std::lock_guard lock(mutex);
    pushVideoLocked(sample);
  }
  // Caller re-sets caps when the output was rebuilt.
  void reattachCapsLocked() {
    if (videoSrc && videoCaps) gst_app_src_set_caps(GST_APP_SRC(videoSrc), videoCaps);
  }

  // Audio keeps the source's clock times (exact, contiguous).
  void pushAudio(GstSample *sample, GstClockTime absolute) {
    std::lock_guard lock(mutex);
    // The pipeline the audio sink is in (its own base time; both run on
    // the system clock, so the absolute times stay exact).
    GstElement *owner = audioPipeline ? audioPipeline : pipeline;
    if (!audioSrc || !owner || !GST_CLOCK_TIME_IS_VALID(absolute)) return;
    if (!running(owner)) return;
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    GstCaps *caps = gst_sample_get_caps(sample);
    if (!buffer || !caps) return;
    const GstClockTime base = gst_element_get_base_time(owner);
    if (absolute < base) return;
    GstClockTime ts = absolute - base;
    const GstClockTime clockNow = gst_clock_get_time(systemClock());
    const GstClockTime now = clockNow > base ? clockNow - base : 0;
    if (GST_CLOCK_TIME_IS_VALID(now) && ts + 20 * GST_MSECOND < now) ts = now; // very late: no pile-up
    if (!audioCaps || !gst_caps_is_equal(audioCaps, caps)) {
      if (audioCaps) gst_caps_unref(audioCaps);
      audioCaps = gst_caps_ref(caps);
      gst_app_src_set_caps(GST_APP_SRC(audioSrc), audioCaps);
    }
    GstBuffer *out = gst_buffer_copy(buffer);
    GST_BUFFER_PTS(out) = ts;
    GST_BUFFER_DTS(out) = GST_CLOCK_TIME_NONE;
    if (GST_CLOCK_TIME_IS_VALID(lastAudioEnd) && ts > lastAudioEnd + 10 * GST_MSECOND)
      GST_BUFFER_FLAG_SET(out, GST_BUFFER_FLAG_DISCONT);
    lastAudioEnd = ts + (GST_BUFFER_DURATION_IS_VALID(buffer) ? GST_BUFFER_DURATION(buffer) : 0);
    gst_app_src_push_buffer(GST_APP_SRC(audioSrc), out);
  }
};

// One decoding pipeline (playbin -> appsinks).
struct AuxSource {
  GstElement *pipeline = nullptr;
  GstElement *previewSink = nullptr;
  QString path;
  qint64 startMs = 0;
  AuxOutputDeck::Loop loop;
  QString channelGains; // VidDeck 1.34.3: AUDIO CH selection of the clip
  bool prerolled = false;
  bool playAfterPreroll = false;
  bool playing = false;
  bool ended = false;
  bool failed = false;
  QString error;
  std::atomic<bool> active{false};
  // The first preroll frame (at 0) is not shown when a start seek follows.
  std::atomic<bool> initialSeekPending{false};
  std::shared_ptr<AuxOutputLink> link;
  std::mutex mutex;
  GstSample *prerollSample = nullptr; // latest preroll frame (shown at activation)

  ~AuxSource() {
    if (prerollSample) gst_sample_unref(prerollSample);
    if (previewSink) gst_object_unref(previewSink);
  }

  static GstFlowReturn onVideoSample(GstAppSink *sink, gpointer data) {
    auto *self = static_cast<AuxSource *>(data);
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_OK;
    if (self->active.load()) self->link->pushVideo(sample);
    gst_sample_unref(sample);
    return GST_FLOW_OK;
  }
  static GstFlowReturn onVideoPreroll(GstAppSink *sink, gpointer data) {
    auto *self = static_cast<AuxSource *>(data);
    GstSample *sample = gst_app_sink_pull_preroll(sink);
    if (!sample) return GST_FLOW_OK;
    {
      std::lock_guard lock(self->mutex);
      if (self->prerollSample) gst_sample_unref(self->prerollSample);
      self->prerollSample = gst_sample_ref(sample);
    }
    // Paused seek / frame step: the output shows the new frame.
    if (self->active.load() && !self->initialSeekPending.load()) self->link->pushVideo(sample);
    gst_sample_unref(sample);
    return GST_FLOW_OK;
  }
  static GstFlowReturn onAudioSample(GstAppSink *sink, gpointer data) {
    auto *self = static_cast<AuxSource *>(data);
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_OK;
    if (self->active.load()) {
      GstClockTime absolute = GST_CLOCK_TIME_NONE;
      GstBuffer *buffer = gst_sample_get_buffer(sample);
      const GstSegment *segment = gst_sample_get_segment(sample);
      if (buffer && segment && GST_BUFFER_PTS_IS_VALID(buffer)) {
        const guint64 running = gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
        if (GST_CLOCK_TIME_IS_VALID(running)) absolute = gst_element_get_base_time(self->pipeline) + running;
      }
      self->link->pushAudio(sample, absolute);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
  }
  static GstFlowReturn onAudioPreroll(GstAppSink *sink, gpointer) {
    if (GstSample *sample = gst_app_sink_pull_preroll(sink)) gst_sample_unref(sample);
    return GST_FLOW_OK;
  }
};

AuxOutputDeck::AuxOutputDeck(int index, QObject *parent)
    : QObject(parent), index_(index), link_(std::make_shared<AuxOutputLink>()) {
  busTimer_ = new QTimer(this);
  busTimer_->setInterval(30);
  connect(busTimer_, &QTimer::timeout, this, [this] { pollBus(); });
  keepAliveTimer_ = new QTimer(this);
  keepAliveTimer_->setInterval(15);
  keepAliveTimer_->setTimerType(Qt::PreciseTimer);
  connect(keepAliveTimer_, &QTimer::timeout, this, [this] { keepAlive(); });
  audioReturnTimer_ = new QTimer(this);
  audioReturnTimer_->setInterval(3000);
  connect(audioReturnTimer_, &QTimer::timeout, this, [this] { checkAudioDeviceBack(); });
}

AuxOutputDeck::~AuxOutputDeck() {
  retire(standby_);
  retire(current_);
  destroyOutput();
  if (window_) window_->deleteLater();
}

void AuxOutputDeck::outputSize(int *width, int *height) const {
  // VidDeck 1.29: every target (display, NDI) is 1920x1080.
  *width = 1920;
  *height = 1080;
}

void AuxOutputDeck::applyConfig(const AuxOutputConfig &config) {
  const bool targetChanged = config.target != config_.target || config.screenName != config_.screenName
      || config.ndiName != config_.ndiName || config.audioDeviceId != config_.audioDeviceId
      || config.target != config_.target
      || config.audioEnabled != config_.audioEnabled || config.enabled != config_.enabled;
  int oldWidth = 0, oldHeight = 0;
  outputSize(&oldWidth, &oldHeight);
  if (config.audioDeviceId != config_.audioDeviceId || config.audioEnabled != config_.audioEnabled) {
    audioFallback_ = false; // a newly chosen device is tried again
    audioDeviceLost_ = false;
  }
  config_ = config;
  if (targetChanged) {
    destroyOutput();
    if (window_ && (!showsScreen() || !config_.enabled))
      window_->hide();
    int width = 0, height = 0;
    outputSize(&width, &height);
    if (!config_.enabled) {
      retire(standby_);
      retire(current_);
      black_ = true;
      setState(State::Idle);
    } else if (current_ && (width != oldWidth || height != oldHeight)) {
      // The sources scale to the output size: start the file again.
      const QString path = current_->path;
      const bool playing = state_ == State::Playing;
      const qint64 position = positionMs();
      const Loop loop = current_->loop;
      const QString gains = current_->channelGains;
      retire(standby_);
      take(path, playing, std::max<qint64>(0, position), loop, gains);
    } else if (current_ || crosshatch_) {
      (void)ensureOutput();
    }
  } else {
    applyKeystoneUniforms();
    applyAspect();
    refreshOutputPicture();
  }
  if (config_.enabled && showsScreen()) ensureWindow();
}

QString AuxOutputDeck::targetDescription() const {
  QStringList parts;
  if (showsScreen()) parts << uiText("multi_output.target.monitor_named").arg(config_.screenName);
  if (sendsNdi()) parts << uiText("multi_output.target.ndi_named").arg(config_.ndiName);
  if (parts.isEmpty()) return uiText("settings.video_output.display_none");
  return parts.join(QStringLiteral(" + "));
}

QWidget *AuxOutputDeck::outputWindow() const { return window_; }

void AuxOutputDeck::applyAspect() {
  if (!output_ || !showsScreen()) return;
  if (GstElement *sink = gst_bin_get_by_name(GST_BIN(output_), "aux-sink")) {
    g_object_set(sink, "force-aspect-ratio", gboolean(config_.fitAspect), nullptr);
    // glimagesink lays the picture out again on the next expose. VidDeck
    // 1.31.0: on a worker; expose waits for the GL thread, which may be
    // waiting for the GUI thread (see updateOutputLatency).
    if (GST_IS_VIDEO_OVERLAY(sink)) {
      std::thread([sink] {
        gst_video_overlay_expose(GST_VIDEO_OVERLAY(sink));
        gst_object_unref(sink);
      }).detach();
    } else {
      gst_object_unref(sink);
    }
  }
}

void AuxOutputDeck::ensureWindow() {
  if (!window_) {
    window_ = new QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint);
    window_->setObjectName(QStringLiteral("auxOutputWindow%1").arg(index_ + 2));
    window_->setWindowTitle(QStringLiteral("VidDeck Output %1").arg(index_ + 2));
    window_->setAttribute(Qt::WA_NativeWindow);
    window_->setAttribute(Qt::WA_NoSystemBackground);
    window_->setStyleSheet(QStringLiteral("background: black;"));
    window_->setCursor(Qt::BlankCursor);
  }
  QScreen *target = nullptr;
  for (QScreen *screen : QGuiApplication::screens())
    if (screen->name() == config_.screenName) target = screen;
  if (!target) {
    qWarning() << "AUX OUTPUT" << index_ + 2 << "screen not found" << config_.screenName << "available:" << [] { QStringList n; for (QScreen *s : QGuiApplication::screens()) n << s->name(); return n; }();
    window_->hide();
    windowHandle_.store(0);
    return;
  }
  window_->setGeometry(target->geometry());
  window_->showFullScreen();
  windowHandle_.store(guintptr(window_->winId()));
}

// ---------------------------------------------------------------- output

QString AuxOutputDeck::outputVideoDescription() {
  int width = 1920, height = 1080;
  outputSize(&width, &height);
  // VidDeck 1.39.0: the display and the NDI destination run together (a
  // tee); each has its own keystone. With one of them the pipeline is the
  // same as before.
  QString screenSink;
  if (showsScreen()) {
    ensureWindow();
    // Never let the GL sink open its own window (it would cover the desktop).
    if (!windowHandle_.load()) {
      error_ = uiText("multi_output.error.screen");
      return {};
    }
    // VidDeck 1.29: keep 16:9 (black bars) or stretch to the display.
    screenSink = QStringLiteral("glimagesink name=aux-sink force-aspect-ratio=%1")
                     .arg(config_.fitAspect ? QStringLiteral("true") : QStringLiteral("false"));
  } else {
    // VidDeck 1.30.0: display "None". The deck plays as usual (the quad
    // monitor shows it) but no window.
    if (window_) window_->hide();
    windowHandle_.store(0);
  }
  const QString ndiSink = QStringLiteral(
      "glcolorconvert ! video/x-raw(memory:GLMemory),format=UYVY ! gldownload ! "
      "video/x-raw,format=UYVY ! ndisink name=aux-ndi-sink");
  // Without GStreamer's NDI sink the display still runs (the NDI part is
  // left out and reported), instead of the whole output failing.
  bool ndi = sendsNdi();
  if (ndi) {
    if (GstElementFactory *factory = gst_element_factory_find("ndisink")) {
      gst_object_unref(factory);
    } else {
      ndi = false;
      qWarning() << "AUX OUTPUT" << index_ + 2 << "NDI sink not available; NDI left out";
      if (screenSink.isEmpty()) {
        error_ = QStringLiteral("NDI sink not available (GStreamer NDI plugin / NDI runtime).");
        return {};
      }
    }
  }
  QString tail;
  if (!screenSink.isEmpty() && ndi) {
    tail = QStringLiteral(
               "tee name=aux-tee "
               "aux-tee. ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
               "glshader name=aux-keystone ! %1 "
               "aux-tee. ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
               "glshader name=aux-ndi-keystone ! %2").arg(screenSink, ndiSink);
  } else if (!screenSink.isEmpty()) {
    tail = QStringLiteral("glshader name=aux-keystone ! %1").arg(screenSink);
  } else if (ndi) {
    tail = QStringLiteral("glshader name=aux-ndi-keystone ! %1").arg(ndiSink);
  } else {
    tail = QStringLiteral("glshader name=aux-keystone ! fakesink name=aux-sink sync=true async=false");
  }
  outputWidth_ = width;
  outputHeight_ = height;
  return QStringLiteral(
      "appsrc name=aux-video-src is-live=true format=time do-timestamp=false block=false "
      "max-buffers=4 leaky-type=downstream min-latency=%1 ! "
      "queue max-size-buffers=3 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
      "glupload ! glcolorconvert ! %2")
      .arg(kOutputHeadroom).arg(tail);
}

QString AuxOutputDeck::outputAudioDescription() const {
  // VidDeck 1.35.11: a live mixer keeps silence flowing to the device while
  // no clip plays, so the sink keeps correcting the device clock drift
  // (audio_idle_silence.h). Without it a long idle ended in crackle.
  const QString stereo = QStringLiteral("audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
  const QString source = QStringLiteral(
      "appsrc name=aux-audio-src is-live=true format=time do-timestamp=false block=false "
      "max-bytes=4000000 min-latency=%1 ! queue max-size-time=500000000 max-size-buffers=0 max-size-bytes=0 ! "
      "audioconvert ! audioresample ! %2 ! aux-idle-mixer. "
      "audiomixer name=aux-idle-mixer force-live=true ignore-inactive-pads=true ! %2 ! "
      "volume name=aux-volume ! ").arg(kOutputHeadroom).arg(stereo);
  if (!config_.audioEnabled) return {};
  // continue-on-error: a lost device (HDMI unplugged) must not stop the
  // picture of this output; the sound is moved in audioDeviceFailed().
  // VidDeck 1.36.0: the device's word clock is followed smoothly
  // (audio_drift_follow.h) instead of the sink's 20 ms jumps.
  QString sink = QStringLiteral("vtrpondriftfollow name=aux-audio-follow ! "
                                "audioconvert ! audioresample ! wasapi2sink name=aux-audio-sink continue-on-error=true");
  if (!config_.audioDeviceId.isEmpty() && !audioFallback_) {
    QString device = config_.audioDeviceId;
    device.replace(QLatin1Char('"'), QString());
    sink += QStringLiteral(" device=\"%1\"").arg(device);
  }
  return source + sink;
}

bool AuxOutputDeck::buildOutput() {
  const QString video = outputVideoDescription();
  if (video.isEmpty()) return false;
  // The sound runs in its own pipeline (buildAudioOutput).
  GError *error = nullptr;
  GstElement *pipeline = gst_parse_launch(video.toUtf8().constData(), &error);
  if (error) {
    error_ = QString::fromUtf8(error->message);
    qWarning() << "AUX OUTPUT" << index_ + 2 << "output:" << error_;
    g_error_free(error);
    if (pipeline) gst_object_unref(pipeline);
    return false;
  }
  if (!pipeline) return false;
  gst_element_set_name(pipeline, QStringLiteral("aux-output-%1").arg(index_ + 2).toUtf8().constData());
  gst_pipeline_use_clock(GST_PIPELINE(pipeline), systemClock());
  if (GstElement *ndi = gst_bin_get_by_name(GST_BIN(pipeline), "aux-ndi-sink")) {
    g_object_set(ndi, "ndi-name", config_.ndiName.toUtf8().constData(), nullptr);
    gst_object_unref(ndi);
  }
  shader_ = gst_bin_get_by_name(GST_BIN(pipeline), "aux-keystone");
  if (shader_) g_object_set(shader_, "fragment", keystoneGlslFragment(), nullptr);
  ndiShader_ = gst_bin_get_by_name(GST_BIN(pipeline), "aux-ndi-keystone");
  if (ndiShader_) g_object_set(ndiShader_, "fragment", keystoneGlslFragment(), nullptr);
  audioVolume_ = gst_bin_get_by_name(GST_BIN(pipeline), "aux-volume");
  if (audioVolume_) g_object_set(audioVolume_, "mute", blank_ ? TRUE : FALSE, nullptr);
  applyVolume();
  output_ = pipeline;
  {
    std::lock_guard lock(link_->mutex);
    link_->detach();
    link_->pipeline = GST_ELEMENT(gst_object_ref(pipeline));
    link_->videoSrc = gst_bin_get_by_name(GST_BIN(pipeline), "aux-video-src");
    link_->audioSrc = gst_bin_get_by_name(GST_BIN(pipeline), "aux-audio-src");
    link_->reattachCapsLocked();
  }
  applyKeystoneUniforms();
  GstBus *bus = gst_element_get_bus(pipeline);
  gst_bus_set_sync_handler(bus, &AuxOutputDeck::busSync, this, nullptr);
  gst_object_unref(bus);
  // VidDeck 1.31.0: started on a worker. Going to READY makes the GL sink
  // create its GL context and window and wait for its GL thread, which
  // sends window messages to this (GUI) thread: waiting here froze the
  // Controller.
  {
    GstElement *starting = GST_ELEMENT(gst_object_ref(pipeline));
    std::thread([starting] {
      gst_element_set_state(starting, GST_STATE_PLAYING);
      gst_object_unref(starting);
    }).detach();
  }
  buildAudioOutput();
  busTimer_->start();
  keepAliveTimer_->start();
  // The sinks reach PLAYING with their first frame: black (or the frame
  // the previous output showed).
  refreshOutputPicture();
  ++outputBuilds_;
  qInfo() << "AUX OUTPUT" << index_ + 2 << "output open" << targetDescription();
  return true;
}

void AuxOutputDeck::buildAudioOutput() {
  if (audioOutput_ || !output_) return;
  const QString description = outputAudioDescription();
  if (description.isEmpty()) return;
  vtrpon::registerAudioDriftFollow();
  GError *error = nullptr;
  GstElement *pipeline = gst_parse_launch(description.toUtf8().constData(), &error);
  if (error) {
    qWarning() << "AUX OUTPUT" << index_ + 2 << "audio output:" << error->message;
    g_error_free(error);
    if (pipeline) gst_object_unref(pipeline);
    return;
  }
  if (!pipeline) return;
  gst_element_set_name(pipeline, QStringLiteral("aux-audio-%1").arg(index_ + 2).toUtf8().constData());
  vtrpon::keepSkewCorrectionWhileIdle(pipeline, "aux-audio-sink");
  gst_pipeline_use_clock(GST_PIPELINE(pipeline), systemClock());
  audioVolume_ = gst_bin_get_by_name(GST_BIN(pipeline), "aux-volume");
  if (audioVolume_) g_object_set(audioVolume_, "mute", blank_ ? TRUE : FALSE, nullptr);
  applyVolume();
  audioOutput_ = pipeline;
  {
    std::lock_guard lock(link_->mutex);
    link_->detachAudio();
    link_->audioPipeline = GST_ELEMENT(gst_object_ref(pipeline));
    link_->audioSrc = gst_bin_get_by_name(GST_BIN(pipeline), "aux-audio-src");
  }
  gst_element_set_state(pipeline, GST_STATE_PLAYING);
  if (audioFallback_ && !config_.audioDeviceId.isEmpty()) audioReturnTimer_->start();
  else audioReturnTimer_->stop();
  qInfo() << "AUX OUTPUT" << index_ + 2 << "audio open"
          << (config_.audioDeviceId.isEmpty() || audioFallback_ ? "default device" : "chosen device");
}

void AuxOutputDeck::destroyAudioOutput() {
  audioReturnTimer_->stop();
  if (!audioOutput_) return;
  {
    std::lock_guard lock(link_->mutex);
    link_->detachAudio();
  }
  if (audioVolume_ && gst_object_has_as_ancestor(GST_OBJECT(audioVolume_), GST_OBJECT(audioOutput_))) {
    gst_object_unref(audioVolume_);
    audioVolume_ = nullptr;
  }
  GstElement *pipeline = audioOutput_;
  audioOutput_ = nullptr;
  std::thread([pipeline] {
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
  }).detach();
}

bool AuxOutputDeck::ensureOutput() {
  if (output_) return true;
  if (!config_.enabled) return false;
  if (teardowns_->load() > 0) {
    // Let the previous sink release the window / port / sender name first.
    QTimer::singleShot(20, this, [this] {
      if (!output_ && config_.enabled && (current_ || crosshatch_) && ensureOutput()) refreshOutputPicture();
    });
    return true; // pending
  }
  if (!buildOutput()) {
    setState(State::Error);
    return false;
  }
  return true;
}

void AuxOutputDeck::destroyOutput() {
  keepAliveTimer_->stop();
  destroyAudioOutput();
  {
    std::lock_guard lock(link_->mutex);
    link_->detach();
  }
  if (shader_) {
    gst_object_unref(shader_);
    shader_ = nullptr;
  }
  if (ndiShader_) {
    gst_object_unref(ndiShader_);
    ndiShader_ = nullptr;
  }
  if (audioVolume_) {
    gst_object_unref(audioVolume_);
    audioVolume_ = nullptr;
  }
  outputLatencyMs_ = 0;
  if (output_) {
    // Tear down on a worker: the GL sink's window thread may send messages
    // to the GUI thread while stopping, so blocking here would deadlock.
    GstElement *pipeline = output_;
    output_ = nullptr;
    GstBus *bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
    gst_object_unref(bus);
    std::shared_ptr<std::atomic<int>> teardowns = teardowns_;
    teardowns->fetch_add(1);
    std::thread([pipeline, teardowns] {
      gst_element_set_state(pipeline, GST_STATE_NULL);
      gst_object_unref(pipeline);
      teardowns->fetch_sub(1);
    }).detach();
  }
  if (window_) window_->update();
}

void AuxOutputDeck::refreshOutputPicture() {
  if (!output_) return;
  std::lock_guard lock(link_->mutex);
  if (!link_->lastVideo) {
    // Nothing shown yet: a black frame (for the crosshatch / black).
    GstVideoInfo info;
    gst_video_info_set_format(&info, GST_VIDEO_FORMAT_NV12, guint(outputWidth_), guint(outputHeight_));
    GstBuffer *buffer = gst_buffer_new_allocate(nullptr, info.size, nullptr);
    GstMapInfo map;
    if (gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
      const gsize luma = GST_VIDEO_INFO_PLANE_OFFSET(&info, 1);
      memset(map.data, 16, luma);
      memset(map.data + luma, 128, map.size - luma);
      gst_buffer_unmap(buffer, &map);
    }
    GstCaps *caps = gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "NV12",
                                        "width", G_TYPE_INT, outputWidth_, "height", G_TYPE_INT, outputHeight_,
                                        "pixel-aspect-ratio", gst_fraction_get_type(), 1, 1,
                                        "framerate", gst_fraction_get_type(), 30, 1, nullptr);
    GstSample *sample = gst_sample_new(buffer, caps, nullptr, nullptr);
    link_->pushVideoLocked(sample);
    gst_sample_unref(sample);
    gst_caps_unref(caps);
    gst_buffer_unref(buffer);
    return;
  }
  link_->pushVideoLocked(nullptr);
}

void AuxOutputDeck::keepAlive() {
  if (!output_) return;
  const qint64 now = qint64(gst_clock_get_time(systemClock()) / GST_MSECOND);
  const qint64 idle = now - link_->lastPushMs.load();
  // NDI / display: a frame now and then is enough (receivers hold the
  // picture).
  if (idle > 500) refreshOutputPicture();
}

// ---------------------------------------------------------------- sources

namespace {
// VidDeck 1.28: passes at most one preview frame per 100 ms (wall clock) to
// the 320x180 quad-monitor branch. A probe, not videorate: videorate would
// hold back the frames of a paused step and answer position queries with
// its own late timestamps. A flush (seek, step) lets the next frame through.
void throttlePreview(GstElement *bin) {
  GstElement *queue = gst_bin_get_by_name(GST_BIN(bin), "aux-preview-queue");
  if (!queue) return;
  if (GstPad *pad = gst_element_get_static_pad(queue, "src")) {
    auto *last = new std::atomic<gint64>(G_MININT64);
    gst_pad_add_probe(pad,
        GstPadProbeType(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_FLUSH),
        [](GstPad *, GstPadProbeInfo *info, gpointer data) -> GstPadProbeReturn {
          auto *lastPassed = static_cast<std::atomic<gint64> *>(data);
          if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_FLUSH) {
            lastPassed->store(G_MININT64);
            return GST_PAD_PROBE_OK;
          }
          // VidDeck 1.31.0: the first frame of each 100 ms slot of the system
          // clock. The appsink below shows frames on time, so a frame passes
          // here at about the moment it is shown. OUT 1 uses the same slots
          // (program_gpu_compositor), so the 4-split views change together
          // and show the same instant.
          const gint64 slot = gint64(gst_clock_get_time(systemClock()) / (100 * GST_MSECOND));
          if (lastPassed->load() == slot) return GST_PAD_PROBE_DROP;
          lastPassed->store(slot);
          return GST_PAD_PROBE_OK;
        },
        last, [](gpointer data) { delete static_cast<std::atomic<gint64> *>(data); });
    gst_object_unref(pad);
  }
  gst_object_unref(queue);
}
}  // namespace

std::shared_ptr<AuxSource> AuxOutputDeck::createSource(const QString &path, qint64 startMs, Loop loop,
                                                       const QString &channelGains) {
  auto source = std::make_shared<AuxSource>();
  source->path = path;
  source->startMs = std::max<qint64>(0, startMs);
  source->loop = loop;
  source->channelGains = channelGains;
  source->initialSeekPending.store(source->startMs > 0 || loop.on());
  source->link = link_;
  int width = 1920, height = 1080;
  outputSize(&width, &height);
  // System memory first: hardware decoders otherwise offer D3D11 memory
  // that the GL upload path cannot take. Scaled (with borders) to the
  // output size here, on the decode side; the output takes it as it is.
  // VidDeck 1.24: a 320x180 branch feeds the ON AIR quad monitor.
  const QString videoDescription = QStringLiteral(
      "capsfilter caps=video/x-raw ! videoconvert ! videoscale add-borders=true ! "
      "video/x-raw,format={NV12,I420,YV12,BGRx,BGRA,RGBx,RGBA,YUY2,UYVY},width=%1,height=%2,pixel-aspect-ratio=1/1 ! "
      "tee name=aux-preview-tee "
      "aux-preview-tee. ! queue max-size-buffers=3 max-size-bytes=0 max-size-time=0 ! "
      "appsink name=aux-video sync=true max-buffers=2 drop=false enable-last-sample=false wait-on-eos=false "
      "aux-preview-tee. ! queue name=aux-preview-queue leaky=downstream max-size-buffers=2 max-size-bytes=0 max-size-time=0 ! "
      // VidDeck 1.28: the quad monitor shows 10 fps (100 ms refresh); only
      // those frames are scaled and converted (see throttlePreview).
      "videoscale ! videoconvert ! "
      "video/x-raw,format=BGRx,width=320,height=180,pixel-aspect-ratio=1/1 ! "
      "appsink name=aux-preview sync=true async=false max-buffers=1 drop=true enable-last-sample=true wait-on-eos=false")
      .arg(width).arg(height);
  GError *error = nullptr;
  GstElement *video = gst_parse_bin_from_description(videoDescription.toUtf8().constData(), TRUE, &error);
  if (error) {
    source->error = QString::fromUtf8(error->message);
    g_error_free(error);
    error = nullptr;
  }
  if (video) throttlePreview(video);
  // VidDeck 1.34.3: the clip's AUDIO CH selection and trims are applied at
  // the input as on OUT 1 (an unchecked channel never enters the app and is
  // not processed), together with the main stereo mix.
  (void)vtrpon::registerAudioChannelMap();
  const QString audioDescription = QStringLiteral(
      "audioconvert ! audioresample ! "
      "audio/x-raw,format=F32LE,rate=48000,layout=interleaved ! "
      // Same order as OUT 1 (a mono source also feeds channel 2); the mix
      // reads only the channels that are on.
      "vtrponchannelmap name=aux-channel-trim pad-mode=true out-channels=16 ! "
      "vtrponchannelmap name=aux-downmix out-channels=2 matrix=\"%1\" ! "
      "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved ! "
      "appsink name=aux-audio sync=true max-buffers=0 drop=false enable-last-sample=false wait-on-eos=false")
      .arg(vtrpon::audioMatrixText(vtrpon::effectiveMainMatrix(vtrpon::savedAudioRoutingConfig())));
  GstElement *audio = gst_parse_bin_from_description(audioDescription.toUtf8().constData(), TRUE, &error);
  if (audio && !source->channelGains.isEmpty())
    if (GstElement *map = gst_bin_get_by_name(GST_BIN(audio), "aux-channel-trim")) {
      g_object_set(map, "input-gains", source->channelGains.toUtf8().constData(), nullptr);
      gst_object_unref(map);
    }
  if (error) {
    g_error_free(error);
    error = nullptr;
  }
  GstElement *pipeline = gst_element_factory_make(
      "playbin", QStringLiteral("aux-source-%1").arg(index_ + 2).toUtf8().constData());
  if (!video || !pipeline) {
    if (video) gst_object_unref(video);
    if (audio) gst_object_unref(audio);
    if (pipeline) gst_object_unref(pipeline);
    source->failed = true;
    if (source->error.isEmpty()) source->error = QStringLiteral("playbin");
    return source;
  }
  gst_pipeline_use_clock(GST_PIPELINE(pipeline), systemClock());
  vtrpon::guardInterlacedDecoding(pipeline);
  const QByteArray uri = QUrl::fromLocalFile(path).toEncoded();
  g_object_set(pipeline, "uri", uri.constData(), "video-sink", video, nullptr);
  if (audio) g_object_set(pipeline, "audio-sink", audio, nullptr);
  if (GstElement *sink = gst_bin_get_by_name(GST_BIN(video), "aux-video")) {
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = &AuxSource::onVideoSample;
    callbacks.new_preroll = &AuxSource::onVideoPreroll;
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, source.get(), nullptr);
    gst_object_unref(sink);
  }
  if (audio) {
    if (GstElement *sink = gst_bin_get_by_name(GST_BIN(audio), "aux-audio")) {
      GstAppSinkCallbacks callbacks{};
      callbacks.new_sample = &AuxSource::onAudioSample;
      callbacks.new_preroll = &AuxSource::onAudioPreroll;
      gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, source.get(), nullptr);
      gst_object_unref(sink);
    }
  }
  source->previewSink = gst_bin_get_by_name(GST_BIN(video), "aux-preview");
  source->pipeline = pipeline;
  return source;
}

void AuxOutputDeck::startSource(const std::shared_ptr<AuxSource> &source) {
  if (!source || !source->pipeline) return;
  gst_element_set_state(source->pipeline, GST_STATE_PAUSED);
  busTimer_->start();
}

void AuxOutputDeck::activate(const std::shared_ptr<AuxSource> &source) {
  current_ = source;
  black_ = false;
  {
    std::lock_guard lock(link_->mutex);
    link_->black.store(blank_);
  }
  applyKeystoneUniforms();
  GstSample *preroll = nullptr;
  {
    std::lock_guard lock(source->mutex);
    if (source->prerollSample && !source->initialSeekPending.load())
      preroll = gst_sample_ref(source->prerollSample);
    source->active.store(true);
  }
  // The prepared frame goes out at once (the TAKE moment).
  if (preroll) {
    link_->pushVideo(preroll);
    gst_sample_unref(preroll);
  }
  preview_ = QImage();
  previewPts_ = GST_CLOCK_TIME_NONE;
  previewPositionMs_ = -1;
}

void AuxOutputDeck::retire(std::shared_ptr<AuxSource> &source) {
  if (!source) return;
  std::shared_ptr<AuxSource> retired = std::move(source);
  source.reset();
  retired->active.store(false);
  if (!retired->pipeline) return;
  GstElement *pipeline = retired->pipeline;
  retired->pipeline = nullptr;
  // The source has no exclusive device: no need to wait for it.
  std::thread([pipeline, retired] {
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
  }).detach();
}

bool AuxOutputDeck::take(const QString &path, bool play, qint64 startMs, Loop loop, const QString &channelGains) {
  error_.clear();
  endHold();
  if (!config_.enabled || path.isEmpty()) {
    retire(standby_);
    retire(current_);
    black_ = true;
    applyKeystoneUniforms();
    refreshOutputPicture();
    setState(State::Idle);
    return false;
  }
  if (!ensureOutput()) return false;
  startMs = std::max<qint64>(0, startMs);
  std::shared_ptr<AuxSource> next;
  if (standby_ && !standby_->failed && standby_->path == path && standby_->loop == loop) {
    next = std::move(standby_);
    standby_.reset();
  } else {
    retire(standby_);
    next = createSource(path, startMs, loop, channelGains);
  }
  retire(current_);
  if (next->failed) {
    error_ = next->error;
    current_ = next;
    setState(State::Error);
    return false;
  }
  activate(next);
  setChannelGains(channelGains);
  AuxSource &source = *current_;
  source.playAfterPreroll = play;
  if (source.prerolled) {
    if (std::llabs(startMs - source.startMs) > 20) sourceSeek(source, startMs, true);
    if (play) {
      gst_element_set_state(source.pipeline, GST_STATE_PLAYING);
      source.playing = true;
      setState(State::Playing);
    } else {
      setState(State::Paused);
    }
  } else {
    source.startMs = startMs;
    source.initialSeekPending.store(startMs > 0 || source.loop.on());
    if (GST_STATE(source.pipeline) == GST_STATE_NULL && GST_STATE_PENDING(source.pipeline) == GST_STATE_VOID_PENDING)
      startSource(current_);
    setState(State::Loading);
  }
  return true;
}

static void applyChannelGains(AuxSource *source, const QString &channelGains) {
  if (!source || !source->pipeline || source->channelGains == channelGains) return;
  source->channelGains = channelGains;
  if (GstElement *map = gst_bin_get_by_name(GST_BIN(source->pipeline), "aux-channel-trim")) {
    // Empty: every channel at unity.
    g_object_set(map, "input-gains", channelGains.toUtf8().constData(), nullptr);
    gst_object_unref(map);
  }
}

void AuxOutputDeck::setChannelGains(const QString &channelGains) {
  applyChannelGains(current_.get(), channelGains);
}

QString AuxOutputDeck::channelGains() const {
  return current_ ? current_->channelGains : QString();
}

void AuxOutputDeck::prepare(const QString &path, qint64 startMs, Loop loop, const QString &channelGains) {
  if (!config_.enabled || path.isEmpty()) {
    retire(standby_);
    return;
  }
  startMs = std::max<qint64>(0, startMs);
  if (standby_ && standby_->path == path && standby_->loop == loop && !standby_->failed) {
    applyChannelGains(standby_.get(), channelGains);
    if (std::llabs(standby_->startMs - startMs) > 20) {
      if (standby_->prerolled) sourceSeek(*standby_, startMs, true);
      standby_->startMs = startMs;
    }
    return;
  }
  retire(standby_);
  standby_ = createSource(path, startMs, loop, channelGains);
  if (standby_->failed) return;
  startSource(standby_);
}

void AuxOutputDeck::cancelPrepare() { retire(standby_); }

bool AuxOutputDeck::prepared(const QString &path, Loop loop) const {
  return standby_ && !standby_->failed && standby_->path == path && standby_->loop == loop && standby_->prerolled;
}

void AuxOutputDeck::sourceSeek(AuxSource &source, qint64 positionMs, bool flush) {
  if (!source.pipeline) return;
  positionMs = std::max<qint64>(0, positionMs);
  int flags = GST_SEEK_FLAG_ACCURATE;
  if (flush) flags |= GST_SEEK_FLAG_FLUSH;
  if (source.loop.on()) {
    flags |= GST_SEEK_FLAG_SEGMENT;
    positionMs = std::clamp<qint64>(positionMs, source.loop.inMs, source.loop.outMs - 1);
    gst_element_seek(source.pipeline, 1.0, GST_FORMAT_TIME, GstSeekFlags(flags),
                     GST_SEEK_TYPE_SET, positionMs * GST_MSECOND,
                     GST_SEEK_TYPE_SET, source.loop.outMs * GST_MSECOND);
  } else {
    gst_element_seek(source.pipeline, 1.0, GST_FORMAT_TIME, GstSeekFlags(flags),
                     GST_SEEK_TYPE_SET, positionMs * GST_MSECOND, GST_SEEK_TYPE_NONE, 0);
  }
}

void AuxOutputDeck::setCrosshatch(bool enabled, bool ndi) {
  crosshatch_ = enabled;
  crosshatchNdi_ = ndi;
  if (enabled) (void)ensureOutput();
  applyKeystoneUniforms();
  refreshOutputPicture();
}

GstBusSyncReply AuxOutputDeck::busSync(GstBus *, GstMessage *message, gpointer data) {
  auto *self = static_cast<AuxOutputDeck *>(data);
  if (!gst_is_video_overlay_prepare_window_handle_message(message)) return GST_BUS_PASS;
  const guintptr handle = self->windowHandle_.load();
  if (handle) {
    gst_video_overlay_set_window_handle(GST_VIDEO_OVERLAY(GST_MESSAGE_SRC(message)), handle);
    // VidDeck 1.31.0: the output window only shows the picture. Without
    // this, its GL thread posts a navigation message for every mouse move
    // over the window, taking pipeline locks (part of the freeze above).
    gst_video_overlay_handle_events(GST_VIDEO_OVERLAY(GST_MESSAGE_SRC(message)), FALSE);
  }
  gst_message_unref(message);
  return GST_BUS_DROP;
}

void AuxOutputDeck::applyKeystoneUniforms() {
  // The crosshatch shows only on the picture being adjusted (an NDI
  // receiver may be on air while the display is set up, and the reverse).
  const auto apply = [&](GstElement *shader, const KeystoneCorners &corners) {
    if (!shader) return;
    const bool hatch = crosshatch_ && (shader == ndiShader_ ? (crosshatchNdi_ || !shader_) : !crosshatchNdi_);
    const bool black = (blank_ || black_) && !hatch;
    const auto h = keystoneOutputToSource(corners);
    GstStructure *uniforms = gst_structure_new("uniforms",
        "h00", G_TYPE_FLOAT, h[0], "h01", G_TYPE_FLOAT, h[1], "h02", G_TYPE_FLOAT, h[2],
        "h10", G_TYPE_FLOAT, h[3], "h11", G_TYPE_FLOAT, h[4], "h12", G_TYPE_FLOAT, h[5],
        "h20", G_TYPE_FLOAT, h[6], "h21", G_TYPE_FLOAT, h[7], "h22", G_TYPE_FLOAT, h[8],
        "hatch", G_TYPE_FLOAT, hatch ? 1.0F : 0.0F,
        "blank", G_TYPE_FLOAT, black ? 1.0F : 0.0F,
        "fade", G_TYPE_FLOAT, hatch ? 0.0F : float(ftb_), nullptr);
    g_object_set(shader, "uniforms", uniforms, nullptr);
    gst_structure_free(uniforms);
  };
  apply(shader_, config_.keystone);
  // An output without a display (1.38: target NDI) keeps using `keystone`
  // when no NDI keystone is given (the tests and older callers).
  apply(ndiShader_, shader_ ? config_.ndiKeystone : (config_.ndiKeystone.isIdentity() ? config_.keystone : config_.ndiKeystone));
}

void AuxOutputDeck::setKeystone(const KeystoneCorners &corners) {
  config_.keystone = corners;
  applyKeystoneUniforms();
  if (state_ != State::Playing) refreshOutputPicture();
}

void AuxOutputDeck::setNdiKeystone(const KeystoneCorners &corners) {
  config_.ndiKeystone = corners;
  applyKeystoneUniforms();
  if (state_ != State::Playing) refreshOutputPicture();
}

// ---------------------------------------------------------------- bus

bool AuxOutputDeck::pollSource(std::shared_ptr<AuxSource> &source, bool current) {
  if (!source || !source->pipeline) return true;
  GstBus *bus = gst_element_get_bus(source->pipeline);
  bool alive = true;
  while (GstMessage *message = gst_bus_pop(bus)) {
    switch (GST_MESSAGE_TYPE(message)) {
    case GST_MESSAGE_ASYNC_DONE:
      if (!source->prerolled) {
        source->prerolled = true;
        if (source->startMs > 0 || source->loop.on()) sourceSeek(*source, source->startMs, true);
        source->initialSeekPending.store(false);
        if (current) {
          if (source->playAfterPreroll) {
            gst_element_set_state(source->pipeline, GST_STATE_PLAYING);
            source->playing = true;
            setState(State::Playing);
          } else {
            setState(State::Paused);
          }
        }
      }
      break;
    case GST_MESSAGE_SEGMENT_DONE:
      // Seamless loop: back to IN without a flush.
      if (source->loop.on()) sourceSeek(*source, source->loop.inMs, false);
      break;
    case GST_MESSAGE_EOS:
      if (current) {
        gst_element_set_state(source->pipeline, GST_STATE_PAUSED);
        source->playing = false;
        source->ended = true;
        setState(State::Ended);
        emit ended();
      }
      break;
    case GST_MESSAGE_ERROR: {
      GError *error = nullptr;
      gchar *debug = nullptr;
      gst_message_parse_error(message, &error, &debug);
      const QString text = error ? QString::fromUtf8(error->message) : QStringLiteral("error");
      qWarning() << "AUX OUTPUT" << index_ + 2 << (current ? "source" : "prepared source") << text
                 << (debug ? debug : "");
      if (error) g_error_free(error);
      g_free(debug);
      alive = false;
      if (current) {
        error_ = text;
        setState(State::Error);
      }
      break;
    }
    default:
      break;
    }
    gst_message_unref(message);
    if (!alive) break;
  }
  gst_object_unref(bus);
  if (!alive) {
    if (current) {
      // Keep the path (status shows it), drop the pipeline.
      std::shared_ptr<AuxSource> failed = source;
      retire(failed);
      source->failed = true;
    } else {
      retire(source);
    }
  }
  return alive;
}

void AuxOutputDeck::pollAudioOutput() {
  if (!audioOutput_) return;
  GstBus *bus = gst_element_get_bus(audioOutput_);
  QString failure;
  while (GstMessage *message = gst_bus_pop(bus)) {
    const GstMessageType type = GST_MESSAGE_TYPE(message);
    if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_WARNING) {
      GError *error = nullptr;
      gchar *debug = nullptr;
      if (type == GST_MESSAGE_ERROR) gst_message_parse_error(message, &error, &debug);
      else gst_message_parse_warning(message, &error, &debug);
      if (failure.isEmpty()) failure = error ? QString::fromUtf8(error->message) : QStringLiteral("audio device");
      if (error) g_error_free(error);
      g_free(debug);
    } else if (type == GST_MESSAGE_LATENCY) {
      updateOutputLatency(true);
    }
    gst_message_unref(message);
  }
  gst_object_unref(bus);
  if (!failure.isEmpty()) audioDeviceFailed(failure);
}

void AuxOutputDeck::pollOutput() {
  pollAudioOutput();
  if (!output_) return;
  GstBus *bus = gst_element_get_bus(output_);
  bool failed = false;
  while (GstMessage *message = gst_bus_pop(bus)) {
    switch (GST_MESSAGE_TYPE(message)) {
    case GST_MESSAGE_STATE_CHANGED:
      if (GST_MESSAGE_SRC(message) == GST_OBJECT(output_)) {
        GstState oldState, newState;
        gst_message_parse_state_changed(message, &oldState, &newState, nullptr);
        if (newState == GST_STATE_PLAYING) {
          QTimer::singleShot(0, this, [this] { refreshOutputPicture(); });
          QTimer::singleShot(300, this, [this] { updateOutputLatency(false); });
        }
      }
      break;
    case GST_MESSAGE_LATENCY:
      updateOutputLatency(true);
      break;
    case GST_MESSAGE_WARNING:
    case GST_MESSAGE_ERROR: {
      GError *error = nullptr;
      gchar *debug = nullptr;
      const bool warning = GST_MESSAGE_TYPE(message) == GST_MESSAGE_WARNING;
      if (warning) gst_message_parse_warning(message, &error, &debug);
      else gst_message_parse_error(message, &error, &debug);
      const gchar *source = GST_MESSAGE_SRC(message) ? GST_OBJECT_NAME(GST_MESSAGE_SRC(message)) : nullptr;
      if (source && g_str_equal(source, "aux-audio-sink")) {
        // The audio device only: the picture runs on.
        const QString detail = error ? QString::fromUtf8(error->message) : QStringLiteral("audio device");
        if (error) g_error_free(error);
        g_free(debug);
        audioDeviceFailed(detail);
        break;
      }
      if (warning) {
        if (error) g_error_free(error);
        g_free(debug);
        break;
      }
      error_ = error ? QString::fromUtf8(error->message) : QStringLiteral("error");
      qWarning() << "AUX OUTPUT" << index_ + 2 << "output" << error_ << (debug ? debug : "");
      if (error) g_error_free(error);
      g_free(debug);
      failed = true;
      break;
    }
    default:
      break;
    }
    gst_message_unref(message);
    if (failed) break;
  }
  gst_object_unref(bus);
  if (failed) {
    destroyOutput();
    setState(State::Error);
  }
}

void AuxOutputDeck::audioDeviceFailed(const QString &detail) {
  if (audioDeviceLost_ || audioReopenPending_) return; // already handled
  // A device that keeps failing is reopened at most every 5 s.
  if (audioReopenClock_.isValid() && audioReopenClock_.elapsed() < 5000) return;
  qWarning().noquote() << "AUX OUTPUT" << index_ + 2 << "audio device failed:" << detail
                       << "follow default=" << (!followDefaultAudio_ || followDefaultAudio_()) << "on default=" << audioFallback_;
  // Explicit device lost and following is on: reopen on the Windows default
  // device. Already on the default device: reopen once it has had time to
  // change (an unplugged default device makes Windows pick another).
  const bool toDefault = !config_.audioDeviceId.isEmpty() && !audioFallback_;
  const bool follow = !followDefaultAudio_ || followDefaultAudio_();
  if (toDefault && !follow) {
    // Stays silent (the picture runs); the chosen device is tried again
    // when it is back.
    audioDeviceLost_ = true;
    audioReturnTimer_->start();
    return;
  }
  if (audioReopenPending_) return;
  audioReopenPending_ = true;
  // Only the audio pipeline is reopened: the picture (NDI sender or
  // window) is not touched.
  QTimer::singleShot(1000, this, [this, toDefault] {
    audioReopenPending_ = false;
    if (!output_ || !config_.enabled) return;
    if (toDefault) audioFallback_ = true;
    audioReopenClock_.start();
    qInfo() << "AUX OUTPUT" << index_ + 2 << "audio reopened on the default device";
    destroyAudioOutput();
    buildAudioOutput();
  });
}

namespace {
// The audio endpoint is present and active (e.g. the HDMI monitor is
// plugged in again).
bool audioEndpointActive(const QString &id) {
  if (id.isEmpty()) return false;
  const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  bool active = false;
  {
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&enumerator)))) {
      Microsoft::WRL::ComPtr<IMMDevice> device;
      DWORD state = 0;
      if (SUCCEEDED(enumerator->GetDevice(reinterpret_cast<LPCWSTR>(id.utf16()), &device)) &&
          SUCCEEDED(device->GetState(&state)))
        active = state == DEVICE_STATE_ACTIVE;
    }
  }
  if (SUCCEEDED(init)) CoUninitialize();
  return active;
}
} // namespace

void AuxOutputDeck::checkAudioDeviceBack() {
  if (!output_ || config_.audioDeviceId.isEmpty()) {
    audioReturnTimer_->stop();
    return;
  }
  const bool silent = !audioOutput_ || !audioFallback_;
  if (!audioFallback_ && audioOutput_ && !audioDeviceLost_) {
    audioReturnTimer_->stop();
    return;
  }
  QString id = config_.audioDeviceId;
  id.replace(QLatin1Char('"'), QString());
  if (!audioEndpointActive(id)) return;
  qInfo() << "AUX OUTPUT" << index_ + 2 << "chosen audio device is back; audio moves back"
          << (silent ? "(was silent)" : "(was on the default device)");
  audioFallback_ = false;
  audioDeviceLost_ = false;
  audioReturnTimer_->stop();
  destroyAudioOutput();
  buildAudioOutput();
}

namespace {
GstClockTime pipelineMinLatency(GstElement *pipeline) {
  GstClockTime result = GST_CLOCK_TIME_NONE;
  GstQuery *query = gst_query_new_latency();
  if (gst_element_query(pipeline, query)) {
    gboolean live = FALSE;
    GstClockTime minimum = 0, maximum = 0;
    gst_query_parse_latency(query, &live, &minimum, &maximum);
    result = minimum;
  }
  gst_query_unref(query);
  return result;
}

void forceLatency(GstElement *pipeline, GstClockTime latency) {
  if (gst_pipeline_get_latency(GST_PIPELINE(pipeline)) == latency) return;
  gst_pipeline_set_latency(GST_PIPELINE(pipeline), latency);
  gst_bin_recalculate_latency(GST_BIN(pipeline));
}
} // namespace

// VidDeck 1.31.0: on a worker thread, never on the GUI thread. A latency
// query waits for the sinks; the GL sink's streaming thread can be waiting
// for its GL thread, which can be waiting for a lock of its own. Run on the
// GUI thread this froze the Controller (seen with outputs 2 / 3 on the
// Controller's display, as the mouse moved over their windows).
void AuxOutputDeck::updateOutputLatency(bool recalculate) {
  if (!output_) return;
  if (latencyJob_->running.exchange(true)) {
    latencyJob_->again.store(true);  // run once more when this one ends
    latencyJob_->recalculate.store(latencyJob_->recalculate.load() || recalculate);
    return;
  }
  GstElement *video = GST_ELEMENT(gst_object_ref(output_));
  GstElement *audio = audioOutput_ ? GST_ELEMENT(gst_object_ref(audioOutput_)) : nullptr;
  const QPointer<AuxOutputDeck> guard(this);
  std::shared_ptr<LatencyJob> job = latencyJob_;
  std::thread([video, audio, recalculate, guard, job] {
    if (recalculate) {
      gst_bin_recalculate_latency(GST_BIN(video));
      if (audio) gst_bin_recalculate_latency(GST_BIN(audio));
    }
    const GstClockTime videoLatency = pipelineMinLatency(video);
    const GstClockTime audioLatency = audio ? pipelineMinLatency(audio) : GST_CLOCK_TIME_NONE;
    GstClockTime target = videoLatency;
    if (GST_CLOCK_TIME_IS_VALID(audioLatency) && (!GST_CLOCK_TIME_IS_VALID(target) || audioLatency > target))
      target = audioLatency;
    if (GST_CLOCK_TIME_IS_VALID(target)) {
      // VidDeck 1.26: the picture and the sound (separate pipelines) wait
      // the same time, so they stay in step.
      if (audio) {
        forceLatency(video, target);
        forceLatency(audio, target);
      } else {
        forceLatency(video, GST_CLOCK_TIME_NONE);
      }
    }
    QMetaObject::invokeMethod(qApp, [guard, job, video, audio, target] {
      job->running.store(false);
      if (AuxOutputDeck *self = guard.data()) {
        if (self->output_ == video && GST_CLOCK_TIME_IS_VALID(target)) {
          const qint64 before = self->outputLatencyMs_;
          self->outputLatencyMs_ = qint64(target / GST_MSECOND);
          if (self->outputLatencyMs_ != before)
            qInfo() << "AUX OUTPUT" << self->index_ + 2 << "output latency" << self->outputLatencyMs_ << "ms";
        }
        // Asked again meanwhile (also for a new output): run once more.
        if (job->again.exchange(false)) self->updateOutputLatency(job->recalculate.exchange(false));
      }
      // Released on a worker: dropping the last reference stops a pipeline.
      std::thread([video, audio] {
        gst_object_unref(video);
        if (audio) gst_object_unref(audio);
      }).detach();
    }, Qt::QueuedConnection);
  }).detach();
}

void AuxOutputDeck::pollBus() {
  pollOutput();
  (void)pollSource(current_, true);
  (void)pollSource(standby_, false);
  if (!output_ && !(current_ && current_->pipeline) && !(standby_ && standby_->pipeline)) busTimer_->stop();
}

// ---------------------------------------------------------------- transport

void AuxOutputDeck::hold(qint64 ms) {
  if (!current_ || !current_->pipeline || state_ != State::Playing || ms <= 0) return;
  gst_element_set_state(current_->pipeline, GST_STATE_PAUSED);
  const quint64 generation = ++holdCounter_;
  holdGeneration_ = generation;
  QTimer::singleShot(int(std::min<qint64>(ms, 2000)), Qt::PreciseTimer, this, [this, generation] {
    if (holdGeneration_ != generation) return; // cancelled
    holdGeneration_ = 0;
    if (current_ && current_->pipeline && state_ == State::Playing)
      gst_element_set_state(current_->pipeline, GST_STATE_PLAYING);
  });
}

void AuxOutputDeck::endHold() { holdGeneration_ = 0; }

void AuxOutputDeck::play() {
  if (holding()) return; // runs on when the hold ends
  if (!current_ || !current_->pipeline) return;
  AuxSource &source = *current_;
  if (!source.prerolled) {
    source.playAfterPreroll = true;
    return;
  }
  if (state_ == State::Ended) seek(source.loop.on() ? source.loop.inMs : 0);
  source.ended = false;
  gst_element_set_state(source.pipeline, GST_STATE_PLAYING);
  source.playing = true;
  setState(State::Playing);
}

void AuxOutputDeck::pause() {
  endHold();
  if (!current_ || !current_->pipeline) return;
  AuxSource &source = *current_;
  if (!source.prerolled) {
    source.playAfterPreroll = false;
    return;
  }
  gst_element_set_state(source.pipeline, GST_STATE_PAUSED);
  source.playing = false;
  if (state_ == State::Playing) setState(State::Paused);
}

void AuxOutputDeck::stop() {
  endHold();
  blank_ = false;
  retire(standby_);
  retire(current_);
  black_ = true;
  if (audioVolume_) g_object_set(audioVolume_, "mute", FALSE, nullptr);
  applyKeystoneUniforms();
  refreshOutputPicture();
  preview_ = QImage();
  previewPositionMs_ = -1;
  previewPts_ = GST_CLOCK_TIME_NONE;
  setState(State::Idle);
}

void AuxOutputDeck::seek(qint64 positionMs) {
  if (holding() && current_ && current_->pipeline) {
    endHold();
    gst_element_set_state(current_->pipeline, GST_STATE_PLAYING);
  }
  if (!current_ || !current_->pipeline) return;
  AuxSource &source = *current_;
  if (!source.prerolled) {
    source.startMs = std::max<qint64>(0, positionMs);
    return;
  }
  sourceSeek(source, positionMs, true);
  source.ended = false;
  if (state_ == State::Ended) setState(State::Paused);
}

void AuxOutputDeck::setBlank(bool blank) {
  if (blank_ == blank) return;
  blank_ = blank;
  link_->black.store(blank);
  applyKeystoneUniforms();
  if (audioVolume_) g_object_set(audioVolume_, "mute", blank ? TRUE : FALSE, nullptr);
  if (state_ != State::Playing) refreshOutputPicture();
}

void AuxOutputDeck::setFtbCoverage(double coverage) {
  coverage = std::clamp(coverage, 0.0, 1.0);
  if (std::abs(ftb_ - coverage) < 0.001) return;
  ftb_ = coverage;
  applyKeystoneUniforms();
  applyVolume();
  if (state_ != State::Playing) refreshOutputPicture();
}

void AuxOutputDeck::setMasterMuted(bool muted) {
  if (masterMuted_ == muted) return;
  masterMuted_ = muted;
  applyVolume();
}

void AuxOutputDeck::applyVolume() {
  // "mute" stays for the blank picture (setBlank); FTB and MUTE use the level.
  if (audioVolume_) g_object_set(audioVolume_, "volume", masterMuted_ ? 0.0 : 1.0 - ftb_, nullptr);
}

bool AuxOutputDeck::outputRunning() const { return output_ && GST_STATE(output_) == GST_STATE_PLAYING; }

quint64 AuxOutputDeck::framesSent() const { return link_->framesSent.load(); }

QString AuxOutputDeck::currentPath() const { return current_ ? current_->path : QString(); }

bool AuxOutputDeck::looping() const { return current_ && current_->loop.on(); }

QImage AuxOutputDeck::previewFrame() {
  GstElement *previewSink = current_ ? current_->previewSink : nullptr;
  if (!previewSink || !current_->pipeline) return {};
  if (blank_) {
    QImage black(320, 180, QImage::Format_RGB32);
    black.fill(Qt::black);
    return black;
  }
  // The frame last rendered (also the preroll frame when paused / after a
  // seek). Nothing is pulled: the one-buffer queue just drops.
  GstSample *sample = nullptr;
  g_object_get(previewSink, "last-sample", &sample, nullptr);
  GstBuffer *last = sample ? gst_sample_get_buffer(sample) : nullptr;
  if (sample && (!last || (GST_BUFFER_PTS_IS_VALID(last) && GST_BUFFER_PTS(last) == previewPts_ && !preview_.isNull()))) {
    gst_sample_unref(sample); // same frame as last time
    sample = nullptr;
  }
  if (sample) {
    previewPts_ = GST_BUFFER_PTS(last);
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    GstVideoInfo info;
    GstMapInfo map;
    if (buffer && gst_video_info_from_caps(&info, gst_sample_get_caps(sample))
        && gst_buffer_map(buffer, &map, GST_MAP_READ)) {
      const QImage view(map.data, GST_VIDEO_INFO_WIDTH(&info), GST_VIDEO_INFO_HEIGHT(&info),
                        GST_VIDEO_INFO_PLANE_STRIDE(&info, 0), QImage::Format_RGB32);
      preview_ = view.copy();
      gst_buffer_unmap(buffer, &map);
      if (const GstSegment *segment = gst_sample_get_segment(sample);
          segment && GST_BUFFER_PTS_IS_VALID(buffer)) {
        const guint64 stream = gst_segment_to_stream_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
        if (GST_CLOCK_TIME_IS_VALID(stream)) previewPositionMs_ = qint64(stream / GST_MSECOND);
      }
    }
    gst_sample_unref(sample);
  }
  return preview_;
}

void AuxOutputDeck::stepFrames(int frames) {
  if (!current_ || !current_->pipeline || frames == 0) return;
  if (state_ == State::Playing) pause();
  int fpsN = 30, fpsD = 1;
  if (GstElement *previewSink = current_->previewSink) {
    if (GstPad *pad = gst_element_get_static_pad(previewSink, "sink")) {
      if (GstCaps *caps = gst_pad_get_current_caps(pad)) {
        const GstStructure *s = gst_caps_get_structure(caps, 0);
        int n = 0, d = 1;
        if (s && gst_structure_get_fraction(s, "framerate", &n, &d) && n > 0 && d > 0) { fpsN = n; fpsD = d; }
        gst_caps_unref(caps);
      }
      gst_object_unref(pad);
    }
  }
  const qint64 position = positionMs();
  if (position < 0) return;
  const qint64 frameMs = std::max<qint64>(1, qint64(std::llround(1000.0 * fpsD / fpsN)));
  const qint64 duration = durationMs();
  qint64 target = std::max<qint64>(0, position + frames * frameMs);
  if (duration > 0) target = std::min(target, duration - 1);
  seek(target);
}

qint64 AuxOutputDeck::positionMs() const {
  if (!current_ || !current_->pipeline) return -1;
  gint64 position = -1;
  if (!gst_element_query_position(current_->pipeline, GST_FORMAT_TIME, &position) || position < 0) return -1;
  qint64 ms = position / GST_MSECOND;
  // A playing frame reaches the output this much later.
  if (state_ == State::Playing && !holding()) {
    ms -= outputLatencyMs_;
    if (current_->loop.on() && ms < current_->loop.inMs)
      ms += current_->loop.outMs - current_->loop.inMs;
    ms = std::max<qint64>(0, ms);
  }
  return ms;
}

qint64 AuxOutputDeck::durationMs() const {
  gint64 duration = -1;
  if (current_ && current_->pipeline && gst_element_query_duration(current_->pipeline, GST_FORMAT_TIME, &duration)
      && duration >= 0)
    return duration / GST_MSECOND;
  return -1;
}

void AuxOutputDeck::setState(State state) {
  if (state_ == state) return;
  state_ = state;
  qInfo() << "STATE AUX OUTPUT" << index_ + 2 << int(state) << currentPath();
  emit stateChanged();
}

} // namespace vtrpon
