#include "controller_window_scaling.h"
#include "controller_scaling.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QFont>
#include <QGridLayout>
#include <QHash>
#include <QLayout>
#include <QListView>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>
#include <QVariant>
#include <QWidget>

#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace vtrpon {
namespace {

constexpr qreal kMinimumWindowScale = 0.75;
// Never smaller than this absolute UI scale, even when the content does not fit.
constexpr qreal kMinimumFitScale = 0.5;

QSize normalClientSize(QWidget *window) {
  // A maximized QWidget can still report its larger layout minimum at startup
  // even though Windows has fitted the native window to the work area.
  if (window->isMaximized()) {
    RECT client{};
    if (GetClientRect(reinterpret_cast<HWND>(window->winId()), &client) &&
        client.right > 0 && client.bottom > 0) {
      const HWND handle = reinterpret_cast<HWND>(window->winId());
      POINT origin{};
      MONITORINFO monitor{};
      monitor.cbSize = sizeof(monitor);
      if (ClientToScreen(handle, &origin) &&
          GetMonitorInfo(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST),
                         &monitor)) {
        // The initial oversized layout may also extend the native client below
        // the taskbar. Use the visible maximized work area, excluding the title.
        client.right = std::min(client.right, monitor.rcWork.right - origin.x);
        client.bottom = std::min(client.bottom, monitor.rcWork.bottom - origin.y);
      }
      const qreal dpr = window->devicePixelRatioF();
      return {qRound(client.right / dpr), qRound(client.bottom / dpr)};
    }
  }
  return window->size();
}

int scaledDimension(int value, qreal ratio) {
  // Preserve automatic spacing and unconstrained maximum dimensions.
  if (value < 0 || value == QWIDGETSIZE_MAX)
    return value;
  return value == 0 ? 0 : std::max(1, qRound(value * ratio));
}

QSize scaled(const QSize &size, qreal ratio) {
  return {scaledDimension(size.width(), ratio),
          scaledDimension(size.height(), ratio)};
}

QMargins scaled(const QMargins &margins, qreal ratio) {
  return {scaledDimension(margins.left(), ratio),
          scaledDimension(margins.top(), ratio),
          scaledDimension(margins.right(), ratio),
          scaledDimension(margins.bottom(), ratio)};
}

int scaled(int value, qreal ratio) { return scaledDimension(value, ratio); }

QFont scaled(QFont font, qreal ratio) {
  if (font.pointSizeF() > 0)
    font.setPointSizeF(font.pointSizeF() * ratio);
  else if (font.pixelSize() > 0)
    font.setPixelSize(scaledDimension(font.pixelSize(), ratio));
  return font;
}

QString scaled(const QString &sheet, qreal ratio) {
  return scaledStyleSheet(sheet, ratio);
}

// Always derive from the captured value, never from the previous rounded size.
// An external change (e.g. timer visibility, clock font or list/tile mode)
// starts a new baseline at the current scale without restoring obsolete
// settings.
template <typename T> struct Metric {
  T base{};
  T last{};
  qreal baseScale = 0;

  void capture(const T &value, qreal scale) {
    if (baseScale == 0 || last != value) {
      base = value;
      baseScale = scale;
    }
    last = value;
  }
  T at(qreal scale) const { return scaled(base, scale / baseScale); }
};

struct WidgetMetrics {
  QPointer<QWidget> widget;
  Metric<QSize> minimum, maximum, icon, grid;
  Metric<QFont> font;
  Metric<QString> sheet;
  Metric<int> listSpacing;

  void capture(QWidget *value, qreal scale) {
    if (!widget)
      *this = WidgetMetrics{};
    widget = value;
    minimum.capture(value->minimumSize(), scale);
    maximum.capture(value->maximumSize(), scale);
    font.capture(value->font(), scale);
    sheet.capture(value->styleSheet(), scale);
    if (auto *button = qobject_cast<QAbstractButton *>(value))
      icon.capture(button->iconSize(), scale);
    if (auto *list = qobject_cast<QListView *>(value)) {
      grid.capture(list->gridSize(), scale);
      listSpacing.capture(list->spacing(), scale);
    }
  }

  void apply(qreal scale) {
    if (!widget)
      return;
    widget->setFont(font.at(scale));
    if (!sheet.base.isEmpty())
      widget->setStyleSheet(sheet.at(scale));
    widget->setMinimumSize(minimum.at(scale));
    widget->setMaximumSize(maximum.at(scale));
    if (auto *button = qobject_cast<QAbstractButton *>(widget.data()))
      button->setIconSize(icon.at(scale));
    if (auto *list = qobject_cast<QListView *>(widget.data())) {
      list->setGridSize(grid.at(scale));
      list->setSpacing(listSpacing.at(scale));
      list->doItemsLayout();
    }
    widget->updateGeometry();
    widget->update();
  }
};

struct SpacerMetrics {
  QSpacerItem *item = nullptr;
  Metric<QSize> size;
};

struct LayoutMetrics {
  QPointer<QLayout> layout;
  Metric<QMargins> margins;
  Metric<int> horizontalSpacing, verticalSpacing;
  QList<SpacerMetrics> spacers;

