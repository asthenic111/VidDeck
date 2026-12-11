#include "network_video_settings_page.h"
#include <QDoubleSpinBox>
#include <QMenu>
#include <QAction>
#include "playlist_model.h"
#include "playlist_panel.h"
#include "playlist_thumbnail_store.h"
#include "media_thumbnailer.h"
#include "playlist_view_roles.h"
#include "controller_scaling.h"
#include "controller_window_scaling.h"
#include <QVBoxLayout>
#include "controller_settings_dialog.h"
#include "controller_settings.h"
#include "settings_style.h"
#include "addon_management_page.h"
#include "addon_runtime_guidance.h"
#include "addon_runtime_initialization.h"
#include <QPointer>
#include "skins/controller_skin.h"
#include "view_menu_controller.h"
#include "video_output_settings.h"
#include "screen_display_name.h"
#include <QMenuBar>
#include "controller_settings_io.h"
#include "controller_shortcut_settings.h"
#include <QKeySequenceEdit>
#include <QTableWidget>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include "audio_output_settings.h"
#include "switcher_control.h"
#include "switcher_check_window.h"
#include "user_info.h"

#include <QApplication>
#include <QAction>
#include <QWindow>
#include <QScreen>
#include <QContextMenuEvent>
#include <QCheckBox>
#include <QSpinBox>
#include <QSlider>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontComboBox>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QScopeGuard>
#include <QScrollBar>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>
#include <QToolButton>
#include <QTranslator>
#include <QUrl>
#include <QUrlQuery>
#include <QElapsedTimer>
#include <QThread>
#include <QProcessEnvironment>

#include <array>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>

namespace {

constexpr int kCompactDurationWidth = 41;

bool waitForAvailability(PlaylistModel &model, quint64 id, bool offline) {
  QElapsedTimer timer;
  timer.start();
  while (model.itemMediaOffline(id) != offline && timer.elapsed() < 2000) {
    QApplication::processEvents();
    QThread::msleep(1);
  }
  return model.itemMediaOffline(id) == offline;
}

bool check(bool condition, const char *expression, int line) {
  if (condition) {
    return true;
  }
  std::fprintf(stderr, "line %d: check failed: %s\n", line, expression);
  return false;
}

#define CHECK(expression)                                                       \
  do {                                                                          \
    if (!check((expression), #expression, __LINE__)) {                          \
      return 1;                                                                 \
    }                                                                           \
  } while (false)

bool createImageFile(QTemporaryFile &file, const QColor &color) {
  if (!file.open()) {
    return false;
  }
  const QString path = file.fileName();
  file.close();
  QImage image(32, 18, QImage::Format_RGB32);
  image.fill(color);
  return image.save(path, "PNG");
}

template <typename Predicate>
int matchingPixelCount(const QImage &image, const QRect &rect,
                       Predicate predicate) {
  int count = 0;
  const QRect bounded = rect.intersected(image.rect());
  for (int y = bounded.top(); y <= bounded.bottom(); ++y) {
    for (int x = bounded.left(); x <= bounded.right(); ++x) {
      if (predicate(image.pixelColor(x, y))) {
        ++count;
      }
    }
  }
  return count;
}

qint64 redDominanceScore(const QImage &image, const QRect &rect) {
  qint64 score = 0;
  const QRect bounded = rect.intersected(image.rect());
  for (int y = bounded.top(); y <= bounded.bottom(); ++y) {
    for (int x = bounded.left(); x <= bounded.right(); ++x) {
      const QColor pixel = image.pixelColor(x, y);
      score += (std::max)(0, pixel.red() - pixel.green());
    }
  }
  return score;
}

int differingPixelCount(const QImage &first, const QImage &second,
                        const QRect &rect) {
  int count = 0;
  const QRect bounded = rect.intersected(first.rect()).intersected(second.rect());
  for (int y = bounded.top(); y <= bounded.bottom(); ++y) {
    for (int x = bounded.left(); x <= bounded.right(); ++x) {
      if (first.pixel(x, y) != second.pixel(x, y)) {
        ++count;
      }
    }
  }
  return count;
}

} // namespace

int verifyThumbnailReuse() {
  QTemporaryDir directory;
  CHECK(directory.isValid());
  const QString redPath = directory.filePath(QStringLiteral("red.png"));
  const QString bluePath = directory.filePath(QStringLiteral("blue.png"));
  QImage image(120, 68, QImage::Format_RGB32);
  image.fill(Qt::red);
  CHECK(image.save(redPath));
  image.fill(Qt::blue);
  CHECK(image.save(bluePath));
  ControllerOperations operations;
  PlaylistModel model;
  PlaylistPanel panel(&model, nullptr, true, nullptr, false, &operations);
  auto *thumbnailer = panel.findChild<MediaThumbnailer *>();
  auto *list = panel.findChild<QListWidget *>();
  CHECK(thumbnailer && list);
  int completions = 0;
  QObject::connect(thumbnailer, &MediaThumbnailer::thumbnailReady, &panel,
                   [&](quint64, const MediaThumbnailResult &) { ++completions; });
  const auto settle = [] {
    QEventLoop loop;
    QTimer::singleShot(200, &loop, &QEventLoop::quit);
    loop.exec();
  };
  const auto waitForCompletion = [&](int expected) {
    QEventLoop loop;
    const auto connection = QObject::connect(
        thumbnailer, &MediaThumbnailer::thumbnailReady, &loop,
        [&](quint64, const MediaThumbnailResult &) {
          if (completions >= expected) loop.quit();
        });
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    if (completions < expected) loop.exec();
    QObject::disconnect(connection);
    settle();
    return completions == expected;
  };
  const auto thumbnail = [&] {
    return list->item(0)->data(Qt::UserRole + 2).value<QPixmap>();
  };
  const int secondPlaylist = model.createPlaylist();
  CHECK(model.setActivePlaylistNumber(1));
  PlaylistItemRegistration registration;
  registration.filePath = redPath;
  registration.mediaType = PlaylistMediaType::StillImage;
  const auto ids = model.addItems({registration});
  CHECK(ids.size() == 1);

  // Round trips before the queued completion arrives must share one request.
  for (int repeat = 0; repeat < 20; ++repeat) {
    CHECK(model.setActivePlaylistNumber(secondPlaylist));
    CHECK(model.setActivePlaylistNumber(1));
  }
  CHECK(waitForCompletion(1));
  CHECK(thumbnail().toImage().pixelColor(60, 34) == QColor(Qt::red));
  CHECK(list->item(0)->data(playlist_view::kItemResolutionRole).toString() == QStringLiteral("120x68"));
  CHECK(list->item(0)->data(playlist_view::kItemMediaTypeRole).toString() == QStringLiteral("PNG"));
  auto trimmed = model.itemState(ids.front())->settings;
  trimmed.inPointMs = 1250;
  trimmed.outPointMs = 6500;
  trimmed.nominalVolumeTenthsDb = -60;
  CHECK(model.updateItemSettings(ids.front(), trimmed));
  CHECK(list->item(0)->data(playlist_view::kItemDurationRole).toString() == QStringLiteral("00:00:05.25"));
  CHECK(list->item(0)->data(playlist_view::kItemVolumeRole).toString() == QStringLiteral("-6.00 dB"));  // VidDeck: dB like the EDIT fader
  if (const QString rowCapture = qEnvironmentVariable("VTRPON_PLAYLIST_ROW_CAPTURE_DIR");
      !rowCapture.isEmpty()) {
    // VidDeck: render playlist rows with the flat skin for layout review.
    CHECK(vtrpon::applyControllerSkin(*qApp, QStringLiteral("viddeck-flat")));
    QTranslator japanese;
    const QDir binaryDirectory(QCoreApplication::applicationDirPath());
    const QString parentCatalog = binaryDirectory.filePath("../vtrpon_ja.qm");
    CHECK(japanese.load(QFileInfo::exists(parentCatalog) ? parentCatalog
                                                         : binaryDirectory.filePath("vtrpon_ja.qm")));
    QCoreApplication::installTranslator(&japanese);
    model.setCueItemState(ids.front(), PlaylistCueState::Ready);
    model.setEditItemId(ids.front());
    panel.resize(vtrpon::scaleSize(820, 520));
    panel.show();
    QApplication::processEvents();
    QDir().mkpath(rowCapture);
    CHECK(list->grab().save(QDir(rowCapture).filePath(QStringLiteral("playlist-rows.png"))));
    model.setEditItemId(0);
    model.clearCueItem();
    QCoreApplication::removeTranslator(&japanese);
    QApplication::processEvents();
  }
  const qint64 cachedKey = thumbnail().cacheKey();
  for (int repeat = 0; repeat < 20; ++repeat) {
    CHECK(model.setActivePlaylistNumber(secondPlaylist));
    CHECK(model.setActivePlaylistNumber(1));
  }
  settle();
  CHECK(completions == 1);
  CHECK(thumbnail().cacheKey() == cachedKey);
  CHECK(list->item(0)->data(playlist_view::kItemResolutionRole).toString() == QStringLiteral("120x68"));

  // Replacement still invalidates the cached image, including on hidden tabs.
  CHECK(model.setActivePlaylistNumber(secondPlaylist));
  registration.filePath = bluePath;
  CHECK(model.replaceItemAtomically(ids.front(), {registration}) == ids);
  CHECK(model.setActivePlaylistNumber(1));
  CHECK(waitForCompletion(2));
  CHECK(thumbnail().toImage().pixelColor(60, 34) == QColor(Qt::blue));

  // A restore can reuse the same item ID while an old request is in flight.
  const auto blueSnapshot = model.snapshot();
  registration.filePath = redPath;
  CHECK(model.replaceItemAtomically(ids.front(), {registration}) == ids);
  CHECK(model.restoreSnapshot(blueSnapshot));
  CHECK(waitForCompletion(3));
  CHECK(thumbnail().toImage().pixelColor(60, 34) == QColor(Qt::blue));

  // Offline recovery must regenerate even when the item had a cached image.
  CHECK(QFile::remove(bluePath));
  model.refreshMediaAvailability();
  CHECK(waitForAvailability(model, ids.front(), true));
  image.fill(Qt::green);
  CHECK(image.save(bluePath));
  model.refreshMediaAvailability();
  CHECK(waitForAvailability(model, ids.front(), false));
  CHECK(waitForCompletion(4));
  CHECK(thumbnail().toImage().pixelColor(60, 34) == QColor(Qt::green));

  CHECK(model.replaceItemAtomically(ids.front(), {registration}) == ids);
  CHECK(model.removeItem(ids.front()));
  settle();
  CHECK(completions == 4);
  qInfo() << "Thumbnail reuse: 20 pending and 20 cached tab round trips;"
             " replacement, restore, offline recovery and removal passed";
  return 0;
}

// VidDeck 1.36.10: while ON AIR the list keeps the ON AIR clip at the top;
// it holds still while a clip is in EDIT or Filler Content is ON AIR.
int verifyOnAirFollow() {
  ControllerOperations operations;
  PlaylistModel model;
  model.enableLibraryPlaylist();
  PlaylistPanel panel(&model, nullptr, false, nullptr, false, &operations);
  QList<QTemporaryFile *> files;
  const auto cleanup = qScopeGuard([&] { qDeleteAll(files); });
  QList<PlaylistItemRegistration> registrations;
  for (int i = 0; i < 20; ++i) {
    auto *file = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/follow-XXXXXX.mp4"));
    files.append(file);
    CHECK(file->open());
    PlaylistItemRegistration registration;
    registration.filePath = file->fileName();
    registrations.append(registration);
  }
  const auto ids = model.addItems(registrations);
  CHECK(ids.size() == 20);
  auto *fillerFile = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/follow-filler-XXXXXX.mp4"));
  files.append(fillerFile);
  CHECK(fillerFile->open());
  PlaylistItemRegistration fillerRegistration;
  fillerRegistration.filePath = fillerFile->fileName();
  fillerRegistration.playlistNumber = model.libraryPlaylistNumber();
  const auto filler = model.addItems({fillerRegistration});
  CHECK(filler.size() == 1 && model.isLibraryPlaylist(model.itemState(filler[0])->playlistNumber));
  panel.resize(640, 420);
  panel.show();
  auto *list = panel.findChild<QListWidget *>(QStringLiteral("playlistList"));
  CHECK(list && list->count() == 20);
  const auto settle = [] { for (int i = 0; i < 5; ++i) QApplication::processEvents(); };
  const auto topRow = [&] { return list->row(list->itemAt(QPoint(4, 4))); };
  const auto scroll = [&] { return list->verticalScrollBar()->value(); };
  settle();
  CHECK(list->verticalScrollBar()->maximum() > 0);  // the list must scroll

  model.setOnAirItemId(ids[6]);
  settle();
  CHECK(topRow() == 6);
  model.setOnAirItemId(ids[8]);
  settle();
  CHECK(topRow() == 8);

  // A clip in EDIT: the view stays where it was.
  model.setEditItemId(ids[2]);
  settle();
  const int held = scroll();
  model.setOnAirItemId(ids[11]);
  settle();
  CHECK(scroll() == held);
  CHECK(panel.selectNextItemAfter(ids[11]));
  settle();
  CHECK(scroll() == held && panel.selectedItemId() == ids[12]);
  // Apply (EDIT empty again): back to the ON AIR clip at once.
  model.setEditItemId(0);
  settle();
  CHECK(topRow() == 11);

  // Filler Content ON AIR: the view stays at the clip it left.
  model.setOnAirItemId(filler[0]);
  settle();
  CHECK(topRow() == 11);
  list->verticalScrollBar()->setValue(0);
  model.setOnAirItemId(filler[0]);
  settle();
  CHECK(scroll() == 0);
  // Back to a playlist clip: following again.
  model.setOnAirItemId(ids[4]);
  settle();
  CHECK(topRow() == 4);
  model.setOnAirItemId(0);
  return 0;
}

int verifySelectionOperations() {
  ControllerOperations operations;
  PlaylistModel model;
  PlaylistPanel panel(&model, nullptr, false, nullptr, false, &operations);
  using A = ControllerOperations::Action;
  using S = ControllerOperations::Status;
  QTemporaryFile first(QDir::tempPath() + QStringLiteral("/operation-a-XXXXXX.mp4"));
  QTemporaryFile second(QDir::tempPath() + QStringLiteral("/operation-b-XXXXXX.mp4"));
  CHECK(first.open() && second.open());
  PlaylistItemRegistration registration;
  registration.filePath = first.fileName();
  PlaylistItemRegistration other;
  other.filePath = second.fileName();
  const auto ids = model.addItems({registration, other});
  CHECK(ids.size() == 2);
  int edits = 0;
  QObject::connect(&panel, &PlaylistPanel::editRequested, &panel, [&] { ++edits; });
  panel.setEditActivationMode(PlaylistEditActivationMode::Selection);
  CHECK(operations.execute(A::SelectItemNumber, 2).invoked());
  CHECK(panel.selectedItemId() == ids[1]);
  CHECK(edits == 1);
  CHECK(operations.execute(A::SelectItemNumber, 0).status == S::Rejected);
  CHECK(operations.execute(A::SelectItemNumber, 3).status == S::Rejected);
  CHECK(panel.selectedItemId() == ids[1] && edits == 1);
  CHECK(operations.execute(A::CopySelectedState).invoked());
  CHECK(operations.execute(A::SelectItem, ids[0]).invoked());
  CHECK(operations.execute(A::PasteSelectedState).invoked());
  CHECK(operations.execute(A::CreatePlaylist).invoked());
  CHECK(model.activePlaylistNumber() != 1);
  CHECK(operations.execute(A::SelectItem, ids[0]).status == S::Rejected);
  CHECK(operations.execute(A::ActivatePlaylist, 1).invoked());
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(operations.execute(A::ActivatePlaylist, 99999).status == S::Rejected);
  CHECK(model.activePlaylistNumber() == 1);

  auto *list = panel.findChild<QListWidget *>(QStringLiteral("playlistList"));
  auto *nameEdit = panel.findChild<QLineEdit *>(QStringLiteral("playlistNameEdit"));
  CHECK(list && nameEdit);
  const int beforeRestoredClick = edits;
  CHECK(panel.selectedItemId() == ids[0]);
  list->itemClicked(list->item(0));
  CHECK(edits == beforeRestoredClick + 1);
  list->itemClicked(list->item(0));
  CHECK(edits == beforeRestoredClick + 1);
  CHECK(operations.execute(A::SelectItem, ids[1]).invoked());
  const int afterNewSelection = edits;
  list->itemClicked(list->item(1));
  CHECK(edits == afterNewSelection);
  CHECK(operations.execute(A::SelectItem, ids[0]).invoked());
  CHECK(operations.executeFrom("test-device", A::SetItemDisplayName, ids[0],
                               QStringLiteral("External title")).invoked());
  CHECK(operations.executeFrom("test-device", A::SetItemColor, ids[0],
                               PlaylistItemColor::Green).invoked());
  CHECK(operations.executeFrom("test-device", A::SetItemSeparatorBelow, ids[0], true).invoked());
  CHECK(list->item(0)->data(Qt::UserRole + 7).toString() == QStringLiteral("External title"));
  CHECK(list->item(0)->data(Qt::UserRole + 15).toInt() == static_cast<int>(PlaylistItemColor::Green));
  CHECK(list->item(0)->data(Qt::UserRole + 16).toBool());
  nameEdit->textEdited(QStringLiteral("From UI"));
  CHECK(model.playlistName(1) == QStringLiteral("From UI"));
  CHECK(operations.executeFrom("test-device", A::RenamePlaylist, 1,
                               QStringLiteral("From device")).invoked());
  CHECK(nameEdit->text() == QStringLiteral("From device"));
  operations.disable();
  nameEdit->textEdited(QStringLiteral("Disabled"));
  CHECK(model.playlistName(1) == QStringLiteral("From device"));
  return 0;
}

int verifyPlaylistOperationGuards() {
  ControllerOperations operations;
  PlaylistModel model;
  PlaylistPanel panel(&model, nullptr, false, nullptr, false, &operations);
  using A = ControllerOperations::Action;
  using S = ControllerOperations::Status;
  int accepted = 0;
  int bulkCalls = 0;
  operations.bind<PlaylistBulkOperation>(A::PlaylistBulk, &panel,
      [&](PlaylistBulkOperation) { ++bulkCalls; });
  QObject::connect(&operations, &ControllerOperations::operationAboutToExecute,
                   &panel, [&](A, const QVariantList &, const QString &) { ++accepted; });
  for (const auto operation : {PlaylistBulkOperation::PlayOnce,
                               PlaylistBulkOperation::RepeatAll,
                               PlaylistBulkOperation::Shuffle,
                               PlaylistBulkOperation::Clear,
                               PlaylistBulkOperation::DeletePlaylist,
                               PlaylistBulkOperation::Undo}) {
    CHECK(operations.executeFrom("Shortcut", A::PlaylistBulk, operation).status == S::Rejected);
  }
  CHECK(operations.executeFrom("Shortcut", A::SelectRelativeItem, 1).status == S::Rejected);
  CHECK(operations.executeFrom("Shortcut", A::SelectItemNumber, 1).status == S::Rejected);
  CHECK(operations.executeFrom("Shortcut", A::RemoveSelectedItem).status == S::Rejected);
  CHECK(accepted == 0 && bulkCalls == 0);
  // VidDeck 1.28.0: with no clips only Undo and Delete Playlist apply (the
  // BGM / standard mode entries that also did were removed).
  panel.setBulkUndoAvailable(true);
  CHECK(operations.executeFrom("Shortcut", A::PlaylistBulk, PlaylistBulkOperation::Undo).invoked());
  model.createPlaylist();
  CHECK(operations.executeFrom("test-device", A::PlaylistBulk, PlaylistBulkOperation::DeletePlaylist).invoked());
  CHECK(bulkCalls == 2 && accepted == 2);

  QTemporaryFile media(QDir::tempPath() + QStringLiteral("/relative-selection-XXXXXX.mp4"));
  CHECK(media.open());
  PlaylistItemRegistration registration;
  registration.filePath = media.fileName();
  const auto ids = model.addItems({registration, registration, registration});
  CHECK(ids.size() == 3);
  CHECK(model.moveItemTo(ids[2], 0));
  auto *list = panel.findChild<QListWidget *>(QStringLiteral("playlistList"));
  CHECK(list);
  list->clearSelection();
  CHECK(operations.executeFrom("Shortcut", A::SelectRelativeItem, -1).invoked());
  CHECK(panel.selectedItemId() == ids[2]);
  CHECK(operations.executeFrom("test-device", A::SelectRelativeItem, 1).invoked());
  CHECK(panel.selectedItemId() == ids[0]);
  CHECK(operations.executeFrom("Shortcut", A::SelectRelativeItem, 1).invoked());
  CHECK(panel.selectedItemId() == ids[1]);
  const int beforeBoundary = accepted;
  CHECK(operations.executeFrom("Shortcut", A::SelectRelativeItem, 1).status == S::Rejected);
  CHECK(operations.executeFrom("Shortcut", A::SelectRelativeItem, 0).status == S::Rejected);
  CHECK(accepted == beforeBoundary);
  QAction *playOnce = nullptr;
  for (auto *action : panel.bulkOperationsMenu()->actions()) {
    if (action->data().isValid() &&
        action->data().toInt() == static_cast<int>(PlaylistBulkOperation::PlayOnce)) playOnce = action;
  }
  CHECK(playOnce);
  playOnce->setEnabled(false); // Presentation cannot veto an allowed shared operation.
  CHECK(operations.executeFrom("Shortcut", A::PlaylistBulk, PlaylistBulkOperation::PlayOnce).invoked());
  CHECK(bulkCalls == 3);
  return 0;
}

int verifyBulkUndoPresentation() {
  ControllerOperations operations;
  PlaylistModel model;
  PlaylistPanel panel(&model, nullptr, false, nullptr, false, &operations);
  QObject::connect(&model, &PlaylistModel::bulkUndoAvailableChanged,
                   &panel, &PlaylistPanel::setBulkUndoAvailable);
  QTemporaryFile image(QDir::tempPath() + QStringLiteral("/undo-XXXXXX.png"));
  CHECK(createImageFile(image, Qt::blue));
  PlaylistItemRegistration registration;
  registration.filePath = image.fileName();
  registration.mediaType = PlaylistMediaType::StillImage;
  const auto ids = model.addItems({registration, registration, registration, registration});
  CHECK(ids.size() == 4);
  auto *list = panel.findChild<QListWidget *>(QStringLiteral("playlistList"));
  CHECK(list);
  CHECK(operations.execute(ControllerOperations::Action::SelectItem, ids[1]).invoked());
  const auto before = model.snapshot();
  CHECK(model.applyBulkPlaybackOperation(1, PlaylistBulkPlaybackOperation::Shuffle));
  model.rememberBulkOperation(before, 1);
  CHECK(model.setItemDisplayName(ids[1], QStringLiteral("Name after Shuffle")));
  CHECK(model.undoBulkOperation());
  CHECK(panel.selectedItemId() == ids[1]);
  for (int row = 0; row < ids.size(); ++row) {
    CHECK(list->item(row)->data(Qt::UserRole).toULongLong() == ids[row]);
    CHECK(list->item(row)->data(Qt::UserRole + 6).toInt() == row + 1);
  }
  CHECK(list->item(1)->data(Qt::UserRole + 7).toString() == QStringLiteral("Name after Shuffle"));
  const auto startModeBefore = list->item(1)->data(Qt::UserRole + 12);
  const auto beforePlayOnce = model.snapshot();
  CHECK(model.applyBulkPlaybackOperation(1, PlaylistBulkPlaybackOperation::PlayOnce));
  model.rememberBulkOperation(beforePlayOnce, 1);
  auto laterSettings = model.itemState(ids[1])->settings;
  laterSettings.endMode = PlaylistEndMode::Goto;
  laterSettings.gotoTargetItemId = ids[0];
  CHECK(model.updateItemSettings(ids[1], laterSettings));
  const auto laterEndMode = list->item(1)->data(Qt::UserRole + 13);
  bool keptLaterChanges = false;
  CHECK(model.undoBulkOperation(nullptr, &keptLaterChanges));
  CHECK(keptLaterChanges && panel.selectedItemId() == ids[1]);
  CHECK(list->item(1)->data(Qt::UserRole + 12) == startModeBefore);
  CHECK(list->item(1)->data(Qt::UserRole + 13) == laterEndMode);
  CHECK(model.itemState(ids[1])->settings.gotoTargetItemId == ids[0]);
  const auto beforeClear = model.snapshot();
  for (const auto id : ids) CHECK(model.removeItem(id));
  model.rememberBulkOperation(beforeClear, 1);
  const auto added = model.addItems({registration});
  CHECK(operations.execute(ControllerOperations::Action::SelectItem, added[0]).invoked());
  CHECK(model.undoBulkOperation());
  CHECK(list->count() == ids.size() + 1 && panel.selectedItemId() == added[0]);
  for (int row = 0; row < list->count(); ++row) {
    CHECK(list->item(row)->data(Qt::UserRole).toULongLong() == model.itemIdAt(row));
    CHECK(list->item(row)->data(Qt::UserRole + 6).toInt() == row + 1);
  }
  return 0;
}

int verifyPlaylistDeletion() {
  PlaylistModel model;
  ControllerOperations operations;
  PlaylistPanel panel(&model, nullptr, false, nullptr, false, &operations);
  QObject::connect(&model, &PlaylistModel::bulkUndoAvailableChanged,
                   &panel, &PlaylistPanel::setBulkUndoAvailable);
  auto *tabs = panel.findChild<QTabBar *>(QStringLiteral("playlistTabs"));
  auto *combo = panel.findChild<QComboBox *>(QStringLiteral("playlistBulkOperationComboBox"));
  auto *apply = panel.findChild<QPushButton *>(QStringLiteral("playlistBulkApplyButton"));
  CHECK(tabs && combo && apply);
  // VidDeck: Clear / Delete Playlist / Undo stay in the Playlist menu but
  // are not offered in the combo under the list.
  int menuDestructive = 0;
  for (auto *action : panel.bulkOperationsMenu()->actions()) {
    const int value = action->data().isValid() ? action->data().toInt() : -1;
    if (value == static_cast<int>(PlaylistBulkOperation::Clear) ||
        value == static_cast<int>(PlaylistBulkOperation::DeletePlaylist) ||
        value == static_cast<int>(PlaylistBulkOperation::Undo)) ++menuDestructive;
  }
  CHECK(menuDestructive == 3);
  for (const auto hidden : {PlaylistBulkOperation::Clear, PlaylistBulkOperation::DeletePlaylist,
                            PlaylistBulkOperation::Undo})
    CHECK(combo->findData(static_cast<int>(hidden)) < 0);
  const int startPlayIndex = combo->findData(static_cast<int>(PlaylistBulkOperation::StartPlayAll));
  CHECK(startPlayIndex >= 0);
  combo->setCurrentIndex(startPlayIndex);
  CHECK(!apply->isEnabled()); // No rows yet.
  CHECK(!model.removeEmptyPlaylist(1));
  CHECK(!model.removeEmptyPlaylist(999));
  const int second = model.createPlaylist();
  CHECK(model.setActivePlaylistNumber(second));
  CHECK(model.setPlaylistName(second, QStringLiteral("Delete and restore")));
  model.setManualCrossfadeEnabled(second, true);
  const auto emptyBefore = model.snapshot();
  CHECK(model.removeEmptyPlaylist(second));
  model.rememberBulkOperation(emptyBefore, second);
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(tabs->count() == 2); // One playlist and the add tab.
  bool keptLaterChanges = true;
  CHECK(model.undoBulkOperation(nullptr, &keptLaterChanges));
  CHECK(!keptLaterChanges);
  CHECK(model.playlists() == emptyBefore.playlists);
  CHECK(tabs->count() == 3);

  CHECK(model.setActivePlaylistNumber(second));
  QTemporaryFile image(QDir::tempPath() + QStringLiteral("/delete-playlist-XXXXXX.png"));
  CHECK(createImageFile(image, Qt::blue));
  PlaylistItemRegistration registration;
  registration.filePath = image.fileName();
  registration.mediaType = PlaylistMediaType::StillImage;
  registration.playlistNumber = second;
  const auto ids = model.addItems({registration, registration});
  CHECK(ids.size() == 2);
  CHECK(!model.removeEmptyPlaylist(second));
  const auto before = model.snapshot();
  for (const auto id : ids) CHECK(model.removeItem(id));
  CHECK(model.removeEmptyPlaylist(second));
  model.rememberBulkOperation(before, second);
  const int later = model.createPlaylist();
  CHECK(later > second); // Creating a tab must not reuse the undo target.
  CHECK(model.setPlaylistName(later, QStringLiteral("Keep later changes")));
  CHECK(model.setActivePlaylistNumber(later));
  CHECK(model.undoBulkOperation(nullptr, &keptLaterChanges));
  CHECK(!keptLaterChanges);
  CHECK(model.activePlaylistNumber() == later);
  CHECK(model.playlistName(later) == QStringLiteral("Keep later changes"));
  CHECK(model.itemCount(second) == 2);
  for (const auto &item : before.items) CHECK(model.itemState(item.id) == item);
  CHECK(model.playlists()[1] == before.playlists[1]);
  CHECK(tabs->tabData(1).toInt() == second);
  CHECK(tabs->tabData(2).toInt() == later);
  CHECK(PlaylistModel::canRestoreSnapshot(model.snapshot()));
  CHECK(model.setActivePlaylistNumber(second));
  CHECK(panel.itemCount() == 2);
  return 0;
}

int verifyAddonRestartPrompt(QApplication &application,
                            ControllerSettingsDialog &settings) {
  QTranslator japanese;
  const QDir binaryDirectory(QCoreApplication::applicationDirPath());
  const QString parentCatalog = binaryDirectory.filePath("../vtrpon_ja.qm");
  CHECK(japanese.load(QFileInfo::exists(parentCatalog) ? parentCatalog :
                       binaryDirectory.filePath("vtrpon_ja.qm")));
  CHECK(application.installTranslator(&japanese));
  // The running app switched language long before; deliver LanguageChange
  // now so it does not reset the dialog's button texts afterwards.
  QCoreApplication::sendPostedEvents(nullptr, QEvent::LanguageChange);
  QCoreApplication::processEvents();
  auto *page = settings.findChild<AddonManagementPage *>("addonManagementPage");
  CHECK(page);
  const QString originalSkin = vtrpon::currentControllerSkinKey();
  int requests = 0;
  const auto connection = QObject::connect(&settings, &ControllerSettingsDialog::addonRestartRequested,
      &settings, [&requests] { ++requests; });
  for (const auto &skin : vtrpon::availableControllerSkins()) {
    CHECK(vtrpon::applyControllerSkin(application, skin.key));
    for (const auto answer : {QMessageBox::No, QMessageBox::Yes}) {
      bool verified = false;
      QTimer::singleShot(0, page, [&, answer] {
        auto *question = page->findChild<QMessageBox *>("addonRestartDialog");
        if (!question) return;
        verified = question->text() == QStringLiteral(
            "アドオンを有効にするためにはVidDeckの再起動が必要です。\n再起動していいですか？") &&
            question->button(QMessageBox::Yes)->text().remove(QLatin1Char('&')) == QStringLiteral("はい") &&
            question->button(QMessageBox::No)->text().remove(QLatin1Char('&')) == QStringLiteral("いいえ") &&
            question->defaultButton() == question->button(QMessageBox::No) &&
            question->palette().color(QPalette::Window) == QColor("#121417");
        if (!verified) {
          std::fprintf(stderr, "restart question=[%s] yes=[%s] no=[%s] default=%d background=%s\n",
              qPrintable(question->text()), qPrintable(question->button(QMessageBox::Yes)->text()),
              qPrintable(question->button(QMessageBox::No)->text()),
              question->defaultButton() == question->button(QMessageBox::No),
              qPrintable(question->palette().color(QPalette::Window).name()));
        }
        const QString captureDirectory = qEnvironmentVariable("VTRPON_ADDON_RESTART_CAPTURE_DIR");
        if (!captureDirectory.isEmpty() && answer == QMessageBox::No) {
          verified = QDir().mkpath(captureDirectory) &&
              question->grab().save(QDir(captureDirectory).filePath(skin.key + ".png")) && verified;
        }
        question->button(answer)->click();
      });
      const int before = requests;
      CHECK(QMetaObject::invokeMethod(page, "promptRestart", Qt::DirectConnection));
      CHECK(verified);
      CHECK(requests == before + (answer == QMessageBox::Yes ? 1 : 0));
    }
  }
  QObject::disconnect(connection);
  CHECK(vtrpon::applyControllerSkin(application, originalSkin));
  CHECK(application.removeTranslator(&japanese));
  application.processEvents();
  return 0;
}

int verifySettingsStyle(QApplication &application,
                        ControllerSettingsDialog &dialog) {
  const QString originalSheet = application.styleSheet();
  const QString originalDialogSheet = dialog.styleSheet();
  const QFont originalFont = application.font();
  const QPalette originalPalette = application.palette();
  const QString originalSkin = vtrpon::currentControllerSkinKey();
  const QVariant originalSkinProperty = application.property("controllerSkinKey");
  const QVariant originalUnscaledSheet = application.property("controllerUnscaledStyleSheet");
  const int originalTextSize = vtrpon::uiTextSize();
  const qreal originalScale = vtrpon::uiScale();
  vtrpon::setUiScale(1.0);

  // Exercise the optional NDI page even when its addon is not installed.
  std::unique_ptr<NetworkVideoSettingsPage> networkProbe;
  QWidget *networkPage = dialog.findChild<QWidget *>(QStringLiteral("networkVideoSettingsPage"));
  if (!networkPage) {
    networkProbe = std::make_unique<NetworkVideoSettingsPage>(&dialog);
    networkPage = networkProbe.get();
    networkPage->hide();
  }
  QWidget *patternPage = dialog.findChild<QWidget *>(QStringLiteral("testPatternSettingsPage"));
  CHECK(patternPage);
  CHECK(!dialog.findChild<QWidget *>(QStringLiteral("operatorMonitorSettingsPage")));
  auto *shortcutTable = dialog.findChild<QTableWidget *>(QStringLiteral("shortcutBindingsTable"));
  CHECK(shortcutTable && shortcutTable->styleSheet().isEmpty());
  for (QWidget *page : {networkPage, patternPage}) {
    CHECK(page->styleSheet().isEmpty());
    for (QWidget *child : page->findChildren<QWidget *>())
      CHECK(child->styleSheet().isEmpty());
  }

  const auto foreground = [](QWidget *widget) {
    widget->ensurePolished();
    return widget->palette().color(widget->isEnabled() ? QPalette::Active : QPalette::Disabled,
                                    widget->foregroundRole());
  };
  const auto repolish = [](QWidget *widget) {
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
  };
  const QColor enabledColor(QStringLiteral("#FFFFFF"));
  const QColor disabledColor(QStringLiteral("#8A8A8A"));
  const QColor descriptionColor(QStringLiteral("#BBBBBB"));
  const QColor errorColor(QStringLiteral("#f28b82"));
  std::array<QImage, 3> settingsControls[2];

  for (const auto &skin : vtrpon::availableControllerSkins()) {
    for (int textSize : {0, 2}) {
      vtrpon::setUiTextSize(textSize);
      CHECK(vtrpon::applyControllerSkin(application, skin.key));
      // A Controller control outside Settings must retain its skin, even if
      // it happens to use the same semantic role as a Settings label.
      QWidget outside;
      outside.setObjectName(QStringLiteral("controllerWindow"));
      QComboBox outsideCombo(&outside);
      QLabel outsideLabel(QStringLiteral("Outside"), &outside);
      vtrpon::setSettingsRole(&outsideLabel, "pageTitle");
      const QColor outsideColor = foreground(&outsideCombo);
      const QFont outsideFont = outsideCombo.font();
      const QColor outsideLabelColor = foreground(&outsideLabel);
      const QFont outsideLabelFont = outsideLabel.font();
      dialog.setStyleSheet(vtrpon::settingsStyleSheet());
      CHECK(!dialog.styleSheet().isEmpty());
      CHECK(foreground(&outsideCombo) == outsideColor);
      CHECK(outsideCombo.font() == outsideFont);
      CHECK(foreground(&outsideLabel) == outsideLabelColor);
      CHECK(outsideLabel.font() == outsideLabelFont);

      // These controls previously depended on whichever Controller skin
      // happened to be active instead of sharing the Settings rules.
      for (const char *name : {"gpuAdapterComboBox", "timeZoneCombo",
                               "timeRemainingDefaultCombo", "currentTimeFontCombo",
                               "currentTimeFontSize", "defaultAudioFallbackCheckBox"}) {
        auto *control = dialog.findChild<QWidget *>(QString::fromLatin1(name));
        CHECK(control && control->styleSheet().isEmpty());
        CHECK(foreground(control) == (control->isEnabled() ? enabledColor : disabledColor));
        CHECK(control->font().pixelSize() == vtrpon::scaleTextPx(12));
      }
      CHECK(dialog.findChild<QFontComboBox *>(QStringLiteral("currentTimeFontCombo")));
      for (QWidget *page : {networkPage, patternPage}) {
        int titles = 0;
        int descriptions = 0;
        for (QLabel *label : page->findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly)) {
          const QString role = label->property("settingsRole").toString();
          if (role == QStringLiteral("pageTitle")) {
            ++titles;
            CHECK(foreground(label) == enabledColor);
            CHECK(label->font().pixelSize() == vtrpon::scaleTextPx(20));
          } else if (role == QStringLiteral("description") || role == QStringLiteral("status")) {
            ++descriptions;
            CHECK(foreground(label) == descriptionColor);
            CHECK(label->font().pixelSize() == vtrpon::scaleTextPx(11));
          }
        }
        CHECK(titles == 1 && descriptions > 0);
      }

      // New controls created after styling need no object-name allowlist or
      // page-local stylesheet, including controls nested inside a new page.
      QWidget newPage(&dialog);
      vtrpon::setSettingsRole(&newPage, "page");
      QWidget nested(&newPage);
      QComboBox newCombo(&nested);
      QCheckBox newCheck(QStringLiteral("New setting"), &nested);
      QLineEdit newLine(&nested);
      QSpinBox newSpin(&nested);
      QPushButton newButton(QStringLiteral("New action"), &nested);
      for (QWidget *control : std::array<QWidget *, 4>{&newCombo, &newCheck, &newLine, &newSpin}) {
        CHECK(control->objectName().isEmpty() && control->styleSheet().isEmpty());
        CHECK(foreground(control) == enabledColor);
        CHECK(control->font().pixelSize() == vtrpon::scaleTextPx(12));
        control->setEnabled(false);
        repolish(control);
        CHECK(foreground(control) == disabledColor);
        control->setEnabled(true);
        repolish(control);
        CHECK(foreground(control) == enabledColor);
      }
      auto *existingCombo = dialog.findChild<QComboBox *>(QStringLiteral("playlistEditModeComboBox"));
      auto *existingButton = dialog.findChild<QPushButton *>(QStringLiteral("closeSettingsButton"));
      CHECK(existingCombo && existingButton);
      CHECK(foreground(&newCombo) == foreground(existingCombo));
      CHECK(newCombo.font() == existingCombo->font());
      CHECK(foreground(&newButton) == foreground(existingButton));
      CHECK(newButton.font().pixelSize() == existingButton->font().pixelSize());
      // Arrow/subcontrol rendering must also remain Clasic when the global
      // Controller palette changes, not only the text covered by QSS.
      newCombo.addItems({QStringLiteral("First"), QStringLiteral("Second")});
      newSpin.setValue(5);
      const std::array<QWidget *, 3> controls{&newCombo, &newSpin, &newButton};
      for (size_t i = 0; i < controls.size(); ++i) {
        controls[i]->resize(180, 36);
        const QImage rendered = controls[i]->grab().toImage();
        QImage &reference = settingsControls[textSize / 2][i];
        if (reference.isNull()) reference = rendered;
        CHECK(rendered == reference);
      }
      newButton.setEnabled(false);
      repolish(&newButton);
      CHECK(foreground(&newButton) == QColor(QStringLiteral("#B0B0B0")));

      QLabel status(QStringLiteral("Status"), &nested);
      vtrpon::setSettingsRole(&status, "status");
      CHECK(foreground(&status) == descriptionColor);
      const QString capture = qEnvironmentVariable("VTRPON_SETTINGS_UI_CAPTURE_DIR");
      if (!capture.isEmpty()) {
        auto *navigation = dialog.findChild<QListWidget *>(QStringLiteral("settingsNavigationList"));
        CHECK(navigation && QDir().mkpath(capture));
        const int previousRow = navigation->currentRow();
        const int previousWidth = navigation->parentWidget()->width();
        const bool wasVisible = dialog.isVisible();
        newPage.hide();
        navigation->parentWidget()->setFixedWidth(vtrpon::scaleTextPx(190));
        for (int row = 0; row < navigation->count(); ++row) {
          if (navigation->item(row)->data(Qt::UserRole).toString() == QStringLiteral("time_language")) {
            navigation->setCurrentRow(row);
            break;
          }
        }
        dialog.show();
        application.processEvents();
        CHECK(dialog.grab().save(QDir(capture).filePath(
            QStringLiteral("settings-%1-%2.png").arg(skin.key).arg(textSize))));
        navigation->setCurrentRow(previousRow);
        navigation->parentWidget()->setFixedWidth(previousWidth);
        dialog.setVisible(wasVisible);
      }
      status.setProperty("error", true);
      repolish(&status);
      CHECK(foreground(&status) == errorColor);
      status.setProperty("error", false);
      repolish(&status);
      CHECK(foreground(&status) == descriptionColor);
      vtrpon::setSettingsRole(&status, "error");
      CHECK(foreground(&status) == errorColor);
      vtrpon::setSettingsRole(&status, "status");
      CHECK(foreground(&status) == descriptionColor);
    }
  }

