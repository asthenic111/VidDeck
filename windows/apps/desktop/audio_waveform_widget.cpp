#include "audio_waveform_widget.h"

#include "controller_scaling.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>

namespace {

// Values of decodebin's GstAutoplugSelectResult (not in a public header).
constexpr gint kAutoplugTry = 0;
constexpr gint kAutoplugExpose = 1;

// Only the audio stream is decoded: video decoders are not plugged, the
// encoded video pad is exposed and dropped into a fakesink.
gint skipVideoDecoders(GstElement *, GstPad *, GstCaps *,
                                          GstElementFactory *factory, gpointer) {
  const gchar *klass = gst_element_factory_get_metadata(
      factory, GST_ELEMENT_METADATA_KLASS);
  if (klass && std::strstr(klass, "Decoder") &&
      (std::strstr(klass, "Video") || std::strstr(klass, "Image")))
    return kAutoplugExpose;
  return kAutoplugTry;
}

struct DecodeContext {
  GstElement *pipeline = nullptr;
  GstElement *convert = nullptr;
  bool audioLinked = false;
};

void linkDecodedPad(GstElement *, GstPad *pad, gpointer data) {
  auto *context = static_cast<DecodeContext *>(data);
  GstCaps *caps = gst_pad_get_current_caps(pad);
  if (!caps) caps = gst_pad_query_caps(pad, nullptr);
  const gchar *name = caps && gst_caps_get_size(caps) > 0
      ? gst_structure_get_name(gst_caps_get_structure(caps, 0)) : "";
  const bool audio = g_str_has_prefix(name, "audio/x-raw");
  if (caps) gst_caps_unref(caps);
  if (audio && !context->audioLinked) {
    GstPad *sink = gst_element_get_static_pad(context->convert, "sink");
    context->audioLinked = gst_pad_link(pad, sink) == GST_PAD_LINK_OK;
    gst_object_unref(sink);
    return;
  }
  // Extra streams (encoded video, a second audio track) are discarded.
  GstElement *drop = gst_element_factory_make("fakesink", nullptr);
  g_object_set(drop, "sync", FALSE, "async", FALSE, nullptr);
  gst_bin_add(GST_BIN(context->pipeline), drop);
  gst_element_sync_state_with_parent(drop);
  GstPad *sink = gst_element_get_static_pad(drop, "sink");
  gst_pad_link(pad, sink);
  gst_object_unref(sink);
}

// VidDeck 1.23.1: workers are detached (see stopWorker()).
std::atomic_int activeWorkers{0};
std::mutex workerStartHookMutex;
std::function<void(const QString &)> workerStartHook;

using DeliverPeaks = std::function<void(const QVector<float> &, bool)>;

void decodePeaks(const QString &path, std::shared_ptr<std::atomic_bool> cancel,
                 const DeliverPeaks &deliver) {
  std::function<void(const QString &)> hook;
  {
    std::lock_guard lock(workerStartHookMutex);
    hook = workerStartHook;
  }
  if (hook) hook(path);
  if (cancel->load()) return;
  // The file check runs here rather than on the GUI thread: on an
  // unreachable network path it can block for many seconds.
  if (!QFileInfo(path).isFile()) {
    deliver({}, true);
    return;
  }
  // GLib file names are UTF-8 on Windows; QFile::encodeName() would give the
  // ANSI code page and break Japanese paths (for example OneDrive folders).
  gchar *uri = gst_filename_to_uri(path.toUtf8().constData(), nullptr);
  if (!uri) {
    deliver({}, true);
    return;
  }
  DecodeContext context;
  context.pipeline = gst_pipeline_new("viddeck-waveform");
  GstElement *source = gst_element_factory_make("uridecodebin", nullptr);
  context.convert = gst_element_factory_make("audioconvert", nullptr);
  GstElement *resample = gst_element_factory_make("audioresample", nullptr);
  GstElement *sink = gst_element_factory_make("appsink", nullptr);
  if (!source || !context.convert || !resample || !sink) {
    for (GstElement *e : {source, context.convert, resample, sink})
      if (e) gst_object_unref(e);
    gst_object_unref(context.pipeline);
    g_free(uri);
    deliver({}, true);
    return;
  }
  g_object_set(source, "uri", uri, nullptr);
  g_free(uri);
  GstCaps *caps = gst_caps_new_simple(
      "audio/x-raw", "format", G_TYPE_STRING, "F32LE", "channels", G_TYPE_INT, 1,
      "rate", G_TYPE_INT, AudioWaveformWidget::kSampleRate, nullptr);
  g_object_set(sink, "caps", caps, "sync", FALSE, "max-buffers", 64, nullptr);
  gst_caps_unref(caps);
  gst_bin_add_many(GST_BIN(context.pipeline), source, context.convert, resample,
                   sink, nullptr);
  gst_element_link_many(context.convert, resample, sink, nullptr);
  g_signal_connect(source, "autoplug-select", G_CALLBACK(skipVideoDecoders), nullptr);
  g_signal_connect(source, "pad-added", G_CALLBACK(linkDecodedPad), &context);

  QVector<float> batch;
  float runningPeak = 0.0f;
  int runningCount = 0;
  auto lastDelivery = std::chrono::steady_clock::now();
  GstBus *bus = gst_element_get_bus(context.pipeline);
  if (gst_element_set_state(context.pipeline, GST_STATE_PLAYING) !=
      GST_STATE_CHANGE_FAILURE) {
    while (!cancel->load()) {
      if (GstMessage *message = gst_bus_pop_filtered(
              bus, GstMessageType(GST_MESSAGE_ERROR | GST_MESSAGE_EOS))) {
        gst_message_unref(message);
        break;
      }
      GstSample *sample =
          gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 100 * GST_MSECOND);
      if (!sample) {
        if (gst_app_sink_is_eos(GST_APP_SINK(sink))) break;
        continue;
      }
      GstBuffer *buffer = gst_sample_get_buffer(sample);
      GstMapInfo map;
      if (buffer && gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        const auto *values = reinterpret_cast<const float *>(map.data);
        const gsize count = map.size / sizeof(float);
        for (gsize i = 0; i < count; ++i) {
          runningPeak = std::max(runningPeak, std::fabs(values[i]));
          if (++runningCount == AudioWaveformWidget::kSamplesPerPeak) {
            batch.append(std::min(runningPeak, 1.0f));
            runningPeak = 0.0f;
            runningCount = 0;
          }
        }
        gst_buffer_unmap(buffer, &map);
      }
      gst_sample_unref(sample);
      const auto now = std::chrono::steady_clock::now();
      if (!batch.isEmpty() && now - lastDelivery > std::chrono::milliseconds(300)) {
        deliver(batch, false);
        batch.clear();
        lastDelivery = now;
      }
    }
  }
  if (runningCount > 0) batch.append(std::min(runningPeak, 1.0f));
  gst_element_set_state(context.pipeline, GST_STATE_NULL);
  gst_object_unref(bus);
  gst_object_unref(context.pipeline);
  if (!cancel->load()) deliver(batch, true);
}

} // namespace