  void capture(QLayout *value, qreal scale) {
    if (!layout)
      *this = LayoutMetrics{};
    layout = value;
    margins.capture(value->contentsMargins(), scale);
    auto *grid = qobject_cast<QGridLayout *>(value);
    horizontalSpacing.capture(
        grid ? grid->horizontalSpacing() : value->spacing(), scale);
    verticalSpacing.capture(grid ? grid->verticalSpacing() : value->spacing(),
                            scale);
    QList<SpacerMetrics> current;
    for (int i = 0; i < value->count(); ++i) {
      if (auto *spacer = value->itemAt(i)->spacerItem()) {
        SpacerMetrics metrics;
        for (const auto &previous : spacers) {
          if (previous.item == spacer)
            metrics = previous;
        }
        metrics.item = spacer;
        metrics.size.capture(spacer->sizeHint(), scale);
        current.append(metrics);
      }
    }
    spacers = current;
  }

  void apply(qreal scale) {
    if (!layout)
      return;
    layout->setContentsMargins(margins.at(scale));
    if (auto *grid = qobject_cast<QGridLayout *>(layout.data())) {
      grid->setHorizontalSpacing(horizontalSpacing.at(scale));
      grid->setVerticalSpacing(verticalSpacing.at(scale));
    } else {
      layout->setSpacing(horizontalSpacing.at(scale));
    }
    for (auto &spacer : spacers) {
      const QSize size = spacer.size.at(scale);
      const QSizePolicy policy = spacer.item->sizePolicy();
      spacer.item->changeSize(size.width(), size.height(),
                              policy.horizontalPolicy(),
                              policy.verticalPolicy());
    }
    layout->invalidate();
  }
};

} // namespace

class ControllerWindowScaling::Impl {
public:
  explicit Impl(QWidget *value)
      : window(value), normalSize(normalClientSize(value)),
        normalScale(uiScale()), currentScale(uiScale()) {
    applicationFont.capture(qApp->font(), currentScale);
    applicationSheet.capture(qApp->styleSheet(), currentScale);
    capture();
    // The top-level minimum must allow a smaller resize event to arrive.
    // Children retain their own scaled layout constraints.
    window->layout()->activate();
    const QSize content = window->layout()->totalMinimumSize();
    window->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    // VidDeck 1.23.1: as small as the fit logic can still serve (content at
    // its smallest scale), at most the former 75 % of the maximized size.
    // On a 3440 x 1440 monitor that 75 % (2580 x 1027) kept restored
    // windows from being made 1920 or even 2560 wide.
    minimumWindowSize =
        scaled(normalSize, kMinimumWindowScale)
            .boundedTo(scaled(content, kMinimumFitScale / std::max(0.01, currentScale)));
    qInfo().noquote() << "CONTROLLER_MINIMUM content" << content << "normal" << normalSize
                      << "window minimum" << minimumWindowSize;
    applyMinimumWindowSize();
    timer.setSingleShot(true);
    timer.setInterval(32);
    QObject::connect(&timer, &QTimer::timeout, window, [this] { resize(); });
    timer.start();  // fit the first layout as well
  }

  // VidDeck 1.23.1: just after showMaximized() Qt can still report the
  // smaller pre-maximize size while normalSize already is the maximized
  // client area. Setting the minimum then made Qt shrink the maximized
  // window to 75 % (2580 px on a 3440 px monitor) and the whole UI ran at
  // 0.75 with empty space beside it. Wait until Qt has the real size.
  void applyMinimumWindowSize() {
    if (!minimumWindowSize.isValid())
      return;
    if (window->isMaximized() &&
        (window->width() < minimumWindowSize.width() ||
         window->height() < minimumWindowSize.height()))
      return;
    window->setMinimumSize(minimumWindowSize);
    minimumWindowSize = QSize();
  }

  void capture() {
    for (auto it = widgets.begin(); it != widgets.end();) {
      if (it->widget.isNull())
        it = widgets.erase(it);
      else
        ++it;
    }
    for (auto it = layouts.begin(); it != layouts.end();) {
      if (it->layout.isNull())
        it = layouts.erase(it);
      else
        ++it;
    }
    const auto children = window->findChildren<QWidget *>();
    widgetOrder.clear();
    for (auto *widget : children)
      widgetOrder.append(widget);
    for (auto *widget : children)
      widgets[widget].capture(widget, currentScale);
    const auto childLayouts = window->findChildren<QLayout *>();
    for (auto *layout : childLayouts)
      layouts[layout].capture(layout, currentScale);
  }

