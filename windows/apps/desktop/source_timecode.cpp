#include "source_timecode.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QThreadPool>

#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vtrpon {
namespace {

QMutex cacheMutex;
QHash<QString, SourceTimecodeInfo> &cache() {
  static QHash<QString, SourceTimecodeInfo> entries;
  return entries;
}

quint32 be32(const char *p) {
  const auto *u = reinterpret_cast<const unsigned char *>(p);
  return (quint32(u[0]) << 24) | (quint32(u[1]) << 16) | (quint32(u[2]) << 8) |
         quint32(u[3]);
}

quint64 be64(const char *p) {
  return (quint64(be32(p)) << 32) | be32(p + 4);
}

struct Box {
  QByteArray type;
  qint64 payloadOffset = 0; // offset of the payload inside the buffer
  qint64 payloadSize = 0;
};

// Lists the child boxes of a buffer region.
QList<Box> childBoxes(const QByteArray &data, qint64 begin, qint64 end) {
  QList<Box> boxes;
  qint64 offset = begin;
  while (offset + 8 <= end) {
    quint64 size = be32(data.constData() + offset);
    const QByteArray type = data.mid(offset + 4, 4);
    qint64 header = 8;
    if (size == 1) {
      if (offset + 16 > end) break;
      size = be64(data.constData() + offset + 8);
      header = 16;
    } else if (size == 0) {
      size = quint64(end - offset);
    }
    if (size < quint64(header) || size > quint64(end - offset)) break;
    boxes.append({type, offset + header, qint64(size) - header});
    offset += qint64(size);
  }
  return boxes;
}

std::optional<Box> child(const QByteArray &data, const Box &parent,
                         const char *type) {
  for (const Box &box : childBoxes(data, parent.payloadOffset,
                                   parent.payloadOffset + parent.payloadSize)) {
    if (box.type == type) return box;
  }
  return std::nullopt;
}

// Reads the top-level "moov" atom (it may sit after a large "mdat").
QByteArray readMoov(QFile &file) {
  qint64 offset = 0;
  const qint64 fileSize = file.size();
  while (offset + 8 <= fileSize) {
    if (!file.seek(offset)) return {};
    const QByteArray header = file.read(16);
    if (header.size() < 8) return {};
    quint64 size = be32(header.constData());
    qint64 headerSize = 8;
    if (size == 1 && header.size() >= 16) {
      size = be64(header.constData() + 8);
      headerSize = 16;
    } else if (size == 0) {
      size = quint64(fileSize - offset);
    }
    if (size < quint64(headerSize) || size > quint64(fileSize - offset)) return {};
    if (header.mid(4, 4) == "moov") {
      const qint64 payload = qint64(size) - headerSize;
      if (payload <= 0 || payload > 256 * 1024 * 1024) return {};
      file.seek(offset + headerSize);
      return file.read(payload);
    }
    offset += qint64(size);
  }
  return {};
}

void reduce(int &numerator, int &denominator) {
  const int divisor = std::gcd(numerator, denominator);
  if (divisor > 1) {
    numerator /= divisor;
    denominator /= divisor;
  }
}

void probeFrameRateWithDiscoverer(const QString &path, SourceTimecodeInfo &info) {
  if (!gst_is_initialized()) return;
  GError *error = nullptr;
  GstDiscoverer *discoverer = gst_discoverer_new(5 * GST_SECOND, &error);
  if (!discoverer) {
    if (error) g_error_free(error);
    return;
  }
  gchar *uri = gst_filename_to_uri(path.toUtf8().constData(), nullptr);
  GstDiscovererInfo *result =
      uri ? gst_discoverer_discover_uri(discoverer, uri, &error) : nullptr;
  if (error) g_error_free(error);
  g_free(uri);
  if (result) {
    GList *streams = gst_discoverer_info_get_video_streams(result);
    for (GList *it = streams; it; it = it->next) {
      auto *video = GST_DISCOVERER_VIDEO_INFO(it->data);
      if (gst_discoverer_video_info_is_image(video)) continue;
      const guint n = gst_discoverer_video_info_get_framerate_num(video);
      const guint d = gst_discoverer_video_info_get_framerate_denom(video);
      if (n > 0 && d > 0) {
        info.fpsNumerator = int(n);
        info.fpsDenominator = int(d);
        break;
      }
    }
    gst_discoverer_stream_info_list_free(streams);
    gst_discoverer_info_unref(result);
  }
  g_object_unref(discoverer);
}

} // namespace

