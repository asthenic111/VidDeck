#include "streamdeck_render.h"

#include "audio_fader_scale.h"
#include "streamdeck_settings.h"

#include <QBuffer>
#include <QDebug>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QImageWriter>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace vtrpon::streamDeck {
namespace {
// VidDeck dark / teal look (settings.qss and the controller skins).
const QColor kBackground(0x1c, 0x1f, 0x24);
const QColor kFace(0x25, 0x29, 0x30);
const QColor kText(0xff, 0xff, 0xff);
const QColor kDimText(0x6b, 0x70, 0x79);
const QColor kTeal(0x2b, 0xd1, 0xbe);
const QColor kTealDark(0x14, 0x85, 0x7a);
const QColor kRed(0xd3, 0x2f, 0x2f);
const QColor kAmber(0xf5, 0xa6, 0x23);
const QColor kGreen(0x2e, 0x9d, 0x4f);

enum class Glyph { None, Play, Pause, Up, Down, Left, Right };

struct KeyLook {
  QString top;      // small line above the title
  QString title;    // main label (one or two words)
  QString detail;   // small line below (time, name, page)
  QColor background = kFace;
  QColor foreground = kText;
  QColor border = Qt::transparent;
  Glyph glyph = Glyph::None;
  bool dim = false;
  bool wrapDetail = false;
};

QFont labelFont(int pixelSize, bool bold) {
  QFont font(QStringLiteral("Segoe UI"));
  font.setPixelSize(std::max(1, pixelSize));
  font.setBold(bold);
  font.setStyleStrategy(QFont::PreferAntialias);
  return font;
}

// Largest bold font (one or two lines) that fits the width.
QFont fittedFont(const QString &text, int width, int maximum, int minimum, QStringList *lines) {
  const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
  for (int size = maximum; size >= minimum; --size) {
    const QFont font = labelFont(size, true);
    const QFontMetrics metrics(font);
    if (metrics.horizontalAdvance(text) <= width) {
      *lines = {text};
      return font;
    }
    if (words.size() >= 2) {
      // Split near the middle into two lines.
      for (int split = 1; split < words.size(); ++split) {
        const QString first = words.mid(0, split).join(QLatin1Char(' '));
        const QString second = words.mid(split).join(QLatin1Char(' '));
        if (metrics.horizontalAdvance(first) <= width && metrics.horizontalAdvance(second) <= width) {
          *lines = {first, second};
          return font;
        }
      }
    }
  }
  const QFont font = labelFont(minimum, true);
  *lines = {QFontMetrics(font).elidedText(text, Qt::ElideRight, width)};
  return font;
}

void drawGlyph(QPainter &painter, Glyph glyph, const QRectF &box, const QColor &color) {
  if (glyph == Glyph::None) return;
  painter.save();
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  const qreal s = std::min(box.width(), box.height());
  const QPointF c = box.center();
  QPainterPath path;
  switch (glyph) {
  case Glyph::Play:
    path.moveTo(c.x() - s * 0.38, c.y() - s * 0.45);
    path.lineTo(c.x() + s * 0.45, c.y());
    path.lineTo(c.x() - s * 0.38, c.y() + s * 0.45);
    break;
  case Glyph::Pause:
    path.addRect(QRectF(c.x() - s * 0.42, c.y() - s * 0.45, s * 0.3, s * 0.9));
    path.addRect(QRectF(c.x() + s * 0.12, c.y() - s * 0.45, s * 0.3, s * 0.9));
    break;
  case Glyph::Up:
    path.moveTo(c.x(), c.y() - s * 0.4);
    path.lineTo(c.x() + s * 0.5, c.y() + s * 0.35);
    path.lineTo(c.x() - s * 0.5, c.y() + s * 0.35);
    break;
  case Glyph::Down:
    path.moveTo(c.x(), c.y() + s * 0.4);
    path.lineTo(c.x() + s * 0.5, c.y() - s * 0.35);
    path.lineTo(c.x() - s * 0.5, c.y() - s * 0.35);
    break;
  case Glyph::Left:
    path.moveTo(c.x() - s * 0.4, c.y());
    path.lineTo(c.x() + s * 0.35, c.y() - s * 0.5);
    path.lineTo(c.x() + s * 0.35, c.y() + s * 0.5);
    break;
  case Glyph::Right:
    path.moveTo(c.x() + s * 0.4, c.y());
    path.lineTo(c.x() - s * 0.35, c.y() - s * 0.5);
    path.lineTo(c.x() - s * 0.35, c.y() + s * 0.5);
    break;
  case Glyph::None:
    break;
  }
  path.closeSubpath();
  painter.drawPath(path);
  painter.restore();
}

const QHash<QString, QPair<QString, QString>> &shortLabels() {
  // Broadcast terms stay in English on the keys, as on the VidDeck buttons.
  static const QHash<QString, QPair<QString, QString>> labels{
      {QStringLiteral("OffAir"), {QStringLiteral("OFF AIR"), {}}},
      {QStringLiteral("ToggleFtb"), {QStringLiteral("FTB"), {}}},
      {QStringLiteral("ToggleItemMute"), {QStringLiteral("MUTE"), QStringLiteral("CLIP")}},
      {QStringLiteral("ItemFadeIn"), {QStringLiteral("F/I"), QStringLiteral("CLIP")}},
      {QStringLiteral("ItemFadeOut"), {QStringLiteral("F/O"), QStringLiteral("CLIP")}},
      {QStringLiteral("MasterFadeIn"), {QStringLiteral("F/I"), QStringLiteral("MASTER")}},
      {QStringLiteral("MasterFadeOut"), {QStringLiteral("F/O"), QStringLiteral("MASTER")}},
      {QStringLiteral("TogglePfl"), {QStringLiteral("PFL"), {}}},
      {QStringLiteral("LoadEdit"), {QStringLiteral("EDIT"), QStringLiteral("LOAD")}},
      {QStringLiteral("OnAirFrameBack"), {QStringLiteral("-1F"), QStringLiteral("ON AIR")}},
      {QStringLiteral("OnAirFrameForward"), {QStringLiteral("+1F"), QStringLiteral("ON AIR")}},
      {QStringLiteral("EditPlay"), {QStringLiteral("PLAY"), QStringLiteral("EDIT")}},
      {QStringLiteral("EditPause"), {QStringLiteral("PAUSE"), QStringLiteral("EDIT")}},
      {QStringLiteral("IncreaseItemVolume"), {QStringLiteral("+1 dB"), QStringLiteral("CLIP")}},
      {QStringLiteral("DecreaseItemVolume"), {QStringLiteral("-1 dB"), QStringLiteral("CLIP")}},
      {QStringLiteral("IncreaseMasterVolume"), {QStringLiteral("+1 dB"), QStringLiteral("MASTER")}},
      {QStringLiteral("DecreaseMasterVolume"), {QStringLiteral("-1 dB"), QStringLiteral("MASTER")}},
      {QStringLiteral("PlaylistRepeatAll"), {QStringLiteral("REPEAT"), QStringLiteral("PLAYLIST")}},
      {QStringLiteral("PlaylistPlayOnce"), {QStringLiteral("ONCE"), QStringLiteral("PLAYLIST")}},
      {QStringLiteral("OpenSettings"), {QStringLiteral("SETUP"), {}}},
  };
  return labels;
}

KeyLook lookFor(const QString &id, const DeckState &state, const PageInfo &page) {
  KeyLook look;
  if (id.isEmpty() || id == streamDeckSettings::noneId()) {
    look.background = Qt::black;
    return look;
  }
  if (id == QLatin1StringView("TakeOnAir")) {
    look.title = QStringLiteral("TAKE");
    if (state.onAir) {
      look.background = kRed;
      look.top = QStringLiteral("ON AIR");
      look.detail = formatRemaining(state.remainingMs);
    } else {
      look.top = state.standbyReady ? QStringLiteral("READY") : QString();
      look.detail = state.selectedName;
    }
    if (state.standbyReady) look.border = kTeal;
    return look;
  }
  if (id == QLatin1StringView("ToggleOnAirPlayback")) {
    if (!state.onAir) {
      look.title = QStringLiteral("PLAY");
      look.glyph = Glyph::Play;
      look.dim = true;
    } else if (state.playing) {
      look.title = QStringLiteral("PLAY");
      look.glyph = Glyph::Play;
      look.background = kGreen;
    } else {
      look.title = QStringLiteral("PAUSE");
      look.glyph = Glyph::Pause;
      look.background = kAmber;
      look.foreground = Qt::black;
    }
    return look;
  }
  if (id == QLatin1StringView("SelectNextItem") || id == QLatin1StringView("SelectNextItemTab") ||
      id == QLatin1StringView("SelectPreviousItem") || id == QLatin1StringView("SelectPreviousItemTab")) {
    const bool next = id.startsWith(QLatin1StringView("SelectNext"));
    look.title = next ? QStringLiteral("NEXT") : QStringLiteral("PREV");
    look.glyph = next ? Glyph::Down : Glyph::Up;
    look.detail = state.selectedName.isEmpty() ? QString(QChar(0x2014)) : state.selectedName;
    look.wrapDetail = true;
    return look;
  }
  if (id == streamDeckSettings::pageNextId() || id == streamDeckSettings::pagePreviousId()) {
    const bool next = id == streamDeckSettings::pageNextId();
    look.title = QStringLiteral("PAGE");
    look.glyph = next ? Glyph::Right : Glyph::Left;
    look.detail = QStringLiteral("%1/%2").arg(page.index + 1).arg(page.count);
    look.dim = page.count <= 1;
    return look;
  }
  if (id.startsWith(QLatin1StringView("ActivatePlaylist"))) {
    look.top = QStringLiteral("PLAYLIST");
    look.title = id.mid(16);
    return look;
  }
  if (id.startsWith(QLatin1StringView("SelectItem"))) {
    look.top = QStringLiteral("ITEM");
    look.title = id.mid(10);
    return look;
  }
  if (const auto label = shortLabels().constFind(id); label != shortLabels().constEnd()) {
    look.title = label->first;
    look.top = label->second;
  } else {
    look.detail = streamDeckSettings::actionLabel(id);
    look.wrapDetail = true;
  }
  if (id == QLatin1StringView("OffAir")) look.dim = !state.onAir;
  if (id == QLatin1StringView("ToggleFtb") && state.ftb) {
    look.background = kAmber;
    look.foreground = Qt::black;
  }
  if (id == QLatin1StringView("ToggleItemMute") && state.itemMuted) look.background = kRed;
  return look;
}
} // namespace

