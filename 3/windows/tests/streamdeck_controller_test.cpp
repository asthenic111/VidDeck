// VidDeck 1.15: Stream Deck controller with a fake device, key rendering and
// encoding, saved settings, the Settings page, and a smoke test of the real
// Windows HID backend (no device needed).

#include "controller_settings.h"
#include "controller_settings_io.h"
#include "streamdeck_controller.h"
#include "streamdeck_device.h"
#include "streamdeck_render.h"
#include "streamdeck_settings.h"
#include "streamdeck_settings_page.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QPainter>
#include <QScrollArea>
#include <QTranslator>
#include <QVBoxLayout>
#include "settings_style.h"

#include <cstdio>
#include <memory>

using namespace vtrpon;
using namespace vtrpon::streamDeck;

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "STREAMDECK controller check failed at line %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (false)

namespace {
// What a fake device saw; outlives the device so unplug can be checked.
struct DeviceLog {
  QHash<int, int> keyWrites;
  QHash<int, QByteArray> keys;
  int screenWrites = 0;
  QList<int> brightness;
  bool closed = false;
  bool resetOnClose = false;
  int totalKeyWrites() const {
    int total = 0;
    for (int count : keyWrites) total += count;
    return total;
  }
};

class FakeDevice final : public Device {
public:
  FakeDevice(const DeviceInfo &info, std::shared_ptr<DeviceLog> log, bool failOpen)
      : Device(info), log_(std::move(log)), failOpen_(failOpen) {}
  ~FakeDevice() override { close(false); }
  void open() override {
    QTimer::singleShot(0, this, [this] {
      if (failOpen_) emit openFailed(QStringLiteral("Access is denied. (Windows error 5)"));
      else emit opened();
    });
  }
  void setBrightness(int percent) override { log_->brightness.append(percent); }
  void setKeyImage(int key, const QByteArray &encoded) override {
    ++log_->keyWrites[key];
    log_->keys[key] = encoded;
  }
  void setScreenImage(const QByteArray &, const QRect &) override { ++log_->screenWrites; }
  void close(bool resetDisplay) override {
    if (log_->closed) return;
    log_->closed = true;
    log_->resetOnClose = resetDisplay;
  }
  void press(const QByteArray &report) { emit inputReport(report); }
  void unplug() { emit disconnected(QStringLiteral("device removed")); }

private:
  std::shared_ptr<DeviceLog> log_;
  bool failOpen_;
};

class FakeBackend final : public Backend {
public:
  void start() override { ++starts; }
  void stop() override { ++stops; }
  std::unique_ptr<Device> createDevice(const DeviceInfo &info) override {
    auto log = std::make_shared<DeviceLog>();
    logs[info.path].append(log);
    auto device = std::make_unique<FakeDevice>(info, log, failPaths.contains(info.path));
    devices[info.path] = device.get();
    return device;
  }
  void enumerate(const QList<DeviceInfo> &list, bool elgato = false) { emit devicesEnumerated(list, elgato); }
  int starts = 0, stops = 0;
  QHash<QString, QList<std::shared_ptr<DeviceLog>>> logs;
  QHash<QString, FakeDevice *> devices;
  QSet<QString> failPaths;
};

DeviceInfo info(ModelKind kind, const QString &path) {
  const auto &model = modelInfo(kind);
  return {path, kElgatoVendorId, 0, kind, QString::fromLatin1(model.name)};
}

void settle(int ms = 30) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QThread::msleep(1);
  }
}

template <typename F> bool waitFor(F predicate, int timeoutMs = 5000) {
  QElapsedTimer timer;
  timer.start();
  while (!predicate() && timer.elapsed() < timeoutMs) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QThread::msleep(2);
  }
  return predicate();
}

QByteArray inputReport(int length, std::initializer_list<std::pair<int, int>> values) {
  QByteArray result(length, '\0');
  result[0] = 0x01;
  for (const auto &[offset, value] : values) result[offset] = char(value);
  return result;
}

