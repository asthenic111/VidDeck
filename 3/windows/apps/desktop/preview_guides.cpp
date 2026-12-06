#include "preview_guides.h"

#include "controller_settings.h"
#include "language_text.h"

#include <QAction>
#include <QEvent>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <cstring>
#include <utility>

#include <windows.h>

namespace vtrpon {
namespace {

constexpr auto kEditKey = "previewGuides/edit";
constexpr auto kProgramKey = "previewGuides/onAir";
constexpr auto kGuidesKey = "previewGuides/guides";
constexpr auto kAdaptiveKey = "previewGuides/adaptive";
// VidDeck 1.33.0: how often the picture under the guides is read (15 fps).
constexpr int kAdaptiveIntervalMs = 66;
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
constexpr int kDefaultGuides = PreviewGuideController::Ratio4x3 |
                               PreviewGuideController::SafeAreas |
                               PreviewGuideController::CenterCross;

// Centred rectangle of the given aspect ratio that fits inside `area`.
QRectF fitRatio(const QRectF &area, qreal ratio) {
  if (area.height() <= 0 || ratio <= 0) return area;
  QSizeF size = area.size();
  if (area.width() / area.height() > ratio)
    size.setWidth(area.height() * ratio);
  else
    size.setHeight(area.width() / ratio);
  QRectF rect(QPointF(), size);
  rect.moveCenter(area.center());
  return rect;
}

QRectF scaledAbout(const QRectF &rect, qreal factor) {
  QRectF scaled(QPointF(), rect.size() * factor);
  scaled.moveCenter(rect.center());
  return scaled;
}

// "Difference" against white: the inverse of the picture, so a line is dark
// on a bright picture and bright on a dark one. Near mid grey the inverse
// would match the picture, so there it is pure black or white.
QRgb invertedAgainst(QRgb background) {
  const int r = qRed(background), g = qGreen(background), b = qBlue(background);
  const int luma = (r * 299 + g * 587 + b * 114) / 1000;
  if (luma > 92 && luma < 164) return luma >= 128 ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
  return qRgb(255 - r, 255 - g, 255 - b);
}

} // namespace

class PreviewGuideOverlay final : public QWidget {
public:
  explicit PreviewGuideOverlay(QWidget *target)
      : QWidget(target->window(),
                Qt::Tool | Qt::FramelessWindowHint |
                    Qt::WindowTransparentForInput |
                    Qt::WindowDoesNotAcceptFocus |
                    Qt::NoDropShadowWindowHint),
        target_(target) {
    setObjectName(QStringLiteral("previewGuideOverlay"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    target->installEventFilter(this);
    target->window()->installEventFilter(this);
    // Layout changes move the monitor without a Move event on it when an
    // ancestor moves, so the geometry is also checked periodically.
    follow_.setInterval(250);
    QObject::connect(&follow_, &QTimer::timeout, this, [this] { sync(); });
    capture_.setInterval(kAdaptiveIntervalMs);
    capture_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&capture_, &QTimer::timeout, this, [this] { captureBackground(); });
  }

  void setGuides(bool enabled, int guides, bool adaptive) {
    enabled_ = enabled;
    guides_ = guides;
    adaptive_ = adaptive;
    if (enabled_) follow_.start(); else follow_.stop();
    sync();
    updateCapture();
    update();
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::WindowStateChange:
    case QEvent::ParentChange:
      QTimer::singleShot(0, this, [this] { sync(); });
      break;
    default:
      break;
    }
    return QWidget::eventFilter(watched, event);
  }