QString formatRemaining(qint64 milliseconds) {
  if (milliseconds < 0) return QStringLiteral("--:--");
  const qint64 seconds = (milliseconds + 999) / 1000;
  if (seconds >= 3600)
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600).arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
  return QStringLiteral("%1:%2").arg(seconds / 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString formatVolume(int value) {
  if (value <= audioFaderScale::silence) return QStringLiteral("-inf dB");
  return QStringLiteral("%1 dB").arg(value / 10.0, 0, 'f', 1);
}

QImage renderKey(const QString &actionId, const DeckState &state, const PageInfo &page, int pixels) {
  QImage image(pixels, pixels, QImage::Format_RGB32);
  const KeyLook look = lookFor(actionId, state, page);
  image.fill(look.background);
  if (look.background == QColor(Qt::black) && look.title.isEmpty() && look.detail.isEmpty())
    return image;
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  const int margin = std::max(3, pixels / 18);
  const QColor foreground = look.dim ? kDimText : look.foreground;
  if (look.border.alpha() > 0) {
    QPen pen(look.border, std::max(3, pixels / 20));
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const qreal half = pen.widthF() / 2;
    painter.drawRect(QRectF(half, half, pixels - pen.widthF(), pixels - pen.widthF()));
  }
  const int width = pixels - margin * 2;
  const int smallSize = std::max(10, pixels * 15 / 100);
  const QFont small = labelFont(smallSize, true);
  const QFontMetrics smallMetrics(small);
  int top = margin;
  int bottom = pixels - margin;
  const QColor secondary = look.dim ? kDimText
      : look.foreground == QColor(Qt::black) ? QColor(Qt::black) : QColor(0xc8, 0xcc, 0xd2);
  if (!look.top.isEmpty()) {
    painter.setPen(look.top == QLatin1StringView("READY") ? kTeal
                   : look.top == QLatin1StringView("ON AIR") ? kText : secondary);
    painter.setFont(small);
    painter.drawText(QRect(margin, top, width, smallMetrics.height()), Qt::AlignHCenter | Qt::AlignVCenter,
                     smallMetrics.elidedText(look.top, Qt::ElideRight, width));
    top += smallMetrics.height();
  }
  QStringList detailLines;
  if (!look.detail.isEmpty()) {
    if (look.wrapDetail && look.title.isEmpty()) {
      // Long translated names: up to three wrapped lines filling the key.
      const QFont font = labelFont(smallSize, true);
      const QFontMetrics metrics(font);
      QStringList lines;
      QString remaining = look.detail;
      while (!remaining.isEmpty() && lines.size() < 3) {
        int count = remaining.size();
        while (count > 1 && metrics.horizontalAdvance(remaining.left(count)) > width) --count;
        if (count < remaining.size()) {
          const int space = remaining.left(count + 1).lastIndexOf(QLatin1Char(' '));
          if (space > 0) count = space;
        }
        lines.append(remaining.left(count).trimmed());
        remaining = remaining.mid(count).trimmed();
      }
      if (!remaining.isEmpty() && !lines.isEmpty())
        lines.last() = metrics.elidedText(lines.last() + QLatin1Char(' ') + remaining, Qt::ElideRight, width);
      painter.setFont(font);
      painter.setPen(foreground);
      const int height = metrics.height() * int(lines.size());
      int y = (pixels - height) / 2;
      for (const auto &line : lines) {
        painter.drawText(QRect(margin, y, width, metrics.height()), Qt::AlignHCenter | Qt::AlignVCenter, line);
        y += metrics.height();
      }
      return image;
    }
    detailLines.append(smallMetrics.elidedText(look.detail, Qt::ElideRight, width));
    bottom -= smallMetrics.height();
    painter.setFont(small);
    painter.setPen(secondary);
    painter.drawText(QRect(margin, bottom, width, smallMetrics.height()), Qt::AlignHCenter | Qt::AlignVCenter,
                     detailLines.first());
  }
  QRect middle(margin, top, width, std::max(1, bottom - top));
  if (look.glyph != Glyph::None) {
    const int glyphSize = std::min(middle.height() / 2, pixels / 4);
    const QRect glyphBox(middle.center().x() - glyphSize / 2, middle.top() + std::max(1, pixels / 24),
                         glyphSize, glyphSize);
    drawGlyph(painter, look.glyph, glyphBox, foreground);
    middle.setTop(glyphBox.bottom() + std::max(1, pixels / 30));
  }
  if (!look.title.isEmpty()) {
    QStringList lines;
    const int maximum = std::min(pixels * 30 / 100, std::max(smallSize, middle.height() * 80 / 100));
    const QFont font = fittedFont(look.title, width, maximum, smallSize, &lines);
    painter.setFont(font);
    painter.setPen(foreground);
    painter.drawText(middle, Qt::AlignCenter, lines.join(QLatin1Char('\n')));
  }
  return image;
}

QImage renderInfoScreen(const DeckState &state, const QSize &size) {
  QImage image(size, QImage::Format_RGB32);
  image.fill(state.onAir ? QColor(0x3a, 0x0d, 0x0d) : kBackground);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::TextAntialiasing);
  const int margin = 6;
  const int half = size.height() / 2;
  const QFont tag = labelFont(size.height() * 30 / 100, true);
  painter.setFont(tag);
  painter.setPen(state.onAir ? QColor(0xff, 0x6b, 0x6b) : kDimText);
  painter.drawText(QRect(margin, 0, size.width() / 2, half), Qt::AlignLeft | Qt::AlignVCenter,
                   state.onAir ? QStringLiteral("ON AIR") : QStringLiteral("STANDBY"));
  painter.setFont(labelFont(size.height() * 40 / 100, true));
  painter.setPen(kText);
  painter.drawText(QRect(size.width() / 2, 0, size.width() / 2 - margin, half + 2), Qt::AlignRight | Qt::AlignVCenter,
                   state.onAir ? formatRemaining(state.remainingMs) : QString());
  const QFont nameFont = labelFont(size.height() * 30 / 100, false);
  painter.setFont(nameFont);
  const QString name = state.onAir ? state.onAirName : state.selectedName;
  painter.drawText(QRect(margin, half, size.width() - margin * 2, size.height() - half),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(nameFont).elidedText(name.isEmpty() ? QString(QChar(0x2014)) : name,
                                                     Qt::ElideRight, size.width() - margin * 2));
  return image;
}

