#include "preview_output.h"

#include "controller_settings.h"
#include "network_video.h"
#include "preview_guides.h"
#include "program_fullscreen_layout.h"

#include <QApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QScreen>
#include <QStackedLayout>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWidget>
#include <QWindow>

#include <array>
#include <atomic>
#include <mutex>

namespace vtrpon {
namespace {

constexpr auto kScreensKey = "previewOutput/screens";
constexpr auto kNdiEnabledKey = "previewOutput/ndiEnabled";
constexpr auto kNdiNameKey = "previewOutput/ndiName";
constexpr auto kNdiGuidesKey = "previewOutput/ndiGuides";
// The overlay is painted at 1080p and scaled to the output by the GPU.
constexpr QSize kOverlaySize(1920, 1080);


// The strip the counters live in; only this is redrawn when they change.
QRect counterBand(const QSize &size) {
  const int top = int(size.height() * 0.70);  // two rows of counters fit
  return QRect(0, top, size.width(), size.height() - top);
}

QWidget *findTopLevel(const char *objectName) {
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (widget->objectName() == QLatin1String(objectName)) return widget;
  return nullptr;
}

QScreen *screenNamed(const QString &name) {
  for (QScreen *screen : QGuiApplication::screens())
    if (screen->name() == name) return screen;
  return nullptr;
}

QWidget *createPreviewWindow(QScreen *screen, QWidget **surfaceOut) {
  auto *window = new QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint |
                                          Qt::WindowDoesNotAcceptFocus);
  window->setObjectName(QStringLiteral("previewOutputWindow"));
  window->setWindowTitle(QStringLiteral("VidDeck Preview Output"));
  window->setAttribute(Qt::WA_ShowWithoutActivating);
  window->setFocusPolicy(Qt::NoFocus);
  window->setCursor(Qt::BlankCursor);
  QPalette black = window->palette();
  black.setColor(QPalette::Window, Qt::black);
  window->setPalette(black);
  window->setAutoFillBackground(true);
  auto *backdrop = new QWidget(window);
  backdrop->setAutoFillBackground(true);
  backdrop->setPalette(black);
  auto *content = new QWidget(window);
  new ProgramFullscreenLayout(window, kOverlaySize, backdrop, content);
  auto *layout = new QStackedLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  auto *surface = new QWidget(content);
  surface->setObjectName(QStringLiteral("previewOutputSurface"));
  surface->setFocusPolicy(Qt::NoFocus);
  surface->setAttribute(Qt::WA_NativeWindow);
  surface->setAttribute(Qt::WA_OpaquePaintEvent);
  surface->setAttribute(Qt::WA_TransparentForMouseEvents);
  surface->setAutoFillBackground(true);
  surface->setPalette(black);
  layout->addWidget(surface);
  const QRect geometry = screen->geometry();
  window->winId();
  if (QWindow *handle = window->windowHandle()) {
    handle->setScreen(screen);
    handle->setGeometry(geometry);
  }
  window->setGeometry(geometry);
  window->show();
  window->setGeometry(geometry);
  surface->winId();
  *surfaceOut = surface;
  return window;
}

} // namespace


QString defaultPreviewNdiName() { return QStringLiteral("VidDeck-NDI-PREVIEW"); }

PreviewOutputSettings savedPreviewOutputSettings() {
  const auto settings = makeControllerSettings();
  PreviewOutputSettings result;
  for (const QVariant &entry : settings.value(QString::fromLatin1(kScreensKey)).toList()) {
    const QVariantMap map = entry.toMap();
    const QString name = map.value(QStringLiteral("screen")).toString();
    if (!name.isEmpty())
      result.screens.append({name, map.value(QStringLiteral("guides")).toBool()});
  }
  result.ndiEnabled = settings.value(QString::fromLatin1(kNdiEnabledKey), false).toBool();
  result.ndiName = settings.value(QString::fromLatin1(kNdiNameKey)).toString();
  result.ndiGuides = settings.value(QString::fromLatin1(kNdiGuidesKey), false).toBool();
  return result;
}

