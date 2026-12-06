// VidDeck 1.25: MULTI row timeline (placement of OUT 1 / OUT 2 / OUT 3 clips)
// and the project file keys of the row timing.
#include "multi_row_timeline.h"
#include "playlist_document_io.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <iostream>

namespace {
int failures = 0;
void check(bool condition, const char *message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}

vtrpon::RowTimeline makeRow(qint64 out1, qint64 out2, PlaylistRowTiming mode2, qint64 start2,
                            qint64 out3 = -2) {
  vtrpon::RowTimeline timeline;
  timeline.active = true;
  timeline.clips[0] = {true, false, out1, PlaylistRowTiming::Once, 0};
  timeline.clips[1] = {true, false, out2, mode2, start2};
  if (out3 != -2) timeline.clips[2] = {true, false, out3, PlaylistRowTiming::Once, 0};
  timeline.finish();
  return timeline;
}

void placementCases() {
  // OUT 1 longest (60 s), OUT 2 20 s once from 10 s.
  auto row = makeRow(60000, 20000, PlaylistRowTiming::Once, 10000);
  check(row.lengthMs == 60000 && row.longest == 0, "longest is OUT 1");
  auto p = vtrpon::placeRowClip(row, 1, 5000);
  check(!p.visible && p.beforeStart && p.spanPositionMs == -5000, "before start: black, -5 s");
  p = vtrpon::placeRowClip(row, 1, 15000);
  check(p.visible && p.offsetMs == 5000 && p.spanPositionMs == 5000 && p.spanDurationMs == 20000,
        "inside span: offset 5 s");
  p = vtrpon::placeRowClip(row, 1, 30000);
  check(!p.visible && p.afterEnd && p.offsetMs == 20000, "after span: black");
  p = vtrpon::placeRowClip(row, 0, 42000);
  check(p.visible && p.offsetMs == 42000, "longest plays from 0");

  // Start beyond the end of the row is clamped so the clip still fits.
  row = makeRow(60000, 20000, PlaylistRowTiming::Once, 55000);
  check(vtrpon::rowClipStartMs(row, 1) == 40000, "start clamped to row - clip");

  // Repeat loops for the whole row; the counter counts the row.
  row = makeRow(60000, 20000, PlaylistRowTiming::Repeat, 7000);
  p = vtrpon::placeRowClip(row, 1, 45000);
  check(p.visible && p.loops && p.offsetMs == 5000 && p.spanDurationMs == 60000, "repeat: 45 s -> 5 s");

  // OUT 2 longer than OUT 1: OUT 2 sets the row, OUT 1 follows its timing.
  row = makeRow(10000, 30000, PlaylistRowTiming::Once, 0);
  check(row.lengthMs == 30000 && row.longest == 1, "OUT 2 longest");
  p = vtrpon::placeRowClip(row, 0, 12000);
  check(!p.visible && p.afterEnd, "OUT 1 once from 0: black after 10 s");
  p = vtrpon::placeRowClip(row, 1, 12000);
  check(p.visible && p.offsetMs == 12000, "OUT 2 longest from 0");

  // A tie: OUT 1 wins (normal ON AIR, no row clock).
  row = makeRow(30000, 30000, PlaylistRowTiming::Once, 5000);
  check(row.longest == 0, "tie -> OUT 1");
  p = vtrpon::placeRowClip(row, 1, 1000);
  check(p.visible && p.offsetMs == 1000, "tie: OUT 2 is treated as longest");

  // Unknown length: plays like the longest (old behaviour), not black.
  row = makeRow(30000, -1, PlaylistRowTiming::Once, 5000);
  p = vtrpon::placeRowClip(row, 1, 1000);
  check(p.visible && p.offsetMs == 1000, "unknown length: from 0");

  // Still image: never seeked.
  row = makeRow(30000, 5000, PlaylistRowTiming::Repeat, 0);
  row.clips[1].still = true;
  p = vtrpon::placeRowClip(row, 1, 12000);
  check(p.visible && p.offsetMs == 0, "still repeat: shown, offset 0");

  // Absent clip.
  row = makeRow(30000, 5000, PlaylistRowTiming::Once, 0, -2);
  p = vtrpon::placeRowClip(row, 2, 1000);
  check(!p.visible, "absent clip: black");
}

void documentKeys() {
  PlaylistModelSnapshot snapshot;
  PlaylistState playlist;
  playlist.number = 1;
  snapshot.playlists.append(playlist);
  PlaylistState aux;
  aux.number = 2;
  aux.auxOutput = 2;
  snapshot.playlists.append(aux);
  PlaylistItemState main;
  main.id = 1;
  main.playlistNumber = 1;
  main.filePath = QStringLiteral("C:/a.mp4");
  main.displayName = QStringLiteral("a.mp4");
  main.mediaType = PlaylistMediaType::Video;
  PlaylistItemState cell = main;
  cell.id = 2;
  cell.playlistNumber = 2;
  cell.rowItemId = 1;
  cell.settings.rowTiming = PlaylistRowTiming::Repeat;
  cell.settings.rowStartMs = 12345;
  snapshot.items = {main, cell};
  snapshot.nextItemId = 3;
  QString error;
  const QByteArray json = PlaylistDocumentIo::toJson(snapshot);
  const auto read = PlaylistDocumentIo::fromJson(json, &error);
  check(read.has_value(), "document parses");
  if (!read) {
    std::cerr << error.toStdString() << std::endl;
    return;
  }
  check(read->items.size() == 2, "two clips");
  if (read->items.size() != 2) return;
  const PlaylistItemState &readCell = read->items.at(1);
  check(readCell.settings.rowTiming == PlaylistRowTiming::Repeat && readCell.settings.rowStartMs == 12345,
        "row keys read back");
  check(readCell.rowItemId == 1, "row link read back");
  check(read->items.at(0).settings.rowTiming == PlaylistRowTiming::Once &&
        read->items.at(0).settings.rowStartMs == 0, "defaults read back");
  // Defaults are not written: one rowTiming / rowStartMs key in the document.
  check(json.count("\"rowTiming\"") == 1 && json.count("\"rowStartMs\"") == 1, "defaults omitted");
}
} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  placementCases();
  documentKeys();
  if (failures == 0) std::cout << "multi-row-timeline: all passed\n";
  return failures == 0 ? 0 : 1;
}
