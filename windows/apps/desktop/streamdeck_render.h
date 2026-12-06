#pragma once

// VidDeck 1.15: Stream Deck key / screen images (QPainter) and their device
// encoding (orientation, BMP or JPEG).

#include "streamdeck_protocol.h"

#include <QImage>
#include <QString>
#include <QStringList>

namespace vtrpon::streamDeck {

// Playout state the keys show. Volumes are fader values in 0.1 dB
// (audioFaderScale: -960 is silence).
struct DeckState {
  bool onAir = false;          // an item is ON AIR
  bool playing = false;        // ON AIR is playing (else paused)
  bool ftb = false;
  bool itemMuted = false;
  bool standbyReady = false;   // the selected item is cued and ready to TAKE
  QString onAirName;
  QString selectedName;
  qint64 remainingMs = -1;     // ON AIR remaining time, -1 when unknown
  int itemVolume = 0;
  int masterVolume = 0;
  int editVolume = 0;
  bool operator==(const DeckState &) const = default;
};

struct PageInfo {
  int index = 0;
  int count = 1;
};

QString formatRemaining(qint64 milliseconds);
QString formatVolume(int value);

// Square key image in display orientation (as it looks on the device).
QImage renderKey(const QString &actionId, const DeckState &state, const PageInfo &page,
                 int pixels);
// Neo info screen: ON AIR name and remaining time.
QImage renderInfoScreen(const DeckState &state, const QSize &size);
// Plus touch strip: one segment per dial (name and value) under an ON AIR band.
QImage renderTouchStrip(const QStringList &dialIds, const DeckState &state, const QSize &size);

// Device bytes for a display-orientation image.
QByteArray encodeKeyImage(const ModelInfo &model, const QImage &image);
QByteArray encodeScreenImage(const ModelInfo &model, const QImage &image);
// 24-bit bottom-up BMP (54-byte header), as the Mini expects.
QByteArray encodeBmp(const QImage &image);
// Applies PIL's rotate(degrees counter-clockwise) then the flips.
QImage toDeviceOrientation(const QImage &image, int rotation, bool flipHorizontal,
                           bool flipVertical);

} // namespace vtrpon::streamDeck