AudioWaveformWidget::AudioWaveformWidget(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("editAudioWaveform"));
  setAccessibleName(QStringLiteral("Audio waveform"));
  setFixedHeight(vtrpon::scalePx(26));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setCursor(Qt::PointingHandCursor);
}

AudioWaveformWidget::~AudioWaveformWidget() { stopWorker(); }

int AudioWaveformWidget::activeWorkerCount() { return activeWorkers.load(); }

void AudioWaveformWidget::setWorkerStartHookForTesting(
    std::function<void(const QString &)> hook) {
  std::lock_guard lock(workerStartHookMutex);
  workerStartHook = std::move(hook);
}

void AudioWaveformWidget::stopWorker() {
  // VidDeck 1.23.1: only signal the worker. Joining here froze the GUI
  // (also during ON AIR) while a long or network file was still opening,
  // decoding or shutting its pipeline down. The worker stops at its next
  // check and frees its own pipeline; anything it still delivers carries an
  // old generation and is ignored by appendPeaks().
  if (cancel_) cancel_->store(true);
  cancel_.reset();
}

void AudioWaveformWidget::setSource(const QString &absolutePath) {
  if (absolutePath == source_) return;
  stopWorker();
  source_ = absolutePath;
  peaks_.clear();
  finished_ = false;
  ++generation_;
  update();
  if (source_.isEmpty()) {
    finished_ = true;
    return;
  }
  cancel_ = std::make_shared<std::atomic_bool>(false);
  // The worker may outlive this widget: results are posted to the
  // application object and the guard is tested there, on the GUI thread.
  const QPointer<AudioWaveformWidget> guard(this);
  const quint64 generation = generation_;
  DeliverPeaks deliver = [guard, generation, cancel = cancel_](
                             const QVector<float> &peaks, bool finished) {
    if (cancel->load()) return;
    QCoreApplication *application = QCoreApplication::instance();
    if (!application) return;
    QMetaObject::invokeMethod(
        application, [guard, generation, peaks, finished] {
          if (guard) guard->appendPeaks(generation, peaks, finished);
        },
        Qt::QueuedConnection);
  };
  activeWorkers.fetch_add(1);
  try {
    std::thread([path = source_, cancel = cancel_, deliver = std::move(deliver)] {
      decodePeaks(path, cancel, deliver);
      activeWorkers.fetch_sub(1);
    }).detach();
  } catch (const std::exception &) {
    activeWorkers.fetch_sub(1);
    finished_ = true;
  }
}