  vtrpon::setUiScale(originalScale);
  vtrpon::setUiTextSize(originalTextSize);
  CHECK(vtrpon::applyControllerSkin(application, originalSkin));
  application.setStyleSheet(originalSheet);
  application.setFont(originalFont);
  application.setPalette(originalPalette);
  application.setProperty("controllerSkinKey", originalSkinProperty);
  application.setProperty("controllerUnscaledStyleSheet", originalUnscaledSheet);
  dialog.setStyleSheet(originalDialogSheet);
  return 0;
}

// VidDeck 1.23.1: on a wide window the playlist takes the spare width while
// the decks beside it keep theirs; it never gets narrower than before.
int verifyPlaylistPanelUsesSpareWidth(QApplication &application) {
  vtrpon::setUiScale(1.0);
  QWidget window;
  // The checks use a 2400 px wide window; Windows clamps a shown top-level
  // window to the screen, so keep it off screen (layout still runs) to make
  // the test independent of the monitor this runs on.
  window.setAttribute(Qt::WA_DontShowOnScreen);
  auto *row = new QHBoxLayout(&window);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(0);
  auto *left = new QWidget(&window);
  left->setFixedWidth(300);
  auto *right = new QWidget(&window);
  right->setFixedWidth(300);
  PlaylistModel model;
  auto *panel = new PlaylistPanel(&model, &window, false, nullptr, false);
  row->addWidget(left);
  row->addWidget(panel);
  row->addWidget(right);
  QTemporaryFile media(QDir::tempPath() + QStringLiteral("/wide-XXXXXX.mp4"));
  CHECK(media.open());
  PlaylistItemRegistration item;
  item.filePath = media.fileName();
  CHECK(model.addItems({item, item, item, item, item, item, item, item}).size() == 8);
  const int panelMinimum = vtrpon::scalePx(playlist_view::kPlaylistPanelWidth);
  CHECK(panel->minimumWidth() == panelMinimum);
  CHECK(panel->maximumWidth() == QWIDGETSIZE_MAX);
  CHECK(panel->sizePolicy().horizontalPolicy() == QSizePolicy::Expanding);
  row->activate();
  // The Controller's minimum (used by the shrink-to-fit logic) is unchanged.
  CHECK(row->totalMinimumSize().width() == 600 + panelMinimum);

  window.resize(2400, 900);
  window.show();
  application.processEvents();
  CHECK(left->width() == 300);
  CHECK(right->width() == 300);
  CHECK(panel->width() == 1800);
  auto *onAir = panel->findChild<QPushButton *>(QStringLiteral("playlistOnAirButton"));
  auto *list = panel->findChild<QListWidget *>(QStringLiteral("playlistList"));
  auto *tileButton = panel->findChild<QToolButton *>(QStringLiteral("playlistTileViewButton"));
  auto *listButton = panel->findChild<QToolButton *>(QStringLiteral("playlistListViewButton"));
  CHECK(onAir && list && tileButton && listButton);
  CHECK(onAir->width() > 1200);
  CHECK(list->width() > 1700);
  CHECK(list->visualItemRect(list->item(0)).width() > 1700);
  tileButton->click();
  application.processEvents();
  const auto tilesInFirstRow = [list] {
    int count = 0;
    const int top = list->visualItemRect(list->item(0)).top();
    for (int i = 0; i < list->count(); ++i)
      count += qAbs(list->visualItemRect(list->item(i)).top() - top) <= 2 ? 1 : 0;
    return count;
  };
  CHECK(tilesInFirstRow() == 8);  // 4 per row at the former fixed width

  window.resize(1000, 900);  // below the minimum: the playlist is not squeezed
  application.processEvents();
  CHECK(panel->width() == panelMinimum);
  CHECK(left->width() == 300 && right->width() == 300);
  CHECK(tilesInFirstRow() < 8);
  listButton->click();
  application.processEvents();
  CHECK(list->visualItemRect(list->item(0)).right() < list->viewport()->width());
  window.close();
  return 0;
}

int verifyPlaylistWindowScaling(QApplication &application) {
  QFile skin(QDir(QFileInfo(QString::fromUtf8(__FILE__)).absolutePath())
      .filePath(QStringLiteral("../apps/desktop/skins/viddeck-flat/controller.qss")));
  CHECK(skin.open(QIODevice::ReadOnly));
  const QString originalSheet = application.styleSheet();
  const QFont originalFont = application.font();
  application.setStyleSheet(QString::fromUtf8(skin.readAll()));
  {
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    PlaylistModel model;
    auto *panel = new PlaylistPanel(&model, &window, false, nullptr, false);
    layout->addWidget(panel);
    QTemporaryFile media(QDir::tempPath() + QStringLiteral("/resize-XXXXXX.mp4"));
    CHECK(media.open());
    PlaylistItemRegistration item;
    item.filePath = media.fileName();
    const auto ids = model.addItems({item, item, item});
    CHECK(ids.size() == 3);
    auto *list = panel->findChild<QListWidget *>(QStringLiteral("playlistList"));
    auto *tabs = panel->findChild<QTabBar *>(QStringLiteral("playlistTabs"));
    CHECK(list && tabs);
    list->setCurrentRow(1);
    window.resize(750, 950);
    window.show();
    application.processEvents();
    const QSize normalSize = window.size();
    const int rowHeight = list->visualItemRect(list->item(0)).height();
    const auto before = model.snapshot();
    vtrpon::ControllerWindowScaling scaling(&window);
    const auto resizeAndWait = [&](qreal ratio) {
      window.resize(qRound(normalSize.width() * ratio), qRound(normalSize.height() * ratio));
      QElapsedTimer wait;
      wait.start();
      while (qAbs(vtrpon::uiScale() - ratio) > 0.003 && wait.elapsed() < 2000) {
        application.processEvents();
        QThread::msleep(2);
      }
      application.processEvents();
      return qAbs(vtrpon::uiScale() - ratio) < 0.003;
    };
    CHECK(resizeAndWait(0.75));
    CHECK(qAbs(list->visualItemRect(list->item(0)).height() - qRound(rowHeight * 0.75)) <= 1);
    CHECK(tabs->height() >= tabs->tabRect(0).height());
    auto *tileButton = panel->findChild<QToolButton *>(QStringLiteral("playlistTileViewButton"));
    auto *listButton = panel->findChild<QToolButton *>(QStringLiteral("playlistListViewButton"));
    CHECK(tileButton && listButton);
    tileButton->click();
    const QSize smallGrid = list->gridSize();
    CHECK(resizeAndWait(1.0));
    CHECK(qAbs(list->gridSize().width() - smallGrid.width() / 0.75) <= 1);
    CHECK(list->viewMode() == QListView::IconMode);
    CHECK(list->dragEnabled() && list->acceptDrops());
    CHECK(panel->selectedItemId() == ids[1]);
    CHECK(model.snapshot() == before);
    listButton->click();
    CHECK(resizeAndWait(0.75));
    CHECK(resizeAndWait(1.0));
    CHECK(list->gridSize().isEmpty());
    CHECK(list->visualItemRect(list->item(0)).height() == rowHeight);
    CHECK(panel->selectedItemId() == ids[1]);
    CHECK(tabs->height() >= tabs->tabRect(0).height());
    CHECK(model.snapshot() == before);
    window.close();
  }
  vtrpon::setUiScale(1.0);
  application.setStyleSheet(originalSheet);
  application.setFont(originalFont);
  return 0;
}

// VidDeck 1.1 groups the settings pages; rows are looked up by page id.
// "original" keeps the numbering the assertions below were written with.
QStringList settingsNavigationOrder() {
  QStringList order{"playlist", "on_air", "test_pattern", "video_output"};
  if (vtrpon::networkVideoAddonInstalled()) order << "network_video";
  order << "audio_output"
        << "shortcuts" << "midi" << "stream_deck" << "switcher";
  order << "sync" << "appearance" << "time_language" << "addons" << "save_reset";
  return order;
}

int networkSettingsRow(int original) {
  static const char *ids[] = {"playlist", "on_air", "audio_output", "video_output", "retired_virtual_camera",
                              "uvc_audio", "bgm_player", "switcher", "shortcuts", "appearance",
                              "appearance", "test_pattern", "time_language", "operator_monitor",
                              "save_reset"};
  const QStringList order = settingsNavigationOrder();
  if (original == 15) return order.size() + 1; // page count (the hidden Updates page)
  if (original < 0 || original > 14) return original;
  return order.indexOf(QString::fromLatin1(ids[original]));
}

class RuntimeDownloadReceiver final : public QObject {
  Q_OBJECT
public:
  QUrl opened;
public slots:
  void open(const QUrl &url) { opened = url; }
};

int verifyAddonInitializationChecks() {
  using namespace vtrpon;
  struct State { int creates = 0, destroys = 0, listed = 0; bool failCreate = false, failList = false; uint32_t count = 2; };
  static State state;
  state = {};
  VtrPonNetworkVideoApi ndi{};
  ndi.create = [](char *, uint32_t) -> void * { ++state.creates; return state.failCreate ? nullptr : &state; };
  ndi.destroy = [](void *) { ++state.destroys; };
  CHECK(QByteArray(checkNetworkVideoInitialization(&ndi).status) == "ready");
  CHECK(state.creates == 1 && state.destroys == 1 && state.listed == 0);
  state.failCreate = true;
  CHECK(QByteArray(checkNetworkVideoInitialization(&ndi).status) == "initialization_failed");
  CHECK(state.destroys == 1);
  return 0;
}

int verifyAddonOperationalStatus() {
  using namespace vtrpon;
  NetworkVideoSettings ndi;
  NetworkVideoState network;
  network.error = QStringLiteral("old failure");
  CHECK(networkVideoOperationalStatus(ndi, network) == uiText("addons.runtime.operation_off"));
  network.error.clear();
  ndi.outputEnabled = true; ndi.fillEnabled = true;
  network.outputs[0].running = true;
  CHECK(networkVideoOperationalStatus(ndi, network) == uiText("addons.runtime.operation_partial").arg(1).arg(2));
  network.outputs[1].running = true;
  network.outputs[2].error = QStringLiteral("disabled output failure");
  CHECK(networkVideoOperationalStatus(ndi, network) == uiText("addons.runtime.operation_running"));
  network.outputs[1].error = QStringLiteral("sender initialization failed");
  CHECK(networkVideoOperationalStatus(ndi, network).contains(QStringLiteral("sender initialization failed")));
  ndi.outputEnabled = false;
  CHECK(networkVideoOperationalStatus(ndi, network) == uiText("addons.runtime.operation_off"));

  return 0;
}

int verifyAddonRuntimeGuidance(QApplication &application) {
  CHECK(verifyAddonOperationalStatus() == 0);
  CHECK(verifyAddonInitializationChecks() == 0);
  QTemporaryDir directory;
  CHECK(directory.isValid());
  const auto addonFile = directory.filePath(QStringLiteral("addon.json"));
  const auto writeStatus = [&](const char *status) {
    QFile file(addonFile);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(QJsonDocument(QJsonObject{{QStringLiteral("status"), QString::fromLatin1(status)}})
                          .toJson(QJsonDocument::Compact)) > 0;
  };
  const auto waitState = [&](QWidget &widget, const char *state, int timeout = 3000) {
    QElapsedTimer timer; timer.start();
    while (widget.property("runtimeState").toString() != QLatin1StringView(state)
           && timer.elapsed() < timeout) { application.processEvents(); QThread::msleep(5); }
    return widget.property("runtimeState").toString() == QLatin1StringView(state);
  };
  RuntimeDownloadReceiver receiver;
  QDesktopServices::setUrlHandler(QStringLiteral("https"), &receiver, "open");
  {
    CHECK(writeStatus("missing"));
    vtrpon::AddonRuntimeStatusWidget widget(addonFile, nullptr, application.applicationFilePath());
    widget.resize(520, 190); widget.show();
    CHECK(waitState(widget, "missing"));
    auto *message = widget.findChild<QLabel *>(QStringLiteral("addonRuntimeMessage"));
    auto *download = widget.findChild<QPushButton *>(QStringLiteral("addonRuntimeDownload"));
    auto *retry = widget.findChild<QPushButton *>(QStringLiteral("addonRuntimeRetry"));
    CHECK(message && download && retry && download->isVisible() && retry->isEnabled());
    CHECK(message->text().contains(QStringLiteral("NDI Runtime 6")));
    CHECK(widget.downloadUrl().scheme() == QStringLiteral("https"));
    CHECK(widget.downloadUrl().host() == QStringLiteral("ndi.link"));
    receiver.opened.clear(); download->click(); CHECK(receiver.opened == widget.downloadUrl());
    const auto captureDirectory = qEnvironmentVariable("VTRPON_ADDON_RUNTIME_UI_CAPTURE_DIR");
    if (!captureDirectory.isEmpty()) {
      QDir().mkpath(captureDirectory);
      CHECK(widget.grab().save(QDir(captureDirectory).filePath(QStringLiteral("network-runtime-missing.png"))));
      QTranslator japanese;
      CHECK(japanese.load(application.applicationDirPath() + QStringLiteral("/vtrpon_ja.qm")));
      CHECK(application.installTranslator(&japanese)); widget.retranslate(); application.processEvents();
      CHECK(message->text().contains(QStringLiteral("アドオンは導入済みですが")));
      CHECK(download->text() == QStringLiteral("公式ダウンロードを開く"));
      CHECK(widget.grab().save(QDir(captureDirectory).filePath(QStringLiteral("network-runtime-missing-ja.png"))));
      application.removeTranslator(&japanese); widget.retranslate();
    }
    CHECK(writeStatus("ready")); retry->click();
    CHECK(waitState(widget, "ready")); CHECK(download->isHidden());
    CHECK(writeStatus("incompatible")); retry->click();
    CHECK(waitState(widget, "incompatible")); CHECK(download->isVisible());
    CHECK(writeStatus("initialization_failed")); retry->click();
    CHECK(waitState(widget, "initialization_failed"));
    CHECK(widget.findChild<QLabel *>("addonRuntimeSetupHelp"));
    CHECK(widget.findChild<QLabel *>("addonRuntimeSetupHelp")->isVisible());
    CHECK(writeStatus("addon_error")); retry->click();
    CHECK(waitState(widget, "addon_error")); CHECK(download->isHidden());
    CHECK(writeStatus("malformed")); retry->click();
    CHECK(waitState(widget, "error")); CHECK(download->isHidden());
  }
  QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
  CHECK(writeStatus("slow"));
  {
    vtrpon::AddonRuntimeStatusWidget widget(addonFile, nullptr, application.applicationFilePath());
    QElapsedTimer responsive; responsive.start();
    CHECK(waitState(widget, "timeout", 6500));
    CHECK(responsive.elapsed() < 6400);
    application.processEvents();
  }
  {
    auto *widget = new vtrpon::AddonRuntimeStatusWidget(addonFile, nullptr, application.applicationFilePath());
    widget->check(); application.processEvents();
    QElapsedTimer elapsed; elapsed.start(); delete widget;
    CHECK(elapsed.elapsed() < 250);
    application.processEvents();
  }
  CHECK(writeStatus("ready"));
  vtrpon::AddonRuntimeStatusWidget noHelper(addonFile, nullptr,
      directory.filePath(QStringLiteral("missing-probe.exe")));
  CHECK(waitState(noHelper, "check_unavailable"));
  CHECK(QFile::remove(addonFile)); noHelper.check();
  CHECK(noHelper.isHidden());
  return 0;
}

