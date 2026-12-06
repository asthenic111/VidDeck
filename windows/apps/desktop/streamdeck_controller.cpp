#include "streamdeck_controller.h"

#include "controller_settings.h"
#include "streamdeck_settings.h"

#include <QDebug>
#include <QJsonArray>
#include <QSet>

namespace vtrpon {
using namespace streamDeck;

namespace {
// A horizontal swipe on the Plus touch strip switches pages.
constexpr int kSwipeDistance = 60;
} // namespace

StreamDeckController::StreamDeckController(std::unique_ptr<Backend> backend, Hooks hooks,
                                           QObject *parent)
    : QObject(parent), backend_(std::move(backend)), hooks_(std::move(hooks)) {
  config_ = streamDeckSettings::defaults();
  refreshTimer_.setInterval(kRefreshIntervalMs);
  connect(&refreshTimer_, &QTimer::timeout, this, &StreamDeckController::refresh);
  if (backend_)
    connect(backend_.get(), &Backend::devicesEnumerated, this, &StreamDeckController::devicesEnumerated);
}

StreamDeckController::~StreamDeckController() { stop(); }

void StreamDeckController::reload() {
  if (stopped_) return;
  auto settings = makeControllerSettings();
  config_ = streamDeckSettings::load(settings);
  enabled_ = config_.value("enabled").toBool();
  brightness_ = config_.value("brightness").toInt(streamDeckSettings::kDefaultBrightness);
  qInfo().noquote() << QStringLiteral("STREAMDECK settings enabled=%1 brightness=%2")
                           .arg(enabled_).arg(brightness_);
  if (!enabled_) {
    if (backend_ && backendRunning_) backend_->stop();
    backendRunning_ = false;
    closeAll(true);
    failures_.clear();
    elgatoRunning_ = false;
    updateTimer();
    emit statusChanged();
    return;
  }
  for (auto &[path, slot] : slots_) {
    slot->layout = streamDeckSettings::layoutFor(config_, slot->device->info().kind);
    slot->page = std::clamp(slot->page, 0, int(slot->layout.value("pages").toArray().size()) - 1);
    if (slot->ready) slot->device->setBrightness(brightness_);
  }
  if (backend_ && !backendRunning_) {
    backend_->start();
    backendRunning_ = true;
  }
  refresh();
  emit statusChanged();
}

void StreamDeckController::stop() {
  if (stopped_) return;
  stopped_ = true;
  refreshTimer_.stop();
  if (backend_ && backendRunning_) backend_->stop();
  backendRunning_ = false;
  closeAll(true);
  qInfo() << "STREAMDECK stopped";
}

StreamDeckController::Status StreamDeckController::status() const {
  Status result;
  result.enabled = enabled_;
  result.elgatoSoftwareRunning = elgatoRunning_;
  for (const auto &[path, slot] : slots_)
    if (slot->ready) result.connected.append(slot->device->info());
  for (auto it = failures_.begin(); it != failures_.end(); ++it) result.failures.append(it.value());
  return result;
}

DeckState StreamDeckController::currentState() const {
  return hooks_.state ? hooks_.state() : DeckState{};
}

std::optional<ModelKind> StreamDeckController::connectedModel() const {
  for (const auto &[path, slot] : slots_)
    if (slot->ready) return slot->device->info().kind;
  return std::nullopt;
}

int StreamDeckController::currentPage(const QString &path) const {
  const auto it = slots_.find(path);
  return it == slots_.end() ? -1 : it->second->page;
}

void StreamDeckController::devicesEnumerated(const QList<DeviceInfo> &devices, bool elgatoRunning) {
  if (stopped_ || !enabled_) return;
  bool changed = false;
  if (elgatoRunning != elgatoRunning_) {
    elgatoRunning_ = elgatoRunning;
    changed = true;
    if (elgatoRunning)
      qWarning() << "STREAMDECK the Elgato Stream Deck software (StreamDeck.exe) is running;"
                    " quit it so that only VidDeck controls the device";
    else
      qInfo() << "STREAMDECK the Elgato Stream Deck software is no longer running";
  }
  QSet<QString> present;
  for (const auto &info : devices) {
    present.insert(info.path);
    if (!slots_.count(info.path)) {
      addDevice(info);
      changed = true;
    }
  }
  QStringList gone;
  for (const auto &[path, slot] : slots_)
    if (!present.contains(path)) gone.append(path);
  for (const auto &path : gone) {
    qInfo().noquote() << "STREAMDECK device removed:" << slots_.at(path)->device->info().productName;
    removeDevice(path, false);
    changed = true;
  }
  for (auto it = failures_.begin(); it != failures_.end();) {
    if (!present.contains(it.key())) { it = failures_.erase(it); changed = true; }
    else ++it;
  }
  if (changed) emit statusChanged();
}

void StreamDeckController::addDevice(const DeviceInfo &info) {
  if (!backend_) return;
  auto device = backend_->createDevice(info);
  if (!device) return;
  auto slot = std::make_unique<Slot>(std::move(device));
  slot->layout = streamDeckSettings::layoutFor(config_, info.kind);
  Device *raw = slot->device.get();
  const QString path = info.path;
  connect(raw, &Device::opened, this, [this, path] {
    const auto it = slots_.find(path);
    if (it == slots_.end()) return;
    Slot &opened = *it->second;
    opened.ready = true;
    opened.sentKeys.clear();
    opened.sentScreen = {};
    opened.parser.reset();
    failures_.remove(path);
    qInfo().noquote() << QStringLiteral("STREAMDECK connected %1 (PID 0x%2)")
                             .arg(opened.device->info().productName)
                             .arg(opened.device->info().productId, 4, 16, QLatin1Char('0'));
    opened.device->setBrightness(brightness_);
    render(opened, currentState());
    updateTimer();
    emit statusChanged();
  });
  connect(raw, &Device::openFailed, this, [this, path](const QString &detail) {
    const auto it = slots_.find(path);
    if (it == slots_.end()) return;
    const QString text = QStringLiteral("%1: %2").arg(it->second->device->info().productName, detail);
    if (failures_.value(path) != text)
      qWarning().noquote() << "STREAMDECK open failed" << text;
    failures_.insert(path, text);
    // Retried at the next enumeration.
    scheduleRemoval(path);
    emit statusChanged();
  });
  connect(raw, &Device::inputReport, this, [this, path](const QByteArray &report) {
    const auto it = slots_.find(path);
    if (it != slots_.end() && it->second->ready) handleReport(*it->second, report);
  });
  connect(raw, &Device::disconnected, this, [this, path](const QString &detail) {
    const auto it = slots_.find(path);
    if (it == slots_.end()) return;
    qWarning().noquote() << "STREAMDECK disconnected" << it->second->device->info().productName << detail;
    scheduleRemoval(path);
  });
  qInfo().noquote() << "STREAMDECK opening" << info.productName;
  slots_.emplace(path, std::move(slot));
  raw->open();
}

void StreamDeckController::scheduleRemoval(const QString &path) {
  // Never destroy a device inside its own signal.
  QMetaObject::invokeMethod(this, [this, path] {
    if (!slots_.count(path)) return;
    removeDevice(path, false);
    emit statusChanged();
  }, Qt::QueuedConnection);
}

void StreamDeckController::removeDevice(const QString &path, bool resetDisplay) {
  const auto it = slots_.find(path);
  if (it == slots_.end()) return;
  auto slot = std::move(it->second);
  slots_.erase(it);
  slot->device->disconnect(this);
  slot->device->close(resetDisplay);
  updateTimer();
}

void StreamDeckController::closeAll(bool resetDisplay) {
  QStringList paths;
  for (const auto &[path, slot] : slots_) paths.append(path);
  for (const auto &path : paths) removeDevice(path, resetDisplay);
}

void StreamDeckController::updateTimer() {
  bool anyReady = false;
  for (const auto &[path, slot] : slots_) anyReady = anyReady || slot->ready;
  if (anyReady && !stopped_) {
    if (!refreshTimer_.isActive()) refreshTimer_.start();
  } else {
    refreshTimer_.stop();
  }
}

QStringList StreamDeckController::pageIds(const Slot &slot) const {
  QStringList ids;
  const auto pages = slot.layout.value("pages").toArray();
  if (pages.isEmpty()) return ids;
  const auto page = pages.at(std::clamp(slot.page, 0, int(pages.size()) - 1)).toArray();
  for (const auto &id : page) ids.append(id.toString());
  return ids;
}

QStringList StreamDeckController::dialIds(const Slot &slot) const {
  QStringList ids;
  for (const auto &id : slot.layout.value("dials").toArray()) ids.append(id.toString());
  return ids;
}

void StreamDeckController::refresh() {
  if (stopped_ || slots_.empty()) return;
  bool anyReady = false;
  for (const auto &[path, slot] : slots_) anyReady = anyReady || slot->ready;
  if (!anyReady) return;
  const DeckState state = currentState();
  for (auto &[path, slot] : slots_)
    if (slot->ready) render(*slot, state);
}

void StreamDeckController::render(Slot &slot, const DeckState &state) {
  const ModelInfo &model = slot.device->model();
  const QStringList ids = pageIds(slot);
  const PageInfo page{slot.page, int(slot.layout.value("pages").toArray().size())};
  for (int key = 0; key < model.keyCount; ++key) {
    const QImage image = renderKey(ids.value(key, streamDeckSettings::noneId()), state, page,
                                   model.keyPixels);
    // Only changed content is encoded and written.
    const auto sent = slot.sentKeys.constFind(key);
    if (sent != slot.sentKeys.constEnd() && *sent == image) continue;
    const QByteArray encoded = encodeKeyImage(model, image);
    if (encoded.isEmpty()) continue;
    slot.device->setKeyImage(key, encoded);
    slot.sentKeys.insert(key, image);
  }
  if (model.screenSize.isEmpty()) return;
  const QImage screen = model.kind == ModelKind::Plus
      ? renderTouchStrip(dialIds(slot), state, model.screenSize)
      : renderInfoScreen(state, model.screenSize);
  if (screen == slot.sentScreen) return;
  const QByteArray encoded = encodeScreenImage(model, screen);
  if (encoded.isEmpty()) return;
  slot.device->setScreenImage(encoded, QRect(QPoint(0, 0), model.screenSize));
  slot.sentScreen = screen;
}

void StreamDeckController::handleReport(Slot &slot, const QByteArray &report) {
  const ModelInfo &model = slot.device->model();
  const QString path = slot.device->info().path;
  const QStringList dials = dialIds(slot);
  for (const auto &event : slot.parser.parse(report)) {
    // The handler below may remove devices (e.g. Exit); re-check the slot.
    const auto it = slots_.find(path);
    if (it == slots_.end() || it->second.get() != &slot) return;
    using Type = InputEvent::Type;
    switch (event.type) {
    case Type::KeyDown:
      if (event.index < model.keyCount) {
        pressKey(slot, event.index);
      } else {
        // Neo touch keys: left = previous page, right = next page.
        qInfo().noquote() << "STREAMDECK touch key" << event.index - model.keyCount;
        changePage(slot, event.index == model.keyCount ? -1 : 1);
      }
      break;
    case Type::DialTurn: {
      const QString id = dials.value(event.index, streamDeckSettings::noneId());
      if (id != streamDeckSettings::noneId() && hooks_.turnDial) hooks_.turnDial(id, event.delta);
      break;
    }
    case Type::DialDown: {
      const QString id = dials.value(event.index, streamDeckSettings::noneId());
      qInfo().noquote() << "STREAMDECK dial" << event.index << "push" << id;
      if (id != streamDeckSettings::noneId() && hooks_.resetDial) hooks_.resetDial(id);
      break;
    }
    case Type::TouchDrag:
      if (event.xOut - event.x >= kSwipeDistance) changePage(slot, -1);
      else if (event.x - event.xOut >= kSwipeDistance) changePage(slot, 1);
      break;
    case Type::TouchShort:
    case Type::TouchLong:
      qInfo().noquote() << "STREAMDECK" << describe(event);
      break;
    case Type::KeyUp:
    case Type::DialUp:
      break;
    }
  }
  refresh();
}

void StreamDeckController::pressKey(Slot &slot, int key) {
  const QString id = pageIds(slot).value(key, streamDeckSettings::noneId());
  qInfo().noquote() << QStringLiteral("STREAMDECK key %1 page %2 %3").arg(key).arg(slot.page + 1).arg(id);
  if (id == streamDeckSettings::noneId()) return;
  if (id == streamDeckSettings::pageNextId()) { changePage(slot, 1); return; }
  if (id == streamDeckSettings::pagePreviousId()) { changePage(slot, -1); return; }
  if (hooks_.trigger) hooks_.trigger(id);
}

void StreamDeckController::changePage(Slot &slot, int delta) {
  const int count = int(slot.layout.value("pages").toArray().size());
  if (count <= 1) return;
  slot.page = (slot.page + delta + count) % count;
  qInfo().noquote() << QStringLiteral("STREAMDECK page %1/%2").arg(slot.page + 1).arg(count);
}

} // namespace vtrpon