bool saveConfig(const QJsonObject &config) {
  auto settings = makeControllerSettings();
  auto values = controllerSettingsSnapshot(settings);
  values.insert(streamDeckSettings::settingsKey(), config);
  return replaceControllerSettings(settings, values);
}
} // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir directory;
  CHECK(directory.isValid());
  app.setProperty("vtrpon.settingsFile", directory.filePath(QStringLiteral("settings.ini")));

  // ---- Rendering and encoding -------------------------------------------
  {
    QImage source(80, 80, QImage::Format_RGB32);
    source.fill(Qt::black);
    source.setPixel(10, 2, qRgb(255, 0, 0));
    // Mini: PIL rotate(90) then FLIP_TOP_BOTTOM is a transpose.
    const QImage mini = toDeviceOrientation(source, 90, false, true);
    CHECK(mini.size() == QSize(80, 80) && qRed(mini.pixel(2, 10)) == 255 && qRed(mini.pixel(10, 2)) == 0);
    // V2 family: flipped both ways.
    const QImage v2 = toDeviceOrientation(source, 0, true, true);
    CHECK(qRed(v2.pixel(69, 77)) == 255);
    const QByteArray bmp = encodeBmp(source);
    CHECK(bmp.size() == 54 + 80 * 80 * 3 && bmp.startsWith("BM"));
    CHECK(bmp.at(18) == 80 && bmp.at(22) == 80 && bmp.at(28) == 24 && bmp.at(10) == 54);
    // Bottom-up BGR: pixel (10, 2) is in BMP row 77.
    const int offset = 54 + 77 * 240 + 10 * 3;
    CHECK(uchar(bmp.at(offset)) == 0 && uchar(bmp.at(offset + 2)) == 255);
    CHECK(encodeKeyImage(modelInfo(ModelKind::Mini), source).size() == bmp.size());
    // JPEG (qjpeg plug-in) for the V2 family.
    const QByteArray jpeg = encodeKeyImage(modelInfo(ModelKind::Mk2), source);
    CHECK(jpeg.size() > 100 && uchar(jpeg.at(0)) == 0xff && uchar(jpeg.at(1)) == 0xd8);
    CHECK(!encodeScreenImage(modelInfo(ModelKind::Plus), renderTouchStrip(
        {"ItemVolume", "MasterVolume", "EditVolume", "None"}, {}, {800, 100})).isEmpty());
    CHECK(!encodeScreenImage(modelInfo(ModelKind::Neo), renderInfoScreen({}, {248, 58})).isEmpty());

    DeckState idle;
    DeckState onAir;
    onAir.onAir = true; onAir.playing = true; onAir.remainingMs = 61'200;
    for (int pixels : {72, 80, 96, 120}) {
      const QImage take = renderKey("TakeOnAir", idle, {}, pixels);
      CHECK(take.size() == QSize(pixels, pixels));
      const QImage takeOnAir = renderKey("TakeOnAir", onAir, {}, pixels);
      CHECK(takeOnAir != take);
      // Red when ON AIR.
      const QRgb corner = takeOnAir.pixel(2, pixels / 2);
      CHECK(qRed(corner) > 150 && qGreen(corner) < 90);
      CHECK(renderKey("ToggleOnAirPlayback", onAir, {}, pixels) != renderKey("ToggleOnAirPlayback", idle, {}, pixels));
    }
    CHECK(formatRemaining(61'200) == QStringLiteral("01:02"));
    CHECK(formatRemaining(3'600'000) == QStringLiteral("1:00:00"));
    CHECK(formatRemaining(-1) == QStringLiteral("--:--"));
    CHECK(formatVolume(-60) == QStringLiteral("-6.0 dB") && formatVolume(-960) == QStringLiteral("-inf dB"));
    DeckState ftb; ftb.ftb = true;
    CHECK(renderKey("ToggleFtb", ftb, {}, 72) != renderKey("ToggleFtb", idle, {}, 72));
    DeckState muted; muted.itemMuted = true;
    CHECK(renderKey("ToggleItemMute", muted, {}, 72) != renderKey("ToggleItemMute", idle, {}, 72));
    DeckState selected; selected.selectedName = QStringLiteral("Opening.mp4");
    CHECK(renderKey("SelectNextItem", selected, {}, 72) != renderKey("SelectNextItem", idle, {}, 72));
    // Every assignable action renders without asserting.
    for (const auto &id : streamDeckSettings::keyActionIds()) CHECK(!renderKey(id, onAir, {0, 2}, 72).isNull());
  }

  // ---- Saved settings ----------------------------------------------------
  {
    namespace s = streamDeckSettings;
    CHECK(s::validationError(s::defaults()).isEmpty());
    for (const auto kind : allModels()) {
      const auto layout = s::defaultLayout(kind);
      if (!s::layoutError(kind, layout).isEmpty()) for (const auto &p : layout.value("pages").toArray()) for (const auto &id : p.toArray()) if (!s::keyActionIds().contains(id.toString())) std::fprintf(stderr, "unknown %s\n", qPrintable(id.toString()));
      CHECK(s::layoutError(kind, layout).isEmpty());
      CHECK(layout.value("pages").toArray().first().toArray().size() == modelInfo(kind).keyCount);
    }
    // The promised Mini layout.
    CHECK(s::defaultLayout(ModelKind::Mini).value("pages").toArray().first().toArray() ==
          QJsonArray({"TakeOnAir", "ToggleOnAirPlayback", "OffAir", "SelectNextItem", "ToggleFtb", "ToggleItemMute"}));
    CHECK(s::defaultLayout(ModelKind::Plus).value("dials").toArray() ==
          QJsonArray({"ItemVolume", "MasterVolume", "EditVolume", "None"}));
    // Every default action is a real action id.
    for (const auto kind : allModels())
      for (const auto &page : s::defaultLayout(kind).value("pages").toArray())
        for (const auto &id : page.toArray()) CHECK(s::keyActionIds().contains(id.toString()));
    auto bad = s::defaults(); bad.insert("brightness", 101);
    CHECK(!s::validationError(bad).isEmpty());
    bad = s::defaults(); bad.insert("extra", true);
    CHECK(!s::validationError(bad).isEmpty());
    bad = s::defaults(); bad.insert("layouts", QJsonObject{{"mini", QJsonObject{{"pages", s::pageList({QJsonArray{"TakeOnAir", "None"}})}}}});
    CHECK(!s::validationError(bad).isEmpty());
    bad = s::defaults(); bad.insert("layouts", QJsonObject{{"pedal", s::defaultLayout(ModelKind::Mini)}});
    CHECK(!s::validationError(bad).isEmpty());
    auto unknownAction = s::defaultLayout(ModelKind::Mini);
    unknownAction.insert("pages", s::pageList({QJsonArray{"TakeOnAir", "X", "None", "None", "None", "None"}}));
    bad = s::defaults(); bad.insert("layouts", QJsonObject{{"mini", unknownAction}});
    CHECK(!s::validationError(bad).isEmpty());
    auto dialsOnMini = s::defaultLayout(ModelKind::Mini);
    dialsOnMini.insert("dials", QJsonArray{"ItemVolume"});
    CHECK(!s::layoutError(ModelKind::Mini, dialsOnMini).isEmpty());

    // Round trip through the INI file and through export / import.
    auto custom = s::defaults();
    custom.insert("enabled", true);
    custom.insert("brightness", 40);
    custom.insert("layouts", QJsonObject{
        {"mini", QJsonObject{{"pages", QJsonArray{
            QJsonArray{"TakeOnAir", "PageNext", "OffAir", "SelectNextItem", "ToggleFtb", "ToggleItemMute"},
            QJsonArray{"ItemFadeIn", "PagePrevious", "None", "None", "MasterFadeOut", "ActivatePlaylist2"}}}}},
        {"plus", QJsonObject{{"pages", s::defaultLayout(ModelKind::Plus).value("pages")},
                             {"dials", QJsonArray{"MasterVolume", "None", "EditVolume", "ItemVolume"}}}}});
    CHECK(s::validationError(custom).isEmpty());
    CHECK(saveConfig(custom));
    {
      auto settings = makeControllerSettings();
      CHECK(s::load(settings) == custom);
      const QString exported = directory.filePath(QStringLiteral("export.json"));
      CHECK(exportControllerSettings(settings, exported));
      QSettings other(directory.filePath(QStringLiteral("other.ini")), QSettings::IniFormat);
      CHECK(importControllerSettings(other, exported));
      CHECK(s::load(other) == custom);
    }
    // An invalid stored value falls back to defaults without blocking saves.
    {
      auto settings = makeControllerSettings();
      settings.setValue(s::settingsKey(), QVariantMap{{"enabled", true}, {"brightness", 500}});
      settings.sync();
      CHECK(s::load(settings) == s::defaults());
      CHECK(saveConfig(s::defaults()));
    }
  }

  // ---- Controller with fake devices -------------------------------------
  {
    auto config = streamDeckSettings::defaults();
    config.insert("enabled", true);
    CHECK(saveConfig(config));
    auto backendOwner = std::make_unique<FakeBackend>();
    FakeBackend *backend = backendOwner.get();
    DeckState state;
    state.selectedName = QStringLiteral("Clip A.mp4");
    QStringList triggered;
    QList<QPair<QString, int>> turns;
    QStringList resets;
    StreamDeckController controller(std::move(backendOwner), StreamDeckController::Hooks{
        [&] { return state; },
        [&](const QString &id) { triggered.append(id); },
        [&](const QString &dial, int steps) { turns.append({dial, steps}); },
        [&](const QString &dial) { resets.append(dial); }});
    controller.reload();
    CHECK(backend->starts == 1);
    CHECK(controller.status().enabled && controller.status().connected.isEmpty());

    // Mini plugged in: all six keys drawn once, brightness applied.
    const QString miniPath = QStringLiteral("\\\\?\\hid#vid_0fd9&pid_0063#mini");
    backend->enumerate({info(ModelKind::Mini, miniPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 1; }));
    auto miniLog = backend->logs.value(miniPath).last();
    CHECK(miniLog->keyWrites.size() == 6 && miniLog->totalKeyWrites() == 6);
    CHECK(miniLog->brightness == QList<int>({streamDeckSettings::kDefaultBrightness}));
    CHECK(miniLog->keys.value(0).startsWith("BM"));
    CHECK(controller.connectedModel() == ModelKind::Mini);

    // TAKE (key 1, top left) triggers TakeOnAir; release does nothing.
    backend->devices.value(miniPath)->press(inputReport(17, {{1, 1}}));
    backend->devices.value(miniPath)->press(inputReport(17, {}));
    CHECK(triggered == QStringList({"TakeOnAir"}));
    backend->devices.value(miniPath)->press(inputReport(17, {{6, 1}}));
    backend->devices.value(miniPath)->press(inputReport(17, {}));
    CHECK(triggered == QStringList({"TakeOnAir", "ToggleItemMute"}));

    // No change: nothing is re-sent, even across ticks.
    const int before = miniLog->totalKeyWrites();
    controller.refresh();
    settle(StreamDeckController::kRefreshIntervalMs * 3);
    CHECK(miniLog->totalKeyWrites() == before);
    // ON AIR: TAKE, PLAY/PAUSE and OFF AIR change; NEXT, FTB and MUTE do not.
    state.onAir = true; state.playing = true; state.remainingMs = 30'000;
    controller.refresh();
    CHECK(miniLog->keyWrites.value(0) == 2 && miniLog->keyWrites.value(1) == 2 && miniLog->keyWrites.value(2) == 2);
    CHECK(miniLog->keyWrites.value(3) == 1 && miniLog->keyWrites.value(4) == 1 && miniLog->keyWrites.value(5) == 1);
    // The remaining time ticks only the TAKE key.
    state.remainingMs = 28'500;
    settle(StreamDeckController::kRefreshIntervalMs * 3);
    CHECK(miniLog->keyWrites.value(0) == 3 && miniLog->keyWrites.value(1) == 2);
    state.ftb = true; state.itemMuted = true;
    controller.refresh();
    CHECK(miniLog->keyWrites.value(4) == 2 && miniLog->keyWrites.value(5) == 2);

    // Neo: touch keys switch pages; the info screen is drawn.
    const QString neoPath = QStringLiteral("\\\\?\\hid#vid_0fd9&pid_009a#neo");
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 2; }));
    auto neoLog = backend->logs.value(neoPath).last();
    CHECK(neoLog->totalKeyWrites() == 8 && neoLog->screenWrites == 1);
    CHECK(controller.currentPage(neoPath) == 0);
    backend->devices.value(neoPath)->press(inputReport(512, {{4 + 9, 1}}));   // right touch key
    backend->devices.value(neoPath)->press(inputReport(512, {}));
    CHECK(controller.currentPage(neoPath) == 1);
    CHECK(neoLog->totalKeyWrites() == 16);   // page 2 differs on every key
    CHECK(triggered.size() == 2);            // page keys trigger no action
    backend->devices.value(neoPath)->press(inputReport(512, {{4 + 0, 1}}));   // CLIP F/I on page 2
    backend->devices.value(neoPath)->press(inputReport(512, {}));
    CHECK(triggered.last() == QStringLiteral("ItemFadeIn"));
    backend->devices.value(neoPath)->press(inputReport(512, {{4 + 8, 1}}));   // left touch key
    backend->devices.value(neoPath)->press(inputReport(512, {}));
    CHECK(controller.currentPage(neoPath) == 0);
    backend->devices.value(neoPath)->press(inputReport(512, {{4 + 8, 1}}));   // wraps to the last page
    backend->devices.value(neoPath)->press(inputReport(512, {}));
    CHECK(controller.currentPage(neoPath) == 1);

    // Plus: dials and the touch strip.
    const QString plusPath = QStringLiteral("\\\\?\\hid#vid_0fd9&pid_0084#plus");
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath),
                        info(ModelKind::Plus, plusPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 3; }));
    auto *plus = backend->devices.value(plusPath);
    plus->press(inputReport(512, {{1, 0x03}, {4, 0x01}, {5, 0x02}, {7, 0xff}}));
    CHECK(turns == QList<QPair<QString, int>>({{"ItemVolume", 2}, {"EditVolume", -1}}));
    // The default fourth dial is empty since 1.28.0; press the EDIT dial (third).
    plus->press(inputReport(512, {{1, 0x03}, {4, 0x00}, {7, 0x01}}));
    plus->press(inputReport(512, {{1, 0x03}, {4, 0x00}}));
    CHECK(resets == QStringList({"EditVolume"}));
    plus->press(inputReport(512, {{1, 0x00}, {4 + 3, 1}}));
    CHECK(triggered.last() == QStringLiteral("ToggleFtb"));
    plus->press(inputReport(512, {{1, 0x00}}));
    // Swipe left on the strip: next page.
    plus->press(inputReport(512, {{1, 0x02}, {4, 3}, {6, 0x90}, {7, 0x01}, {8, 50}, {10, 0x64}, {12, 50}}));
    CHECK(controller.currentPage(plusPath) == 1);
    const int strip = backend->logs.value(plusPath).last()->screenWrites;
    CHECK(strip >= 1);
    state.itemVolume = -120;
    controller.refresh();
    CHECK(backend->logs.value(plusPath).last()->screenWrites == strip + 1);

    // Unplug (enumeration no longer lists it) and replug: a fresh device
    // gets every key again.
    backend->enumerate({info(ModelKind::Neo, neoPath), info(ModelKind::Plus, plusPath)});
    CHECK(miniLog->closed && !miniLog->resetOnClose);
    CHECK(controller.status().connected.size() == 2);
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath),
                        info(ModelKind::Plus, plusPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 3; }));
    CHECK(backend->logs.value(miniPath).size() == 2);
    auto replugged = backend->logs.value(miniPath).last();
    CHECK(replugged->totalKeyWrites() == 6 && !replugged->closed);
    // A read error (device pulled out) removes it until the next enumeration.
    backend->devices.value(neoPath)->unplug();
    CHECK(waitFor([&] { return controller.status().connected.size() == 2; }));
    CHECK(neoLog->closed);
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath),
                        info(ModelKind::Plus, plusPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 3; }));

    // A device that cannot be opened is reported and retried.
    const QString lockedPath = QStringLiteral("\\\\?\\hid#vid_0fd9&pid_0080#locked");
    backend->failPaths.insert(lockedPath);
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath),
                        info(ModelKind::Plus, plusPath), info(ModelKind::Mk2, lockedPath)}, true);
    CHECK(waitFor([&] { return controller.status().failures.size() == 1; }));
    CHECK(controller.status().elgatoSoftwareRunning);
    CHECK(controller.status().failures.first().contains(QStringLiteral("Access is denied")));
    settle();
    backend->enumerate({info(ModelKind::Mini, miniPath), info(ModelKind::Neo, neoPath),
                        info(ModelKind::Plus, plusPath), info(ModelKind::Mk2, lockedPath)}, true);
    settle();
    CHECK(backend->logs.value(lockedPath).size() == 2);
    CHECK(controller.status().connected.size() == 3);

    // Layout change from Settings: the key is redrawn with its new action.
    auto edited = config;
    auto miniLayout = streamDeckSettings::defaultLayout(ModelKind::Mini);
    miniLayout.insert("pages", streamDeckSettings::pageList({QJsonArray{"OffAir", "ToggleOnAirPlayback", "OffAir",
                                                     "SelectNextItem", "ToggleFtb", "ToggleItemMute"}}));
    edited.insert("layouts", QJsonObject{{"mini", miniLayout}});
    edited.insert("brightness", 30);
    CHECK(saveConfig(edited));
    const int miniWrites = replugged->keyWrites.value(0);
    controller.reload();
    CHECK(replugged->keyWrites.value(0) == miniWrites + 1);
    CHECK(replugged->brightness.last() == 30);
    backend->devices.value(miniPath)->press(inputReport(17, {{1, 1}}));
    CHECK(triggered.last() == QStringLiteral("OffAir"));
    backend->devices.value(miniPath)->press(inputReport(17, {}));

    // Disabling closes and blanks every deck and stops enumeration.
    auto disabled = edited;
    disabled.insert("enabled", false);
    CHECK(saveConfig(disabled));
    controller.reload();
    CHECK(replugged->closed && replugged->resetOnClose);
    CHECK(backend->stops == 1 && controller.status().connected.isEmpty());
    backend->enumerate({info(ModelKind::Mini, miniPath)});
    settle();
    CHECK(backend->logs.value(miniPath).size() == 2);   // ignored while disabled

    // Exit with a device present.
    CHECK(saveConfig(edited));
    controller.reload();
    backend->enumerate({info(ModelKind::Mini, miniPath)});
    CHECK(waitFor([&] { return controller.status().connected.size() == 1; }));
    auto last = backend->logs.value(miniPath).last();
    controller.stop();
    CHECK(last->closed && last->resetOnClose);
    controller.stop();
    backend->enumerate({info(ModelKind::Mini, miniPath)});
    settle();
    CHECK(backend->logs.value(miniPath).last() == last);
  }

  // ---- Settings page (virtual Stream Deck) -------------------------------
  {
    CHECK(saveConfig(streamDeckSettings::defaults()));
    QWidget window;
    window.setAttribute(Qt::WA_DontShowOnScreen);
    StreamDeckSettingsPage page(&window);
    window.resize(1000, 900);
    window.show();
    app.processEvents();
    auto *model = page.findChild<QComboBox *>(QStringLiteral("streamDeckModel"));
    auto *action = page.findChild<QComboBox *>(QStringLiteral("streamDeckKeyAction"));
    auto *save = page.findChild<QPushButton *>(QStringLiteral("streamDeckSaveButton"));
    auto *enabled = page.findChild<QCheckBox *>(QStringLiteral("streamDeckEnabled"));
    auto *brightness = page.findChild<QSpinBox *>(QStringLiteral("streamDeckBrightness"));
    auto *addPage = page.findChild<QPushButton *>(QStringLiteral("streamDeckAddPage"));
    auto *pages = page.findChild<QComboBox *>(QStringLiteral("streamDeckPage"));
    CHECK(model && action && save && enabled && brightness && addPage && pages);
    CHECK(page.currentModel() == ModelKind::Mini);
    CHECK(page.findChildren<QToolButton *>().size() == 6);
    auto *fifth = page.findChild<QToolButton *>(QStringLiteral("streamDeckKey5"));
    CHECK(fifth && !fifth->icon().isNull());
    fifth->click();
    CHECK(action->currentData().toString() == QStringLiteral("ToggleFtb"));
    action->setCurrentIndex(action->findData(QStringLiteral("OffAir")));
    enabled->setChecked(true);
    brightness->setValue(55);
    addPage->click();
    CHECK(pages->count() == 2 && pages->currentIndex() == 1);
    page.findChild<QToolButton *>(QStringLiteral("streamDeckKey1"))->click();
    action->setCurrentIndex(action->findData(QStringLiteral("PagePrevious")));
    save->click();
    {
      auto settings = makeControllerSettings();
      const auto saved = streamDeckSettings::load(settings);
      CHECK(saved.value("enabled").toBool() && saved.value("brightness").toInt() == 55);
      const auto savedPages = saved.value("layouts").toObject().value("mini").toObject().value("pages").toArray();
      CHECK(savedPages.size() == 2);
      CHECK(savedPages.at(0).toArray().at(4).toString() == QStringLiteral("OffAir"));
      CHECK(savedPages.at(1).toArray().at(0).toString() == QStringLiteral("PagePrevious"));
    }
    // XL shows 32 keys; Plus shows the dials and the touch strip.
    model->setCurrentIndex(model->findData(QStringLiteral("xl")));
    app.processEvents();
    CHECK(page.findChildren<QToolButton *>().size() == 32);
    model->setCurrentIndex(model->findData(QStringLiteral("plus")));
    app.processEvents();
    CHECK(page.findChildren<QToolButton *>().size() == 8);
    auto *dial4 = page.findChild<QComboBox *>(QStringLiteral("streamDeckDial4"));
    auto *strip = page.findChild<QLabel *>(QStringLiteral("streamDeckScreenPreview"));
    CHECK(dial4 && dial4->isVisible() && strip && strip->isVisible() && !strip->pixmap().isNull());
    // VidDeck 1.28.0: the fourth default dial (BGM) is now empty.
    CHECK(dial4->currentData().toString() == QStringLiteral("None"));
    dial4->setCurrentIndex(dial4->findData(QStringLiteral("MasterVolume")));
    save->click();
    {
      auto settings = makeControllerSettings();
      const auto saved = streamDeckSettings::load(settings);
      CHECK(saved.value("layouts").toObject().value("plus").toObject().value("dials").toArray().at(3) ==
            QJsonValue(QStringLiteral("MasterVolume")));
      CHECK(saved.value("layouts").toObject().contains("mini"));
    }
    // Reset to defaults drops the saved Plus layout.
    page.findChild<QPushButton *>(QStringLiteral("streamDeckResetLayout"))->click();
    CHECK(dial4->currentData().toString() == QStringLiteral("None"));
    save->click();
    {
      auto settings = makeControllerSettings();
      CHECK(!streamDeckSettings::load(settings).value("layouts").toObject().contains("plus"));
    }
    auto *status = page.findChild<QLabel *>(QStringLiteral("streamDeckStatus"));
    CHECK(status && !status->text().isEmpty());
  }

  // Optional review images: <dir> [<ja.qm>]. The page inside a dialog with
  // the real Settings style sheet, and every default layout rendered idle
  // and ON AIR.
  if (app.arguments().size() > 1) {
    const QDir out(app.arguments().at(1));
    QTranslator translator;
    if (app.arguments().size() > 2 && translator.load(app.arguments().at(2)))
      app.installTranslator(&translator);
    QDialog dialog;
    dialog.setObjectName(QStringLiteral("controllerSettingsDialog"));
    dialog.setStyleSheet(settingsStyleSheet());
    auto *layout = new QVBoxLayout(&dialog);
    auto *scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    auto *page = new StreamDeckSettingsPage;
    scroll->setWidget(page);
    layout->addWidget(scroll);
    dialog.resize(900, 1000);
    dialog.show();
    app.processEvents();
    for (const char *id : {"mini", "neo", "plus"}) {
      auto *model = page->findChild<QComboBox *>(QStringLiteral("streamDeckModel"));
      model->setCurrentIndex(model->findData(QString::fromLatin1(id)));
      for (int pass = 0; pass < 3; ++pass) app.processEvents();
      dialog.grab().save(out.filePath(QStringLiteral("streamdeck-settings-%1.png").arg(QString::fromLatin1(id))));
    }
    DeckState onAir;
    onAir.onAir = true; onAir.playing = true; onAir.remainingMs = 83'000; onAir.itemMuted = true;
    onAir.onAirName = QStringLiteral("Interview_Part2.mp4");
    onAir.selectedName = QStringLiteral("Weather_Forecast_Long_Name.mov");
    onAir.standbyReady = true;
    DeckState idle;
    idle.selectedName = QStringLiteral("Opening.mp4");
    for (const auto kind : allModels()) {
      const auto &model = modelInfo(kind);
      const auto pages = streamDeckSettings::defaultLayout(kind).value("pages").toArray();
      const int gap = 6;
      QImage sheet((model.keyPixels + gap) * model.columns, (model.keyPixels + gap) * model.rows * 2 * int(pages.size()),
                   QImage::Format_RGB32);
      sheet.fill(Qt::darkGray);
      QPainter painter(&sheet);
      int y = 0;
      for (const auto &state : {idle, onAir}) {
        for (int p = 0; p < pages.size(); ++p) {
          const auto ids = pages.at(p).toArray();
          for (int key = 0; key < model.keyCount; ++key)
            painter.drawImage((key % model.columns) * (model.keyPixels + gap),
                              y + (key / model.columns) * (model.keyPixels + gap),
                              renderKey(ids.at(key).toString(), state, {p, int(pages.size())}, model.keyPixels));
          y += model.rows * (model.keyPixels + gap);
        }
      }
      painter.end();
      sheet.save(out.filePath(QStringLiteral("streamdeck-keys-%1.png").arg(QString::fromLatin1(model.id))));
    }
    renderTouchStrip({"ItemVolume", "MasterVolume", "EditVolume", "None"}, onAir, {800, 100})
        .save(out.filePath(QStringLiteral("streamdeck-strip.png")));
    renderInfoScreen(onAir, {248, 58}).save(out.filePath(QStringLiteral("streamdeck-neo-screen.png")));
  }

  // ---- Real Windows HID backend: no device, bogus device -----------------
  {
    (void)elgatoSoftwareRunning();
    auto backend = createHidBackend();
    int enumerations = 0;
    QObject::connect(backend.get(), &Backend::devicesEnumerated, [&](const QList<DeviceInfo> &devices, bool) {
      ++enumerations;
      std::printf("STREAMDECK enumeration found %d device(s)\n", int(devices.size()));
    });
    backend->start();
    CHECK(waitFor([&] { return enumerations >= 1; }, 15000));
    backend->stop();
    backend->start();   // restartable
    backend->stop();
    auto device = backend->createDevice(info(ModelKind::Mini, QStringLiteral("\\\\?\\hid#vid_0fd9&pid_0063#does-not-exist")));
    QString failure;
    QObject::connect(device.get(), &Device::openFailed, [&](const QString &detail) { failure = detail; });
    device->open();
    CHECK(waitFor([&] { return !failure.isEmpty(); }));
    device->setKeyImage(0, QByteArray(10, 'x'));   // ignored, never blocks
    device->close(true);
    device.reset();
    // Destroyed while still opening.
    auto pending = backend->createDevice(info(ModelKind::Neo, QStringLiteral("\\\\?\\hid#vid_0fd9&pid_009a#gone")));
    pending->open();
    pending.reset();
  }
  std::puts("STREAMDECK controller test passed");
  return 0;
}
