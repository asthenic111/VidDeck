// Source timecode probe and formatting (VidDeck deck time display).
#include "source_timecode.h"
#include "playlist_item.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>

#include <gst/gst.h>

#include <cstdio>

namespace {

int failures = 0;

void check(bool condition, const char *what, int line) {
  if (!condition) {
    std::fprintf(stderr, "source timecode check failed line %d: %s\n", line, what);
    ++failures;
  }
}
#define CHECK(x) check((x), #x, __LINE__)

void checkText(const QString &actual, const char *expected, int line) {
  if (actual != QLatin1String(expected)) {
    std::fprintf(stderr, "line %d: expected %s, got %s\n", line, expected,
                 actual.toUtf8().constData());
    ++failures;
  }
}
#define CHECK_TEXT(a, e) checkText((a), (e), __LINE__)

bool render(const QString &pipeline) {
  GError *error = nullptr;
  GstElement *element = gst_parse_launch(pipeline.toUtf8().constData(), &error);
  if (!element) {
    if (error) {
      std::fprintf(stderr, "pipeline: %s\n", error->message);
      g_error_free(error);
    }
    return false;
  }
  gst_element_set_state(element, GST_STATE_PLAYING);
  GstBus *bus = gst_element_get_bus(element);
  GstMessage *message = gst_bus_timed_pop_filtered(
      bus, 30 * GST_SECOND,
      static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
  const bool ok = message && GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS;
  if (message) gst_message_unref(message);
  gst_object_unref(bus);
  gst_element_set_state(element, GST_STATE_NULL);
  gst_object_unref(element);
  return ok;
}

QString media(const QDir &dir, const char *name, const char *caps,
              const char *stamper, const char *mux) {
  const QString path = dir.filePath(QString::fromLatin1(name));
  const QString location = QString(path).replace(QLatin1Char('\\'), QLatin1Char('/'));
  const QString pipeline = QStringLiteral(
      "videotestsrc num-buffers=30 ! %1 ! %2 x264enc ! %3 ! filesink location=\"%4\"")
      .arg(QString::fromLatin1(caps), QString::fromLatin1(stamper),
           QString::fromLatin1(mux), location);
  return render(pipeline) ? path : QString();
}

} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  gst_init(&argc, &argv);
  using namespace vtrpon;

  // Formatting rules.
  SourceTimecodeInfo df{30000, 1001, qint64{1800}, true};
  CHECK_TEXT(formatSourceTimecode(0, df, true), "00:01:00;02");
  CHECK_TEXT(formatSourceTimecode(0, df, false), "00:00:00;00");
  SourceTimecodeInfo ndf{25, 1, qint64{90000}, false};
  CHECK_TEXT(formatSourceTimecode(0, ndf, true), "01:00:00:00");
  CHECK_TEXT(formatSourceTimecode(1000, ndf, true), "01:00:01:00");
  CHECK_TEXT(formatSourceTimecode(1040, ndf, true), "01:00:01:01");
  CHECK_TEXT(formatSourceTimecode(1500, SourceTimecodeInfo{}, true), "00:00:01.50");
  CHECK(frameStepTargetMs(0, 1, 30000, 1001) == 34);
  CHECK(frameStepTargetMs(34, -1, 30000, 1001) == 0);
  CHECK(frameStepTargetMs(1000, 1, 25, 1) == 1040);
  CHECK(nextDeckTimeMode(DeckTimeMode::SourceTimecode) == DeckTimeMode::Remaining);

  // VidDeck 1.17 ShowTime: IN 0, Start 1000, End 9000, OUT 10000.
  {
    PlaylistItemSettings settings;
    settings.showStartMs = 1000;
    settings.showEndMs = 9000;
    const PlaylistShowTimeRange range = playlistShowTimeRange(settings, 10000);
    CHECK(range.startMs == 1000 && range.endMs == 9000);
    const ShowTimeCount atIn = showTimeCount(0, range.startMs, range.endMs, false);
    CHECK(atIn.beforeStart && atIn.valueMs == 1000 && !atIn.pastEnd);
    const ShowTimeCount remainingAtStart = showTimeCount(1000, range.startMs, range.endMs, true);
    CHECK(!remainingAtStart.beforeStart && remainingAtStart.valueMs == 8000);
    const ShowTimeCount remainingAtOut = showTimeCount(10000, range.startMs, range.endMs, true);
    CHECK(remainingAtOut.pastEnd && remainingAtOut.valueMs == 1000);
    const ShowTimeCount elapsedAtOut = showTimeCount(10000, range.startMs, range.endMs, false);
    CHECK(elapsedAtOut.pastEnd && elapsedAtOut.valueMs == 9000);
    // Clamped into IN .. OUT, and End never before Start.
    settings.inPointMs = 2000;
    settings.showEndMs = 1500;
    const PlaylistShowTimeRange clamped = playlistShowTimeRange(settings, 10000);
    CHECK(clamped.startMs == 2000 && clamped.endMs == 2000);
    CHECK(!playlistShowTimeActive(PlaylistItemSettings{}));
  }

  // Embedded timecode tracks written by qtmux.
  QTemporaryDir temp;
  CHECK(temp.isValid());
  const QDir dir(temp.path());
  const QString dropFrame = media(
      dir, "tc_df.mov", "video/x-raw,framerate=30000/1001,width=160,height=90",
      "timecodestamper set=always drop-frame=true timecode-offset=107892 !", "qtmux");
  const QString pal = media(
      dir, "tc_25.mov", "video/x-raw,framerate=25/1,width=160,height=90",
      "timecodestamper set=always timecode-offset=90000 !", "qtmux");
  const QString plain = media(
      dir, "plain.mp4", "video/x-raw,framerate=24000/1001,width=160,height=90",
      "", "mp4mux");
  CHECK(!dropFrame.isEmpty() && !pal.isEmpty() && !plain.isEmpty());

  const SourceTimecodeInfo a = probeSourceTimecode(dropFrame);
  CHECK(a.fpsNumerator == 30000 && a.fpsDenominator == 1001);
  CHECK(a.dropFrame);
  CHECK(a.startFrame.has_value());
  CHECK_TEXT(formatSourceTimecode(0, a, true), "01:00:00;00");

  const SourceTimecodeInfo b = probeSourceTimecode(pal);
  CHECK(b.fpsNumerator == 25 && b.fpsDenominator == 1);
  CHECK(!b.dropFrame);
  CHECK_TEXT(formatSourceTimecode(400, b, true), "01:00:00:10");

  const SourceTimecodeInfo c = probeSourceTimecode(plain);
  CHECK(c.fpsNumerator == 24000 && c.fpsDenominator == 1001);
  CHECK(!c.startFrame.has_value());
  CHECK_TEXT(formatSourceTimecode(0, c, true), "00:00:00:00");
  CHECK(cachedSourceTimecode(plain).has_value());

  if (failures == 0) std::printf("source timecode: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