QImage renderTouchStrip(const QStringList &dialIds, const DeckState &state, const QSize &size) {
  QImage image(size, QImage::Format_RGB32);
  image.fill(Qt::black);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::TextAntialiasing);
  const int band = size.height() * 26 / 100;
  painter.fillRect(QRect(0, 0, size.width(), band), state.onAir ? kRed : kBackground);
  painter.setFont(labelFont(band * 70 / 100, true));
  painter.setPen(state.onAir ? kText : kDimText);
  const QString status = state.onAir
      ? QStringLiteral("ON AIR  %1   %2").arg(formatRemaining(state.remainingMs), state.onAirName)
      : QStringLiteral("STANDBY   %1").arg(state.selectedName);
  painter.drawText(QRect(10, 0, size.width() - 20, band), Qt::AlignLeft | Qt::AlignVCenter,
                   painter.fontMetrics().elidedText(status, Qt::ElideRight, size.width() - 20));
  const int segments = std::max<int>(1, int(dialIds.size()));
  const int segmentWidth = size.width() / segments;
  for (int index = 0; index < dialIds.size(); ++index) {
    const QRect area(index * segmentWidth, band, segmentWidth, size.height() - band);
    const QString &id = dialIds.at(index);
    painter.fillRect(area.adjusted(2, 3, -2, -2), kFace);
    if (id == streamDeckSettings::noneId()) continue;
    int value = 0;
    QString name;
    if (id == QLatin1StringView("ItemVolume")) { value = state.itemVolume; name = QStringLiteral("CLIP"); }
    else if (id == QLatin1StringView("MasterVolume")) { value = state.masterVolume; name = QStringLiteral("MASTER"); }
    else if (id == QLatin1StringView("EditVolume")) { value = state.editVolume; name = QStringLiteral("EDIT"); }
    const bool muted = id == QLatin1StringView("ItemVolume") && state.itemMuted;
    painter.setFont(labelFont(area.height() * 26 / 100, true));
    painter.setPen(kTeal);
    painter.drawText(area.adjusted(10, 4, -10, -area.height() / 2), Qt::AlignLeft | Qt::AlignVCenter, name);
    painter.setFont(labelFont(area.height() * 36 / 100, true));
    painter.setPen(muted ? QColor(0xff, 0x6b, 0x6b) : kText);
    painter.drawText(area.adjusted(10, area.height() / 2 - 4, -10, -4), Qt::AlignRight | Qt::AlignVCenter,
                     muted ? QStringLiteral("MUTE") : formatVolume(value));
    // Fader position bar.
    const double position = audioFaderScale::positionForValue(value);
    const QRect bar(area.left() + 10, area.bottom() - 6, area.width() - 20, 3);
    painter.fillRect(bar, QColor(0x3e, 0x43, 0x4c));
    painter.fillRect(QRect(bar.left(), bar.top(), int(bar.width() * position), bar.height()), kTealDark);
  }
  return image;
}