SourceTimecodeInfo parseQuickTimeTimecode(const QString &path) {
  SourceTimecodeInfo info;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return info;
  const QByteArray moov = readMoov(file);
  if (moov.isEmpty()) return info;
  for (const Box &trak : childBoxes(moov, 0, moov.size())) {
    if (trak.type != "trak") continue;
    const auto mdia = child(moov, trak, "mdia");
    if (!mdia) continue;
    const auto hdlr = child(moov, *mdia, "hdlr");
    const auto mdhd = child(moov, *mdia, "mdhd");
    const auto minf = child(moov, *mdia, "minf");
    if (!hdlr || hdlr->payloadSize < 12 || !minf) continue;
    const QByteArray handler = moov.mid(hdlr->payloadOffset + 8, 4);
    const auto stbl = child(moov, *minf, "stbl");
    if (!stbl) continue;

    if (handler == "vide" && !info.valid() && mdhd && mdhd->payloadSize >= 24) {
      const char *p = moov.constData() + mdhd->payloadOffset;
      const quint32 timescale = p[0] == 1 ? be32(p + 20) : be32(p + 12);
      const auto stts = child(moov, *stbl, "stts");
      if (timescale > 0 && stts && stts->payloadSize >= 16) {
        const char *s = moov.constData() + stts->payloadOffset;
        const quint32 delta = be32(s + 12);
        if (delta > 0 && timescale <= 0x7fffffff && delta <= 0x7fffffff) {
          info.fpsNumerator = int(timescale);
          info.fpsDenominator = int(delta);
          reduce(info.fpsNumerator, info.fpsDenominator);
        }
      }
    } else if (handler == "tmcd" && !info.startFrame) {
      const auto stsd = child(moov, *stbl, "stsd");
      if (!stsd || stsd->payloadSize < 8 + 8 + 8 + 17) continue;
      // stsd: version/flags, entry count, then the first sample entry.
      const char *entry = moov.constData() + stsd->payloadOffset + 8;
      if (QByteArray(entry + 4, 4) != "tmcd") continue;
      const char *tc = entry + 16; // after size, format, reserved(6), dref(2)
      const quint32 flags = be32(tc + 4);
      const quint32 timescale = be32(tc + 8);
      const quint32 frameDuration = be32(tc + 12);
      info.dropFrame = (flags & 0x1) != 0;
      qint64 chunkOffset = -1;
      if (const auto stco = child(moov, *stbl, "stco");
          stco && stco->payloadSize >= 12) {
        chunkOffset = be32(moov.constData() + stco->payloadOffset + 8);
      } else if (const auto co64 = child(moov, *stbl, "co64");
                 co64 && co64->payloadSize >= 16) {
        chunkOffset = qint64(be64(moov.constData() + co64->payloadOffset + 8));
      }
      if (chunkOffset >= 0 && file.seek(chunkOffset)) {
        const QByteArray sample = file.read(4);
        if (sample.size() == 4) info.startFrame = qint64(be32(sample.constData()));
      }
      if (!info.valid() && timescale > 0 && frameDuration > 0 &&
          timescale <= 0x7fffffff && frameDuration <= 0x7fffffff) {
        info.fpsNumerator = int(timescale);
        info.fpsDenominator = int(frameDuration);
        reduce(info.fpsNumerator, info.fpsDenominator);
      }
    }
  }
  return info;
}

SourceTimecodeInfo probeSourceTimecode(const QString &path) {
  if (path.isEmpty()) return {};
  {
    QMutexLocker locker(&cacheMutex);
    const auto found = cache().constFind(path);
    if (found != cache().constEnd()) return *found;
  }
  SourceTimecodeInfo info = parseQuickTimeTimecode(path);
  if (!info.valid()) {
    const SourceTimecodeInfo tc = info;
    probeFrameRateWithDiscoverer(path, info);
    info.startFrame = tc.startFrame;
    info.dropFrame = tc.dropFrame;
  }
  QMutexLocker locker(&cacheMutex);
  cache().insert(path, info);
  return info;
}

std::optional<SourceTimecodeInfo> cachedSourceTimecode(const QString &path) {
  QMutexLocker locker(&cacheMutex);
  const auto found = cache().constFind(path);
  if (found == cache().constEnd()) return std::nullopt;
  return *found;
}