void savePreviewOutputSettings(const PreviewOutputSettings &value) {
  auto settings = makeControllerSettings();
  QVariantList screens;
  for (const PreviewOutputScreen &screen : value.screens)
    screens.append(QVariantMap{{QStringLiteral("screen"), screen.screenName},
                               {QStringLiteral("guides"), screen.guides}});
  settings.setValue(QString::fromLatin1(kScreensKey), screens);
  // VidDeck 1.39.0: the NDI destination is chosen in the NDI list
  // (ndi_outputs.h), which writes ndiEnabled / ndiName.
  settings.setValue(QString::fromLatin1(kNdiGuidesKey), value.ndiGuides);
  settings.sync();
}


PreviewOutputController::PreviewOutputController(QWidget *controlWindow,
                                                 TargetsCallback targets,
                                                 QObject *parent)
    : QObject(parent), controlWindow_(controlWindow), targets_(std::move(targets)) {
  const auto rebuild = [this] { QMetaObject::invokeMethod(this, [this] { rebuildWindows(); },
                                                          Qt::QueuedConnection); };
  connect(qApp, &QGuiApplication::screenAdded, this, rebuild);
  connect(qApp, &QGuiApplication::screenRemoved, this, rebuild);
  // Starts once the Controller is on screen (its place is restored by
  // then). Afterwards: an output or the Controller moved to a screen in
  // use, or a screen changed size: rebuild.
  settings_ = savedPreviewOutputSettings();
  auto *watch = new QTimer(this);
  watch->setInterval(500);
  connect(watch, &QTimer::timeout, this, [this] {
    if (!started_) {
      if (!controlWindow_ || !controlWindow_->isVisible()) return;
      started_ = true;
      lastLayout_ = screenLayoutKey();
      applySettings(settings_);
      return;
    }
    const QString layout = screenLayoutKey();
    if (layout == lastLayout_) return;
    lastLayout_ = layout;
    rebuildWindows();
  });
  watch->start();
}

PreviewOutputController::~PreviewOutputController() {
  // No callback here: the player may be gone already. shutdown() (called
  // while closing) has let the compositor go of the windows.
  setPreviewNetworkVideoOutput(false, QString());
  for (int variant = 0; variant < 2; ++variant) {
    PreviewOverlayStore &store = previewOverlayStore(variant);
    std::lock_guard lock(store.mutex);
    store.present = false;
  }
}

void PreviewOutputController::shutdown() {
  if (shutDown_) return;
  shutDown_ = true;
  suppressed_ = true;
  if (targets_) targets_({});
  targets_ = nullptr;
  for (const QPointer<QWidget> &window : std::as_const(windows_)) delete window.data();
  windows_.clear();
  setPreviewNetworkVideoOutput(false, QString());
  repaint(true);  // nothing needed: the overlays are released
}

QStringList PreviewOutputController::blockedScreenNames() const {
  QStringList names;
  if (controlWindow_ && controlWindow_->screen()) names << controlWindow_->screen()->name();
  // OUT 1, and OUT 2 / OUT 3 of the multi-output.
  for (const char *name : {"programVideoWindow", "auxOutputWindow2", "auxOutputWindow3"})
    if (QWidget *out = findTopLevel(name); out && out->isVisible() && out->screen())
      names << out->screen()->name();
  names.removeDuplicates();
  return names;
}

QString PreviewOutputController::screenLayoutKey() const {
  QStringList parts = blockedScreenNames();
  for (QScreen *screen : QGuiApplication::screens()) {
    const QRect g = screen->geometry();
    parts << QStringLiteral("%1=%2,%3,%4x%5").arg(screen->name()).arg(g.x()).arg(g.y())
                 .arg(g.width()).arg(g.height());
  }
  return parts.join(QLatin1Char('|'));
}

void PreviewOutputController::applySettings(const PreviewOutputSettings &settings) {
  settings_ = settings;
  if (shutDown_ || !started_) return;
  setPreviewOutputNdiGuides(settings_.ndiGuides);
  const bool ndi = settings_.ndiEnabled && !suppressed_;
  qInfo().noquote() << "PREVIEW_OUTPUT settings screens=" << settings_.screens.size()
                    << "ndi=" << ndi << "ndiGuides=" << settings_.ndiGuides;
  setPreviewNetworkVideoOutput(ndi, settings_.ndiName.trimmed().isEmpty()
                                        ? defaultPreviewNdiName() : settings_.ndiName.trimmed());
  rebuildWindows();
  repaint(true);
}