  void paintEvent(QPaintEvent *) override {
    if (guides_ == 0) return;
    QPainter screen(this);
    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    // Dim what falls outside the aspect frames so the framing reads at a
    // glance (drawn as before in both modes).
    using G = PreviewGuideController;
    for (const auto &[flag, ratio] : {std::pair{int(G::Ratio4x3), 4.0 / 3.0}, std::pair{int(G::Ratio1x1), 1.0},
                                      std::pair{int(G::Ratio9x16), 9.0 / 16.0}, std::pair{int(G::Ratio239), 2.39}}) {
      if (!(guides_ & flag)) continue;
      QPainterPath outside;
      outside.addRect(area);
      QPainterPath inside;
      inside.addRect(fitRatio(area, ratio));
      screen.fillPath(outside.subtracted(inside), QColor(0, 0, 0, 70));
    }
    if (!adaptiveActive()) {
      screen.setRenderHint(QPainter::Antialiasing, false);
      drawLines(screen, area, false);
      return;
    }
    // VidDeck 1.33.0: the lines take the inverse of the picture under each
    // pixel ("difference" blend). They are drawn into a mask the size of
    // the captured picture (physical pixels), then coloured pixel by pixel.
    const qreal dpr = devicePixelRatioF();
    QImage mask(background_.size(), QImage::Format_ARGB32_Premultiplied);
    mask.setDevicePixelRatio(dpr);
    mask.fill(Qt::transparent);
    {
      QPainter p(&mask);
      p.setRenderHint(QPainter::Antialiasing, false);
      drawLines(p, area, true);
    }
    const int width = std::min(mask.width(), background_.width());
    const int height = std::min(mask.height(), background_.height());
    for (int y = 0; y < height; ++y) {
      auto *line = reinterpret_cast<QRgb *>(mask.scanLine(y));
      const auto *under = reinterpret_cast<const QRgb *>(background_.constScanLine(y));
      for (int x = 0; x < width; ++x) {
        const int alpha = qAlpha(line[x]);
        if (alpha == 0) continue;
        const QRgb colour = invertedAgainst(under[x]);
        line[x] = qRgba(qRed(colour) * alpha / 255, qGreen(colour) * alpha / 255,
                        qBlue(colour) * alpha / 255, alpha);
      }
    }
    screen.drawImage(QPointF(0, 0), mask);
  }

  // adaptive: opaque white lines into the mask (the colour comes later);
  // otherwise the fixed colours.
  void drawLines(QPainter &p, const QRectF &area, bool adaptive) {
    constexpr qreal w = 1.0;
    const QColor ratioColor = adaptive ? QColor(255, 255, 255, 235) : QColor(43, 209, 190, 220);   // VidDeck accent
    const QColor safeColor = adaptive ? QColor(255, 255, 255, 220) : QColor(255, 255, 255, 150);
    const QColor lineColor = adaptive ? QColor(255, 255, 255, 170) : QColor(255, 255, 255, 90);

    const auto frame = [&](qreal ratio) {
      const QRectF r = fitRatio(area, ratio);
      p.setPen(QPen(ratioColor, w, Qt::DashLine));
      p.drawRect(r);
    };
    using G = PreviewGuideController;
    if (guides_ & G::Ratio4x3) frame(4.0 / 3.0);
    if (guides_ & G::Ratio1x1) frame(1.0);
    if (guides_ & G::Ratio9x16) frame(9.0 / 16.0);
    if (guides_ & G::Ratio239) frame(2.39);
    if (guides_ & G::SafeAreas) {
      // SMPTE ST 2046-1: action safe 93 %, title safe 90 %.
      p.setPen(QPen(safeColor, w));
      p.drawRect(scaledAbout(area, 0.93));
      p.setPen(QPen(safeColor, w, Qt::DotLine));
      p.drawRect(scaledAbout(area, 0.90));
    }
    if (guides_ & G::Thirds) {
      p.setPen(QPen(lineColor, w));
      for (int i = 1; i <= 2; ++i) {
        const qreal x = area.left() + area.width() * i / 3.0;
        const qreal y = area.top() + area.height() * i / 3.0;
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
      }
    }
    if (guides_ & G::CenterCross) {
      p.setPen(QPen(safeColor, w));
      const QPointF c = area.center();
      const qreal arm = std::min(area.width(), area.height()) * 0.04;
      p.drawLine(QPointF(c.x() - arm, c.y()), QPointF(c.x() + arm, c.y()));
      p.drawLine(QPointF(c.x(), c.y() - arm), QPointF(c.x(), c.y() + arm));
    }
  }

private:
  bool adaptiveActive() const {
    return adaptive_ && excludedFromCapture_ && !background_.isNull();
  }