QString formatClockTime(qint64 ms) {
  const qint64 totalCentiseconds = (std::max)(ms, qint64{0}) / 10;
  const qint64 totalSeconds = totalCentiseconds / 100;
  return QStringLiteral("%1:%2:%3.%4")
      .arg(totalSeconds / 3600, 2, 10, QLatin1Char('0'))
      .arg((totalSeconds / 60) % 60, 2, 10, QLatin1Char('0'))
      .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'))
      .arg(totalCentiseconds % 100, 2, 10, QLatin1Char('0'));
}

QString formatSourceTimecode(qint64 positionMs, const SourceTimecodeInfo &info,
                             bool includeStart) {
  if (!info.valid()) return formatClockTime(positionMs);
  const long double fps =
      static_cast<long double>(info.fpsNumerator) / info.fpsDenominator;
  const int base = int(std::lround(double(fps)));
  if (base <= 0) return formatClockTime(positionMs);
  const qint64 frameIndex = static_cast<qint64>(std::floor(
      static_cast<long double>((std::max)(positionMs, qint64{0})) * fps /
          1000.0L + 1e-3L));
  qint64 total = frameIndex + (includeStart && info.startFrame ? *info.startFrame : 0);
  const bool drop = info.dropFrame && (base == 30 || base == 60);
  if (drop) {
    const qint64 dropFrames = base == 30 ? 2 : 4;
    const qint64 perMinute = qint64(base) * 60 - dropFrames;
    const qint64 perTenMinutes = qint64(base) * 600 - dropFrames * 9;
    const qint64 tens = total / perTenMinutes;
    const qint64 rest = total % perTenMinutes;
    total += dropFrames * 9 * tens;
    if (rest > dropFrames) total += dropFrames * ((rest - dropFrames) / perMinute);
  }
  const qint64 frames = total % base;
  const qint64 seconds = total / base;
  return QStringLiteral("%1:%2:%3%4%5")
      .arg((seconds / 3600) % 24, 2, 10, QLatin1Char('0'))
      .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'))
      .arg(drop ? QLatin1Char(';') : QLatin1Char(':'))
      .arg(frames, 2, 10, QLatin1Char('0'));
}

qint64 frameStepTargetMs(qint64 positionMs, int frameCount, int fpsNumerator,
                         int fpsDenominator) {
  if (fpsNumerator <= 0 || fpsDenominator <= 0) {
    return (std::max)(qint64{0}, positionMs + qint64(frameCount) * 33);
  }
  const long double frameIndex =
      static_cast<long double>((std::max)(positionMs, qint64{0})) *
      fpsNumerator / (1000.0L * fpsDenominator);
  const qint64 target = (std::max)(
      qint64{0}, qint64(std::llround(frameIndex)) + qint64(frameCount));
  return static_cast<qint64>(std::ceil(static_cast<long double>(target) *
                                       1000.0L * fpsDenominator / fpsNumerator));
}

ShowTimeCount showTimeCount(qint64 positionMs, qint64 startMs, qint64 endMs,
                            bool remaining) {
  ShowTimeCount count;
  if (positionMs < startMs) {
    count.valueMs = startMs - positionMs;
    count.beforeStart = true;
    return count;
  }
  count.pastEnd = positionMs > endMs;
  count.valueMs = remaining ? (count.pastEnd ? positionMs - endMs : endMs - positionMs)
                            : positionMs - startMs;
  return count;
}

DeckTimeMode nextDeckTimeMode(DeckTimeMode mode) {
  switch (mode) {
  case DeckTimeMode::Remaining: return DeckTimeMode::Elapsed;
  case DeckTimeMode::Elapsed: return DeckTimeMode::SourceTimecode;
  case DeckTimeMode::SourceTimecode: return DeckTimeMode::Remaining;
  }
  return DeckTimeMode::Remaining;
}

void requestSourceTimecode(const QString &path, QObject *context,
                           std::function<void(const SourceTimecodeInfo &)> done) {
  if (path.isEmpty() || !context || !done) return;
  if (const auto cached = cachedSourceTimecode(path)) {
    done(*cached);
    return;
  }
  QPointer<QObject> guard(context);
  QThreadPool::globalInstance()->start([path, guard, done = std::move(done)] {
    const SourceTimecodeInfo info = probeSourceTimecode(path);
    // VidDeck 1.14.1: the panel may be deleted on the GUI thread at any
    // moment; post to the application object and test the guard there.
    QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, done, info] {
      if (guard) done(info);
    }, Qt::QueuedConnection);
  });
}

} // namespace vtrpon