int verifyAddonRuntimeStartupWarning(QApplication &application) {
  using namespace vtrpon;
  QTemporaryDir directory;
  CHECK(directory.isValid());
  const auto writeStatus = [&](const QString &fileName, const char *status) {
    QFile file(directory.filePath(fileName));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(QJsonDocument(QJsonObject{{QStringLiteral("status"), QString::fromLatin1(status)}})
        .toJson(QJsonDocument::Compact)) > 0;
  };
  const auto waitFor = [&](auto predicate, int timeout = 3000) {
    QElapsedTimer timer; timer.start();
    while (!predicate() && timer.elapsed() < timeout) {
      application.processEvents();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      QThread::msleep(5);
    }
    return predicate();
  };
  QWidget controller;
  controller.show();
  const QString ndiFile = directory.filePath(QStringLiteral("ndi.json"));
  const QVector<AddonRuntimeTarget> targets{{QStringLiteral("ndi"), QStringLiteral("NDI"), ndiFile}};
  const auto start = [&](const QString &probe = {}) {
    return QPointer<AddonRuntimeStartupWarning>(new AddonRuntimeStartupWarning(&controller, targets,
        probe.isEmpty() ? application.applicationFilePath() : probe));
  };
  auto absent = start();
  CHECK(!absent->isVisible()); CHECK(waitFor([&] { return absent.isNull(); }));
  CHECK(writeStatus(QStringLiteral("ndi.json"), "ready"));
  auto ready = start();
  CHECK(!ready->isVisible()); CHECK(waitFor([&] { return ready.isNull(); }));

  CHECK(writeStatus(QStringLiteral("ndi.json"), "missing"));
  auto warning = start();
  CHECK(waitFor([&] { return warning && warning->isVisible(); }));
  CHECK(!warning->isModal() && controller.isEnabled() && QApplication::activeModalWidget() == nullptr);
  auto *ndi = static_cast<AddonRuntimeStatusWidget *>(warning->findChild<QWidget *>("networkVideoRuntimeStatus"));
  CHECK(ndi && ndi->isVisible());
  CHECK(ndi->findChild<QPushButton *>("addonRuntimeDownload")->isVisible());
  const auto captures = qEnvironmentVariable("VTRPON_ADDON_RUNTIME_UI_CAPTURE_DIR");
  if (!captures.isEmpty()) {
    CHECK(QDir().mkpath(captures));
    QTranslator japanese;
    CHECK(japanese.load(application.applicationDirPath() + QStringLiteral("/vtrpon_ja.qm")));
    CHECK(application.installTranslator(&japanese)); application.processEvents();
    CHECK(warning->windowTitle() == QStringLiteral("アドオンの動作環境に注意が必要です"));
    CHECK(warning->findChild<QPushButton *>("addonRuntimeClose")->text() == QStringLiteral("閉じる"));
    const QString originalSkin = currentControllerSkinKey();
    for (const QString &skin : {QStringLiteral("viddeck-flat")}) {
      CHECK(applyControllerSkin(application, skin)); application.processEvents();
      CHECK(warning->findChild<QPushButton *>("addonRuntimeClose")->text() == QStringLiteral("閉じる"));
      CHECK(warning->grab().save(QDir(captures).filePath(QStringLiteral("startup-runtime-%1-ja.png").arg(skin))));
    }
    CHECK(applyControllerSkin(application, originalSkin));
    application.removeTranslator(&japanese); application.processEvents();
  }
  CHECK(writeStatus(QStringLiteral("ndi.json"), "ready")); ndi->check();
  CHECK(waitFor([&] { return warning.isNull(); }));

  auto noHelper = start(directory.filePath(QStringLiteral("missing-probe")));
  CHECK(waitFor([&] { return noHelper && noHelper->isVisible(); }));
  for (auto *widget : noHelper->findChildren<QWidget *>()) {
    auto *runtime = dynamic_cast<AddonRuntimeStatusWidget *>(widget);
    if (!runtime) continue;
    CHECK(runtime->runtimeState() == QLatin1StringView("check_unavailable"));
    CHECK(runtime->findChild<QPushButton *>("addonRuntimeDownload")->isHidden());
  }
  noHelper->close(); CHECK(waitFor([&] { return noHelper.isNull(); }));
  CHECK(writeStatus(QStringLiteral("ndi.json"), "slow"));
  auto stalled = start();
  int ticks = 0;
  QTimer heartbeat;
  QObject::connect(&heartbeat, &QTimer::timeout, &controller, [&] { ++ticks; });
  heartbeat.start(10);
  CHECK(waitFor([&] { return stalled && stalled->isVisible(); }, 6500));
  CHECK(ticks > 20 && controller.isEnabled());
  CHECK(stalled->findChild<QWidget *>("networkVideoRuntimeStatus")->property("runtimeState").toString() == QLatin1StringView("timeout"));
  stalled->close(); CHECK(waitFor([&] { return stalled.isNull(); }));
  heartbeat.stop();
  AddonManagementPage management;
  CHECK(management.findChild<QWidget *>("networkVideoRuntimeStatus"));
  return 0;
}

int verifyMissingAddons(QApplication &application) {
  using namespace vtrpon;
  QTranslator english;
  CHECK(english.load(application.applicationDirPath() + QStringLiteral("/vtrpon_en.qm")));
  application.installTranslator(&english);
  CHECK(!networkVideoAddonInstalled());
  {
    auto settings = makeControllerSettings();
    settings.setValue("networkVideo/outputEnabled", true);
  }
  SwitcherControlSettings switcherSettings;
  CHECK(saveSwitcherControlSettings(switcherSettings));
  SwitcherController switcher(nullptr);
  CHECK(switcher.isShutdownComplete()); // No worker while Roland is off.
  switcher.applySettings(switcherSettings);
  CHECK(switcher.isShutdownComplete() && !switcher.switcherReady());

  NetworkVideoRuntime network;
  CHECK(network.shutdownComplete()); // No discovery/retry thread was launched.
  applyNetworkVideoSettings({true, QStringLiteral("saved-output")});

  ControllerSettingsDialog dialog(nullptr, nullptr);
  // VidDeck 1.29: ATEM was removed.
  CHECK(!dialog.findChild<QWidget *>(QStringLiteral("atemSwitcherSettingsCard")));
  CHECK(!dialog.findChild<QWidget *>(QStringLiteral("atemRuntimeStatus")));
  // VidDeck: VST plug-ins were removed; Settings has no VST controls.
  CHECK(!dialog.findChild<QCheckBox *>(QStringLiteral("useVstPluginsCheckBox")));
  auto *roland = dialog.findChild<QCheckBox *>(QStringLiteral("rolandV8HdEnabledCheckBox"));
  CHECK(!dialog.findChild<QWidget *>(QStringLiteral("networkVideoSettingsPage")));
  CHECK(roland && roland->toolTip().isEmpty());
  roland->setChecked(true);
  CHECK(loadSwitcherControlSettings().rolandV8HdEnabled);
  dialog.reloadSavedSettings();
  CHECK(roland->isChecked());

  QElapsedTimer elapsed; elapsed.start();
  while (elapsed.elapsed() < 3200) {
    application.processEvents(); QThread::msleep(10);
  }
  const auto state = networkVideoState();
  CHECK(!state.outputRunning);
  CHECK(state.error.isEmpty() && state.sentFrames == 0 && !networkVideoOutputGeneration());
  CHECK(savedNetworkVideoSettings().outputEnabled);
  network.requestShutdown(); switcher.requestShutdown();
  CHECK(network.shutdownComplete() && switcher.isShutdownComplete());
  std::puts("PASS: absent NDI UI, saved ON and idle runtime");
  return 0;
}


int verifyMissingAddonsInChild(QApplication &application) {
  // Run the normal test binary without optional payloads. Do not rename/remove
  // the developer's installed add-ons or touch their configuration.
  QTemporaryDir directory;
  CHECK(directory.isValid());
  const auto executable = directory.filePath(QFileInfo(application.applicationFilePath()).fileName());
  CHECK(QFile::copy(application.applicationFilePath(), executable));
  CHECK(QFile::copy(application.applicationDirPath() + QStringLiteral("/vtrpon_en.qm"),
                   directory.filePath(QStringLiteral("vtrpon_en.qm"))));
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("QT_PLUGIN_PATH", application.libraryPaths().join(QDir::listSeparator()));
  // The normal Windows deployment includes qwindows, not the offscreen plug-in.
  environment.insert("QT_QPA_PLATFORM", "windows");
  QProcess child;
  child.setProcessEnvironment(environment);
  child.start(executable, {QStringLiteral("--verify-missing-addons")});
  CHECK(child.waitForStarted(5000));
  const bool finished = child.waitForFinished(20000);
  if (!finished) { child.kill(); child.waitForFinished(5000); }
  const auto output = child.readAllStandardOutput() + child.readAllStandardError();
  std::fwrite(output.constData(), 1, size_t(output.size()), stdout);
  CHECK(finished);
  CHECK(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0);
  return 0;
}

#include "playlist_panel_drag_drop_test.moc"