  // VidDeck 1.18: below 1920x1080 or at another display scale the EDIT and
  // ON AIR decks no longer fitted (their minimum heights exceed the screen)
  // and were cut off. After every resize, shrink the whole Controller
  // further until the layout's minimum size fits the window.
  void resize() {
    if (applying || window->isMinimized())
      return;
    applyMinimumWindowSize();
    // The native client size: a maximized window may not have its final Qt
    // size yet.
    const QSize have = normalClientSize(window);
    // VidDeck 1.23.1: the height sets the proportional scale. Spare width
    // goes to the playlist, and a window too narrow for the content is
    // handled by the fit loop below.
    const qreal ratio = std::clamp(qreal(have.height()) / normalSize.height(),
                                   kMinimumWindowScale, 1.0);
    if (fitSize.isValid() && (have.width() > fitSize.width() ||
                              have.height() > fitSize.height()))
      fitFactor = 1.0;  // more room: try the normal size again
    applyScale(normalScale * ratio * fitFactor);
    for (int pass = 0; pass < 5; ++pass) {
      window->layout()->activate();
      const QSize need = window->layout()->totalMinimumSize();
      // A few pixels of rounding between scales are not worth another pass.
      const int slackW = std::max(4, have.width() / 50);
      const int slackH = std::max(4, have.height() / 50);
      if (need.width() <= have.width() + slackW && need.height() <= have.height() + slackH)
        break;
      const qreal shrink = std::min(qreal(have.width()) / std::max(1, need.width()),
                                    qreal(have.height()) / std::max(1, need.height()));
      const qreal floor = kMinimumFitScale / std::max(0.01, normalScale * ratio);
      const qreal next = std::max(floor, fitFactor * shrink * 0.99);
      if (next >= fitFactor - 0.001)
        break;
      fitFactor = next;
      qInfo().noquote() << "CONTROLLER_FIT window" << have << "needs" << need
                        << "scale" << normalScale * ratio * fitFactor;
      applyScale(normalScale * ratio * fitFactor);
    }
    fitSize = have;
  }

  void applyScale(qreal targetScale) {
    if (qAbs(targetScale - currentScale) < 0.002 * normalScale)
      return;
    QScopedValueRollback guard(applying, true);
    capture();
    applicationSheet.capture(qApp->styleSheet(), currentScale);
    applicationFont.capture(qApp->font(), currentScale);
    setUiScale(targetScale);
    window->setUpdatesEnabled(false);
    qApp->setFont(applicationFont.at(targetScale));
    qApp->setFont(applicationFont.at(targetScale), "QMenuBar");
    qApp->setFont(applicationFont.at(targetScale), "QMenu");
    const QVariant source = qApp->property("controllerUnscaledStyleSheet");
    qApp->setStyleSheet(source.isValid() ? scaledStyleSheet(source.toString())
                                         : applicationSheet.at(targetScale));
    for (auto &layout : layouts)
      layout.apply(targetScale);
    // Apply parent styles before child constraints and explicit fonts.
    for (const auto &widget : widgetOrder)
      if (widget)
        widgets[widget.data()].apply(targetScale);
    currentScale = targetScale;
    window->layout()->activate();
    // Record actual post-polish values without replacing their baselines.
    for (auto &widget : widgets) {
      if (!widget.widget)
        continue;
      auto *value = widget.widget.data();
      widget.minimum.last = value->minimumSize();
      widget.maximum.last = value->maximumSize();
      widget.font.last = value->font();
      widget.sheet.last = value->styleSheet();
      if (auto *button = qobject_cast<QAbstractButton *>(value))
        widget.icon.last = button->iconSize();
      if (auto *list = qobject_cast<QListView *>(value)) {
        widget.grid.last = list->gridSize();
        widget.listSpacing.last = list->spacing();
      }
    }
    for (auto &layout : layouts) {
      if (!layout.layout)
        continue;
      layout.margins.last = layout.layout->contentsMargins();
      auto *grid = qobject_cast<QGridLayout *>(layout.layout.data());
      layout.horizontalSpacing.last =
          grid ? grid->horizontalSpacing() : layout.layout->spacing();
      layout.verticalSpacing.last =
          grid ? grid->verticalSpacing() : layout.layout->spacing();
      for (auto &spacer : layout.spacers)
        spacer.size.last = spacer.item->sizeHint();
    }
    applicationSheet.last = qApp->styleSheet();
    window->setUpdatesEnabled(true);
  }

  QWidget *window;
  QSize normalSize;
  qreal normalScale;
  qreal currentScale;
  bool applying = false;
  qreal fitFactor = 1.0;  // extra shrink so the content fits
  QSize fitSize;          // window size fitFactor was found for
  QSize minimumWindowSize;  // still to apply (see applyMinimumWindowSize)
  QTimer timer;
  Metric<QFont> applicationFont;
  Metric<QString> applicationSheet;
  QHash<QWidget *, WidgetMetrics> widgets;
  QList<QPointer<QWidget>> widgetOrder;
  QHash<QLayout *, LayoutMetrics> layouts;
};

ControllerWindowScaling::ControllerWindowScaling(QWidget *window)
    : QObject(window), impl_(std::make_unique<Impl>(window)) {
  window->installEventFilter(this);
}

ControllerWindowScaling::~ControllerWindowScaling() = default;

bool ControllerWindowScaling::eventFilter(QObject *object, QEvent *event) {
  if (object == impl_->window && event->type() == QEvent::Resize &&
      !impl_->applying && !impl_->timer.isActive())
    impl_->timer.start();
  return QObject::eventFilter(object, event);
}

} // namespace vtrpon