  void updateCapture() {
    const bool wanted = adaptive_ && enabled_ && guides_ != 0 && isVisible();
    if (wanted && !excludedFromCapture_ && !exclusionTried_) {
      exclusionTried_ = true;
      // Leaves this window out of screen reads (Windows 10 2004 and later),
      // so reading the screen under it gives the picture without the lines.
      excludedFromCapture_ =
          SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()), WDA_EXCLUDEFROMCAPTURE) != FALSE;
    }
    if (wanted && excludedFromCapture_) {
      if (!capture_.isActive()) {
        capture_.start();
        captureBackground();
      }
    } else {
      capture_.stop();
      if (!background_.isNull()) {
        background_ = QImage();
        update();
      }
    }
  }

  // Reads the screen under this window (the video surface below it).
  void captureBackground() {
    if (!isVisible()) return;
    RECT r{};
    if (!GetWindowRect(reinterpret_cast<HWND>(winId()), &r)) return;
    const int width = r.right - r.left, height = r.bottom - r.top;
    if (width <= 0 || height <= 0) return;
    if (background_.width() != width || background_.height() != height)
      background_ = QImage(width, height, QImage::Format_RGB32);
    HDC screenDc = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screenDc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memoryDc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap && bits) {
      HGDIOBJ old = SelectObject(memoryDc, bitmap);
      if (BitBlt(memoryDc, 0, 0, width, height, screenDc, r.left, r.top, SRCCOPY)) {
        for (int y = 0; y < height; ++y)
          std::memcpy(background_.scanLine(y), static_cast<const uchar *>(bits) + size_t(y) * width * 4,
                      size_t(width) * 4);
        update();
      }
      SelectObject(memoryDc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screenDc);
  }

  void sync() {
    QWidget *window = target_ ? target_->window() : nullptr;
    const bool visible = enabled_ && guides_ != 0 && target_ &&
                         target_->isVisible() && window &&
                         window->isVisible() && !window->isMinimized();
    if (!visible) {
      if (isVisible()) hide();
      updateCapture();
      return;
    }
    // Inside the 1 px monitor frame, matching the video surface.
    const QRect global(target_->mapToGlobal(QPoint(1, 1)),
                       target_->size() - QSize(2, 2));
    if (geometry() != global) setGeometry(global);
    if (!isVisible()) {
      show();
      updateCapture();
    }
    keepJustAboveController(window);
  }

  // Owned windows always stay above their owner, but raise() would also put
  // the guides above Settings and other dialogs opened over the Controller.
  // Keep the guides directly above the Controller instead, i.e. below every
  // other window that is currently above it.
  void keepJustAboveController(QWidget *window) {
    const HWND self = reinterpret_cast<HWND>(winId());
    const HWND owner = reinterpret_cast<HWND>(window->winId());
    HWND above = GetWindow(owner, GW_HWNDPREV);
    // Skip the other preview's guide window; both may sit above the owner.
    while (above && above != self &&
           GetWindow(above, GW_OWNER) == owner &&
           QWidget::find(reinterpret_cast<WId>(above)) &&
           QWidget::find(reinterpret_cast<WId>(above))->objectName() ==
               objectName()) {
      above = GetWindow(above, GW_HWNDPREV);
    }
    if (above == self) return;  // already directly above the Controller
    SetWindowPos(self, above ? above : HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  }

  QPointer<QWidget> target_;
  QTimer follow_;
  QTimer capture_;
  QImage background_;  // the picture under the window, physical pixels
  bool enabled_ = false;
  bool adaptive_ = false;
  bool exclusionTried_ = false;
  bool excludedFromCapture_ = false;
  int guides_ = 0;
};