int main(int argc, char *argv[]) {
  if (argc == 2 && QByteArray(argv[1]) == "--verify-missing-addons") {
    // Keep child startup diagnostics in the test output, including Qt failures.
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &message) {
      std::fprintf(stderr, "%s\n", qPrintable(message)); std::fflush(stderr);
    });
  }
  // Disposable probe used only by the runtime-guidance tests. It never loads
  // a vendor DLL or changes the machine's installed runtime/COM registration.
  if (argc == 5 && QByteArray(argv[1]) == "--kind" && QByteArray(argv[3]) == "--addon-file") {
    QCoreApplication probeApplication(argc, argv);
    QFile file(QString::fromLocal8Bit(argv[4]));
    if (!file.open(QIODevice::ReadOnly)) return 2;
    const auto data = file.readAll();
    const auto status = QJsonDocument::fromJson(data).object().value(QStringLiteral("status")).toString();
    if (status == QLatin1StringView("slow")) QThread::msleep(15000);
    if (status == QLatin1StringView("malformed")) { std::fputs("not JSON", stdout); return 0; }
    std::fwrite(data.constData(), 1, size_t(data.size()), stdout);
    return 0;
  }
  QTemporaryDir settingsDirectory;
  CHECK(settingsDirectory.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     settingsDirectory.path());
  qputenv("VTRPON_SWITCHER_SETTINGS_FILE",
          QDir(settingsDirectory.path())
              .filePath(QStringLiteral("switcher-settings.ini"))
              .toUtf8());
  QApplication application(argc, argv);
  if (application.arguments().contains(QStringLiteral("--addon-runtime-only"))) {
    QTranslator english;
    CHECK(english.load(application.applicationDirPath() + QStringLiteral("/vtrpon_en.qm")));
    CHECK(application.installTranslator(&english));
    CHECK(verifyAddonRuntimeGuidance(application) == 0);
    return verifyAddonRuntimeStartupWarning(application);
  }
  if (application.arguments().contains(QStringLiteral("--verify-addon-restart-only"))) {
    ControllerSettingsDialog dialog(nullptr, nullptr);
    return verifyAddonRestartPrompt(application, dialog);
  }
  if (application.arguments().contains(QStringLiteral("--verify-missing-addons")))
    return verifyMissingAddons(application);
  CHECK(verifyMissingAddonsInChild(application) == 0);
  if (application.arguments().contains(QStringLiteral("--verify-addon-absence-only"))) return 0;
  {
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    auto *pflButton = new QPushButton(QStringLiteral("PFL"), &window);
    layout->addWidget(pflButton);
    PlaylistModel model;
    auto *panel = new PlaylistPanel(&model, &window, false);
    layout->addWidget(panel);
    auto *list = panel->findChild<QListWidget *>(QStringLiteral("playlistList"));
    auto *name = panel->findChild<QLineEdit *>(QStringLiteral("playlistNameEdit"));
    auto *combo = panel->findChild<QComboBox *>(QStringLiteral("playlistBulkOperationComboBox"));
    CHECK(list && name && combo);
    QTemporaryFile media(QDir::tempPath() + QStringLiteral("/arrows-XXXXXX.mp4"));
    CHECK(media.open());
    PlaylistItemRegistration registration;
    registration.filePath = media.fileName();
    const auto ids = model.addItems({registration, registration, registration});
    CHECK(ids.size() == 3);
    window.show();
    window.activateWindow();
    application.processEvents();
    const auto press = [](QWidget *target, int key, bool repeat = false) {
      QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier, QString(), repeat);
      QApplication::sendEvent(target, &event);
    };
    for (const auto mode : {QListView::ListMode, QListView::IconMode}) {
      list->setViewMode(mode);
      for (const int key : {Qt::Key_Up, Qt::Key_Down}) {
        for (QWidget *origin : {static_cast<QWidget *>(pflButton),
                               static_cast<QWidget *>(name),
                               static_cast<QWidget *>(combo),
                               static_cast<QWidget *>(list)}) {
          // A stale current row must not count as a selected item.
          list->setCurrentRow(2);
          list->clearSelection();
          origin->setFocus();
          CHECK(panel->selectedItemId() == 0);
          const QString originalName = name->text();
          const int originalOption = combo->currentIndex();
          QKeyEvent overrideEvent(QEvent::ShortcutOverride, key, Qt::NoModifier);
          overrideEvent.ignore();
          QApplication::sendEvent(origin, &overrideEvent);
          CHECK(overrideEvent.isAccepted());
          CHECK(panel->selectedItemId() == 0);
          press(origin, key);
          CHECK(panel->selectedItemId() == ids[0]);
          CHECK(window.focusWidget() == list);
          CHECK(name->text() == originalName && combo->currentIndex() == originalOption);
          press(list, Qt::Key_Down);
          CHECK(panel->selectedItemId() == ids[1]);
          press(list, Qt::Key_Down, true);
          CHECK(panel->selectedItemId() == ids[2]);
          press(list, Qt::Key_Down);
          CHECK(panel->selectedItemId() == ids[2]);
          press(list, Qt::Key_Up);
          CHECK(panel->selectedItemId() == ids[1]);
          press(list, Qt::Key_Up);
          press(list, Qt::Key_Up);
          CHECK(panel->selectedItemId() == ids[0]);
          CHECK(window.focusWidget() == list);
          CHECK(model.itemIdAt(model.activePlaylistNumber(), 0) == ids[0]);
        }
      }
    }
    // Dialog and popup arrows retain their own navigation.
    QDialog dialog(&window);
    auto *dialogLayout = new QVBoxLayout(&dialog);
    auto *dialogCombo = new QComboBox(&dialog);
    dialogCombo->addItems({QStringLiteral("A"), QStringLiteral("B")});
    dialogLayout->addWidget(dialogCombo);
    dialog.show();
    application.processEvents();
    press(dialogCombo, Qt::Key_Down);
    CHECK(dialogCombo->currentIndex() == 1 && panel->selectedItemId() == ids[0]);
    dialog.hide();
    window.activateWindow();
    combo->showPopup();
    QElapsedTimer popupWait;
    popupWait.start();
    while (!QApplication::activePopupWidget() && popupWait.elapsed() < 1000) {
      application.processEvents();
      QThread::msleep(5);
    }
    CHECK(QApplication::activePopupWidget());
    const auto popupRow = combo->view()->currentIndex().row();
    press(combo->view(), Qt::Key_Down);
    CHECK(combo->view()->currentIndex().row() > popupRow);
    CHECK(panel->selectedItemId() == ids[0]);
    combo->hidePopup();
    // An empty active playlist consumes arrows without jumping to controls.
    const int emptyPlaylist = model.createPlaylist();
    CHECK(model.setActivePlaylistNumber(emptyPlaylist));
    CHECK(list->count() == 0);
    for (const int key : {Qt::Key_Up, Qt::Key_Down}) {
      pflButton->setFocus();
      press(pflButton, key);
      CHECK(panel->selectedItemId() == 0 && window.focusWidget() == list);
    }
  }
  {
    PlaylistModel deleteModel;
    ControllerOperations deleteOperations;
    PlaylistPanel deletePanel(&deleteModel, nullptr, false, nullptr, false, &deleteOperations);
    QTemporaryFile media(QDir::tempPath() + QStringLiteral("/delete-XXXXXX.mp4"));
    CHECK(media.open());
    PlaylistItemRegistration registration;
    registration.filePath = media.fileName();
    const auto ids = deleteModel.addItems({registration, registration});
    CHECK(ids.size() == 2);
    auto *list = deletePanel.findChild<QListWidget *>(QStringLiteral("playlistList"));
    auto *nameEdit = deletePanel.findChild<QLineEdit *>(QStringLiteral("playlistNameEdit"));
    CHECK(list && nameEdit);
    int removals = 0;
    quint64 removedId = 0;
    deleteOperations.bind<quint64>(ControllerOperations::Action::RemoveItem, &deletePanel,
                     [&](quint64 id) {
      ++removals;
      removedId = id;
      deleteModel.removeItem(id);
    });
    QStringList removalSources;
    QObject::connect(&deleteOperations, &ControllerOperations::operationAboutToExecute,
                     &deletePanel, [&](ControllerOperations::Action action,
                                       const QVariantList &, const QString &source) {
      if (action == ControllerOperations::Action::RemoveSelectedItem ||
          action == ControllerOperations::Action::RemoveItem) removalSources.append(source);
    });
    deletePanel.show();
    deletePanel.activateWindow();
    list->setCurrentRow(0);
    list->setFocus();
    QApplication::processEvents();
    auto pressDelete = [](QWidget *target, bool repeat = false) {
      QKeyEvent press(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier,
                      QString(), repeat);
      QApplication::sendEvent(target, &press);
      QKeyEvent release(QEvent::KeyRelease, Qt::Key_Delete, Qt::NoModifier);
      QApplication::sendEvent(target, &release);
    };
    deleteModel.setOnAirItemId(ids[0]);
    pressDelete(list);
    CHECK(removals == 0);
    deleteModel.setOnAirItemId(0);
    nameEdit->setFocus();
    nameEdit->setText(QStringLiteral("abc"));
    nameEdit->setCursorPosition(0);
    pressDelete(nameEdit);
    CHECK(nameEdit->text() == QStringLiteral("bc"));
    CHECK(removals == 0);
    list->setFocus();
    list->clearSelection();
    pressDelete(list);
    CHECK(removals == 0);
    list->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
    pressDelete(list, true);
    CHECK(removals == 0);
    CHECK(removalSources.isEmpty());
    auto *removeButton = deletePanel.findChild<QPushButton *>(QStringLiteral("playlistDeleteButton"));
    CHECK(removeButton);
    int buttonClicks = 0;
    QObject::connect(removeButton, &QPushButton::clicked, &deletePanel, [&] { ++buttonClicks; });
    removeButton->setEnabled(false);
    // VidDeck 1.35.4: the Delete key never removes a clip (list or tile
    // view, MULTI included); the right-click menu and MIDI / Stream Deck do.
    pressDelete(list);
    CHECK(removals == 0 && deleteModel.itemCount() == 2);
    CHECK(buttonClicks == 0);
    list->setViewMode(QListView::IconMode);
    list->setCurrentRow(0, QItemSelectionModel::ClearAndSelect);
    pressDelete(list);
    CHECK(removals == 0 && deleteModel.itemCount() == 2);
    CHECK(removalSources.isEmpty());
    CHECK(deleteOperations.executeFrom("MIDI", ControllerOperations::Action::RemoveSelectedItem).status ==
          ControllerOperations::Status::Invoked);
    CHECK(removals == 1 && deleteModel.itemCount() == 1);
  }
  {
    PlaylistModel crossfadeModel;
    PlaylistPanel crossfadePanel(&crossfadeModel, nullptr, false);
    auto *checkBox = crossfadePanel.findChild<QCheckBox *>(
        QStringLiteral("playlistCrossfadeCheckBox"));
    auto *duration = crossfadePanel.findChild<QDoubleSpinBox *>(
        QStringLiteral("playlistCrossfadeDurationSpinBox"));
    auto *tabs = crossfadePanel.findChild<QTabBar *>();
    CHECK(checkBox && duration && tabs);
    const int first = crossfadeModel.activePlaylistNumber();
    CHECK(!crossfadePanel.crossfadeEnabled());
    checkBox->setChecked(true);
    const int second = crossfadeModel.createPlaylist();
    CHECK(crossfadeModel.setActivePlaylistNumber(second));
    CHECK(!crossfadePanel.crossfadeEnabled());
    CHECK(!duration->isEnabled());
    tabs->setCurrentIndex(0);
    CHECK(crossfadeModel.activePlaylistNumber() == first);
    CHECK(crossfadePanel.crossfadeEnabled());
    CHECK(duration->isEnabled());
    CHECK(crossfadeModel.setActivePlaylistNumber(second));
    checkBox->setChecked(true);
    CHECK(crossfadeModel.setActivePlaylistNumber(first));
    checkBox->setChecked(false);
    CHECK(crossfadeModel.setActivePlaylistNumber(second));
    CHECK(crossfadePanel.crossfadeEnabled());
    CHECK(duration->isEnabled());
    CHECK(crossfadeModel.setActivePlaylistNumber(first));
    CHECK(!crossfadePanel.crossfadeEnabled());
    CHECK(!duration->isEnabled());
    CHECK(crossfadeModel.setActivePlaylistNumber(second));
    duration->setValue(2.7);
    const auto savedCrossfade = crossfadeModel.snapshot();
    checkBox->setChecked(false);
    duration->setValue(0.5);
    CHECK(crossfadeModel.restoreSnapshot(savedCrossfade));
    CHECK(crossfadePanel.crossfadeEnabled());
    CHECK(duration->isEnabled());
    CHECK(crossfadePanel.crossfadeDurationMs() == 2700);
    CHECK(crossfadeModel.setActivePlaylistNumber(first));
    CHECK(!crossfadePanel.crossfadeEnabled());
    CHECK(crossfadePanel.crossfadeDurationMs() == 2700);
    CHECK(crossfadeModel.setActivePlaylistNumber(second));
    CHECK(crossfadeModel.restoreSnapshot(PlaylistModel().snapshot()));
    CHECK(!crossfadePanel.crossfadeEnabled());
    CHECK(!duration->isEnabled());
    CHECK(crossfadePanel.crossfadeDurationMs() == kDefaultItemFadeDurationMs);
  }
  CHECK(verifyPlaylistWindowScaling(application) == 0);
  CHECK(verifyPlaylistPanelUsesSpareWidth(application) == 0);
  CHECK(verifySelectionOperations() == 0);
  CHECK(verifyOnAirFollow() == 0);
  CHECK(verifyBulkUndoPresentation() == 0);
  CHECK(verifyPlaylistOperationGuards() == 0);
  CHECK(verifyPlaylistDeletion() == 0);
  CHECK(verifyThumbnailReuse() == 0);
  QSettings isolatedSettings(
      QDir(settingsDirectory.path()).filePath(QStringLiteral("settings.ini")),
      QSettings::IniFormat);
  CHECK(vtrpon::loadPlaylistEditActivationMode(isolatedSettings) ==
        PlaylistEditActivationMode::EditButton);
  CHECK(!vtrpon::loadAutoSelectNextItemAfterOnAir(isolatedSettings));
  CHECK(!vtrpon::loadPreferAudioAlbumArt(isolatedSettings));
  CHECK(!vtrpon::loadAllowSameItemOnAirRetake(isolatedSettings));
  CHECK(vtrpon::loadShowPlaybackRateControls(isolatedSettings));
  CHECK(!vtrpon::loadDisableFtbButton(isolatedSettings));
  CHECK(vtrpon::savePlaylistSettings(
      isolatedSettings, PlaylistEditActivationMode::Selection, true, true));
  CHECK(vtrpon::saveOnAirSettings(isolatedSettings, true, false, true));
  CHECK(vtrpon::loadPlaylistEditActivationMode(isolatedSettings) ==
        PlaylistEditActivationMode::Selection);
  CHECK(vtrpon::loadAutoSelectNextItemAfterOnAir(isolatedSettings));
  CHECK(vtrpon::loadPreferAudioAlbumArt(isolatedSettings));
  CHECK(vtrpon::loadAllowSameItemOnAirRetake(isolatedSettings));
  CHECK(!vtrpon::loadShowPlaybackRateControls(isolatedSettings));
  CHECK(vtrpon::loadDisableFtbButton(isolatedSettings));
  CHECK(!vtrpon::loadOnAirToggleMode(isolatedSettings));
  CHECK(vtrpon::saveOnAirSettings(isolatedSettings, true, false, true, true));
  CHECK(vtrpon::loadOnAirToggleMode(isolatedSettings));
  CHECK(!vtrpon::loadAllowSameItemOnAirRetake(isolatedSettings));
  CHECK(vtrpon::saveOnAirSettings(isolatedSettings, true, false, true));
  {
    const QString mappingKey = QStringLiteral("audio/uvcMappings/") + QString(64, QLatin1Char('a'));
    isolatedSettings.setValue(mappingKey, QStringLiteral("device-test"));
    isolatedSettings.setValue(QStringLiteral("fileDialog/lastMediaDirectory"), QStringLiteral("keep"));
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("player/backgroundColor").toString() == QStringLiteral("#000000"));
    CHECK(!vtrpon::controllerSettingsSnapshot(isolatedSettings).contains("player/fadeToBackground"));
    isolatedSettings.setValue(QStringLiteral("player/backgroundColor"), QStringLiteral("#123abc"));
    isolatedSettings.setValue(QStringLiteral("player/fadeToBackground"), true);
    isolatedSettings.setValue("time/timeZone", "Asia/Tokyo");
    isolatedSettings.setValue("time/remainingTotal", true);
    isolatedSettings.setValue("time/fontFamily", "Consolas");
    isolatedSettings.setValue("time/fontSize", 24);
    isolatedSettings.setValue("video/programOutput4k", true);
    const QStringList patternEntries{
        QStringLiteral("builtin:bars.png"),
        settingsDirectory.filePath(QStringLiteral("custom-pattern.png"))};
    isolatedSettings.setValue("testPatterns/entries", patternEntries);
    isolatedSettings.setValue("networkVideo/compositeEnabled", false);
    isolatedSettings.setValue("networkVideo/fillEnabled", true);
    isolatedSettings.setValue("networkVideo/keyEnabled", true);
    isolatedSettings.setValue("networkVideo/alphaEnabled", true);
    isolatedSettings.setValue("networkVideo/fillFormat", "premultiplied");
    isolatedSettings.setValue("switcher/roland/model", "vr50hd-mk2");
    isolatedSettings.setValue("switcher/rolandVr50Hd/host", "192.168.2.1");
    isolatedSettings.setValue("switcher/rolandVr50Hd/port", 8023);
    isolatedSettings.setValue("switcher/rolandVr50Hd/sourceNumber", 4);
    isolatedSettings.setValue("switcher/rolandVr50Hd/takeProgramWhenOnAir", true);
    const auto snapshot = vtrpon::controllerSettingsSnapshot(isolatedSettings);
    CHECK(!snapshot.contains("player/fadeToBackground"));
    auto legacySnapshot = snapshot;
    legacySnapshot.insert("player/fadeToBackground", false);
    // Exports made before 1.13 may carry the removed live input settings.
    legacySnapshot.insert("networkVideo/inputEnabled", true);
    legacySnapshot.insert("deckLink/inputEnabled", true);
    legacySnapshot.insert("deckLink/inputMode", "0");
    // VidDeck 1.29.0: ATEM, DeckLink and the virtual camera were removed.
    legacySnapshot.insert("virtualCamera/enabled", true);
    legacySnapshot.insert("deckLink/outputEnabled", true);
    legacySnapshot.insert("switcher/atem/enabled", true);
    legacySnapshot.insert(mappingKey, "device-test");
    // VidDeck 1.28.0: the return monitor, timer, still capture and BGM player were removed.
    legacySnapshot.insert("operatorMonitor/timerEnabled", true);
    legacySnapshot.insert("files/stillCaptureDirectory", "C:/captures");
    legacySnapshot.insert("audio/showBgmPlayerControls", true);
    CHECK(vtrpon::replaceControllerSettings(isolatedSettings, legacySnapshot));
    CHECK(!isolatedSettings.contains("player/fadeToBackground"));
    CHECK(!isolatedSettings.contains(mappingKey) && !isolatedSettings.contains("networkVideo/inputEnabled"));
    CHECK(!isolatedSettings.contains("operatorMonitor/timerEnabled") &&
          !isolatedSettings.contains("files/stillCaptureDirectory") &&
          !isolatedSettings.contains("audio/showBgmPlayerControls"));
    CHECK(!isolatedSettings.contains("virtualCamera/enabled") &&
          !isolatedSettings.contains("deckLink/outputEnabled") &&
          !isolatedSettings.contains("switcher/atem/enabled"));
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings) == snapshot);
    CHECK(snapshot.value("video/programOutput4k").toBool());
    CHECK(snapshot.value("playlist/preferAudioAlbumArt").toBool());
    CHECK(!snapshot.contains("virtualCamera/enabled"));
    CHECK(snapshot.value("testPatterns/entries").toArray().size() == 2);
    const QString exportPath = settingsDirectory.filePath(QStringLiteral("settings.json"));
    CHECK(vtrpon::exportControllerSettings(isolatedSettings, exportPath));
    CHECK(vtrpon::replaceControllerSettings(isolatedSettings, {}));
    CHECK(!vtrpon::controllerSettingsSnapshot(isolatedSettings).value("video/programOutput4k").toBool());
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("switcher/roland/model").toString() == QStringLiteral("v8hd"));
    CHECK(!isolatedSettings.contains("switcher/rolandVr50Hd/host"));
    CHECK(!isolatedSettings.contains("testPatterns/entries"));
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("testPatterns/entries").isNull());
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("networkVideo/compositeEnabled").toBool());
    CHECK(!isolatedSettings.value("networkVideo/fillEnabled").toBool());
    CHECK(!isolatedSettings.value("networkVideo/keyEnabled").toBool());
    CHECK(!isolatedSettings.value("networkVideo/alphaEnabled").toBool());
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("networkVideo/fillFormat").toString() == QStringLiteral("straight"));
    CHECK(!isolatedSettings.contains(mappingKey));
    CHECK(isolatedSettings.value(QStringLiteral("fileDialog/lastMediaDirectory")).toString() == QStringLiteral("keep"));
    CHECK(vtrpon::importControllerSettings(isolatedSettings, exportPath));
    QSettings reopened(isolatedSettings.fileName(), QSettings::IniFormat);
    CHECK(vtrpon::controllerSettingsSnapshot(reopened) == snapshot);
    CHECK(vtrpon::loadPreferAudioAlbumArt(reopened));
    CHECK(reopened.value("testPatterns/entries").toStringList() == patternEntries);
    auto emptyPatterns = snapshot;
    emptyPatterns.insert("testPatterns/entries", QJsonArray{});
    CHECK(vtrpon::replaceControllerSettings(isolatedSettings, emptyPatterns));
    CHECK(isolatedSettings.contains("testPatterns/entries"));
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings).value("testPatterns/entries").toArray().isEmpty());
    auto olderExport = snapshot;
    olderExport.remove("testPatterns/entries");
    CHECK(vtrpon::replaceControllerSettings(isolatedSettings, olderExport));
    CHECK(!isolatedSettings.contains("testPatterns/entries"));
    CHECK(vtrpon::replaceControllerSettings(isolatedSettings, snapshot));
    auto invalid = snapshot;
    invalid.insert("testPatterns/entries", QStringLiteral("not an array"));
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("testPatterns/entries", QJsonArray{QStringLiteral("relative.png")});
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("testPatterns/entries", QJsonArray{QStringLiteral("builtin:../bad.png")});
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("testPatterns/entries", QJsonArray{true});
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("networkVideo/fillFormat", "invalid");
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("time/timeZone", "Invalid/Zone");
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert("time/fontSize", 49);
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert(QStringLiteral("player/backgroundColor"), QStringLiteral("#00000000"));
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert(QStringLiteral("player/backgroundColor"), QStringLiteral("nonsense"));
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    invalid = snapshot;
    invalid.insert(QStringLiteral("onAir/allowSameItemRetake"), QStringLiteral("true"));
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    for (const auto &entry : QList<QPair<QString, QJsonValue>>{
             {"switcher/roland/model", "unknown"},
             {"switcher/rolandVr50Hd/host", "999.1.1.1"},
             {"switcher/rolandVr50Hd/port", 65536},
             {"switcher/rolandVr50Hd/sourceNumber", 5}}) {
      invalid = snapshot;
      invalid.insert(entry.first, entry.second);
      CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    }
    invalid = snapshot;
    invalid.insert(QStringLiteral("unknown/key"), true);
    CHECK(!vtrpon::replaceControllerSettings(isolatedSettings, invalid));
    QFile corrupt(exportPath);
    CHECK(corrupt.open(QIODevice::WriteOnly));
    CHECK(corrupt.write("{broken") > 0);
    corrupt.close();
    CHECK(!vtrpon::importControllerSettings(isolatedSettings, exportPath));
    CHECK(vtrpon::controllerSettingsSnapshot(isolatedSettings) == snapshot);
    CHECK(!vtrpon::exportControllerSettings(isolatedSettings, settingsDirectory.path()));
  }

  QTranslator englishTranslator;
  CHECK(englishTranslator.load(
      QCoreApplication::applicationDirPath()
      + QStringLiteral("/vtrpon_en.qm")));
  CHECK(application.installTranslator(&englishTranslator));
  CHECK(verifyAddonRuntimeGuidance(application) == 0);
  CHECK(verifyAddonRuntimeStartupWarning(application) == 0);
  {
    QFile skin(QDir(QFileInfo(QString::fromUtf8(__FILE__)).absolutePath())
        .filePath(QStringLiteral("../apps/desktop/skins/viddeck-flat/controller.qss")));
    CHECK(skin.open(QIODevice::ReadOnly));
    const QString sheet = QString::fromUtf8(skin.readAll());
    const QFont baseFont = application.font();
    for (qreal scale : {1.0, 4.0 / 3.0, 2.0}) {
      vtrpon::setUiScale(scale);
      QFont font = baseFont;
      font.setPointSizeF(baseFont.pointSizeF() * scale);
      application.setFont(font);
      application.setStyleSheet(vtrpon::scaledStyleSheet(sheet));
      PlaylistModel scaledModel;
      PlaylistPanel scaledPanel(&scaledModel, nullptr, false);
      scaledPanel.resize(vtrpon::scaleSize(664, 940));
      scaledPanel.show();
      application.processEvents();
      auto *tabs = scaledPanel.findChild<QTabBar *>(QStringLiteral("playlistTabs"));
      CHECK(tabs && tabs->count() >= 2);
      std::fprintf(stderr, "density tabs scale=%.3f height=%d tabHeight=%d hint=%d\n",
          scale, tabs->height(), tabs->tabRect(0).height(), tabs->sizeHint().height());
      CHECK(tabs->rect().contains(tabs->tabRect(0)));
      const QString captureDir = qEnvironmentVariable("VTRPON_DENSITY_CAPTURE_DIR");
      if (!captureDir.isEmpty()) {
        CHECK(QDir().mkpath(captureDir));
        CHECK(scaledPanel.grab().save(QDir(captureDir).filePath(
            QStringLiteral("playlist-%1.png").arg(qRound(scale * 100)))));
      }
    }
    application.setStyleSheet(QString());
    application.setFont(baseFont);
    vtrpon::setUiScale(1.0);
  }
  {
    PlaylistModel toggleModel;
    PlaylistPanel togglePanel(&toggleModel, nullptr, false);
    PlaylistItemRegistration item;
    QTemporaryFile image(QDir::tempPath() + QStringLiteral("/toggle-XXXXXX.png"));
    CHECK(createImageFile(image, Qt::blue));
    item.filePath = image.fileName();
    item.mediaType = PlaylistMediaType::StillImage;
    const auto ids = toggleModel.addItems({item, item});
    CHECK(ids.size() == 2);
    auto *button = togglePanel.findChild<QPushButton *>(QStringLiteral("playlistOnAirButton"));
    auto *list = togglePanel.findChild<QListWidget *>();
    CHECK(button && list);
    list->setCurrentRow(0);
    int takeCount = 0, offCount = 0;
    QObject::connect(&togglePanel, &PlaylistPanel::onAirRequested, &togglePanel,
        [&] { ++takeCount; });
    QObject::connect(&togglePanel, &PlaylistPanel::offAirRequested, &togglePanel,
        [&] { ++offCount; toggleModel.setOnAirItemId(0); });
    togglePanel.setOnAirToggleMode(true);
    CHECK(toggleModel.onAirItemId() == 0);
    CHECK(button->text() == QStringLiteral("ON AIR"));
    button->click();
    CHECK(takeCount == 1 && offCount == 0);
    // A failed take must not change the presentation just because it was clicked.
    CHECK(button->text() == QStringLiteral("ON AIR"));
    toggleModel.setOnAirItemId(ids[0]);
    CHECK(button->text() == QStringLiteral("ON AIR"));
    list->setCurrentRow(1);
    button->click();
    CHECK(takeCount == 1 && offCount == 1);
    CHECK(button->text() == QStringLiteral("ON AIR"));
    toggleModel.setOnAirItemId(ids[0]);
    list->setCurrentRow(-1);
    CHECK(button->isEnabled());
    button->click();
    CHECK(offCount == 2);
    togglePanel.setOnAirToggleMode(false);
    CHECK(button->text() == QStringLiteral("ON AIR"));
    CHECK(!button->isEnabled());
  }

  {
    QWidget programWindow;
    QWidget controllerWindow;
    QMenuBar viewMenuBar;
    vtrpon::ViewMenuController viewController(&viewMenuBar, &programWindow, &controllerWindow);
    ControllerSettingsDialog settingsDialog(nullptr, nullptr);
    settingsDialog.addVideoOutputControls(viewController.createSettingsWidget(settingsDialog.videoOutputPage()));
    auto *videoFullscreen = settingsDialog.findChild<QCheckBox *>(QStringLiteral("videoOutputControllerFullScreenCheckBox"));
    auto *videoMinimize = settingsDialog.findChild<QPushButton *>(QStringLiteral("videoOutputMinimizeButton"));
    auto *videoDisplays = settingsDialog.findChild<QComboBox *>(QStringLiteral("videoOutputDisplayComboBox"));
    CHECK(videoFullscreen && videoMinimize && videoDisplays);
    auto *resolution = settingsDialog.findChild<QComboBox *>(QStringLiteral("videoOutputResolutionComboBox"));
    auto *resolutionStatus = settingsDialog.findChild<QLabel *>(QStringLiteral("videoOutputResolutionStatus"));
    CHECK(resolution && resolutionStatus && resolution->count() == 2);
    const auto active4k = application.property("video.startupProgramOutput4k");
    const int savedResolution = resolution->currentIndex();
    resolution->setCurrentIndex(active4k.toBool() ? 0 : 1);
    CHECK(vtrpon::makeControllerSettings().value("video/programOutput4k").toBool() != active4k.toBool());
    CHECK(application.property("video.startupProgramOutput4k") == active4k);
    CHECK(resolutionStatus->text().contains(QStringLiteral("Restart")));
    resolution->setCurrentIndex(savedResolution);
    auto *gpuChoice = settingsDialog.findChild<QComboBox *>(QStringLiteral("gpuAdapterComboBox"));
    auto *softwareDecode = settingsDialog.findChild<QCheckBox *>(QStringLiteral("softwareDecodingCheckBox"));
    auto *gpuRestart = settingsDialog.findChild<QLabel *>(QStringLiteral("gpuRestartLabel"));
    CHECK(gpuChoice && softwareDecode && gpuRestart);
    CHECK(gpuChoice->itemData(0).toString().isEmpty());
    const bool previousSoftware = softwareDecode->isChecked();
    const auto activeSoftware = application.property("gpu.startupSoftwareDecoding");
    softwareDecode->setChecked(!previousSoftware);
    CHECK(vtrpon::makeControllerSettings().value(QStringLiteral("video/softwareDecoding")).toBool() == !previousSoftware);
    CHECK(application.property("gpu.startupSoftwareDecoding") == activeSoftware);
    CHECK(gpuRestart->text().contains(QStringLiteral("Restart")));
    softwareDecode->setChecked(previousSoftware);
    // VidDeck 1.31.0: readable display names, never the device name.
    for (QScreen *screen : QGuiApplication::screens()) {
      const QString label = vtrpon::screenDisplayLabel(screen);
      CHECK(!label.contains(QStringLiteral("\\.\\")));
      CHECK(label.startsWith(QString::number(QGuiApplication::screens().indexOf(screen) + 1) + QLatin1Char(':')));
    }
    // VidDeck 1.30.0: item 0 is "None (Controller only)".
    CHECK(videoDisplays->count() == QGuiApplication::screens().size() + 1);
    auto *topmost = settingsDialog.findChild<QCheckBox *>(QStringLiteral("videoOutputAlwaysOnTopCheckBox"));
    auto *topmostAction = viewMenuBar.findChild<QAction *>(QStringLiteral("programAlwaysOnTopAction"));
    CHECK(topmost && topmostAction);
    CHECK(!topmost->isEnabled() && !topmostAction->isEnabled());
    topmost->setChecked(true);
    CHECK(!topmost->isChecked() && !topmostAction->isChecked());
    const WId programId = programWindow.winId();
    if (QGuiApplication::screens().size() > 1) {
      const auto screens = QGuiApplication::screens();
      QScreen *controllerScreen = controllerWindow.windowHandle()->screen();
      const int other = controllerScreen == screens.first() ? 1 : 0;
      videoDisplays->activated(other + 1);
      CHECK(topmost->isEnabled() && topmostAction->isEnabled());
      topmost->setChecked(true);
      CHECK(topmostAction->isChecked());
      videoDisplays->activated(screens.indexOf(controllerScreen) + 1);
      CHECK(!topmost->isChecked() && !topmost->isEnabled());
      CHECK(!topmostAction->isChecked() && !topmostAction->isEnabled());
      CHECK(programWindow.winId() == programId);
    }
    {
      // VidDeck 1.30.0: display "None" hides the ON AIR window (saved) and a
      // display brings it back.
      if (!programWindow.isVisible()) programWindow.show();
      CHECK(programWindow.isVisible());
      videoDisplays->activated(0);
      CHECK(!programWindow.isVisible());
      CHECK(vtrpon::currentExternalVideoOutputDisabled());
      auto *noneAction = viewMenuBar.findChild<QAction *>(QStringLiteral("displayTargetNoneAction"));
      CHECK(noneAction && noneAction->isChecked());
      videoMinimize->click();
      CHECK(!programWindow.isVisible());
      videoDisplays->activated(1);
      CHECK(programWindow.isVisible());
      CHECK(!vtrpon::currentExternalVideoOutputDisabled());
      CHECK(programWindow.winId() == programId);
    }
    videoFullscreen->setChecked(true);
    CHECK(controllerWindow.isFullScreen());
    videoFullscreen->setChecked(false);
    CHECK(!controllerWindow.isFullScreen());
    videoMinimize->click();
    CHECK(programWindow.isMinimized());
    controllerWindow.hide();
    programWindow.hide();
    auto *settingsNavigation = settingsDialog.findChild<QListWidget *>(
        QStringLiteral("settingsNavigationList"));
    auto *editModeCombo = settingsDialog.findChild<QComboBox *>(
        QStringLiteral("playlistEditModeComboBox"));
    auto *autoSelectNext = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("playlistAutoSelectNextItemCheckBox"));
    auto *audioThumbnailCombo = settingsDialog.findChild<QComboBox *>(
        QStringLiteral("playlistAudioThumbnailComboBox"));
    auto *allowSameItemRetake = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("allowSameItemOnAirRetakeCheckBox"));
    auto *showPlaybackRateControls = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("showPlaybackRateControlsCheckBox"));
    auto *disableFtbButton = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("disableFtbButtonCheckBox"));
    CHECK(!settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("showBgmPlayerControlsCheckBox")));
    CHECK(!settingsDialog.findChild<QCheckBox *>(QStringLiteral("atemEnabledCheckBox")));
    CHECK(!settingsDialog.findChild<QCheckBox *>(QStringLiteral("virtualCameraEnabled")));
    auto *rolandEnabled = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("rolandV8HdEnabledCheckBox"));
    auto *rolandConnection = settingsDialog.findChild<QLabel *>(
        QStringLiteral("rolandConnectionLabel"));
    auto *settingsPages = settingsDialog.findChild<QStackedWidget *>();
    auto *fallbackCheckBox = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("defaultAudioFallbackCheckBox"));
    CHECK(fallbackCheckBox != nullptr);
    CHECK(fallbackCheckBox->isChecked() == vtrpon::savedUseDefaultAudioOutputWhenMissing());
    // VidDeck 1.23.1: follow the Windows default device (default ON).
    auto *followDefaultCheckBox = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("followDefaultDeviceCheckBox"));
    CHECK(followDefaultCheckBox != nullptr);
    CHECK(followDefaultCheckBox->isChecked() == vtrpon::savedFollowDefaultAudioDevice());
    CHECK(!followDefaultCheckBox->text().isEmpty());
    auto *audioOutputCard = settingsDialog.findChild<QWidget *>(
        QStringLiteral("audioOutputSettingsCard"));
    CHECK(audioOutputCard);
    CHECK(!settingsDialog.findChild<QWidget *>(QStringLiteral("vstSettingsCard")));
    auto *pflDeviceCombo = settingsDialog.findChild<QComboBox *>(
        QStringLiteral("editPflOutputDeviceComboBox"));
    CHECK(pflDeviceCombo != nullptr);
    CHECK(pflDeviceCombo->findData(QString::fromLatin1(vtrpon::kSystemDefaultPflDeviceId)) >= 0);
    CHECK(settingsNavigation != nullptr);
    CHECK(settingsNavigation->count() == networkSettingsRow(15) - 1);
    auto *addonPage = settingsDialog.findChild<QWidget *>(
        QStringLiteral("addonManagementPage"));
    auto *installLocal = settingsDialog.findChild<QPushButton *>(
        QStringLiteral("addonInstallLocal"));
    CHECK(addonPage && installLocal && installLocal->isEnabled());
    CHECK(verifyAddonRestartPrompt(application, settingsDialog) == 0);
    CHECK(settingsDialog.findChild<QPushButton *>(
        QStringLiteral("addonUninstall0")) != nullptr);
    CHECK(!settingsNavigation->dragEnabled());
    CHECK(!settingsNavigation->acceptDrops());
    QStringList expectedSettingsOrder{
        QStringLiteral("Playlist Settings"),
        QStringLiteral("ON AIR Settings"),
        QStringLiteral("Test Pattern"),
        QStringLiteral("Video Output")};
    if (vtrpon::networkVideoAddonInstalled()) {
      expectedSettingsOrder.push_back(QStringLiteral("NDI"));
    }
    expectedSettingsOrder.append(
        {QStringLiteral("Audio OUTPUT"),
         QStringLiteral("Shortcut Keys"),
         QStringLiteral("MIDI Control"),
         QStringLiteral("Stream Deck"),
         QStringLiteral("Roland Integration")});
    expectedSettingsOrder.append(QStringLiteral("Redundancy"));
    expectedSettingsOrder.append(
        {QStringLiteral("Appearance"),
         QStringLiteral("Language & Time"),
         QStringLiteral("Add-ons"),
         QStringLiteral("Save / Reset")});
    CHECK(settingsNavigation->count() == expectedSettingsOrder.size());
    for (int row = 0; row < expectedSettingsOrder.size(); ++row) {
      CHECK(settingsNavigation->item(row)->text() ==
            expectedSettingsOrder.at(row));
      CHECK(!(settingsNavigation->item(row)->flags() &
              Qt::ItemIsDragEnabled));
      CHECK(!(settingsNavigation->item(row)->flags() &
              Qt::ItemIsDropEnabled));
    }
    // VidDeck hides the update and usage notice page.
    settingsNavigation->setCurrentRow(0);
    auto *networkPage = settingsDialog.findChild<QWidget *>(QStringLiteral("networkVideoSettingsPage"));
    CHECK(bool(networkPage) == vtrpon::networkVideoAddonInstalled());
    if (networkPage) {
      CHECK(settingsNavigation->item(4)->text() == QStringLiteral("Video Output"));
      CHECK(settingsNavigation->item(5)->text() == QStringLiteral("NDI"));
      auto *output = networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoOutputEnabled"));
      auto *name = networkPage->findChild<QLineEdit *>(QStringLiteral("networkVideoOutputName"));
      CHECK(output && name);
      CHECK(!networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoInputEnabled")));
      CHECK(name->placeholderText() == QStringLiteral("VidDeck-NDI-OUTPUT"));
      name->setText(QStringLiteral("Custom network output"));
      output->setChecked(true);
      const auto saved = vtrpon::savedNetworkVideoSettings();
      CHECK(saved.outputEnabled && saved.outputName == name->text());
      auto *composite = networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoCompositeEnabled"));
      auto *fill = networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoFillEnabled"));
      auto *key = networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoKeyEnabled"));
      auto *alpha = networkPage->findChild<QCheckBox *>(QStringLiteral("networkVideoAlphaEnabled"));
      auto *format = networkPage->findChild<QComboBox *>(QStringLiteral("networkVideoFillFormat"));
      auto *details = networkPage->findChild<QToolButton *>(QStringLiteral("networkVideoDetails"));
      CHECK(composite && fill && key && alpha && format && details);
      CHECK(composite->isChecked() && !fill->isChecked() && !key->isChecked() && !alpha->isChecked());
      CHECK(!format->isEnabled() && !details->isChecked());
      fill->setChecked(true); key->setChecked(true); alpha->setChecked(true);
      details->setChecked(true); format->setCurrentIndex(1);
      CHECK(format->isEnabled() && vtrpon::savedNetworkVideoSettings().outputMask() == 15);
      CHECK(vtrpon::savedNetworkVideoSettings().premultipliedFill);
      static_cast<NetworkVideoSettingsPage *>(networkPage)->reload();
      CHECK(fill->isChecked() && key->isChecked() && alpha->isChecked() && format->currentIndex() == 1);
      composite->setChecked(false); fill->setChecked(false); key->setChecked(false); alpha->setChecked(false);
      CHECK(vtrpon::savedNetworkVideoSettings().outputMask() == 0);
      composite->setChecked(true); format->setCurrentIndex(0); details->setChecked(false);
      output->setChecked(false);
      name->clear(); QMetaObject::invokeMethod(name, "editingFinished");
      const auto captureDirectory = qEnvironmentVariable("VTRPON_NETWORK_VIDEO_UI_CAPTURE_DIR");
      if (!captureDirectory.isEmpty()) {
        settingsNavigation->setCurrentRow(int(settingsNavigationOrder().indexOf(QStringLiteral("network_video")))); settingsDialog.show(); QCoreApplication::processEvents();
        CHECK(settingsDialog.grab().save(QDir(captureDirectory).filePath(QStringLiteral("network-settings-en.png"))));
      }
    }
    auto *testPatternList = settingsDialog.findChild<QListWidget *>(QStringLiteral("testPatternList"));
    CHECK(testPatternList != nullptr);
    {
      auto savedSettings = vtrpon::makeControllerSettings();
      const bool hadPatterns = savedSettings.contains(QStringLiteral("testPatterns/entries"));
      const QVariant oldPatterns = savedSettings.value(QStringLiteral("testPatterns/entries"));
      savedSettings.setValue(QStringLiteral("testPatterns/entries"),
                             QStringList{settingsDirectory.filePath(QStringLiteral("custom-pattern.png"))});
      savedSettings.sync();
      settingsDialog.reloadSavedSettings();
      CHECK(testPatternList->count() == 1);
      CHECK(testPatternList->item(0)->text() == QStringLiteral("custom-pattern.png"));
      if (hadPatterns) savedSettings.setValue(QStringLiteral("testPatterns/entries"), oldPatterns);
      else savedSettings.remove(QStringLiteral("testPatterns/entries"));
      savedSettings.sync();
      settingsDialog.reloadSavedSettings();
    }
    CHECK(settingsNavigation->item(networkSettingsRow(11))->text() == QStringLiteral("Test Pattern"));
    CHECK(settingsNavigation->item(networkSettingsRow(8))->text() == QStringLiteral("Shortcut Keys"));
    CHECK(settingsNavigation->item(networkSettingsRow(9))->text() == QStringLiteral("Appearance"));
    CHECK(settingsNavigation->item(networkSettingsRow(12))->text() ==
          QStringLiteral("Language & Time"));
    auto *textSlider = settingsDialog.findChild<QSlider *>(QStringLiteral("uiTextSizeSlider"));
    CHECK(textSlider && textSlider->minimum() == 0 && textSlider->maximum() == 2);
    auto *accessibilityCard = settingsDialog.findChild<QWidget *>(
        QStringLiteral("accessibilitySettingsCard"));
    auto *languageCombo = settingsDialog.findChild<QComboBox *>(
        QStringLiteral("languageComboBox"));
    CHECK(accessibilityCard && accessibilityCard->isAncestorOf(textSlider));
    CHECK(languageCombo != nullptr);
    settingsNavigation->setCurrentRow(networkSettingsRow(9));
    CHECK(settingsPages->currentWidget()->isAncestorOf(textSlider));
    settingsNavigation->setCurrentRow(networkSettingsRow(12));
    CHECK(settingsPages->currentWidget()->isAncestorOf(languageCombo));
    CHECK(verifySettingsStyle(application, settingsDialog) == 0);
    const QString textSheet = QStringLiteral("QLabel { font-size: 10px; padding: 4px; } QSpinBox[audioDelayControl=\"true\"] { font-size: 9px; }");
    const auto smallSheet = vtrpon::scaledStyleSheet(textSheet);
    const auto waitForTextSize = [](int size) {
      QElapsedTimer timeout;
      timeout.start();
      while (vtrpon::uiTextSize() != size && timeout.elapsed() < 3000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
      }
      return vtrpon::uiTextSize() == size;
    };
    // Dragging must move the handle without restyling, even after the debounce
    // interval. Releasing applies only the final position, asynchronously.
    textSlider->setSliderDown(true);
    textSlider->setSliderPosition(1);
    textSlider->setSliderPosition(2);
    CHECK(textSlider->sliderPosition() == 2);
    QEventLoop dragWait;
    QTimer::singleShot(220, &dragWait, &QEventLoop::quit);
    dragWait.exec();
    CHECK(vtrpon::uiTextSize() == 0);
    textSlider->setSliderDown(false);
    CHECK(vtrpon::uiTextSize() == 0);
    CHECK(waitForTextSize(2));
    textSlider->setValue(0);
    CHECK(waitForTextSize(0));
    // Rapid clicks/keys are coalesced; returning to the current size cancels
    // the intermediate value instead of briefly applying it.
    textSlider->setValue(2);
    textSlider->setValue(1);
    textSlider->setValue(0);
    QTimer::singleShot(220, &dragWait, &QEventLoop::quit);
    dragWait.exec();
    CHECK(vtrpon::uiTextSize() == 0);

    for (int size : {1, 2, 0, 2, 0}) {
      const int previousSize = vtrpon::uiTextSize();
      textSlider->setValue(size);
      CHECK(textSlider->value() == size);
      CHECK(vtrpon::uiTextSize() == previousSize);
      CHECK(waitForTextSize(size));
      QCoreApplication::processEvents();
      CHECK(vtrpon::uiTextSize() == size);
      CHECK(vtrpon::makeControllerSettings().value("accessibility/textSize").toInt() == size);
      CHECK(vtrpon::controllerSettingsSnapshot(vtrpon::makeControllerSettings()).value("accessibility/textSize").toInt() == size);
      CHECK(vtrpon::scaledStyleSheet(textSheet).contains(QStringLiteral("font-size: %1px").arg(vtrpon::scaleTextPx(10))));
      CHECK(vtrpon::scaledStyleSheet(textSheet).contains(QStringLiteral("font-size: %1px").arg(vtrpon::scalePx(9))));
      CHECK(vtrpon::scaledStyleSheet(textSheet).contains(QStringLiteral("padding: %1px").arg(vtrpon::scalePx(4))));
      if (size == 0) CHECK(vtrpon::scaledStyleSheet(textSheet) == smallSheet);
      const auto capture = qEnvironmentVariable("VTRPON_ACCESSIBILITY_CAPTURE_DIR");
      if (!capture.isEmpty()) {
        QDir().mkpath(capture);
        settingsNavigation->setCurrentRow(networkSettingsRow(9));
        settingsDialog.show();
        QCoreApplication::processEvents();
        CHECK(settingsDialog.grab().save(QDir(capture).filePath(QStringLiteral("accessibility-%1.png").arg(size))));
      }
    }
    settingsDialog.hide();

    const auto accessibilityCapture = qEnvironmentVariable("VTRPON_ACCESSIBILITY_CAPTURE_DIR");
    if (!accessibilityCapture.isEmpty()) {
      QTranslator japaneseAccessibility;
      CHECK(japaneseAccessibility.load(application.applicationDirPath() + QStringLiteral("/vtrpon_ja.qm")));
      CHECK(application.installTranslator(&japaneseAccessibility));
      textSlider->setValue(2);
      CHECK(waitForTextSize(2));
      settingsDialog.show();
      QCoreApplication::processEvents();
      CHECK(settingsDialog.grab().save(QDir(accessibilityCapture).filePath(QStringLiteral("accessibility-ja-large.png"))));
      const int originalRow = settingsNavigation->currentRow();
      for (int row = 0; row < settingsNavigation->count(); ++row) {
        settingsNavigation->setCurrentRow(row);
        QCoreApplication::processEvents();
        CHECK(settingsDialog.grab().save(QDir(accessibilityCapture).filePath(
            QStringLiteral("settings-ja-large-%1.png").arg(row, 2, 10, QLatin1Char('0')))));
      }
      settingsNavigation->setCurrentRow(originalRow);
      application.removeTranslator(&japaneseAccessibility);
      textSlider->setValue(0);
      CHECK(waitForTextSize(0));
      settingsDialog.hide();
    }
    auto *editKey = settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_LoadEdit_1"));
    auto *displayKey = settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_NextOutputDisplay_1"));
    CHECK(displayKey && displayKey->keySequence() == QKeySequence(Qt::ALT | Qt::Key_W));
    auto *saveKeys = settingsDialog.findChild<QPushButton *>(QStringLiteral("saveShortcutsButton"));
    auto *resetKeys = settingsDialog.findChild<QPushButton *>(QStringLiteral("resetShortcutsButton"));
    // VidDeck 1.28.0: still capture and the return timer were removed.
    CHECK(!settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_PreviewCapture_1")));
    CHECK(!settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_OperatorTimerStart_1")));
    CHECK(!settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_BgmFadeIn_1")));
    CHECK(editKey && saveKeys && resetKeys);
    int shortcutChanges = 0;
    QObject::connect(&settingsDialog, &ControllerSettingsDialog::shortcutsChanged,
                     &settingsDialog, [&] { ++shortcutChanges; });
    editKey->setKeySequence(QKeySequence(Qt::Key_F6));
    displayKey->setKeySequence(QKeySequence(Qt::Key_F7));
    saveKeys->click();
    CHECK(shortcutChanges == 1);
    settingsDialog.reloadSavedSettings();
    CHECK(editKey->keySequence() == QKeySequence(Qt::Key_F6));
    CHECK(displayKey->keySequence() == QKeySequence(Qt::Key_F7));
    editKey->setKeySequence(QKeySequence(Qt::Key_Space));
    saveKeys->click();
    CHECK(shortcutChanges == 1);
    settingsDialog.reloadSavedSettings();
    CHECK(editKey->keySequence() == QKeySequence(Qt::Key_F6));
    editKey->clear();
    saveKeys->click();
    CHECK(shortcutChanges == 2);
    settingsDialog.reloadSavedSettings();
    CHECK(editKey->keySequence().isEmpty());
    resetKeys->click();
    CHECK(shortcutChanges == 2);
    saveKeys->click();
    CHECK(shortcutChanges == 3);
    auto *shortcutTable = settingsDialog.findChild<QTableWidget *>(QStringLiteral("shortcutBindingsTable"));
    CHECK(shortcutTable && shortcutTable->rowCount() == 64);
    const auto &shortcutOrder = vtrpon::shortcutSettings::displayOrder();
    CHECK(shortcutOrder.size() == shortcutTable->rowCount());
    // VidDeck: ToggleDsk (DSK retired) and the PDF / PowerPoint page actions
    // (removed in 1.14.4) are not listed.
    for (int index = 0; index < int(vtrpon::shortcutSettings::definitions().size()); ++index)
      CHECK(shortcutOrder.count(index)
            == (vtrpon::shortcutSettings::retiredAction(
                    static_cast<vtrpon::shortcutSettings::Action>(index)) ? 0 : 1));
    const auto rowFor = [&shortcutOrder](vtrpon::shortcutSettings::Action action) {
      return shortcutOrder.indexOf(static_cast<int>(action));
    };
    using ShortcutAction = vtrpon::shortcutSettings::Action;
    // VidDeck: EDIT navigation (Premiere style) sits right after Set Out.
    CHECK(rowFor(ShortcutAction::EditJumpIn) == rowFor(ShortcutAction::EditSetOut) + 1);
    CHECK(rowFor(ShortcutAction::SelectNextItemTab) == rowFor(ShortcutAction::TakeOnAir) + 1);
    CHECK(rowFor(ShortcutAction::TogglePfl) == rowFor(ShortcutAction::LoadEdit) + 1);
    CHECK(rowFor(ShortcutAction::PlaylistDelete) == rowFor(ShortcutAction::PlaylistClear) + 1);
    CHECK(rowFor(ShortcutAction::PreviewCapture) < 0 && rowFor(ShortcutAction::OperatorTimerStart) < 0);
    CHECK(shortcutTable->item(rowFor(ShortcutAction::PlaylistDelete), 0)->text() == QStringLiteral("Playlist: Delete Playlist"));
    CHECK(displayKey->keySequence() == QKeySequence(Qt::ALT | Qt::Key_W));
    CHECK(shortcutTable->item(shortcutOrder.indexOf(18), 0)->text() == QStringLiteral("Select clip 1"));
    CHECK(shortcutTable->item(shortcutOrder.indexOf(19), 0)->text() == QStringLiteral("Activate playlist 1"));
    CHECK(shortcutTable->item(shortcutOrder.indexOf(36), 0)->text() == QStringLiteral("Playlist: Play List Once"));
    CHECK(shortcutTable->item(shortcutOrder.indexOf(42), 0)->text() == QStringLiteral("Playlist: Undo Bulk Operation"));
    auto *bulkKey = settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_PlaylistPlayOnce_1"));
    CHECK(bulkKey && bulkKey->keySequence() == QKeySequence(Qt::CTRL | Qt::Key_L));

    CHECK(settingsDialog.findChild<QKeySequenceEdit *>(QStringLiteral("shortcut_LoadEdit_1"))->keySequence() == QKeySequence(Qt::Key_E));
    {
      namespace shortcuts = vtrpon::shortcutSettings;
      auto bindings = shortcuts::defaults();
      CHECK(shortcuts::validationError(bindings).isEmpty());
      // Previously customized keys win over all newly introduced defaults.
      for (int index = static_cast<int>(ShortcutAction::PreviewCapture);
           index < shortcuts::definitions().size(); ++index) {
        auto legacy = bindings;
        for (int added = static_cast<int>(ShortcutAction::PreviewCapture);
             added < shortcuts::definitions().size(); ++added)
          legacy.remove(shortcuts::definitions().at(added).id);
        const auto id = shortcuts::definitions().at(index).id;
        legacy.insert("LoadEdit", bindings.value(id));
        CHECK(shortcuts::validationError(legacy).isEmpty());
        const auto resolved = shortcuts::resolved(legacy);
        CHECK(resolved.value("LoadEdit") == bindings.value(id));
        CHECK(resolved.value(id).toArray().isEmpty());
      }

      CHECK(bindings.value("EditToggleStartMode") == QJsonArray{"Alt+S"});
      CHECK(bindings.value("EditReset") == QJsonArray{"Alt+C"});
      // VidDeck: Premiere Pro style keys.
      CHECK(bindings.value("EditSetIn") == QJsonArray{"I"});
      CHECK(bindings.value("EditSetOut") == QJsonArray{"O"});
      CHECK(bindings.value("SelectNextItemTab") == QJsonArray{"Tab"});
      CHECK(bindings.value("EditFrameBack") == QJsonArray{"Left"});
      CHECK(bindings.value("EditPlay") == QJsonArray{"L"});
      auto duplicateEdit = bindings;
      duplicateEdit.insert("EditReset", QJsonArray{"Alt+S"});
      CHECK(!shortcuts::validationError(duplicateEdit).isEmpty());
      auto oldEditBindings = bindings;
      for (int row = 43; row < shortcuts::definitions().size(); ++row)
        oldEditBindings.remove(shortcuts::definitions().at(row).id);
      oldEditBindings.insert("LoadEdit", QJsonArray{"Alt+S"});
      CHECK(shortcuts::validationError(oldEditBindings).isEmpty());
      CHECK(shortcuts::resolved(oldEditBindings).value("EditToggleStartMode").toArray().isEmpty());
      auto duplicateBulk = bindings;
      duplicateBulk.insert("PlaylistPlayOnce", QJsonArray{"Ctrl+1"});
      CHECK(!shortcuts::validationError(duplicateBulk).isEmpty());
      auto olderBindings = bindings;
      for (int row = 36; row < shortcuts::definitions().size(); ++row)
        olderBindings.remove(shortcuts::definitions().at(row).id);
      olderBindings.insert("LoadEdit", QJsonArray{"Ctrl+L"});
      CHECK(shortcuts::validationError(olderBindings).isEmpty());
      const auto migrated = shortcuts::resolved(olderBindings);
      CHECK(migrated.value("LoadEdit") == QJsonArray{"Ctrl+L"});
      CHECK(migrated.value("PlaylistPlayOnce").toArray().isEmpty());
      CHECK(migrated.value("PlaylistRepeatAll") == QJsonArray{"Ctrl+R"});
      bindings.insert("LoadEdit", QJsonArray{"Space"});
      CHECK(!shortcuts::validationError(bindings).isEmpty());
      bindings.insert("LoadEdit", QJsonArray{"Ctrl+Up"});
      CHECK(!shortcuts::validationError(bindings).isEmpty());
      bindings.insert("LoadEdit", QJsonArray{"Ctrl+Alt+S"});
      CHECK(!shortcuts::validationError(bindings).isEmpty());
      bindings.insert("LoadEdit", QJsonArray{"Ctrl+K, Ctrl+E"});
      CHECK(!shortcuts::validationError(bindings).isEmpty());
      bindings.insert("PlaylistPlayOnce", QJsonArray{"F8"});
      bindings.insert("LoadEdit", QJsonArray{"F6"});
      bindings.insert("TakeOnAir", QJsonArray{});
      CHECK(shortcuts::validationError(bindings).isEmpty());
      QSettings isolated(settingsDirectory.filePath("shortcut-test.ini"), QSettings::IniFormat);
      auto snapshot = vtrpon::controllerSettingsSnapshot(isolated);
      snapshot.insert(shortcuts::key(), bindings);
      CHECK(vtrpon::replaceControllerSettings(isolated, snapshot));
      CHECK(shortcuts::load(isolated) == bindings);
      const auto path = settingsDirectory.filePath("shortcut-export.json");
      CHECK(vtrpon::exportControllerSettings(isolated, path));
      CHECK(vtrpon::replaceControllerSettings(isolated, {}));
      CHECK(shortcuts::load(isolated) == shortcuts::defaults());
      CHECK(vtrpon::importControllerSettings(isolated, path));
      CHECK(shortcuts::load(isolated) == bindings);
      auto invalid = bindings;
      invalid.insert("LoadEdit", QJsonArray{"Space"});
      snapshot.insert(shortcuts::key(), invalid);
      CHECK(!vtrpon::replaceControllerSettings(isolated, snapshot));
      CHECK(shortcuts::load(isolated) == bindings);
    }
    CHECK(settingsNavigation->item(networkSettingsRow(2))->text() == QStringLiteral("Audio OUTPUT"));
    CHECK(settingsNavigation->item(networkSettingsRow(0))->text() ==
          QStringLiteral("Playlist Settings"));
    CHECK(settingsNavigation->item(networkSettingsRow(1))->text() ==
          QStringLiteral("ON AIR Settings"));
    CHECK(settingsNavigation->item(networkSettingsRow(7))->text() ==
          QStringLiteral("Roland Integration"));
    CHECK(settingsPages != nullptr);
    CHECK(settingsPages->count() == networkSettingsRow(15) - 1);  // 1.29.0 removed the hidden Updates page
    CHECK(!settingsDialog.findChild<QCheckBox *>("operatorMonitorInformation"));
    CHECK(!settingsDialog.findChild<QPushButton *>("operatorMonitorTimerSettingsButton"));
    CHECK(settingsNavigation->item(networkSettingsRow(3))->text() == QStringLiteral("Video Output"));
    settingsNavigation->setCurrentRow(networkSettingsRow(3));
    CHECK(settingsPages->currentWidget()->isAncestorOf(videoFullscreen));
    settingsDialog.showAudioOutputPage();
    CHECK(settingsNavigation->currentRow() == networkSettingsRow(2));
    CHECK(settingsPages->currentWidget()->isAncestorOf(pflDeviceCombo));
    CHECK(editModeCombo != nullptr);
    CHECK(autoSelectNext != nullptr);
    CHECK(audioThumbnailCombo != nullptr);
    CHECK(allowSameItemRetake != nullptr);
    CHECK(showPlaybackRateControls != nullptr);
    CHECK(editModeCombo->findData(
              static_cast<int>(PlaylistEditActivationMode::EditButton)) >= 0);
    CHECK(editModeCombo->findData(
              static_cast<int>(PlaylistEditActivationMode::Selection)) >= 0);
    CHECK(autoSelectNext->text() ==
          QStringLiteral("Select the next clip after ON AIR ends"));
    CHECK(audioThumbnailCombo->itemText(audioThumbnailCombo->findData(false)) ==
          QStringLiteral("Waveform"));
    CHECK(audioThumbnailCombo->itemText(audioThumbnailCombo->findData(true)) ==
          QStringLiteral("Album art (waveform if unavailable)"));
    CHECK(allowSameItemRetake->text() == QStringLiteral(
        "Allow the same clip to be taken ON AIR again while it is already ON AIR"));
    CHECK(showPlaybackRateControls->text() ==
          QStringLiteral("Show playback-rate buttons"));
    CHECK(disableFtbButton != nullptr);
    CHECK(disableFtbButton->text() == QStringLiteral("Disable the FTB button"));
    CHECK(rolandEnabled != nullptr);
    auto *rolandModel = settingsDialog.findChild<QComboBox *>(QStringLiteral("rolandModelComboBox"));
    auto *rolandLan = settingsDialog.findChild<QWidget *>(QStringLiteral("rolandLanSettings"));
    auto *rolandTransport = settingsDialog.findChild<QComboBox *>(QStringLiteral("rolandTransportComboBox"));
    auto *rolandHost = settingsDialog.findChild<QLineEdit *>(QStringLiteral("rolandHostEdit"));
    auto *rolandPort = settingsDialog.findChild<QSpinBox *>(QStringLiteral("rolandPortSpinBox"));
    auto *rolandSource = settingsDialog.findChild<QSpinBox *>(QStringLiteral("rolandV8HdSourceSpinBox"));
    auto *rolandTake = settingsDialog.findChild<QCheckBox *>(QStringLiteral("rolandTakeProgramWhenOnAirCheckBox"));
    CHECK(rolandModel && rolandLan && rolandTransport && rolandHost && rolandPort && rolandSource && rolandTake);
    CHECK(rolandModel->count() == 13 && rolandLan->isHidden());
    CHECK(rolandSource->maximum() == 8);
    rolandSource->setValue(8);
    rolandTake->setChecked(true);
    rolandModel->setCurrentIndex(1);
    CHECK(!rolandLan->isHidden() && rolandSource->maximum() == 4);
    CHECK(rolandSource->value() == 1 && !rolandTake->isChecked());
    CHECK(rolandPort->value() == 8023);
    rolandHost->setText(QStringLiteral("127.0.0.1"));
    QMetaObject::invokeMethod(rolandHost, "editingFinished", Qt::DirectConnection);
    rolandSource->setValue(4);
    rolandModel->setCurrentIndex(0);
    CHECK(rolandLan->isHidden() && rolandSource->value() == 8 && rolandTake->isChecked());
    rolandModel->setCurrentIndex(1);
    settingsDialog.reloadSavedSettings();
    CHECK(rolandModel->currentIndex() == 1 && rolandSource->value() == 4);
    CHECK(rolandHost->text() == QStringLiteral("127.0.0.1"));
    CHECK(vtrpon::loadSwitcherControlSettings().rolandVr50HdSourceNumber == 4);
    auto *password = settingsDialog.findChild<QLineEdit *>("rolandPasswordEdit");
    auto *serial = settingsDialog.findChild<QLineEdit *>("rolandSerialEdit");
    auto *receive = settingsDialog.findChild<QCheckBox *>("rolandTakeOnAirWhenProgramSelectedCheckBox");
    auto *fade = settingsDialog.findChild<QCheckBox *>("rolandFtbFollowsProgramCheckBox");
    CHECK(password && serial && receive && fade);
    CHECK(password->echoMode() == QLineEdit::Password);
    for (const auto &profile : vtrpon::rolandSwitcherProfiles()) {
      if (profile.model == vtrpon::RolandSwitcherModel::V8Hd || profile.model == vtrpon::RolandSwitcherModel::Vr50HdMk2) continue;
      rolandModel->setCurrentIndex(rolandModel->findData(static_cast<int>(profile.model)));
      CHECK(rolandSource->maximum() == profile.inputs);
      CHECK(receive->isEnabled() == profile.receive && fade->isEnabled() == profile.fade);
      CHECK(rolandLan->isHidden() == (profile.transport != vtrpon::RolandTransport::Lan));
      CHECK(password->isHidden() == (profile.passwordLength == 0));
      rolandSource->setValue(profile.inputs); rolandTake->setChecked(true);
      if (profile.model == vtrpon::RolandSwitcherModel::Vr120Hd) {
        CHECK(password->maxLength() == 4);
        password->setText(QStringLiteral("P@55"));
        QMetaObject::invokeMethod(password, "editingFinished", Qt::DirectConnection);
        receive->setChecked(true); fade->setChecked(true);
      }
      rolandModel->setCurrentIndex(0);
      rolandModel->setCurrentIndex(rolandModel->findData(static_cast<int>(profile.model)));
      settingsDialog.reloadSavedSettings();
      CHECK(rolandSource->value() == profile.inputs && rolandTake->isChecked());
      CHECK(vtrpon::loadSwitcherControlSettings().rolandModel == profile.model);
      if (profile.model == vtrpon::RolandSwitcherModel::Vr120Hd) {
        CHECK(password->text() == QStringLiteral("P@55"));
        CHECK(receive->isChecked() && fade->isChecked());
      }
      if (vtrpon::rolandHasUsbMidiChoice(profile.model)) {
        const auto lanSettings = vtrpon::activeRolandSettings(settingsDialog.switcherControlSettings());
        CHECK(!rolandTransport->parentWidget()->isHidden() && rolandTransport->currentIndex() == 0);
        rolandTransport->setCurrentIndex(1);
        CHECK(rolandLan->isHidden() && receive->isEnabled() && !fade->isEnabled() && !fade->isChecked());
        CHECK(vtrpon::activeRolandSettings(vtrpon::loadSwitcherControlSettings()).useUsbMidi);
        rolandModel->setCurrentIndex(0);
        rolandModel->setCurrentIndex(rolandModel->findData(static_cast<int>(profile.model)));
        settingsDialog.reloadSavedSettings();
        CHECK(rolandTransport->currentIndex() == 1 && rolandLan->isHidden());
        rolandTransport->setCurrentIndex(0);
        CHECK(!rolandLan->isHidden());
        CHECK(vtrpon::activeRolandSettings(settingsDialog.switcherControlSettings()) == lanSettings);
        CHECK(fade->isEnabled() == profile.fade && fade->isChecked() == lanSettings.ftbFollowsProgram);
      } else CHECK(rolandTransport->parentWidget()->isHidden());
    }
    rolandModel->setCurrentIndex(0);
    rolandSource->setValue(1);
    rolandTake->setChecked(false);
    CHECK(rolandConnection != nullptr);
    CHECK(rolandConnection->text() == QStringLiteral("Disabled"));
    rolandEnabled->setChecked(true);
    CHECK(rolandEnabled->isChecked());
    CHECK(rolandConnection->text() == QStringLiteral("No Connection"));
    CHECK(!settingsDialog.findChild<QWidget *>(QStringLiteral("playerBackgroundSettingsCard")));
    CHECK(!settingsDialog.findChild<QCheckBox *>(QStringLiteral("fadeToBackgroundCheckBox")));
    auto *resetButton = settingsDialog.findChild<QPushButton *>(QStringLiteral("resetSettingsButton"));
    CHECK(resetButton != nullptr);
    settingsNavigation->setCurrentRow(networkSettingsRow(14));
    CHECK(settingsPages->currentWidget()->isAncestorOf(resetButton));
    audioThumbnailCombo->setCurrentIndex(audioThumbnailCombo->findData(true));
    CHECK(settingsDialog.preferAudioAlbumArt());
    CHECK(ControllerSettingsDialog::savedPreferAudioAlbumArt());
    const QByteArray switcherOverride = qgetenv("VTRPON_SWITCHER_SETTINGS_FILE");
    qunsetenv("VTRPON_SWITCHER_SETTINGS_FILE");
    resetButton->click();
    CHECK(!audioThumbnailCombo->currentData().toBool());
    CHECK(!allowSameItemRetake->isChecked());
    CHECK(!disableFtbButton->isChecked());
    auto *toggleMode = settingsDialog.findChild<QCheckBox *>(QStringLiteral("onAirToggleModeCheckBox"));
    CHECK(toggleMode && !toggleMode->isChecked());
    allowSameItemRetake->setChecked(true);
    toggleMode->setChecked(true);
    CHECK(!allowSameItemRetake->isChecked());
    CHECK(ControllerSettingsDialog::savedOnAirToggleMode());
    CHECK(!ControllerSettingsDialog::savedAllowSameItemOnAirRetake());
    allowSameItemRetake->setChecked(true);
    CHECK(!toggleMode->isChecked());
    CHECK(!ControllerSettingsDialog::savedOnAirToggleMode());
    CHECK(ControllerSettingsDialog::savedAllowSameItemOnAirRetake());
    allowSameItemRetake->setChecked(false);
    CHECK(showPlaybackRateControls->isChecked());
    disableFtbButton->setChecked(true);
    CHECK(ControllerSettingsDialog::savedDisableFtbButton());
    disableFtbButton->setChecked(false);
    CHECK(!rolandEnabled->isChecked());
    CHECK(ControllerSettingsDialog::savedPlayerBackgroundColor() == QColor(Qt::black));
    CHECK(settingsNavigation->currentRow() == networkSettingsRow(14));
    CHECK(settingsNavigation->item(networkSettingsRow(14))->text() ==
          QStringLiteral("Save / Reset"));
    qputenv("VTRPON_SWITCHER_SETTINGS_FILE", switcherOverride);
  }

  {
    PlaylistModel clockModel;
    UserInfoCenter clockInfo;
    PlaylistPanel clockPanel(&clockModel, nullptr, false, &clockInfo, false);
    clockPanel.resize(clockPanel.width(), 600);
    clockPanel.show();
    QApplication::processEvents();

    auto *infoBar = clockPanel.findChild<QWidget *>(
        QStringLiteral("userInfoBar"));
    auto *clockRow = clockPanel.findChild<QWidget *>(
        QStringLiteral("playlistClockRow"));
    auto *clockTitle = clockPanel.findChild<QLabel *>(
        QStringLiteral("playlistClockTitle"));
    auto *clockValue = clockPanel.findChild<QLabel *>(
        QStringLiteral("playlistCurrentTime"));
    auto *actionPanel = clockPanel.findChild<QWidget *>(
        QStringLiteral("playlistActionPanel"));
    CHECK(infoBar != nullptr);
    CHECK(clockRow != nullptr);
    CHECK(clockTitle != nullptr);
    CHECK(clockValue != nullptr);
    CHECK(actionPanel != nullptr);
    CHECK(clockTitle->text() == QStringLiteral("CURRENT TIME"));
    // VidDeck: the clock is enlarged, so the row grows with its font.
    CHECK(clockRow->height() >= clockValue->fontMetrics().height());
    // VidDeck: current time and the ON AIR row lead the panel; the info
    // bar stays below the list.
    CHECK(clockRow->geometry().bottom() < actionPanel->geometry().top());
    CHECK(actionPanel->geometry().bottom() < infoBar->geometry().top());
    CHECK(qAbs(clockValue->geometry().center().x()
               - clockRow->rect().center().x()) <= vtrpon::scalePx(1));
    CHECK(clockTitle->geometry().right() < clockValue->geometry().left());
    CHECK(clockValue->font().pointSizeF()
          == 24.0 * vtrpon::uiScale());  // VidDeck: 2 x the 12 pt clock font
    auto *hourGauge = clockPanel.findChild<QWidget *>(QStringLiteral("playlistHourGauge"));
    CHECK(hourGauge != nullptr);
    CHECK(clockRow->geometry().bottom() < hourGauge->geometry().top());
    const QString displayedTime = clockValue->text();
    CHECK(displayedTime.size() == 8);
    CHECK(displayedTime.at(2) == QLatin1Char(':'));
    CHECK(displayedTime.at(5) == QLatin1Char(':'));
    for (int index : {0, 1, 3, 4, 6, 7}) {
      CHECK(displayedTime.at(index).isDigit());
    }
    CHECK(clockRow->accessibleName().startsWith(
        QStringLiteral("Current time:")));
    CHECK(clockRow->accessibleDescription() == QStringLiteral(
        "Showing the local computer time because NTP is unavailable."));
  }

  QTemporaryFile imageA(QDir::tempPath() + QStringLiteral("/vtrpon-a-XXXXXX.png"));
  QTemporaryFile imageB(QDir::tempPath() + QStringLiteral("/vtrpon-b-XXXXXX.png"));
  QTemporaryFile imageC(QDir::tempPath() + QStringLiteral("/vtrpon-c-XXXXXX.png"));
  CHECK(createImageFile(imageA, Qt::red));
  CHECK(createImageFile(imageB, Qt::green));
  CHECK(createImageFile(imageC, Qt::blue));

  {
    PlaylistModel conversionModel;
    UserInfoCenter conversionInfo;
    conversionInfo.setDisplayDuration(0);
    PlaylistPanel conversionPanel(&conversionModel, nullptr, false,
                                  &conversionInfo);
    PlaylistItemRegistration firstItem;
    firstItem.filePath = imageA.fileName();
    firstItem.mediaType = PlaylistMediaType::StillImage;
    firstItem.settings.outPointMs = 1000;
    PlaylistItemRegistration conversionItem;
    conversionItem.filePath = imageB.fileName();
    conversionItem.mediaType = PlaylistMediaType::StillImage;
    conversionItem.conversionState = PlaylistItemConversionState{};
    PlaylistItemRegistration lastItem = firstItem;
    lastItem.filePath = imageC.fileName();
    const QList<quint64> conversionIds = conversionModel.addItems(
        {firstItem, conversionItem, lastItem});
    CHECK(conversionIds.size() == 3);
    const quint64 conversionId = conversionIds.at(1);
    CHECK(conversionModel.itemConversionInProgress(conversionId));
    CHECK(conversionModel.nextItemIdForPlayout(conversionIds.constFirst()) ==
          conversionIds.constLast());
    CHECK(conversionModel.copyItemToPlaylist(conversionId, 1, 0) == 0);
    CHECK(conversionModel.setItemConversionProgress(
        conversionId, PlaylistItemConversionStage::Analyzing, 456));

    conversionPanel.resize(conversionPanel.width(), 420);
    conversionPanel.show();
    QApplication::processEvents();
    auto *conversionList = conversionPanel.findChild<QListWidget *>(
        QStringLiteral("playlistList"));
    CHECK(conversionList != nullptr);
    CHECK(conversionList->count() == 3);
    constexpr int kItemConversionActiveRole = Qt::UserRole + 19;
    constexpr int kItemConversionProgressRole = Qt::UserRole + 20;
    constexpr int kItemConversionStageRole = Qt::UserRole + 21;
    QListWidgetItem *pendingItem = conversionList->item(1);
    CHECK(pendingItem->data(kItemConversionActiveRole).toBool());
    CHECK(pendingItem->data(kItemConversionProgressRole).toInt() == -1);
    CHECK(pendingItem->data(kItemConversionStageRole).toString() ==
          QStringLiteral("Analyzing media…"));
    CHECK(pendingItem->data(Qt::AccessibleTextRole).toString().contains(
        QStringLiteral("Analyzing media…")));
    CHECK(!conversionPanel.allowItemAction(
        conversionId, PlaylistItemAction::OnAir));
    CHECK(conversionInfo.severity() == UserInfoSeverity::Warning);
    CHECK(conversionInfo.text().contains(QStringLiteral("ON AIR")));

    PlaylistItemRegistration replacementA;
    replacementA.filePath = imageB.fileName();
    replacementA.mediaType = PlaylistMediaType::StillImage;
    replacementA.settings.outPointMs = 1500;
    PlaylistItemRegistration replacementB = replacementA;
    replacementB.filePath = imageC.fileName();
    CHECK(conversionModel.setItemDisplayName(
        conversionId, QStringLiteral("Edited while converting")));
    CHECK(conversionModel.setItemColor(conversionId, PlaylistItemColor::Blue));
    CHECK(conversionModel.setItemSeparatorBelow(conversionId, true));
    const QList<quint64> replacements = conversionModel.replaceItemAtomically(
        conversionId, {replacementA, replacementB});
    CHECK(replacements.size() == 2);
    CHECK(replacements.constFirst() == conversionId);
    CHECK(!conversionModel.itemConversionInProgress(conversionId));
    CHECK(conversionModel.itemCount() == 4);
    CHECK(conversionModel.itemIdAt(1) == conversionId);
    CHECK(conversionModel.itemIdAt(2) == replacements.constLast());
    CHECK(conversionModel.itemState(conversionId)->displayName ==
          QStringLiteral("Edited while converting"));
    CHECK(conversionModel.itemState(conversionId)->color ==
          PlaylistItemColor::Blue);
    CHECK(!conversionModel.itemState(conversionId)->separatorBelow);
    CHECK(conversionModel.itemState(replacements.constLast())->displayName ==
          QFileInfo(replacementB.filePath).fileName());
    CHECK(conversionModel.itemState(replacements.constLast())->color ==
          PlaylistItemColor::Blue);
    CHECK(conversionModel.itemState(replacements.constLast())->separatorBelow);
    CHECK(conversionModel.setItemDisplayName(
        conversionId, QStringLiteral("Edited after conversion")));
    CHECK(conversionModel.itemState(conversionId)->displayName ==
          QStringLiteral("Edited after conversion"));
    QApplication::processEvents();
    CHECK(conversionList->count() == 4);
    CHECK(!conversionList->item(1)
               ->data(kItemConversionActiveRole)
               .toBool());

    const auto singleIds = conversionModel.addItems({conversionItem});
    CHECK(singleIds.size() == 1);
    const quint64 singleId = singleIds.constFirst();
    CHECK(conversionModel.setItemDisplayName(
        singleId, QStringLiteral("Single converted item")));
    CHECK(conversionModel.setItemColor(singleId, PlaylistItemColor::Red));
    CHECK(conversionModel.setItemSeparatorBelow(singleId, true));
    CHECK(conversionModel.replaceItemAtomically(singleId, {replacementA}) ==
          singleIds);
    CHECK(conversionModel.itemState(singleId)->displayName ==
          QStringLiteral("Single converted item"));
    CHECK(conversionModel.itemState(singleId)->color == PlaylistItemColor::Red);
    CHECK(conversionModel.itemState(singleId)->separatorBelow);

    const auto uneditedIds = conversionModel.addItems({conversionItem});
    CHECK(uneditedIds.size() == 1);
    CHECK(conversionModel.replaceItemAtomically(
              uneditedIds.constFirst(), {replacementA}) == uneditedIds);
    CHECK(conversionModel.itemState(uneditedIds.constFirst())->displayName ==
          QFileInfo(replacementA.filePath).fileName());
  }

  {
    PlaylistModel analysisModel;
    UserInfoCenter analysisInfo;
    PlaylistPanel analysisPanel(&analysisModel, nullptr, false, &analysisInfo);
    const auto id = analysisModel.addPendingMediaItem(imageA.fileName(), 1);
    CHECK(id != 0);
    auto *list = analysisPanel.findChild<QListWidget *>("playlistList");
    CHECK(list && list->count() == 1);
    analysisPanel.setEditActivationMode(PlaylistEditActivationMode::Selection);
    int editRequests = 0;
    QObject::connect(&analysisPanel, &PlaylistPanel::editRequested,
                     &analysisPanel, [&] { ++editRequests; });
    list->setCurrentItem(list->item(0));
    CHECK(analysisPanel.selectedItemId() == id);
    CHECK(editRequests == 0);
    CHECK(list->item(0)->data(Qt::AccessibleTextRole).toString().contains(
        QStringLiteral("Waiting to analyze…")));
    CHECK(!analysisPanel.allowItemAction(id, PlaylistItemAction::OnAir));
    CHECK(!analysisPanel.allowItemAction(id, PlaylistItemAction::Edit));
    CHECK(analysisModel.setItemConversionProgress(
        id, PlaylistItemConversionStage::Analyzing, 0));
    CHECK(list->item(0)->data(Qt::AccessibleTextRole).toString().contains(
        QStringLiteral("Analyzing media…")));
    CHECK(!list->item(0)->data(Qt::AccessibleTextRole).toString().contains('%'));
    CHECK(analysisModel.completePendingMediaItem(
        id, PlaylistMediaType::StillImage, 5500));
    QApplication::processEvents();
    CHECK(editRequests == 1);
    CHECK(analysisPanel.allowItemAction(id, PlaylistItemAction::Edit));
    CHECK(analysisModel.itemState(id)->settings.outPointMs == 5500);
  }

  PlaylistModel model;
  UserInfoCenter userInfoCenter;
  PlaylistPanel panel(&model, nullptr, false, &userInfoCenter);
  QWidget *userInfoBar =
      panel.findChild<QWidget *>(QStringLiteral("userInfoBar"));
  QLabel *userInfoSeverity =
      panel.findChild<QLabel *>(QStringLiteral("userInfoSeverityLabel"));
  QLabel *userInfoSource =
      panel.findChild<QLabel *>(QStringLiteral("userInfoSourceLabel"));
  QLabel *userInfoMessage =
      panel.findChild<QLabel *>(QStringLiteral("userInfoMessageLabel"));
  CHECK(userInfoBar != nullptr);
  CHECK(userInfoSeverity != nullptr);
  CHECK(userInfoSource != nullptr);
  CHECK(userInfoMessage != nullptr);
  CHECK(panel.findChild<QLabel *>(QStringLiteral("playlistCueStatus")) ==
        nullptr);
  CHECK(userInfoCenter.severity() == UserInfoSeverity::None);
  CHECK(userInfoCenter.source().isEmpty());
  CHECK(userInfoCenter.text().isEmpty());
  CHECK(userInfoSeverity->text().isEmpty());
  CHECK(userInfoSource->text().isEmpty());
  CHECK(userInfoMessage->text().isEmpty());
  CHECK(userInfoSeverity->isHidden());
  CHECK(userInfoSource->isHidden());
  CHECK(userInfoMessage->isHidden());
  userInfoCenter.showWarning(QStringLiteral("PLAYLIST"),
                             QStringLiteral("Import is blocked."));
  CHECK(!userInfoSeverity->isHidden());
  CHECK(!userInfoSource->isHidden());
  CHECK(!userInfoMessage->isHidden());
  userInfoCenter.showSuccess(QStringLiteral("PLAYLIST"),
                             QStringLiteral("Import completed."));
  CHECK(userInfoCenter.severity() == UserInfoSeverity::Warning);
  CHECK(userInfoMessage->text() == QStringLiteral("Import is blocked."));
  userInfoCenter.showError(QStringLiteral("PROGRAM"),
                           QStringLiteral("Playback failed."),
                           QStringLiteral("test detail"));
  CHECK(userInfoBar->property("severity").toString() ==
        QStringLiteral("error"));
  CHECK(userInfoMessage->text() == QStringLiteral("Playback failed."));
  CHECK(userInfoBar->toolTip() == QStringLiteral("test detail"));

  UserInfoCenter audioWarningCenter;
  audioWarningCenter.setDisplayDuration(100);
  UserInfoBar audioWarningBar(&audioWarningCenter);
  auto *audioWarningLabel = audioWarningBar.findChild<QLabel *>(
      QStringLiteral("userInfoMessageLabel"));
  CHECK(audioWarningLabel != nullptr);
  int audioSettingsRequests = 0;
  QObject::connect(&audioWarningCenter, &UserInfoCenter::audioSettingsRequested,
                   &audioWarningBar, [&] { ++audioSettingsRequests; });
  audioWarningCenter.showAudioOutputWarning(
      vtrpon::LocalizedText("startup.audio_outputs_missing"));
  CHECK(audioWarningCenter.severity() == UserInfoSeverity::Warning);
  CHECK(audioWarningLabel->text().contains(QStringLiteral("href=\"audio-settings\"")));
  CHECK(audioWarningLabel->text().contains(QStringLiteral("text-decoration: underline")));
  CHECK(audioWarningLabel->text().contains(QStringLiteral("Open audio device settings")));
  CHECK(!audioWarningLabel->openExternalLinks());
  CHECK(audioWarningLabel->textInteractionFlags() & Qt::LinksAccessibleByKeyboard);
  audioWarningLabel->linkActivated(QStringLiteral("audio-settings"));
  CHECK(audioSettingsRequests == 1);
  audioWarningLabel->linkActivated(QStringLiteral("https://example.invalid"));
  CHECK(audioSettingsRequests == 1);
  QEventLoop audioWarningLoop;
  QTimer::singleShot(150, &audioWarningLoop, &QEventLoop::quit);
  audioWarningLoop.exec();
  CHECK(!audioWarningCenter.hasAudioSettingsAction());
  CHECK(!audioWarningLabel->text().contains(QStringLiteral("href=")));
  audioWarningLabel->linkActivated(QStringLiteral("audio-settings"));
  CHECK(audioSettingsRequests == 1);

  audioWarningCenter.showAudioOutputError(
      vtrpon::LocalizedText("startup.pfl_output_missing"));
  CHECK(audioWarningCenter.severity() == UserInfoSeverity::Error);
  CHECK(audioWarningCenter.text() == QStringLiteral("PFL audio device not found."));
  CHECK(audioWarningLabel->text().contains(QStringLiteral("href=\"audio-settings\"")));
  audioWarningLabel->linkActivated(QStringLiteral("audio-settings"));
  CHECK(audioSettingsRequests == 2);

  UserInfoCenter pflConfirmCenter;
  pflConfirmCenter.setDisplayDuration(50);
  UserInfoBar pflConfirmBar(&pflConfirmCenter);
  auto *pflConfirmLabel = pflConfirmBar.findChild<QLabel *>(
      QStringLiteral("userInfoMessageLabel"));
  CHECK(pflConfirmLabel != nullptr);
  int pflAccepted = 0;
  int pflDeclined = 0;
  int pflSettingsRequests = 0;
  QObject::connect(&pflConfirmCenter, &UserInfoCenter::pflSameDeviceDecision,
                   &pflConfirmBar, [&](bool accepted) {
                     if (accepted) ++pflAccepted;
                     else ++pflDeclined;
                   });
  QObject::connect(&pflConfirmCenter, &UserInfoCenter::audioSettingsRequested,
                   &pflConfirmBar, [&] { ++pflSettingsRequests; });
  pflConfirmCenter.showPflSameDeviceConfirmation();
  CHECK(pflConfirmCenter.hasPflSameDeviceConfirmation());
  CHECK(pflConfirmLabel->text().contains(QStringLiteral("href=\"pfl-yes\"")));
  CHECK(pflConfirmLabel->text().contains(QStringLiteral("href=\"pfl-no\"")));
  CHECK(pflConfirmLabel->text().contains(QStringLiteral("href=\"audio-settings\"")));
  QEventLoop pflConfirmLoop;
  QTimer::singleShot(80, &pflConfirmLoop, &QEventLoop::quit);
  pflConfirmLoop.exec();
  CHECK(pflConfirmCenter.hasPflSameDeviceConfirmation());
  pflConfirmCenter.showWarning(QStringLiteral("SYSTEM"), QStringLiteral("Queued warning."));
  CHECK(pflConfirmCenter.hasPflSameDeviceConfirmation());
  pflConfirmLabel->linkActivated(QStringLiteral("pfl-no"));
  CHECK(pflDeclined == 1 && pflAccepted == 0 && pflSettingsRequests == 0);
  CHECK(!pflConfirmCenter.hasPflSameDeviceConfirmation());
  pflConfirmLabel->linkActivated(QStringLiteral("pfl-yes"));
  CHECK(pflAccepted == 0);
  pflConfirmCenter.showPflSameDeviceConfirmation();
  pflConfirmLabel->linkActivated(QStringLiteral("audio-settings"));
  CHECK(pflDeclined == 2 && pflSettingsRequests == 1);
  CHECK(!pflConfirmCenter.hasPflSameDeviceConfirmation());
  pflConfirmCenter.showPflSameDeviceConfirmation();
  pflConfirmLabel->linkActivated(QStringLiteral("pfl-yes"));
  CHECK(pflAccepted == 1 && pflDeclined == 2);
  CHECK(!pflConfirmCenter.hasPflSameDeviceConfirmation());

  UserInfoCenter timingCenter;
  timingCenter.setDisplayDuration(100);
  timingCenter.showWarning(QStringLiteral("PLAYLIST"),
                           QStringLiteral("First important message."));
  timingCenter.showSuccess(QStringLiteral("PLAYLIST"),
                           QStringLiteral("Second important message."));
  CHECK(timingCenter.text() == QStringLiteral("First important message."));
  QEventLoop timingLoop;
  QTimer::singleShot(150, &timingLoop, &QEventLoop::quit);
  timingLoop.exec();
  CHECK(timingCenter.text() == QStringLiteral("Second important message."));
  QEventLoop clearLoop;
  QTimer::singleShot(100, &clearLoop, &QEventLoop::quit);
  clearLoop.exec();
  CHECK(timingCenter.severity() == UserInfoSeverity::None);
  CHECK(timingCenter.source().isEmpty());
  CHECK(timingCenter.text().isEmpty());
  QListWidget *list = panel.findChild<QListWidget *>(QStringLiteral("playlistList"));
  CHECK(list != nullptr);
  QTabBar *tabs = panel.findChild<QTabBar *>(QStringLiteral("playlistTabs"));
  QLineEdit *nameEdit =
      panel.findChild<QLineEdit *>(QStringLiteral("playlistNameEdit"));
  CHECK(tabs != nullptr);
  CHECK(nameEdit != nullptr);
  CHECK(tabs->acceptDrops());
  CHECK(tabs->count() == 2);
  CHECK(tabs->tabText(0) == QStringLiteral("1"));
  CHECK(tabs->tabText(1) == QStringLiteral("+"));
  CHECK(tabs->usesScrollButtons());
  CHECK(!tabs->expanding());
  auto *listViewButton = panel.findChild<QToolButton *>(
      QStringLiteral("playlistListViewButton"));
  auto *tileViewButton = panel.findChild<QToolButton *>(
      QStringLiteral("playlistTileViewButton"));
  CHECK(listViewButton != nullptr);
  CHECK(tileViewButton != nullptr);
  CHECK(listViewButton->text().isEmpty());
  CHECK(tileViewButton->text().isEmpty());
  CHECK(!listViewButton->icon().isNull());
  CHECK(!tileViewButton->icon().isNull());
  const QImage tileViewIcon = tileViewButton->icon()
      .pixmap(vtrpon::scaleSize(16, 16)).toImage();
  int tileIconVerticalPixels = 0;
  int tileIconHorizontalPixels = 0;
  const int tileIconCenterX = tileViewIcon.width() / 2;
  const int tileIconCenterY = tileViewIcon.height() / 2;
  for (int y = 0; y < tileViewIcon.height(); ++y) {
    if (tileViewIcon.pixelColor(tileIconCenterX, y).alpha() > 80) {
      ++tileIconVerticalPixels;
    }
  }
  for (int x = 0; x < tileViewIcon.width(); ++x) {
    if (tileViewIcon.pixelColor(x, tileIconCenterY).alpha() > 80) {
      ++tileIconHorizontalPixels;
    }
  }
  CHECK(tileIconVerticalPixels > tileViewIcon.height() / 2);
  CHECK(tileIconHorizontalPixels > tileViewIcon.width() / 2);
  CHECK(listViewButton->isChecked());
  CHECK(!tileViewButton->isChecked());
  CHECK(listViewButton->toolTip() == QStringLiteral("List view"));
  CHECK(tileViewButton->toolTip() == QStringLiteral(
      "Tile view\nClick a tile: ON AIR\nCtrl+Click: Select and prepare only"));
  CHECK(list->viewMode() == QListView::ListMode);
  CHECK(list->acceptDrops());
  auto *crossfadeCheckBox = panel.findChild<QCheckBox *>(
      QStringLiteral("playlistCrossfadeCheckBox"));
  auto *crossfadeDuration = panel.findChild<QDoubleSpinBox *>(
      QStringLiteral("playlistCrossfadeDurationSpinBox"));
  auto *crossfadeIncrease = panel.findChild<QToolButton *>(
      QStringLiteral("playlistCrossfadeDurationIncreaseButton"));
  auto *crossfadeDecrease = panel.findChild<QToolButton *>(
      QStringLiteral("playlistCrossfadeDurationDecreaseButton"));
  auto *bulkMenu = panel.bulkOperationsMenu();
  CHECK(bulkMenu != nullptr);
  CHECK(bulkMenu->title() == QStringLiteral("Playlist"));
  QList<QAction *> bulkActions;
  for (auto *action : bulkMenu->actions()) {
    if (action->data().isValid()) bulkActions.append(action);
  }
  // VidDeck: StartPlayAll | PlayOnce, RepeatAll, Shuffle | Clear,
  // DeletePlaylist | Undo (1.28.0 removed the BGM / standard mode entries).
  CHECK(bulkActions.size() == 7);
  CHECK(!bulkActions[0]->isEnabled());
  CHECK(!bulkActions[1]->isEnabled());
  CHECK(!bulkActions[4]->isEnabled());
  CHECK(!bulkActions[6]->isEnabled());
  auto *bulkApply = panel.findChild<QPushButton *>(QStringLiteral("playlistBulkApplyButton"));
  auto *bulkCombo = panel.findChild<QComboBox *>(QStringLiteral("playlistBulkOperationComboBox"));
  CHECK(bulkApply && bulkCombo);
  CHECK(!bulkApply->isEnabled());
  CHECK(bulkCombo->findData(static_cast<int>(PlaylistBulkOperation::Shuffle)) >= 0);
  CHECK(crossfadeCheckBox != nullptr);
  CHECK(crossfadeDuration != nullptr);
  CHECK(crossfadeIncrease != nullptr);
  CHECK(crossfadeDecrease != nullptr);
  CHECK(crossfadeDuration->width() ==
        vtrpon::scalePx(kCompactDurationWidth));
  CHECK(crossfadeIncrease->size() == vtrpon::scaleSize(18, 12));
  CHECK(crossfadeDecrease->size() == vtrpon::scaleSize(18, 12));
  CHECK(!crossfadeDuration->isEnabled());
  CHECK(crossfadeDuration->buttonSymbols() == QAbstractSpinBox::NoButtons);
  CHECK(panel.crossfadeDurationMs() == 1000);
  crossfadeCheckBox->setChecked(true);
  CHECK(panel.crossfadeEnabled());
  CHECK(crossfadeDuration->isEnabled());
  crossfadeIncrease->click();
  CHECK(panel.crossfadeDurationMs() == 1100);
  crossfadeDecrease->click();
  CHECK(panel.crossfadeDurationMs() == 1000);
  list->setStyleSheet(QStringLiteral(
      "QListWidget#playlistList::item { background: #1d2123; }"
      "QListWidget#playlistList::item:selected {"
      " background: #21472b; color: #f3fff5;"
      " border: 2px solid #5fc36a; }"));

  QStringList droppedPaths;
  QObject::connect(&panel, &PlaylistPanel::filesDropped, &panel,
                   [&](const QStringList &paths) { droppedPaths = paths; });
  QObject::connect(
      &panel, &PlaylistPanel::itemDropRequested, &model,
      [&](quint64 itemId, int targetPlaylistNumber,
          int targetInsertionRow, bool copy) {
        if (copy) {
          (void)model.copyItemToPlaylist(itemId, targetPlaylistNumber,
                                         targetInsertionRow);
        } else {
          (void)model.moveItemToPlaylist(itemId, targetPlaylistNumber,
                                         targetInsertionRow);
        }
      });
  CHECK(qFuzzyCompare(list->property("dragPixmapOpacity").toDouble(), 0.60));

  QMimeData fileDropData;
  fileDropData.setUrls({QUrl::fromLocalFile(imageA.fileName()),
                        QUrl::fromLocalFile(imageB.fileName())});
  QDragEnterEvent dragEnter(QPoint(10, 10), Qt::CopyAction, &fileDropData,
                            Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &dragEnter);
  CHECK(dragEnter.isAccepted());
  QDropEvent fileDrop(QPointF(10, 10), Qt::CopyAction, &fileDropData,
                      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &fileDrop);
  CHECK(fileDrop.isAccepted());
  CHECK(droppedPaths == QStringList({imageA.fileName(), imageB.fileName()}));

  QMimeData webDropData;
  webDropData.setUrls({QUrl(QStringLiteral("https://example.com/media.mp4"))});
  QDragEnterEvent webDragEnter(QPoint(10, 10), Qt::CopyAction, &webDropData,
                               Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &webDragEnter);
  CHECK(!webDragEnter.isAccepted());

  QList<PlaylistItemRegistration> registrations;
  for (const QString &path : {imageA.fileName(), imageB.fileName(),
                              imageC.fileName()}) {
    PlaylistItemRegistration item;
    item.filePath = path;
    item.mediaType = PlaylistMediaType::StillImage;
    item.settings.outPointMs = 1000;
    registrations.append(item);
  }
  model.addItems(registrations);
  CHECK(model.itemCount() == 3);
  CHECK(list->count() == 3);
  if (const QString captureDirectory = qEnvironmentVariable("VTRPON_TEST_PLAYLIST_ATTRIBUTES_CAPTURE");
      !captureDirectory.isEmpty()) {
    CHECK(QDir().mkpath(captureDirectory));
    const QString previousStyle = application.styleSheet();
    // Representative source attributes for visual inspection of the real delegate.
    list->item(0)->setData(playlist_view::kItemNameRole, QStringLiteral("1409899-uhd_3840_2160_25fps.mp4"));
    list->item(0)->setData(playlist_view::kItemResolutionRole, QStringLiteral("3840x2160"));
    list->item(0)->setData(playlist_view::kItemDurationRole, QStringLiteral("00:00:21.12"));
    list->item(0)->setData(playlist_view::kItemOutPointRole, QStringLiteral("00:00:21.12"));
    list->item(0)->setData(playlist_view::kItemMediaTypeRole, QStringLiteral("MP4"));
    for (const QString &skin : {QStringLiteral("viddeck-flat")}) {
      QFile style(QDir(QFileInfo(QString::fromUtf8(__FILE__)).absolutePath()).filePath(
          QStringLiteral("../apps/desktop/skins/viddeck-flat/controller.qss")));
      CHECK(style.open(QIODevice::ReadOnly));
      application.setStyleSheet(QString::fromUtf8(style.readAll()));
      for (const int textSize : {0, 2}) {
        vtrpon::setUiTextSize(textSize);
        list->doItemsLayout();
        QApplication::processEvents();
        CHECK(list->grab().save(QDir(captureDirectory).filePath(
            QStringLiteral("%1-%2.png").arg(skin).arg(textSize))));
      }
    }
    vtrpon::setUiTextSize(0);
    application.setStyleSheet(previousStyle);
    list->doItemsLayout();
  }
  const quint64 firstId = model.itemIdAt(0);
  const quint64 secondId = model.itemIdAt(1);
  const quint64 thirdId = model.itemIdAt(2);
  CHECK(!tabs->tabText(0).contains(QStringLiteral("BGM")));
  int bulkRequestCount = 0;
  PlaylistBulkOperation requestedBulkOperation =
      PlaylistBulkOperation::Undo;
  QObject::connect(
      &panel, &PlaylistPanel::bulkOperationRequested, &panel,
      [&](PlaylistBulkOperation operation) {
        ++bulkRequestCount;
        requestedBulkOperation = operation;
      });
  CHECK(bulkActions[1]->isEnabled());
  bulkActions[1]->trigger();
  CHECK(bulkRequestCount == 1);
  CHECK(requestedBulkOperation == PlaylistBulkOperation::PlayOnce);
  CHECK(!bulkActions[6]->isEnabled());
  panel.setBulkUndoAvailable(true);
  CHECK(bulkActions[6]->isEnabled());
  bulkActions[6]->trigger();
  CHECK(bulkRequestCount == 2);
  CHECK(requestedBulkOperation == PlaylistBulkOperation::Undo);
  CHECK(bulkActions[0]->isEnabled());
  bulkActions[0]->trigger();
  CHECK(bulkRequestCount == 3);
  CHECK(requestedBulkOperation == PlaylistBulkOperation::StartPlayAll);
  panel.setBulkUndoAvailable(false);
  panel.resize(panel.width(), 680);  // VidDeck: rows are 100 px tall
  panel.show();
  QApplication::processEvents();
  auto *playlistDeleteButton = panel.findChild<QPushButton *>(
      QStringLiteral("playlistDeleteButton"));
  CHECK(playlistDeleteButton != nullptr);
  CHECK(playlistDeleteButton->geometry().right() < panel.width());
  CHECK(tabs->geometry().right() < listViewButton->geometry().left());
  CHECK(listViewButton->geometry().right() <
        tileViewButton->geometry().left());
  CHECK(panel.width() - tileViewButton->geometry().right() <=
        vtrpon::scalePx(14));
  CHECK(list->visualItemRect(list->item(0)).height() >= 88);

  list->setCurrentRow(1);
  const quint64 selectedBeforeViewChange = panel.selectedItemId();
  tileViewButton->click();
  QApplication::processEvents();
  CHECK(tileViewButton->isChecked());
  CHECK(!listViewButton->isChecked());
  CHECK(list->viewMode() == QListView::IconMode);
  CHECK(list->flow() == QListView::LeftToRight);
  CHECK(list->isWrapping());
  CHECK(list->gridSize() == vtrpon::scaleSize(150, 120));
  CHECK(panel.selectedItemId() == selectedBeforeViewChange);
  const QRect firstTileRect = list->visualItemRect(list->item(0));
  const QRect secondTileRect = list->visualItemRect(list->item(1));
  CHECK(firstTileRect.width() >= vtrpon::scalePx(140));
  CHECK(firstTileRect.height() >= vtrpon::scalePx(110));
  CHECK(qAbs(firstTileRect.top() - secondTileRect.top()) <=
        vtrpon::scalePx(2));
  CHECK(firstTileRect.right() < secondTileRect.left());
  constexpr int kThumbnailRole = Qt::UserRole + 2;
  CHECK(!list->item(0)->data(kThumbnailRole).value<QPixmap>().isNull());
  CHECK(list->viewport()->cursor().shape() == Qt::PointingHandCursor);
  CHECK(list->accessibleDescription() == QStringLiteral(
      "Tile view. Click a tile to take it ON AIR. Ctrl+Click selects and "
      "prepares it without taking it ON AIR."));

  int tileOnAirRequestCount = 0;
  int tileEditRequestCount = 0;
  QObject::connect(&panel, &PlaylistPanel::onAirRequested, &panel,
                   [&tileOnAirRequestCount] { ++tileOnAirRequestCount; });
  QObject::connect(&panel, &PlaylistPanel::editRequested, &panel,
                   [&tileEditRequestCount] { ++tileEditRequestCount; });
  list->setCurrentRow(0);
  QApplication::processEvents();
  QImage liftedTileImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&liftedTileImage);

  QMouseEvent tilePress(QEvent::MouseButtonPress,
                        QPointF(firstTileRect.center()), Qt::LeftButton,
                        Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &tilePress);
  QApplication::processEvents();
  CHECK(list->property("pressedTileItemId").toULongLong() == firstId);
  QImage pressedTileImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&pressedTileImage);
  CHECK(differingPixelCount(liftedTileImage, pressedTileImage,
                            firstTileRect) > firstTileRect.width());
  QMouseEvent tileRelease(QEvent::MouseButtonRelease,
                          QPointF(firstTileRect.center()), Qt::LeftButton,
                          Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &tileRelease);
  QApplication::processEvents();
  CHECK(list->property("pressedTileItemId").toULongLong() == 0);
  CHECK(panel.selectedItemId() == firstId);
  CHECK(tileOnAirRequestCount == 1);

  panel.setEditActivationMode(PlaylistEditActivationMode::Selection);
  QMouseEvent tileSelectPress(QEvent::MouseButtonPress,
                              QPointF(secondTileRect.center()),
                              Qt::LeftButton, Qt::LeftButton,
                              Qt::ControlModifier);
  QApplication::sendEvent(list->viewport(), &tileSelectPress);
  QMouseEvent tileSelectRelease(QEvent::MouseButtonRelease,
                                QPointF(secondTileRect.center()),
                                Qt::LeftButton, Qt::NoButton,
                                Qt::ControlModifier);
  QApplication::sendEvent(list->viewport(), &tileSelectRelease);
  QApplication::processEvents();
  CHECK(panel.selectedItemId() == secondId);
  CHECK(tileOnAirRequestCount == 1);
  CHECK(tileEditRequestCount == 0);
  panel.setEditActivationMode(PlaylistEditActivationMode::EditButton);

  QMimeData tileReorderData;
  tileReorderData.setData(
      QStringLiteral("application/x-qabstractitemmodeldatalist"),
      QByteArrayLiteral("playlist-tile-reorder-test"));
  QDragEnterEvent tileReorderEnter(firstTileRect.center(), Qt::MoveAction,
                                   &tileReorderData, Qt::LeftButton,
                                   Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &tileReorderEnter);
  CHECK(tileReorderEnter.isAccepted());
  CHECK(list->property("dropMarkerGap").toInt() == 1);
  QDragLeaveEvent tileReorderLeave;
  QApplication::sendEvent(list->viewport(), &tileReorderLeave);
  CHECK(list->property("dropMarkerGap").toInt() == -1);

  listViewButton->click();
  QApplication::processEvents();
  CHECK(listViewButton->isChecked());
  CHECK(!tileViewButton->isChecked());
  CHECK(list->viewMode() == QListView::ListMode);
  CHECK(panel.selectedItemId() == selectedBeforeViewChange);
  CHECK(list->viewport()->cursor().shape() == Qt::ArrowCursor);
  CHECK(list->dragEnabled());
  CHECK(list->acceptDrops());
  CHECK(list->dragDropMode() == QAbstractItemView::DragDrop);
  CHECK(list->visualItemRect(list->item(0)).height() >= 88);

  QMimeData reorderDragData;
  reorderDragData.setData(
      QStringLiteral("application/x-qabstractitemmodeldatalist"),
      QByteArrayLiteral("playlist-reorder-test"));
  QDragEnterEvent reorderEnter(QPoint(list->viewport()->width() / 2, 1),
                               Qt::MoveAction, &reorderDragData,
                               Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &reorderEnter);
  CHECK(reorderEnter.isAccepted());
  CHECK(list->property("dropMarkerGap").toInt() == 0);

  QDragMoveEvent reorderAtEnd(
      QPoint(list->viewport()->width() / 2,
             list->viewport()->height() - 2),
      Qt::MoveAction, &reorderDragData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &reorderAtEnd);
  CHECK(reorderAtEnd.isAccepted());
  CHECK(list->property("dropMarkerGap").toInt() == 3);

  QImage markerImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&markerImage);
  int markerPixelCount = 0;
  for (int y = 0; y < markerImage.height(); ++y) {
    for (int x = 0; x < markerImage.width(); ++x) {
      const QColor pixel = markerImage.pixelColor(x, y);
      if (pixel.blue() > 220 && pixel.green() > 100 && pixel.red() < 80) {
        ++markerPixelCount;
      }
    }
  }
  CHECK(markerPixelCount > 100);

  QDragLeaveEvent reorderLeave;
  QApplication::sendEvent(list->viewport(), &reorderLeave);
  CHECK(list->property("dropMarkerGap").toInt() == -1);

  list->setCurrentRow(0);
  CHECK(panel.selectedItemId() == firstId);
  CHECK(!panel.pasteSelectedItemState());
  auto *playlistEditButton =
      panel.findChild<QPushButton *>(QStringLiteral("playlistEditButton"));
  CHECK(playlistEditButton != nullptr);
  int editRequestCount = 0;
  QObject::connect(&panel, &PlaylistPanel::editRequested,
                   [&editRequestCount] { ++editRequestCount; });
  panel.setEditActivationMode(PlaylistEditActivationMode::EditButton);
  CHECK(panel.editActivationMode() ==
        PlaylistEditActivationMode::EditButton);
  // VidDeck: the EDIT button stays hidden; a double click loads the row.
  CHECK(!playlistEditButton->isVisible());
  list->setCurrentRow(1);
  CHECK(editRequestCount == 0);
  emit list->itemDoubleClicked(list->item(0));  // not the current row
  CHECK(editRequestCount == 0);
  emit list->itemDoubleClicked(list->currentItem());
  CHECK(editRequestCount == 1);
  {
    // VidDeck 1.21.0: while ON AIR a mouse click keeps the standby row and a
    // double-click loads that row into EDIT only.
    QList<quint64> editItems;
    const auto connection = QObject::connect(&panel, &PlaylistPanel::editItemRequested,
        [&editItems](quint64 id) { editItems.append(id); });
    model.setOnAirItemId(firstId);
    QApplication::processEvents();
    const quint64 standby = panel.selectedItemId();
    CHECK(standby == model.itemIdAt(1));
    const QPointF rowZero(list->visualItemRect(list->item(0)).center());
    const auto send = [&](QEvent::Type type, Qt::MouseButtons buttons) {
      QMouseEvent event(type, rowZero, list->viewport()->mapToGlobal(rowZero),
                        Qt::LeftButton, buttons, Qt::NoModifier);
      QApplication::sendEvent(list->viewport(), &event);
      QApplication::processEvents();
    };
    send(QEvent::MouseButtonPress, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, Qt::NoButton);
    CHECK(panel.selectedItemId() == standby);          // click: no standby change
    send(QEvent::MouseButtonPress, Qt::LeftButton);
    send(QEvent::MouseButtonDblClick, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, Qt::NoButton);
    CHECK(panel.selectedItemId() == standby);          // double-click: still no change
    CHECK(editItems == QList<quint64>{firstId});        // ... and EDIT gets row 0
    CHECK(editRequestCount == 1);                       // not "EDIT the standby row"
    list->setCurrentRow(2);                             // keyboard / code still select
    CHECK(panel.selectedItemId() == model.itemIdAt(2));
    list->setCurrentRow(1);
    model.setOnAirItemId(0);
    QApplication::processEvents();
    QObject::disconnect(connection);
    editRequestCount = 1;
  }
  panel.setEditActivationMode(PlaylistEditActivationMode::Selection);
  CHECK(panel.editActivationMode() == PlaylistEditActivationMode::Selection);
  CHECK(!playlistEditButton->isVisible());
  list->setCurrentRow(2);
  CHECK(editRequestCount == 2);
  CHECK(panel.selectNextItemAfter(firstId));
  CHECK(panel.selectedItemId() == secondId);
  CHECK(editRequestCount == 3);
  panel.setEditActivationMode(PlaylistEditActivationMode::EditButton);
  list->setCurrentRow(0);
  CHECK(editRequestCount == 3);

  PlaylistItemSettings copiedModeSettings = model.itemState(firstId)->settings;
  copiedModeSettings.inPointMs = 111;
  copiedModeSettings.outPointMs = 911;
  copiedModeSettings.startMode = PlaylistStartMode::Play;
  copiedModeSettings.endMode = PlaylistEndMode::Goto;
  copiedModeSettings.fadeInEnabled = true;
  copiedModeSettings.fadeInDurationMs = 1111;
  copiedModeSettings.fadeOutEnabled = true;
  copiedModeSettings.fadeOutDurationMs = 1222;
  copiedModeSettings.endCrossfadeEnabled = true;
  copiedModeSettings.endCrossfadeDurationMs = 1333;
  copiedModeSettings.gotoTargetItemId = thirdId;
  copiedModeSettings.repeatCount = 3;
  copiedModeSettings.repeatEndMode = PlaylistRepeatEndMode::Pause;
  copiedModeSettings.nominalVolumeTenthsDb = -110;
  CHECK(model.updateItemSettings(firstId, copiedModeSettings));

  PlaylistItemSettings pasteTargetSettings =
      model.itemState(secondId)->settings;
  pasteTargetSettings.inPointMs = 222;
  pasteTargetSettings.outPointMs = 822;
  pasteTargetSettings.startMode = PlaylistStartMode::Pause;
  pasteTargetSettings.endMode = PlaylistEndMode::Repeat;
  pasteTargetSettings.fadeInEnabled = false;
  pasteTargetSettings.fadeInDurationMs = 2111;
  pasteTargetSettings.fadeOutEnabled = false;
  pasteTargetSettings.fadeOutDurationMs = 2222;
  pasteTargetSettings.endCrossfadeEnabled = false;
  pasteTargetSettings.endCrossfadeDurationMs = 2333;
  pasteTargetSettings.gotoTargetItemId = firstId;
  pasteTargetSettings.repeatCount = 7;
  pasteTargetSettings.repeatEndMode = PlaylistRepeatEndMode::Next;
  pasteTargetSettings.nominalVolumeTenthsDb = -230;
  CHECK(model.updateItemSettings(secondId, pasteTargetSettings));
  model.setItemCurrentPlayCount(secondId, 4);
  const PlaylistItemState pasteTargetBefore = *model.itemState(secondId);

  const QString firstFilePathBeforeRename = model.itemState(firstId)->filePath;
  CHECK(model.setItemDisplayName(firstId,
                                 QStringLiteral("  Opening Title  ")));
  CHECK(model.itemState(firstId)->displayName ==
        QStringLiteral("Opening Title"));
  CHECK(model.itemState(firstId)->filePath == firstFilePathBeforeRename);
  CHECK(!model.setItemDisplayName(firstId, QStringLiteral("   ")));
  CHECK(model.itemState(firstId)->displayName ==
        QStringLiteral("Opening Title"));
  CHECK(model.setItemColor(firstId, PlaylistItemColor::Yellow));
  CHECK(model.setItemSeparatorBelow(firstId, true));
  QApplication::processEvents();
  constexpr int kItemNameRole = Qt::UserRole + 7;
  constexpr int kItemColorRole = Qt::UserRole + 15;
  constexpr int kItemSeparatorBelowRole = Qt::UserRole + 16;
  CHECK(list->item(0)->data(kItemNameRole).toString() ==
        QStringLiteral("Opening Title"));
  CHECK(list->item(0)->data(kItemColorRole).toInt() ==
        static_cast<int>(PlaylistItemColor::Yellow));
  CHECK(list->item(0)->data(kItemSeparatorBelowRole).toBool());

  bool contextMenuVerified = false;
  QTimer::singleShot(0, [&] {
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    if (!menu || menu->objectName() !=
                     QStringLiteral("playlistItemContextMenu")) {
      return;
    }
    QAction *renameAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemRenameAction"));
    QAction *copyStateAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemCopyStateAction"));
    QAction *pasteStateAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemPasteStateAction"));
    QMenu *colorMenu = menu->findChild<QMenu *>(
        QStringLiteral("playlistItemColorMenu"));
    QAction *separatorAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemSeparatorBelowAction"));
    QAction *mapAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemMapAction"));
    auto *startMenu = menu->findChild<QMenu *>(QStringLiteral("playlistItemStartModeMenu"));
    auto *endMenu = menu->findChild<QMenu *>(QStringLiteral("playlistItemEndModeMenu"));
    contextMenuVerified = copyStateAction && pasteStateAction &&
                          startMenu && endMenu && startMenu->isEnabled() && endMenu->isEnabled() &&
                          startMenu->actions().size() == 4 && endMenu->actions().size() == 7 &&
                          startMenu->actions().at(static_cast<int>(copiedModeSettings.startMode))->isChecked() &&
                          copyStateAction->text() ==
                              QStringLiteral("Copy State") &&
                          pasteStateAction->text() ==
                              QStringLiteral("Paste State") &&
                          !pasteStateAction->isEnabled() &&
                          renameAction && colorMenu && separatorAction &&
                          mapAction && mapAction->text() ==
                              QStringLiteral("Map") &&
                          colorMenu->actions().size() == 5 &&
                          separatorAction->isCheckable() &&
                          separatorAction->isChecked();
    if (copyStateAction) {
      copyStateAction->trigger();
    }
    menu->close();
  });
  const QPoint contextPosition = list->visualItemRect(list->item(0)).center();
  QContextMenuEvent contextEvent(
      QContextMenuEvent::Mouse, contextPosition,
      list->viewport()->mapToGlobal(contextPosition));
  QApplication::sendEvent(list->viewport(), &contextEvent);
  CHECK(contextMenuVerified);
  CHECK(model.itemState(firstId)->settings == copiedModeSettings);

  list->setCurrentRow(1);
  bool contextPasteVerified = false;
  QTimer::singleShot(0, [&] {
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    if (!menu || menu->objectName() !=
                     QStringLiteral("playlistItemContextMenu")) {
      return;
    }
    QAction *pasteStateAction = menu->findChild<QAction *>(
        QStringLiteral("playlistItemPasteStateAction"));
    contextPasteVerified = pasteStateAction && pasteStateAction->isEnabled();
    if (pasteStateAction) {
      pasteStateAction->trigger();
    }
    menu->close();
  });
  const QPoint pasteContextPosition =
      list->visualItemRect(list->item(1)).center();
  QContextMenuEvent pasteContextEvent(
      QContextMenuEvent::Mouse, pasteContextPosition,
      list->viewport()->mapToGlobal(pasteContextPosition));
  QApplication::sendEvent(list->viewport(), &pasteContextEvent);
  CHECK(contextPasteVerified);

  PlaylistItemSettings expectedPastedSettings = pasteTargetSettings;
  expectedPastedSettings.startMode = copiedModeSettings.startMode;
  expectedPastedSettings.endMode = copiedModeSettings.endMode;
  expectedPastedSettings.fadeInEnabled = copiedModeSettings.fadeInEnabled;
  expectedPastedSettings.fadeOutEnabled = copiedModeSettings.fadeOutEnabled;
  expectedPastedSettings.endCrossfadeEnabled = copiedModeSettings.endCrossfadeEnabled;
  CHECK(list->item(0)->toolTip().isEmpty());
  CHECK(list->item(1)->toolTip().isEmpty());
  const PlaylistItemState pasteTargetAfter = *model.itemState(secondId);
  CHECK(pasteTargetAfter.settings == expectedPastedSettings);
  CHECK(pasteTargetAfter.id == pasteTargetBefore.id);
  CHECK(pasteTargetAfter.itemNumber == pasteTargetBefore.itemNumber);
  CHECK(pasteTargetAfter.playlistNumber == pasteTargetBefore.playlistNumber);
  CHECK(pasteTargetAfter.filePath == pasteTargetBefore.filePath);
  CHECK(pasteTargetAfter.displayName == pasteTargetBefore.displayName);
  CHECK(pasteTargetAfter.sourceType == pasteTargetBefore.sourceType);
  CHECK(pasteTargetAfter.mediaType == pasteTargetBefore.mediaType);
  CHECK(pasteTargetAfter.color == pasteTargetBefore.color);
  CHECK(pasteTargetAfter.separatorBelow == pasteTargetBefore.separatorBelow);
  CHECK(model.itemCurrentPlayCount(secondId) == 4);

  PlaylistItemSettings shortcutSourceSettings = copiedModeSettings;
  shortcutSourceSettings.startMode = PlaylistStartMode::Pause;
  shortcutSourceSettings.endMode = PlaylistEndMode::Stop;
  CHECK(model.updateItemSettings(firstId, shortcutSourceSettings));
  list->setCurrentRow(0);
  auto *menuCopyState = bulkMenu->findChild<QAction *>(QStringLiteral("playlistMenuCopyStateAction"));
  CHECK(menuCopyState && menuCopyState->isEnabled());
  menuCopyState->trigger();
  list->setCurrentRow(1);
  auto *menuPasteState = bulkMenu->findChild<QAction *>(QStringLiteral("playlistMenuPasteStateAction"));
  CHECK(menuPasteState && menuPasteState->isEnabled());
  menuPasteState->trigger();
  expectedPastedSettings.startMode = shortcutSourceSettings.startMode;
  expectedPastedSettings.endMode = shortcutSourceSettings.endMode;
  CHECK(model.itemState(secondId)->settings == expectedPastedSettings);
  CHECK(model.itemCurrentPlayCount(secondId) == 4);
  list->setCurrentRow(0);

  QImage selectedImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&selectedImage);
  const QRect selectedRect = list->visualItemRect(list->item(0));
  const QRect selectedTextRect = selectedRect.adjusted(130, 0, 0, 0);
  CHECK(matchingPixelCount(selectedImage, selectedTextRect,
                           [](const QColor &pixel) {
                             return pixel.red() > 150 &&
                                    pixel.green() > 150 &&
                                    pixel.blue() > 150;
                           }) > 80);
  CHECK(matchingPixelCount(selectedImage, selectedRect,
                           [](const QColor &pixel) {
                             return pixel.red() > pixel.blue() + 20 &&
                                    pixel.green() > pixel.blue() + 20;
                           }) > 500);
  PlaylistItemSettings repeatSettings = model.itemState(firstId)->settings;
  repeatSettings.startMode = PlaylistStartMode::Play;
  repeatSettings.fadeInEnabled = true;
  repeatSettings.fadeInDurationMs = 1234;
  repeatSettings.endMode = PlaylistEndMode::Repeat;
  repeatSettings.repeatCount = 3;
  repeatSettings.repeatEndMode = PlaylistRepeatEndMode::Pause;
  CHECK(model.updateItemSettings(firstId, repeatSettings));
  QApplication::processEvents();
  constexpr int kItemStartModeRole = Qt::UserRole + 12;
  constexpr int kItemEndModeRole = Qt::UserRole + 13;
  CHECK(list->item(0)->data(kItemStartModeRole).toString() ==
        QStringLiteral("PLAY + FI"));
  CHECK(list->item(0)->data(kItemEndModeRole).toString().contains(
      QStringLiteral("REPEAT(0/3)-PAUSE")));
  model.setOnAirItemId(firstId);
  model.setItemCurrentPlayCount(firstId, 1);
  QApplication::processEvents();
  CHECK(list->item(0)->data(kItemEndModeRole).toString().contains(
      QStringLiteral("REPEAT(1/3)-PAUSE")));
  model.setItemCurrentPlayCount(firstId, 2);
  QApplication::processEvents();
  CHECK(list->item(0)->data(kItemEndModeRole).toString().contains(
      QStringLiteral("REPEAT(2/3)-PAUSE")));
  repeatSettings.repeatEndMode = PlaylistRepeatEndMode::Next;
  repeatSettings.fadeOutEnabled = true;
  repeatSettings.fadeOutDurationMs = 2345;
  repeatSettings.endCrossfadeEnabled = true;
  repeatSettings.endCrossfadeDurationMs = 3456;
  CHECK(model.updateItemSettings(firstId, repeatSettings));
  QApplication::processEvents();
  CHECK(list->item(0)->data(kItemEndModeRole).toString() ==
        QStringLiteral("REPEAT(2/3)-NEXT + FO + CF"));
  model.setCueItemState(secondId, PlaylistCueState::Ready);
  model.setDskItemId(thirdId);
  model.setEditItemId(firstId);

  QApplication::processEvents();
  QImage onAirSelectedImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&onAirSelectedImage);
  const QRect onAirRect = list->visualItemRect(list->item(0));
  CHECK(matchingPixelCount(onAirSelectedImage, onAirRect,
                           [](const QColor &pixel) {
                             return pixel.red() > pixel.green() + 25;
                           }) > 1000);

  model.setOnAirItemId(secondId);
  QApplication::processEvents();
  QImage highlightEndpointsImage(list->viewport()->size(),
                                 QImage::Format_RGB32);
  list->viewport()->render(&highlightEndpointsImage);
  const QRect secondRect = list->visualItemRect(list->item(1));
  const qint64 outgoingHiddenScore =
      redDominanceScore(highlightEndpointsImage, onAirRect);
  const qint64 incomingFullScore =
      redDominanceScore(highlightEndpointsImage, secondRect);

  panel.setOnAirHighlightOpacity(firstId, 0.5);
  panel.setOnAirHighlightOpacity(secondId, 0.5);
  QApplication::processEvents();
  QImage highlightMidpointImage(list->viewport()->size(),
                                QImage::Format_RGB32);
  list->viewport()->render(&highlightMidpointImage);
  CHECK(redDominanceScore(highlightMidpointImage, onAirRect)
        > outgoingHiddenScore);
  CHECK(redDominanceScore(highlightMidpointImage, secondRect)
        < incomingFullScore);

  model.setOnAirItemId(firstId);

  list->setCurrentRow(2);
  QApplication::processEvents();
  QImage dskSelectedImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&dskSelectedImage);
  const QRect dskRect = list->visualItemRect(list->item(2));
  CHECK(matchingPixelCount(dskSelectedImage, dskRect,
                           [](const QColor &pixel) {
                             return pixel.blue() > pixel.green() + 10;
                           }) > 1000);
  const QRect dskTextRect = dskRect.adjusted(130, 0, 0, 0);
  CHECK(matchingPixelCount(dskSelectedImage, dskTextRect,
                           [](const QColor &pixel) {
                             return pixel.red() > 150 &&
                                    pixel.green() > 150 &&
                                    pixel.blue() > 150;
                           }) > 80);
  list->setCurrentRow(0);

  QMimeData moveFirstItemData;
  moveFirstItemData.setData(
      QStringLiteral("application/x-vtrpon-playlist-item"),
      QByteArray::number(firstId));
  const QPoint listBottom(list->viewport()->width() / 2,
                          list->viewport()->height() - 2);
  QDragEnterEvent moveFirstEnter(
      listBottom, Qt::MoveAction | Qt::CopyAction, &moveFirstItemData,
      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &moveFirstEnter);
  CHECK(moveFirstEnter.isAccepted());
  QDropEvent moveFirstDrop(
      QPointF(listBottom), Qt::MoveAction | Qt::CopyAction,
      &moveFirstItemData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &moveFirstDrop);
  CHECK(moveFirstDrop.isAccepted());
  CHECK(moveFirstDrop.dropAction() == Qt::MoveAction);
  CHECK(panel.selectedItemId() == firstId);
  CHECK(list->item(0)->text().startsWith(QStringLiteral("1  ")));
  CHECK(list->item(1)->text().startsWith(QStringLiteral("2  ")));
  CHECK(list->item(2)->text().startsWith(QStringLiteral("3  ")));
  CHECK(model.itemState(secondId)->itemNumber == 1);
  CHECK(model.itemState(thirdId)->itemNumber == 2);
  CHECK(model.itemState(firstId)->itemNumber == 3);
  CHECK(list->item(2)->text().contains(QStringLiteral("Opening Title")));
  const QString movedDescription =
      list->item(2)->data(Qt::AccessibleDescriptionRole).toString();
  CHECK(movedDescription.contains(QStringLiteral("ON AIR")));
  CHECK(movedDescription.contains(QStringLiteral("EDIT")));
  CHECK(movedDescription.contains(QStringLiteral("Yellow")));
  CHECK(movedDescription.contains(QStringLiteral("Separator below")));
  const QString dskDescription =
      list->item(1)->data(Qt::AccessibleDescriptionRole).toString();
  CHECK(dskDescription.contains(QStringLiteral("DSK")));
  CHECK(model.onAirItemId() == firstId);
  CHECK(model.cueItemId() == secondId);
  CHECK(model.dskItemId() == thirdId);
  CHECK(model.editItemId() == firstId);

  QMimeData moveThirdItemData;
  moveThirdItemData.setData(
      QStringLiteral("application/x-vtrpon-playlist-item"),
      QByteArray::number(thirdId));
  const QPoint listTop(list->viewport()->width() / 2, 1);
  QDragEnterEvent moveThirdEnter(
      listTop, Qt::MoveAction | Qt::CopyAction, &moveThirdItemData,
      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &moveThirdEnter);
  CHECK(moveThirdEnter.isAccepted());
  QDropEvent moveThirdDrop(
      QPointF(listTop), Qt::MoveAction | Qt::CopyAction,
      &moveThirdItemData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &moveThirdDrop);
  CHECK(moveThirdDrop.isAccepted());
  CHECK(model.itemCount() == 3);
  CHECK(list->count() == 3);
  CHECK(list->item(0)->text().contains(QFileInfo(imageC.fileName()).fileName()));
  CHECK(list->item(1)->text().contains(QFileInfo(imageB.fileName()).fileName()));
  CHECK(list->item(2)->text().contains(QStringLiteral("Opening Title")));
  CHECK(model.itemState(thirdId)->itemNumber == 1);
  CHECK(model.itemState(secondId)->itemNumber == 2);
  CHECK(model.itemState(firstId)->itemNumber == 3);

  const quint64 selectedInFirstPlaylist = panel.selectedItemId();
  tabs->setCurrentIndex(1);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 2);
  CHECK(tabs->count() == 3);
  CHECK(tabs->tabText(1) == QStringLiteral("2"));
  CHECK(tabs->tabText(2) == QStringLiteral("+"));
  CHECK(list->count() == 0);
  nameEdit->setFocus();
  QApplication::processEvents();
  CHECK(nameEdit->testAttribute(Qt::WA_InputMethodEnabled)
        || nameEdit->inputMethodQuery(Qt::ImEnabled).toBool());
  QKeyEvent spacePress(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier,
                       QStringLiteral(" "));
  QKeyEvent spaceRelease(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier,
                         QStringLiteral(" "));
  QApplication::sendEvent(nameEdit, &spacePress);
  QApplication::sendEvent(nameEdit, &spaceRelease);
  CHECK(nameEdit->text() == QStringLiteral(" "));
  CHECK(model.playlistName(2) == QStringLiteral(" "));
  QKeyEvent enterPress(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QKeyEvent enterRelease(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(nameEdit, &enterPress);
  QApplication::sendEvent(nameEdit, &enterRelease);
  CHECK(model.activePlaylistNumber() == 2);
  CHECK(model.playlistName(2) == QStringLiteral(" "));

  PlaylistItemRegistration secondPlaylistItem;
  secondPlaylistItem.filePath = imageA.fileName();
  secondPlaylistItem.mediaType = PlaylistMediaType::StillImage;
  secondPlaylistItem.settings.outPointMs = 1000;
  secondPlaylistItem.playlistNumber = 2;
  model.addItems({secondPlaylistItem});
  QApplication::processEvents();
  CHECK(list->count() == 1);
  const quint64 secondPlaylistItemId = model.itemIdAt(0);
  CHECK(model.itemState(secondPlaylistItemId)->playlistNumber == 2);
  CHECK(model.itemState(secondPlaylistItemId)->itemNumber == 1);

  tabs->setCurrentIndex(0);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(list->count() == 3);
  CHECK(panel.selectedItemId() == selectedInFirstPlaylist);

  QMimeData crossPlaylistDragData;
  crossPlaylistDragData.setData(
      QStringLiteral("application/x-vtrpon-playlist-item"),
      QByteArray::number(firstId));
  QDragEnterEvent enterTabBarAtAddTab(
      tabs->tabRect(2).center(), Qt::MoveAction | Qt::CopyAction,
      &crossPlaylistDragData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(tabs, &enterTabBarAtAddTab);
  CHECK(enterTabBarAtAddTab.isAccepted());
  CHECK(enterTabBarAtAddTab.dropAction() == Qt::MoveAction);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 1);

  QDragEnterEvent hoverSecondPlaylist(
      tabs->tabRect(1).center(), Qt::MoveAction | Qt::CopyAction,
      &crossPlaylistDragData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(tabs, &hoverSecondPlaylist);
  CHECK(hoverSecondPlaylist.isAccepted());
  CHECK(hoverSecondPlaylist.dropAction() == Qt::MoveAction);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 2);
  CHECK(list->count() == 1);

  QDragEnterEvent enterSecondPlaylistList(
      QPoint(list->viewport()->width() / 2,
             list->viewport()->height() - 2),
      Qt::MoveAction | Qt::CopyAction, &crossPlaylistDragData,
      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &enterSecondPlaylistList);
  CHECK(enterSecondPlaylistList.isAccepted());

  QDropEvent moveAcrossPlaylists(
      QPointF(list->viewport()->width() / 2,
              list->viewport()->height() - 2),
      Qt::MoveAction | Qt::CopyAction, &crossPlaylistDragData,
      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(list->viewport(), &moveAcrossPlaylists);
  CHECK(moveAcrossPlaylists.isAccepted());
  CHECK(moveAcrossPlaylists.dropAction() == Qt::MoveAction);
  CHECK(model.itemCount(1) == 2);
  CHECK(model.itemCount(2) == 2);
  CHECK(model.itemIdAt(2, 1) == firstId);
  CHECK(model.itemState(firstId)->playlistNumber == 2);
  CHECK(model.itemState(firstId)->itemNumber == 2);
  CHECK(model.onAirItemId() == firstId);
  CHECK(model.editItemId() == firstId);
  QApplication::processEvents();
  CHECK(tabs->property("onAirPlaylistNumber").toInt() == 2);
  QImage onAirTabImage(tabs->size(), QImage::Format_RGB32);
  tabs->render(&onAirTabImage);
  CHECK(matchingPixelCount(onAirTabImage, tabs->tabRect(1),
                           [](const QColor &pixel) {
                             return pixel.red() > pixel.green() + 25 &&
                                    pixel.red() > pixel.blue() + 15;
                           }) > 100);

  QDragEnterEvent hoverFirstPlaylist(
      tabs->tabRect(0).center(), Qt::MoveAction | Qt::CopyAction,
      &crossPlaylistDragData, Qt::LeftButton, Qt::ControlModifier);
  QApplication::sendEvent(tabs, &hoverFirstPlaylist);
  CHECK(hoverFirstPlaylist.isAccepted());
  CHECK(hoverFirstPlaylist.dropAction() == Qt::CopyAction);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(list->count() == 2);

  QDragEnterEvent enterFirstPlaylistList(
      QPoint(list->viewport()->width() / 2,
             list->viewport()->height() - 2),
      Qt::MoveAction | Qt::CopyAction, &crossPlaylistDragData,
      Qt::LeftButton, Qt::ControlModifier);
  QApplication::sendEvent(list->viewport(), &enterFirstPlaylistList);
  CHECK(enterFirstPlaylistList.isAccepted());
  CHECK(enterFirstPlaylistList.dropAction() == Qt::CopyAction);

  const auto sourceBeforeCopy = model.itemState(firstId);
  CHECK(sourceBeforeCopy.has_value());
  QDropEvent copyAcrossPlaylists(
      QPointF(list->viewport()->width() / 2,
              list->viewport()->height() - 2),
      Qt::MoveAction | Qt::CopyAction, &crossPlaylistDragData,
      Qt::LeftButton, Qt::ControlModifier);
  QApplication::sendEvent(list->viewport(), &copyAcrossPlaylists);
  CHECK(copyAcrossPlaylists.isAccepted());
  CHECK(copyAcrossPlaylists.dropAction() == Qt::CopyAction);
  CHECK(model.itemCount(1) == 3);
  CHECK(model.itemCount(2) == 2);
  const quint64 copiedItemId = model.itemIdAt(1, 2);
  CHECK(copiedItemId != 0);
  CHECK(copiedItemId != firstId);
  const auto copiedItemState = model.itemState(copiedItemId);
  CHECK(copiedItemState.has_value());
  CHECK(copiedItemState->playlistNumber == 1);
  CHECK(copiedItemState->itemNumber == 3);
  CHECK(copiedItemState->filePath == sourceBeforeCopy->filePath);
  CHECK(copiedItemState->displayName == sourceBeforeCopy->displayName);
  CHECK(copiedItemState->color == sourceBeforeCopy->color);
  CHECK(copiedItemState->separatorBelow ==
        sourceBeforeCopy->separatorBelow);
  CHECK(copiedItemState->sourceType == sourceBeforeCopy->sourceType);
  CHECK(copiedItemState->mediaType == sourceBeforeCopy->mediaType);
  CHECK(copiedItemState->settings == sourceBeforeCopy->settings);
  CHECK(panel.selectedItemId() == copiedItemId);

  QMimeData dropOnTabData;
  dropOnTabData.setData(
      QStringLiteral("application/x-vtrpon-playlist-item"),
      QByteArray::number(copiedItemId));
  QDragEnterEvent enterSecondPlaylistTabForDrop(
      tabs->tabRect(1).center(), Qt::MoveAction | Qt::CopyAction,
      &dropOnTabData, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(tabs, &enterSecondPlaylistTabForDrop);
  CHECK(enterSecondPlaylistTabForDrop.isAccepted());
  QApplication::processEvents();
  QDropEvent dropOnSecondPlaylistTab(
      QPointF(tabs->tabRect(1).center()),
      Qt::MoveAction | Qt::CopyAction, &dropOnTabData,
      Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(tabs, &dropOnSecondPlaylistTab);
  CHECK(dropOnSecondPlaylistTab.isAccepted());
  CHECK(dropOnSecondPlaylistTab.dropAction() == Qt::MoveAction);
  CHECK(model.activePlaylistNumber() == 2);
  CHECK(model.itemCount(1) == 2);
  CHECK(model.itemCount(2) == 3);
  CHECK(model.itemIdAt(2, 2) == copiedItemId);
  CHECK(model.moveItemToPlaylist(copiedItemId, 1, model.itemCount(1)));
  tabs->setCurrentIndex(0);
  QApplication::processEvents();
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(model.itemCount(1) == 3);
  CHECK(model.itemCount(2) == 2);

  const auto dragTab = [tabs](int from, int to) -> bool {
    const QPointF start = tabs->tabRect(from).center();
    const QPointF end = tabs->tabRect(to).center();
    QMouseEvent press(QEvent::MouseButtonPress, start, tabs->mapToGlobal(start.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tabs, &press);
    const QImage beforeDrag = tabs->grab().toImage();
    const int sourceNumber = tabs->tabData(from).toInt();
    QMouseEvent move(QEvent::MouseMove, end, tabs->mapToGlobal(end.toPoint()),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tabs, &move);
    const QImage duringDrag = tabs->grab().toImage();
    const bool orderUnchanged = tabs->tabData(from).toInt() == sourceNumber;
    const bool ghostVisible = duringDrag != beforeDrag;
    const bool validTarget = tabs->tabData(to).toInt() > 0;
    const int markerX = to > from ? tabs->tabRect(to).right() : tabs->tabRect(to).left();
    const bool markerVisible = !validTarget || matchingPixelCount(
        duringDrag, QRect(markerX - 4, 0, 9, tabs->height()),
        [](const QColor &color) { return color == QColor(QStringLiteral("#0096ff")); }) > 0;
    QMouseEvent release(QEvent::MouseButtonRelease, end, tabs->mapToGlobal(end.toPoint()),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(tabs, &release);
    return orderUnchanged && ghostVisible && markerVisible;
  };
  CHECK(dragTab(0, 1));
  CHECK(tabs->tabData(0).toInt() == 2);
  CHECK(tabs->tabData(1).toInt() == 1);
  CHECK(model.playlists().at(0).number == 2);
  CHECK(model.snapshot().playlists.at(0).number == 2);
  CHECK(model.activePlaylistNumber() == 1);
  CHECK(model.itemCount(1) == 3);
  CHECK(model.itemCount(2) == 2);
  CHECK(dragTab(1, 2)); // The add tab stays at the right edge.
  CHECK(tabs->count() == 3);
  CHECK(tabs->tabData(2).toInt() == 0);
  CHECK(model.playlists().at(0).number == 2);
  CHECK(!model.movePlaylist(1, 2));
  CHECK(!model.movePlaylist(999, 0));
  CHECK(model.movePlaylist(1, 0));
  CHECK(tabs->tabData(0).toInt() == 1);
  CHECK(model.activePlaylistNumber() == 1);

  for (int expectedPlaylistNumber = 3; expectedPlaylistNumber <= 20;
       ++expectedPlaylistNumber) {
    CHECK(model.createPlaylist() == expectedPlaylistNumber);
  }
  QApplication::processEvents();
  CHECK(tabs->count() == 21);
  CHECK(tabs->tabText(19) == QStringLiteral("20"));
  CHECK(tabs->tabText(20) == QStringLiteral("+"));


  model.clearOnAirItem();
  model.clearCueItem();
  model.clearDskItem();
  model.clearEditItem();
  PlaylistModelSnapshot restoredSnapshot;
  restoredSnapshot.playlists = {
      PlaylistState{5, QStringLiteral("Imported A")},
      PlaylistState{7, QStringLiteral("Imported B")},
  };
  restoredSnapshot.activePlaylistNumber = 7;
  PlaylistItemState restoredFirstItem;
  restoredFirstItem.id = 101;
  restoredFirstItem.itemNumber = 1;
  restoredFirstItem.playlistNumber = 5;
  restoredFirstItem.filePath = imageB.fileName();
  restoredFirstItem.displayName = QFileInfo(imageB.fileName()).fileName();
  restoredFirstItem.mediaType = PlaylistMediaType::StillImage;
  restoredFirstItem.settings.outPointMs = 1000;
  PlaylistItemState restoredSecondItem;
  restoredSecondItem.id = 102;
  restoredSecondItem.itemNumber = 1;
  restoredSecondItem.playlistNumber = 7;
  restoredSecondItem.filePath = imageC.fileName();
  restoredSecondItem.displayName = QFileInfo(imageC.fileName()).fileName();
  restoredSecondItem.mediaType = PlaylistMediaType::StillImage;
  restoredSecondItem.settings.outPointMs = 1000;
  restoredSnapshot.items = {restoredFirstItem, restoredSecondItem};
  CHECK(model.restoreSnapshot(restoredSnapshot));
  QApplication::processEvents();
  CHECK(tabs->count() == 3);
  // VidDeck: tabs show positions; playlists 5 and 7 read as 1 and 2.
  CHECK(tabs->tabText(0) == QStringLiteral("1"));
  CHECK(tabs->tabText(1) == QStringLiteral("2"));
  CHECK(tabs->tabText(2) == QStringLiteral("+"));
  CHECK(tabs->currentIndex() == 1);
  CHECK(nameEdit->text() == QStringLiteral("Imported B"));
  CHECK(list->count() == 1);
  CHECK(list->item(0)->text().contains(
      QFileInfo(imageC.fileName()).fileName()));
  CHECK(panel.selectedItemId() == 0);

  CHECK(imageC.remove());
  model.refreshMediaAvailability();
  QApplication::processEvents();
  constexpr int kItemMediaOfflineRole = Qt::UserRole + 17;
  CHECK(waitForAvailability(model, restoredSecondItem.id, true));
  CHECK(list->item(0)->data(kItemMediaOfflineRole).toBool());
  CHECK(list->item(0)->toolTip().isEmpty());
  QImage offlineImage(list->viewport()->size(), QImage::Format_RGB32);
  list->viewport()->render(&offlineImage);
  const QRect offlineItemRect = list->visualItemRect(list->item(0));
  const QRect offlineThumbnailRect(
      offlineItemRect.left() + 7,
      offlineItemRect.top() + (offlineItemRect.height() - 68) / 2,
      120, 68);
  CHECK(matchingPixelCount(offlineImage, offlineThumbnailRect,
                           [](const QColor &pixel) {
                             return pixel.red() > 150 &&
                                    pixel.red() > pixel.green() * 2 &&
                                    pixel.red() > pixel.blue() * 2;
                           }) > 5000);
  CHECK(matchingPixelCount(offlineImage, offlineThumbnailRect,
                           [](const QColor &pixel) {
                             return pixel.red() > 220 &&
                                    pixel.green() > 220 &&
                                    pixel.blue() > 220;
                           }) > 50);

  UserInfoCenter localizationCenter;
  localizationCenter.setDisplayDuration(0);
  UserInfoBar localizationBar(&localizationCenter);
  localizationCenter.showError(
      QStringLiteral("PLAYLIST"),
      vtrpon::LocalizedText("playlist.error.cue"));
  auto *localizedSeverity = localizationBar.findChild<QLabel *>(
      QStringLiteral("userInfoSeverityLabel"));
  auto *localizedSource = localizationBar.findChild<QLabel *>(
      QStringLiteral("userInfoSourceLabel"));
  auto *localizedMessage = localizationBar.findChild<QLabel *>(
      QStringLiteral("userInfoMessageLabel"));
  CHECK(localizedSeverity != nullptr);
  CHECK(localizedSource != nullptr);
  CHECK(localizedMessage != nullptr);
  CHECK(localizedMessage->text() == QStringLiteral("PREPARATION ERROR"));

  application.removeTranslator(&englishTranslator);
  QTranslator japaneseTranslator;
  CHECK(japaneseTranslator.load(
      QCoreApplication::applicationDirPath()
      + QStringLiteral("/vtrpon_ja.qm")));
  CHECK(application.installTranslator(&japaneseTranslator));
  localizationCenter.retranslate();
  QApplication::processEvents();

  CHECK(panel.findChild<QLabel *>(QStringLiteral("playlistTitle"))->text()
        == QStringLiteral("プレイリスト"));
  CHECK(panel.findChild<QPushButton *>(
            QStringLiteral("playlistAddButton"))->text()
        == QStringLiteral("ファイル追加"));
  CHECK(panel.findChild<QPushButton *>(
            QStringLiteral("playlistDeleteButton"))->text()
        == QStringLiteral("削除"));
  CHECK(bulkMenu->title() ==
        QStringLiteral("プレイリスト"));
  CHECK(bulkActions[0]->text() ==
        QStringLiteral("START をすべて PLAY に"));
  CHECK(bulkActions[1]->text() ==
        QStringLiteral("リストを一巡"));
  CHECK(bulkActions[2]->text() ==
        QStringLiteral("全部リピート"));
  CHECK(bulkActions[3]->text() ==
        QStringLiteral("ランダム再生"));
  CHECK(bulkActions[4]->text() ==
        QStringLiteral("プレイリストをクリア"));
  CHECK(bulkActions[5]->text() ==
        QStringLiteral("プレイリストを削除"));
  CHECK(bulkActions[6]->text() ==
        QStringLiteral("元に戻す"));
  CHECK(listViewButton->toolTip() == QStringLiteral("リスト表示"));
  CHECK(tileViewButton->toolTip() == QStringLiteral(
      "タイル表示\nクリック: オンエア\nCtrl+クリック: 選択・スタンバイのみ"));
  CHECK(panel.findChild<QLabel *>(
            QStringLiteral("playlistItemCount"))->text()
        .contains(QStringLiteral("クリップ")));
  CHECK(list->item(0)->text().contains(QStringLiteral("開始")));
  CHECK(localizedSeverity->text() == QStringLiteral("エラー"));
  CHECK(localizedSource->text() == QStringLiteral("プレイリスト"));
  CHECK(localizedMessage->text() == QStringLiteral("スタンバイエラー"));

  {
    ControllerSettingsDialog settingsDialog(nullptr, nullptr);
    auto *settingsNavigation = settingsDialog.findChild<QListWidget *>(
        QStringLiteral("settingsNavigationList"));
    auto *allowSameItemRetake = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("allowSameItemOnAirRetakeCheckBox"));
    auto *showPlaybackRateControls = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("showPlaybackRateControlsCheckBox"));
    auto *disableFtbButton = settingsDialog.findChild<QCheckBox *>(
        QStringLiteral("disableFtbButtonCheckBox"));
    auto *audioThumbnailCombo = settingsDialog.findChild<QComboBox *>(
        QStringLiteral("playlistAudioThumbnailComboBox"));
    CHECK(settingsNavigation != nullptr);
    CHECK(settingsNavigation->item(0)->text() ==
          QStringLiteral("プレイリスト設定"));
    CHECK(settingsNavigation->item(networkSettingsRow(1))->text() ==
          QStringLiteral("オンエア設定"));
    CHECK(settingsNavigation->item(networkSettingsRow(3))->text() ==
          QStringLiteral("ビデオアウトプット"));
    CHECK(settingsNavigation->item(networkSettingsRow(2))->text() ==
          QStringLiteral("オーディオアウトプット"));
    CHECK(settingsNavigation->item(networkSettingsRow(7))->text() ==
          QStringLiteral("Roland連携"));
    CHECK(settingsNavigation->item(networkSettingsRow(8))->text() == QStringLiteral("ショートカットキー"));
    CHECK(settingsNavigation->item(networkSettingsRow(9))->text() == QStringLiteral("外観"));
    CHECK(settingsNavigation->item(networkSettingsRow(12))->text() ==
          QStringLiteral("言語と時刻"));
    if (vtrpon::networkVideoAddonInstalled()) {
      const int ndiRow = int(settingsNavigationOrder().indexOf(QStringLiteral("network_video")));
      CHECK(settingsNavigation->item(ndiRow - 1)->text() == QStringLiteral("ビデオアウトプット"));
      CHECK(settingsNavigation->item(ndiRow)->text() == QStringLiteral("NDI"));
      CHECK(!settingsDialog.findChild<QCheckBox *>(QStringLiteral("networkVideoInputEnabled")));
      const auto directory = qEnvironmentVariable("VTRPON_NETWORK_VIDEO_UI_CAPTURE_DIR");
      if (!directory.isEmpty()) {
        settingsNavigation->setCurrentRow(ndiRow); settingsDialog.show(); QCoreApplication::processEvents();
        CHECK(settingsDialog.grab().save(QDir(directory).filePath(QStringLiteral("network-settings-ja.png"))));
      }
    }
    auto *timeZone = settingsDialog.findChild<QComboBox *>(QStringLiteral("timeZoneCombo"));
    auto *timeSize = settingsDialog.findChild<QSpinBox *>(QStringLiteral("currentTimeFontSize"));
    auto *timeRemaining = settingsDialog.findChild<QComboBox *>(QStringLiteral("timeRemainingDefaultCombo"));
    auto *timeSync = settingsDialog.findChild<QPushButton *>(QStringLiteral("timeSyncButton"));
    CHECK(timeZone && timeSize && timeRemaining && timeSync);
    timeZone->setCurrentIndex(timeZone->findData(QStringLiteral("Asia/Tokyo")));
    timeSize->setValue(24);
    timeRemaining->setCurrentIndex(1);
    settingsDialog.reloadSavedSettings();
    CHECK(timeZone->currentData().toString() == QStringLiteral("Asia/Tokyo"));
    CHECK(timeSize->value() == 24 && timeRemaining->currentIndex() == 1);
    auto *timeFont = settingsDialog.findChild<QFontComboBox *>(QStringLiteral("currentTimeFontCombo"));
    auto *resetSettings = settingsDialog.findChild<QPushButton *>(QStringLiteral("resetSettingsButton"));
    CHECK(timeFont && resetSettings);
    timeFont->setCurrentFont(QFont(QStringLiteral("Arial")));
    const auto fontRefresh = QObject::connect(&settingsDialog, &ControllerSettingsDialog::settingsReplaced,
        &settingsDialog, [&] { timeFont->setCurrentFont(QFont(QStringLiteral("Consolas"))); });
    resetSettings->click();
    QObject::disconnect(fontRefresh);
    CHECK(timeSize->value() == 12);
    CHECK(vtrpon::makeControllerSettings().value("time/fontSize", 12).toInt() == 12);
    CHECK(vtrpon::makeControllerSettings().value("time/fontFamily").toString().isEmpty());
    CHECK(timeFont->currentFont().family() == QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
    int syncRequests = 0;
    QObject::connect(&settingsDialog, &ControllerSettingsDialog::timeSynchronizationRequested,
                     &settingsDialog, [&] { ++syncRequests; });
    timeSync->click();
    CHECK(syncRequests == 1);
    settingsDialog.setTimeSynchronizationState(true);
    CHECK(!timeSync->isEnabled());
    settingsDialog.setTimeSynchronizationState(false);
    CHECK(timeSync->isEnabled());
    if (const auto screenshot = qgetenv("VTRPON_TEST_TIME_SCREENSHOT"); !screenshot.isEmpty()) {
      settingsNavigation->setCurrentRow(networkSettingsRow(12));
      settingsDialog.show();
      application.processEvents();
      CHECK(settingsDialog.grab().save(QString::fromLocal8Bit(screenshot)));
      settingsDialog.close();
    }
    if (const auto screenshot = qgetenv("VTRPON_TEST_SHORTCUT_SCREENSHOT"); !screenshot.isEmpty()) {
      settingsNavigation->setCurrentRow(networkSettingsRow(8));
      settingsDialog.show();
      application.processEvents();
      CHECK(settingsDialog.grab().save(QString::fromLocal8Bit(screenshot)));
      settingsDialog.close();
    }
    CHECK(allowSameItemRetake != nullptr);
    CHECK(allowSameItemRetake->text() == QStringLiteral(
        "オンエア中に、同じクリップのオンエアを許可する"));
    CHECK(showPlaybackRateControls != nullptr);
    CHECK(showPlaybackRateControls->text() ==
          QStringLiteral("速度変更ボタンを表示する"));
    CHECK(disableFtbButton != nullptr);
    CHECK(disableFtbButton->text() ==
          QStringLiteral("FTBボタンを無効化"));
    CHECK(audioThumbnailCombo != nullptr);
    CHECK(audioThumbnailCombo->itemText(audioThumbnailCombo->findData(false)) ==
          QStringLiteral("波形"));
    CHECK(audioThumbnailCombo->itemText(audioThumbnailCombo->findData(true)) ==
          QStringLiteral("アルバムアート（取得できない場合は波形）"));
    if (const auto screenshot = qgetenv("VTRPON_TEST_PLAYLIST_SETTINGS_SCREENSHOT");
        !screenshot.isEmpty()) {
      settingsNavigation->setCurrentRow(0);
      settingsDialog.show();
      application.processEvents();
      CHECK(settingsDialog.grab().save(QString::fromLocal8Bit(screenshot)));
      settingsDialog.close();
    }
    if (const auto capture = qEnvironmentVariable("VTRPON_TEST_ROLAND_CAPTURE_DIR"); !capture.isEmpty()) {
      CHECK(QDir().mkpath(capture));
      const auto pages = settingsNavigation->findItems(QStringLiteral("Roland連携"), Qt::MatchExactly);
      CHECK(pages.size() == 1);
      settingsNavigation->setCurrentItem(pages.front());
      auto *rolandEnabled = settingsDialog.findChild<QCheckBox *>(QStringLiteral("rolandV8HdEnabledCheckBox"));
      auto *rolandHost = settingsDialog.findChild<QLineEdit *>(QStringLiteral("rolandHostEdit"));
      auto *rolandModel = settingsDialog.findChild<QComboBox *>(QStringLiteral("rolandModelComboBox"));
      auto *rolandTransport = settingsDialog.findChild<QComboBox *>(QStringLiteral("rolandTransportComboBox"));
      CHECK(rolandEnabled && rolandHost && rolandModel);
      rolandEnabled->setChecked(false);
      rolandHost->setText(QStringLiteral("192.168.2.1"));
      QMetaObject::invokeMethod(rolandHost, "editingFinished", Qt::DirectConnection);
      for (const QString &skin : {QStringLiteral("viddeck-flat")}) {
        CHECK(vtrpon::applyControllerSkin(application, skin));
        settingsNavigation->setCurrentItem(pages.front());
        for (int model = 0; model < rolandModel->count(); ++model) {
          rolandModel->setCurrentIndex(model);
          settingsDialog.show();
          application.processEvents();
          CHECK(settingsDialog.grab().save(QDir(capture).filePath(
              skin + "-" + vtrpon::rolandSwitcherProfile(static_cast<vtrpon::RolandSwitcherModel>(rolandModel->itemData(model).toInt())).id + ".png")));
          const auto selectedModel = static_cast<vtrpon::RolandSwitcherModel>(rolandModel->currentData().toInt());
          if (vtrpon::rolandHasUsbMidiChoice(selectedModel)) {
            rolandTransport->setCurrentIndex(1); application.processEvents();
            CHECK(settingsDialog.grab().save(QDir(capture).filePath(
                skin + "-" + vtrpon::rolandSwitcherProfile(selectedModel).id + "-usb.png")));
            rolandTransport->setCurrentIndex(0);
          }
        }
      }
      settingsDialog.close();
    }
  }

  for (const auto checkModel : {vtrpon::RolandSwitcherModel::V80Hd, vtrpon::RolandSwitcherModel::Vr120Hd}) {
    QTemporaryDir checkDirectory;
    CHECK(checkDirectory.isValid());
    const auto previous = qgetenv("VTRPON_SWITCHER_SETTINGS_FILE");
    qputenv("VTRPON_SWITCHER_SETTINGS_FILE", checkDirectory.filePath("check.ini").toUtf8());
    CHECK(vtrpon::saveSwitcherControlSettings({}));
    vtrpon::SwitcherController controller(nullptr);
    auto settings = controller.settings(); settings.rolandV8HdEnabled = true;
    settings.rolandModel = checkModel;
    const QString modelId = QLatin1String(vtrpon::rolandSwitcherProfile(checkModel).id);
    const bool supportsFade = vtrpon::rolandSwitcherProfile(checkModel).fade;
    vtrpon::RolandModelSettings model; model.host = "127.0.0.1"; model.port = 1;
    model.password = supportsFade ? QStringLiteral("P@55") : QStringLiteral("CheckPwd");
    // Use each model's last physical input; FTB support does not set its input count.
    model.sourceNumber = checkModel == vtrpon::RolandSwitcherModel::V80Hd ? 8 : 12;
    vtrpon::setActiveRolandSettings(settings, model); controller.applySettings(settings);
    QWidget owner;
    vtrpon::showSwitcherCheckWindow(&controller, nullptr, &owner);
    auto *window = owner.findChild<QWidget *>("switcherCheckWindow");
    CHECK(window && !window->isModal());
    auto *start = window->findChild<QPushButton *>("switcherCheckStart");
    auto *stop = window->findChild<QPushButton *>("switcherCheckStop");
    auto *save = window->findChild<QPushButton *>("switcherCheckSave");
    CHECK(!window->findChild<QPushButton *>("switcherCheckEmail"));
    auto *folder = window->findChild<QPushButton *>("switcherCheckReportFolder");
    auto *result = window->findChild<QComboBox *>("switcherCheckResult1");
    auto *firmware = window->findChild<QLineEdit *>("switcherCheckFirmware");
    auto *fadeResult = window->findChild<QComboBox *>("switcherCheckResult3");
    CHECK(start && stop && save && folder && result && firmware && fadeResult);
    CHECK(!folder->isEnabled());
    CHECK(!fadeResult->isEnabled());
    CHECK(fadeResult->currentData() == (supportsFade ? QStringLiteral("not-tested") : QStringLiteral("unavailable")));
    start->click(); CHECK(controller.checkSession().active());
    CHECK(fadeResult->isEnabled() == supportsFade);
    firmware->setText("1.23"); result->setCurrentIndex(result->findData(QStringLiteral("failed")));
    stop->click();
    const auto report = controller.checkSession().report();
    CHECK(!controller.checkSession().active() && save->isEnabled());
    CHECK(report.value("model").toString() == modelId);
    CHECK(report.value("settings").toObject().value("sourceNumber").toInt() == model.sourceNumber);
    CHECK(report.value("firmwareReportedByUser").toString() == QStringLiteral("1.23"));
    CHECK(report.value("operatorResults").toObject().value("inputSend").toString() == QStringLiteral("failed"));
    if (const auto capture = qEnvironmentVariable("VTRPON_TEST_ROLAND_CAPTURE_DIR"); !capture.isEmpty()) {
      for (const QString &skin : {QStringLiteral("viddeck-flat")}) {
        CHECK(vtrpon::applyControllerSkin(application, skin)); application.processEvents();
        CHECK(window->grab().save(QDir(capture).filePath(skin + "-check-" + modelId + ".png")));
      }
    }
    start->click(); CHECK(controller.checkSession().active()); window->close();
    CHECK(!controller.checkSession().active());
    controller.requestShutdown();
    QElapsedTimer wait; wait.start();
    while (!controller.isShutdownComplete() && wait.elapsed() < 3000) { application.processEvents(); QThread::msleep(1); }
    CHECK(controller.isShutdownComplete());
    if (previous.isNull()) qunsetenv("VTRPON_SWITCHER_SETTINGS_FILE"); else qputenv("VTRPON_SWITCHER_SETTINGS_FILE", previous);

    QSettings source(checkDirectory.filePath("source.ini"), QSettings::IniFormat);
    QSettings restored(checkDirectory.filePath("restored.ini"), QSettings::IniFormat);
    const QJsonObject profiles{{modelId, vtrpon::rolandSettingsJson(model, true)}};
    CHECK(vtrpon::replaceControllerSettings(source, {{"switcher/roland/model", modelId}, {"switcher/roland/profiles", profiles}}));
    const auto exportPath = checkDirectory.filePath("export.json");
    CHECK(vtrpon::exportControllerSettings(source, exportPath));
    QFile exported(exportPath); CHECK(exported.open(QIODevice::ReadOnly));
    CHECK(!exported.readAll().contains(model.password.toUtf8())); exported.close();
    CHECK(vtrpon::importControllerSettings(restored, exportPath));
    const auto restoredModel = vtrpon::controllerSettingsSnapshot(restored).value("switcher/roland/profiles").toObject().value(modelId).toObject();
    CHECK(restoredModel.value("host").toString() == QStringLiteral("127.0.0.1") && !restoredModel.contains("password"));
  }

  return 0;
}
