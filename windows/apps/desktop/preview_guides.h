#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>

#include <functional>

#include "preview_counter.h"

class QAction;
class QPainter;
class QRectF;
class QMenu;
class QWidget;

namespace vtrpon {

// VidDeck: aspect-ratio and safe-area guides over the EDIT and ON AIR
// preview monitors. The monitors are native windows that GStreamer renders
// into directly, so the guides are painted in a transparent, click-through
// tool window that follows the monitor instead of a child widget (a child
// would be hidden behind the video surface).
class PreviewGuideController final : public QObject {
public:
  enum Guide : int {
    Ratio4x3 = 1 << 0,
    Ratio1x1 = 1 << 1,
    Ratio9x16 = 1 << 2,
    Ratio239 = 1 << 3,
    SafeAreas = 1 << 4,
    Thirds = 1 << 5,
    CenterCross = 1 << 6,
  };

  PreviewGuideController(QMenu *viewMenu, QWidget *editMonitor,
                         QWidget *programMonitor, QObject *parent = nullptr);
  ~PreviewGuideController() override;

  void retranslate();
  // VidDeck 1.29: the OUT 2 / OUT 3 quadrants of the multi-output view take
  // the guides of the ON AIR preview (shown while the quadrants are).
  void addProgramMonitor(QWidget *monitor);
  // VidDeck 1.36.12: counters at the bottom of the ON AIR preview.
  int counterKinds() const;
  void setCounterKindsChanged(std::function<void(int)> callback);
  void setProgramCounters(const QList<PreviewCounterItem> &counters);
  // VidDeck 1.38.0: the guides ticked in the menu (Guide flags).
  int guideFlags() const;
  void setGuidesChanged(std::function<void()> callback);

private:
  void apply();
  void save() const;

  QPointer<QMenu> menu_;
  QAction *editAction_ = nullptr;
  QAction *programAction_ = nullptr;
  QAction *adaptiveAction_ = nullptr;  // VidDeck 1.33.0: lines invert the picture
  QList<QPair<QAction *, Guide>> guideActions_;
  QList<QPair<QAction *, PreviewCounterKind>> counterActions_;
  std::function<void(int)> counterKindsChanged_;
  std::function<void()> guidesChanged_;
  QPointer<QWidget> editOverlay_;
  QPointer<QWidget> programOverlay_;
  QList<QPointer<QWidget>> extraProgramOverlays_;
};

// VidDeck 1.38.0: the drawing shared by the preview windows and the
// preview output (screens / NDI).
void paintPreviewGuideDimming(QPainter &painter, const QRectF &area, int guides);
void paintPreviewGuideLines(QPainter &painter, const QRectF &area, int guides,
                            bool adaptive, qreal lineWidth);
void paintPreviewCounters(QPainter &painter, const QRectF &area,
                          const QList<PreviewCounterItem> &counters, qreal maxValueSize);

} // namespace vtrpon
