#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

class QSettings;
typedef struct _GstElement GstElement;
typedef struct _GstObject GstObject;

namespace vtrpon {
struct GpuPreferences {
  QString adapterId; // Empty selects the Program display's adapter.
  bool softwareDecoding = false;
  bool operator==(const GpuPreferences &) const = default;
};

struct GpuAdapter {
  QString id; // Hardware identity, not the boot-specific DXGI LUID.
  QString name;
  qint64 luid = 0;
};

struct GpuSelection {
  GpuAdapter adapter;
  bool requestedAdapterMissing = false;
  qint64 displayLuid = 0; // Adapter that drives the Program display.
};

GpuPreferences readGpuPreferences(const QSettings &settings);
bool saveGpuPreferences(QSettings &settings, const GpuPreferences &preferences);
void freezeGpuPreferences();
GpuPreferences startupGpuPreferences();
QVector<GpuAdapter> availableGpuAdapters();
GpuSelection selectGpuAdapter(const QVector<GpuAdapter> &adapters,
                              const QString &requestedId, qint64 displayLuid);
// Called at startup, before any media pipeline is created. Never during playback.
void configureVideoDecoders(qint64 adapterLuid, bool softwareOnly);
void publishGpuStatus(const GpuSelection &selection, bool softwareOnly);

// VidDeck 1.23.1: hybrid graphics (integrated + discrete GPU), MUX switches
// and external GPUs.
//
// The GStreamer registry cache stores the D3D11 decoders that the d3d11
// plugin found per GPU (named by DXGI enumeration index, with that GPU's
// codec caps). It is not rebuilt when a GPU or its driver changes, so a
// stale cache can offer decoders for a GPU that is gone or has moved.
// Order-independent: a per-app "Graphics preference" only reorders adapters.
QString gpuFingerprintFromEntries(QStringList entries);
QString gpuHardwareFingerprint();
// Call before gst_init(). Deletes the registry cache when the installed GPUs
// or their drivers changed since the last start (stamp file beside it), so
// GStreamer rescans once. Returns true when the cache was deleted.
bool refreshGstRegistryForGpuChanges(const QString &registryPath);
// One block in the application log: every adapter (LUID, VRAM, driver,
// monitors), the high-performance / power-saving order and the Windows
// per-app graphics preference. Once per process.
void logGpuEnvironment();
bool gpuAdapterPresent(const QVector<GpuAdapter> &adapters, qint64 luid);
// Called by the Program GPU output when its device reports
// GetDeviceRemovedReason() != S_OK (driver update or crash/TDR, external GPU
// unplugged). Thread-safe. Returns the text for the error message.
QString reportGpuDeviceRemoved(long reason);
// For the Controller (GUI thread), for example on a display change, resume
// or a slow timer: non-empty once when the GPU used for the Program output
// was reset or removed, or is no longer enumerated (driver reinstalled or
// restarted, external GPU disconnected). The output cannot recover; offer a
// restart.
QString takeGpuLossDetail();

// Interlaced (field-coded) H.264 and other interlaced streams are decoded in
// software: the GPU decoders fail on some field pictures and the shared
// codec base then crashes the process. Software decoding also gives system
// memory frames, so playbin's deinterlacer can work on them.
// Call on a playbin before it starts (covers its internal decodebin).
void guardInterlacedDecoding(GstElement *playbin);
// Call on a (uri)decodebin that is not inside a playbin.
void guardInterlacedDecodebin(GstElement *decodebin);

// VidDeck 1.23.1: when a GPU decoder fails on a clip, that clip is opened
// again with software decoders only. Set on a playbin before it opens its
// file (requires guardInterlacedDecoding on it); a new playbin starts with
// hardware decoding allowed.
void setSoftwareDecodingOnly(GstElement *playbin, bool softwareOnly);
bool softwareDecodingOnly(GstElement *playbin);
// True when the object (an error message source) or one of its parents is a
// hardware video decoder (d3d11/d3d12/nv/qsv/amf/mf).
bool isHardwareVideoDecoderObject(GstObject *object);
} // namespace vtrpon