void AudioWaveformWidget::clearSource() { setSource(QString()); }

void AudioWaveformWidget::appendPeaks(quint64 generation,
                                      const QVector<float> &peaks,
                                      bool finished) {
  if (generation != generation_) return;
  peaks_ += peaks;
  finished_ = finished;
  update();
}

void AudioWaveformWidget::setDuration(qint64 durationMs) {
  if (durationMs_ == durationMs) return;
  durationMs_ = durationMs;
  update();
}

void AudioWaveformWidget::setPosition(qint64 positionMs) {
  if (positionMs_ == positionMs) return;
  const int before = xAt(positionMs_);
  positionMs_ = positionMs;
  const int after = xAt(positionMs_);
  if (before != after) update();
}

void AudioWaveformWidget::setRange(qint64 inPointMs, qint64 outPointMs) {
  inPointMs_ = inPointMs;
  outPointMs_ = outPointMs;
  update();
}

void AudioWaveformWidget::clearRange() { setRange(-1, -1); }

qint64 AudioWaveformWidget::timeAt(int x) const {
  if (durationMs_ <= 0 || width() <= 0) return -1;
  return std::clamp<qint64>(qint64(double(x) / width() * durationMs_), 0,
                            durationMs_);
}

int AudioWaveformWidget::xAt(qint64 timeMs) const {
  if (durationMs_ <= 0) return -1;
  return int(double(timeMs) / durationMs_ * width());
}

void AudioWaveformWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.fillRect(rect(), QColor(QStringLiteral("#16191D")));
  const int w = width();
  const int h = height();
  const qreal mid = h / 2.0;
  p.setPen(QColor(QStringLiteral("#252930")));
  p.drawLine(0, int(mid), w, int(mid));
  if (peaks_.isEmpty() || w <= 0) return;

  const double peakMs = 1000.0 * kSamplesPerPeak / kSampleRate;
  const double totalMs = durationMs_ > 0 ? double(durationMs_) : peaks_.size() * peakMs;
  const QColor inside(QStringLiteral("#2BD1BE"));
  const QColor outside(QStringLiteral("#3E434C"));
  for (int x = 0; x < w; ++x) {
    const double startMs = totalMs * x / w;
    const double endMs = totalMs * (x + 1) / w;
    const int first = int(startMs / peakMs);
    const int last = std::max(first + 1, int(std::ceil(endMs / peakMs)));
    if (first >= peaks_.size()) break;
    float peak = 0.0f;
    for (int i = first; i < std::min<int>(last, peaks_.size()); ++i)
      peak = std::max(peak, peaks_.at(i));
    // Square root keeps quiet passages visible next to loud ones.
    const qreal half = std::max<qreal>(0.5, std::sqrt(peak) * (mid - 2));
    const bool inRange = (inPointMs_ < 0 || startMs >= inPointMs_) &&
                         (outPointMs_ < 0 || startMs <= outPointMs_);
    p.setPen(inRange ? inside : outside);
    p.drawLine(QPointF(x + 0.5, mid - half), QPointF(x + 0.5, mid + half));
  }
  if (!finished_) {
    p.setPen(QColor(255, 255, 255, 120));
    p.drawText(rect().adjusted(6, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter,
               QStringLiteral("…"));
  }
  const int playhead = xAt(positionMs_);
  if (playhead >= 0) {
    p.setPen(QColor(255, 255, 255, 220));
    p.drawLine(playhead, 0, playhead, h);
  }
}

void AudioWaveformWidget::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton && isEnabled()) {
    const qint64 time = timeAt(int(event->position().x()));
    if (time >= 0) emit seekRequested(time);
  }
  QWidget::mousePressEvent(event);
}

void AudioWaveformWidget::mouseMoveEvent(QMouseEvent *event) {
  if ((event->buttons() & Qt::LeftButton) && isEnabled()) {
    const qint64 time = timeAt(int(event->position().x()));
    if (time >= 0) emit seekRequested(time);
  }
  QWidget::mouseMoveEvent(event);
}
