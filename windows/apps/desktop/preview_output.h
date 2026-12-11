#pragma once
// VidDeck 1.38.0: the preview output. The ON AIR (OUT 1) picture with the
// preview counters (and, per destination, the preview guides) goes to PC
// screens and / or its own NDI source. The overlay is drawn into OUT 1's
// frames on the compositor's draw thread, so it runs at OUT 1's frame rate
// and resolution.
#include "preview_counter.h"

#include <QImage>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>

#include <functional>
#include <mutex>
#include <vector>

class QWidget;

namespace vtrpon {

struct PreviewOutputScreen {
  QString screenName;  // QScreen::name()
  bool guides = false;
  bool operator==(const PreviewOutputScreen &) const = default;
};

struct PreviewOutputSettings {
  QList<PreviewOutputScreen> screens;
  bool ndiEnabled = false;
  QString ndiName;  // empty: defaultPreviewNdiName()
  bool ndiGuides = false;
  bool operator==(const PreviewOutputSettings &) const = default;
};

QString defaultPreviewNdiName();
PreviewOutputSettings savedPreviewOutputSettings();
void savePreviewOutputSettings(const PreviewOutputSettings &settings);

// The overlay of variant 0 (counters) / 1 (counters + guides): premultiplied
// BGRA. The GUI paints it; the draw thread reads the part that changed.
// readPreviewOutputOverlay never waits: Busy while the GUI is painting
// (the GPU keeps the previous overlay for that frame).
enum class PreviewOverlayRead { Busy, Absent, Read };
PreviewOverlayRead readPreviewOutputOverlay(
    int variant, const std::function<void(const QImage &image, const QRect &dirty)> &upload);

// The NDI source takes the overlay with guides (read on the draw thread).
bool previewOutputNdiGuides();
void setPreviewOutputNdiGuides(bool guides);

// Internal (preview_output_overlay.cpp): the overlay of one variant.
struct PreviewOverlayStore {
  std::mutex mutex;
  QImage image;
  QRect dirty;
  bool present = false;
};
PreviewOverlayStore &previewOverlayStore(int variant);

struct PreviewOutputTarget {
  quintptr window = 0;  // HWND of a fullscreen preview window
  bool guides = false;
};

class PreviewOutputController final : public QObject {
public:
  using TargetsCallback = std::function<void(const std::vector<PreviewOutputTarget> &)>;
  // controlWindow: screens holding it (or OUT 1) are never used.
  PreviewOutputController(QWidget *controlWindow, TargetsCallback targets,
                          QObject *parent = nullptr);
  ~PreviewOutputController() override;

  void applySettings(const PreviewOutputSettings &settings);
  void setGuides(int guideFlags);
  void setCounters(const QList<PreviewCounterItem> &counters);
  // VidDeck 1.23.0 Audio Only: nothing is shown or sent while suppressed.
  void setSuppressed(bool suppressed);
  // Screens that cannot take the preview (the Controller's, OUT 1's).
  QStringList blockedScreenNames() const;
  // While closing, before the players stop: windows and NDI end here.
  void shutdown();

private:
  void rebuildWindows();
  QString screenLayoutKey() const;
  void repaint(bool full);

  QPointer<QWidget> controlWindow_;
  TargetsCallback targets_;
  PreviewOutputSettings settings_;
  QMap<QString, QPointer<QWidget>> windows_;
  int guideFlags_ = 0;
  QList<PreviewCounterItem> counters_;
  bool suppressed_ = false;
  QString lastLayout_;
  bool started_ = false;
  bool shutDown_ = false;
};

} // namespace vtrpon