QImage toDeviceOrientation(const QImage &image, int rotation, bool flipHorizontal, bool flipVertical) {
  QImage result = image;
  if (rotation % 360) {
    // PIL rotates counter-clockwise; QTransform::rotate is clockwise on screen.
    result = result.transformed(QTransform().rotate(-rotation));
  }
  if (flipHorizontal || flipVertical) result = result.mirrored(flipHorizontal, flipVertical);
  return result;
}

QByteArray encodeBmp(const QImage &source) {
  const QImage image = source.convertToFormat(QImage::Format_RGB888);
  const int width = image.width();
  const int height = image.height();
  const int stride = (width * 3 + 3) & ~3;
  const int pixelBytes = stride * height;
  QByteArray data(54 + pixelBytes, '\0');
  auto put16 = [&data](int offset, quint16 value) {
    data[offset] = char(value & 0xff); data[offset + 1] = char(value >> 8);
  };
  auto put32 = [&data](int offset, quint32 value) {
    for (int i = 0; i < 4; ++i) data[offset + i] = char((value >> (8 * i)) & 0xff);
  };
  data[0] = 'B'; data[1] = 'M';
  put32(2, quint32(data.size()));
  put32(10, 54);
  put32(14, 40);
  put32(18, quint32(width));
  put32(22, quint32(height));   // positive: bottom-up rows
  put16(26, 1);
  put16(28, 24);
  put32(34, quint32(pixelBytes));
  put32(38, 2835);              // 72 dpi
  put32(42, 2835);
  for (int y = 0; y < height; ++y) {
    const uchar *line = image.constScanLine(height - 1 - y);
    char *out = data.data() + 54 + y * stride;
    for (int x = 0; x < width; ++x) {
      out[x * 3] = char(line[x * 3 + 2]);      // B
      out[x * 3 + 1] = char(line[x * 3 + 1]);  // G
      out[x * 3 + 2] = char(line[x * 3]);      // R
    }
  }
  return data;
}