void PreviewOutputController::setSuppressed(bool suppressed) {
  if (shutDown_ || suppressed_ == suppressed) return;
  suppressed_ = suppressed;
  if (!started_) return;
  applySettings(settings_);
}

void PreviewOutputController::setGuides(int guideFlags) {
  if (guideFlags_ == guideFlags) return;
  guideFlags_ = guideFlags;
  repaint(true);
}

void PreviewOutputController::setCounters(const QList<PreviewCounterItem> &counters) {
  if (counters_ == counters) return;
  const bool layoutChanged = counters_.size() != counters.size();
  counters_ = counters;
  repaint(layoutChanged);
}

void PreviewOutputController::rebuildWindows() {
  if (shutDown_ || !started_) return;
  const QStringList blocked = blockedScreenNames();
  QMap<QString, bool> wanted;  // screen name -> guides
  if (!suppressed_)
    for (const PreviewOutputScreen &screen : std::as_const(settings_.screens))
      if (screenNamed(screen.screenName) && !blocked.contains(screen.screenName))
        wanted.insert(screen.screenName, screen.guides);

  QMap<QString, QPointer<QWidget>> keep;
  QList<QPointer<QWidget>> remove;
  for (auto it = windows_.cbegin(); it != windows_.cend(); ++it) {
    QScreen *screen = screenNamed(it.key());
    if (wanted.contains(it.key()) && it.value() && screen &&
        it.value()->geometry() == screen->geometry())
      keep.insert(it.key(), it.value());
    else
      remove.append(it.value());
  }
  std::vector<PreviewOutputTarget> targets;
  for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
    QWidget *window = keep.value(it.key());
    if (!window) {
      QWidget *surface = nullptr;
      window = createPreviewWindow(screenNamed(it.key()), &surface);
      keep.insert(it.key(), window);
    }
    if (auto *surface = window->findChild<QWidget *>(QStringLiteral("previewOutputSurface")))
      targets.push_back({quintptr(surface->winId()), it.value()});
  }
  windows_ = keep;
  // The compositor lets go of removed windows before they are destroyed.
  if (targets_) targets_(targets);
  for (const QPointer<QWidget> &window : std::as_const(remove)) delete window.data();
  repaint(true);
}

void PreviewOutputController::repaint(bool full) {
  std::array<bool, 2> needed{false, false};
  if (!suppressed_) {
    for (auto it = windows_.cbegin(); it != windows_.cend(); ++it) {
      for (const PreviewOutputScreen &screen : std::as_const(settings_.screens))
        if (screen.screenName == it.key()) needed[screen.guides ? 1 : 0] = true;
    }
    if (settings_.ndiEnabled) needed[settings_.ndiGuides ? 1 : 0] = true;
  }
  for (int variant = 0; variant < 2; ++variant) {
    PreviewOverlayStore &store = previewOverlayStore(variant);
    std::lock_guard lock(store.mutex);
    if (!needed[size_t(variant)]) {
      store.present = false;
      store.image = QImage();
      store.dirty = QRect();
      continue;
    }
    bool wholeImage = full || !store.present || store.image.isNull();
    if (store.image.size() != kOverlaySize) {
      store.image = QImage(kOverlaySize, QImage::Format_ARGB32_Premultiplied);
      wholeImage = true;
    }
    const QRect region = wholeImage ? store.image.rect() : counterBand(kOverlaySize);
    QPainter painter(&store.image);
    painter.setClipRect(region);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(region, Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    const QRectF area(QPointF(0, 0), QSizeF(kOverlaySize));
    if (variant == 1 && guideFlags_) {
      paintPreviewGuideDimming(painter, area, guideFlags_);
      painter.setRenderHint(QPainter::Antialiasing, false);
      paintPreviewGuideLines(painter, area, guideFlags_, false,
                             kOverlaySize.height() / 540.0);
    }
    // Same proportion as on the Controller's preview, without its pixel cap.
    paintPreviewCounters(painter, area, counters_, 10000.0);
    painter.end();
    store.dirty = store.dirty.united(region);
    store.present = true;
  }
}

} // namespace vtrpon