PreviewGuideController::PreviewGuideController(QMenu *viewMenu,
                                               QWidget *editMonitor,
                                               QWidget *programMonitor,
                                               QObject *parent)
    : QObject(parent), menu_(viewMenu) {
  if (editMonitor) editOverlay_ = new PreviewGuideOverlay(editMonitor);
  if (programMonitor) programOverlay_ = new PreviewGuideOverlay(programMonitor);
  if (!viewMenu) return;

  auto *submenu = viewMenu->addMenu(QString());
  submenu->setObjectName(QStringLiteral("previewGuidesMenu"));
  menu_ = submenu;
  const auto settings = makeControllerSettings();
  editAction_ = submenu->addAction(QString());
  editAction_->setObjectName(QStringLiteral("previewGuidesEditAction"));
  editAction_->setCheckable(true);
  editAction_->setChecked(settings.value(QString::fromLatin1(kEditKey), false).toBool());
  programAction_ = submenu->addAction(QString());
  programAction_->setObjectName(QStringLiteral("previewGuidesOnAirAction"));
  programAction_->setCheckable(true);
  programAction_->setChecked(settings.value(QString::fromLatin1(kProgramKey), false).toBool());
  adaptiveAction_ = submenu->addAction(QString());
  adaptiveAction_->setObjectName(QStringLiteral("previewGuidesAdaptiveAction"));
  adaptiveAction_->setCheckable(true);
  adaptiveAction_->setChecked(settings.value(QString::fromLatin1(kAdaptiveKey), true).toBool());
  submenu->addSeparator();
  const int guides = settings.value(QString::fromLatin1(kGuidesKey), kDefaultGuides).toInt();
  for (const Guide guide : {Ratio4x3, Ratio1x1, Ratio9x16, Ratio239, SafeAreas,
                            Thirds, CenterCross}) {
    auto *action = submenu->addAction(QString());
    action->setCheckable(true);
    action->setChecked(guides & guide);
    guideActions_.append({action, guide});
  }
  for (QAction *action : submenu->actions()) {
    if (action->isCheckable())
      connect(action, &QAction::toggled, this, [this] { apply(); save(); });
  }
  retranslate();
  apply();
}

PreviewGuideController::~PreviewGuideController() {
  delete editOverlay_.data();
  delete programOverlay_.data();
  for (const QPointer<QWidget> &overlay : std::as_const(extraProgramOverlays_)) delete overlay.data();
}

void PreviewGuideController::addProgramMonitor(QWidget *monitor) {
  if (!monitor) return;
  extraProgramOverlays_ << new PreviewGuideOverlay(monitor);
  apply();
}

void PreviewGuideController::retranslate() {
  if (!menu_) return;
  menu_->setTitle(uiText("menu.view.guides"));
  if (editAction_) editAction_->setText(uiText("menu.view.guides.edit"));
  if (programAction_) programAction_->setText(uiText("menu.view.guides.on_air"));
  if (adaptiveAction_) adaptiveAction_->setText(uiText("menu.view.guides.adaptive"));
  for (const auto &[action, guide] : guideActions_) {
    const char *id = "";
    switch (guide) {
    case Ratio4x3: id = "menu.view.guides.ratio_4_3"; break;
    case Ratio1x1: id = "menu.view.guides.ratio_1_1"; break;
    case Ratio9x16: id = "menu.view.guides.ratio_9_16"; break;
    case Ratio239: id = "menu.view.guides.ratio_2_39"; break;
    case SafeAreas: id = "menu.view.guides.safe_areas"; break;
    case Thirds: id = "menu.view.guides.thirds"; break;
    case CenterCross: id = "menu.view.guides.center"; break;
    }
    action->setText(uiText(id));
  }
}

void PreviewGuideController::apply() {
  int guides = 0;
  for (const auto &[action, guide] : guideActions_)
    if (action->isChecked()) guides |= guide;
  const bool adaptive = adaptiveAction_ && adaptiveAction_->isChecked();
  if (auto *overlay = static_cast<PreviewGuideOverlay *>(editOverlay_.data()))
    overlay->setGuides(editAction_ && editAction_->isChecked(), guides, adaptive);
  if (auto *overlay = static_cast<PreviewGuideOverlay *>(programOverlay_.data()))
    overlay->setGuides(programAction_ && programAction_->isChecked(), guides, adaptive);
  for (const QPointer<QWidget> &extra : std::as_const(extraProgramOverlays_))
    if (auto *overlay = static_cast<PreviewGuideOverlay *>(extra.data()))
      overlay->setGuides(programAction_ && programAction_->isChecked(), guides, adaptive);
}

void PreviewGuideController::save() const {
  auto settings = makeControllerSettings();
  int guides = 0;
  for (const auto &[action, guide] : guideActions_)
    if (action->isChecked()) guides |= guide;
  settings.setValue(QString::fromLatin1(kEditKey), editAction_ && editAction_->isChecked());
  settings.setValue(QString::fromLatin1(kProgramKey),
                    programAction_ && programAction_->isChecked());
  settings.setValue(QString::fromLatin1(kGuidesKey), guides);
  settings.setValue(QString::fromLatin1(kAdaptiveKey), adaptiveAction_ && adaptiveAction_->isChecked());
  settings.sync();
}

} // namespace vtrpon
