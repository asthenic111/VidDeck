// VidDeck 1.38.0: the preview output's overlay, shared by the GUI (which
// paints it) and the compositor's draw thread (which reads it). Kept apart
// from preview_output.cpp so the compositor builds without the GUI side.
#include "preview_output.h"

#include <array>
#include <atomic>

namespace vtrpon {
namespace {
std::atomic_bool g_ndiGuides{false};
}

bool previewOutputNdiGuides() { return g_ndiGuides.load(std::memory_order_relaxed); }
void setPreviewOutputNdiGuides(bool guides) { g_ndiGuides.store(guides, std::memory_order_relaxed); }

PreviewOverlayStore &previewOverlayStore(int variant) {
  static auto *stores = new std::array<PreviewOverlayStore, 2>;
  return (*stores)[variant == 1 ? 1 : 0];
}

PreviewOverlayRead readPreviewOutputOverlay(
    int variant, const std::function<void(const QImage &, const QRect &)> &upload) {
  if (variant < 0 || variant > 1) return PreviewOverlayRead::Absent;
  PreviewOverlayStore &store = previewOverlayStore(variant);
  std::unique_lock lock(store.mutex, std::try_to_lock);
  if (!lock) return PreviewOverlayRead::Busy;
  if (!store.present || store.image.isNull()) return PreviewOverlayRead::Absent;
  upload(store.image, store.dirty);
  store.dirty = QRect();
  return PreviewOverlayRead::Read;
}

} // namespace vtrpon