namespace {
QByteArray encodeJpeg(const QImage &image) {
  QByteArray data;
  QBuffer buffer(&data);
  buffer.open(QIODevice::WriteOnly);
  QImageWriter writer(&buffer, "jpg");
  writer.setQuality(90);
  if (!writer.write(image.convertToFormat(QImage::Format_RGB888))) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      qWarning().noquote() << "STREAMDECK JPEG encoding failed:" << writer.errorString();
    }
    return {};
  }
  return data;
}
} // namespace

QByteArray encodeKeyImage(const ModelInfo &model, const QImage &image) {
  QImage scaled = image.size() == QSize(model.keyPixels, model.keyPixels)
      ? image : image.scaled(model.keyPixels, model.keyPixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  const QImage oriented = toDeviceOrientation(scaled, model.keyRotation, model.keyFlipHorizontal,
                                              model.keyFlipVertical);
  return model.keyFormat == ImageFormat::Bmp ? encodeBmp(oriented) : encodeJpeg(oriented);
}

QByteArray encodeScreenImage(const ModelInfo &model, const QImage &image) {
  if (model.screenSize.isEmpty()) return {};
  QImage scaled = image.size() == model.screenSize
      ? image : image.scaled(model.screenSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  if (model.screenFlip) scaled = scaled.mirrored(true, true);
  return encodeJpeg(scaled);
}

} // namespace vtrpon::streamDeck
