#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>

class QAction;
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

private:
  void apply();
  void save() const;

  QPointer<QMenu> menu_;
  QAction *editAction_ = nullptr;
  QAction *programAction_ = nullptr;
  QAction *adaptiveAction_ = nullptr;  // VidDeck 1.33.0: lines invert the picture
  QList<QPair<QAction *, Guide>> guideActions_;
  QPointer<QWidget> editOverlay_;
  QPointer<QWidget> programOverlay_;
  QList<QPointer<QWidget>> extraProgramOverlays_;
};

} // namespace vtrpon
