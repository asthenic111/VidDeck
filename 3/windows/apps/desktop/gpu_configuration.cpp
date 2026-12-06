#include "gpu_configuration.h"
#include "controller_settings.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QSaveFile>
#include <QSettings>
#include <gst/gst.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace vtrpon {
namespace {
bool isHardwareVideoDecoder(GstElementFactory *factory) {
  if (!factory || !gst_element_factory_list_is_type(factory,
        GstElementFactoryListType(GST_ELEMENT_FACTORY_TYPE_DECODER | GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO)))
    return false;
  const char *name = gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory));
  const char *klass = gst_element_factory_get_metadata(factory, GST_ELEMENT_METADATA_KLASS);
  const QString featureName = QString::fromUtf8(name ? name : "");
  return (klass && QString::fromUtf8(klass).contains(QLatin1StringView("Hardware")))
      || featureName.startsWith(QLatin1StringView("d3d11"))
      || featureName.startsWith(QLatin1StringView("d3d12"))
      || featureName.startsWith(QLatin1StringView("nv"))
      || featureName.startsWith(QLatin1StringView("qsv"))
      || featureName.startsWith(QLatin1StringView("amf"))
      || featureName.startsWith(QLatin1StringView("mf"));
}

bool capsAreInterlaced(GstCaps *caps) {
  if (!caps) return false;
  for (guint i = 0; i < gst_caps_get_size(caps); ++i) {
    const GstStructure *s = gst_caps_get_structure(caps, i);
    // h264parse: "field" when frame_mbs_only_flag is 0 (PAFF / MBAFF).
    const char *structure = gst_structure_get_string(s, "coded-picture-structure");
    if (structure && std::strcmp(structure, "frame") != 0) return true;
    const char *mode = gst_structure_get_string(s, "interlace-mode");
    if (mode && std::strcmp(mode, "progressive") != 0) return true;
  }
  return false;
}

// GstAutoplugSelectResult (decodebin, not in a public header).
constexpr gint kAutoplugTry = 0;
constexpr gint kAutoplugSkip = 2;

GQuark softwareOnlyQuark() {
  static const GQuark quark = g_quark_from_static_string("viddeck-software-decoding-only");
  return quark;
}

gint skipHardwareForInterlaced(GstElement *decodebin, GstPad *, GstCaps *caps,
                               GstElementFactory *factory, gpointer) {
  if (!isHardwareVideoDecoder(factory)) return kAutoplugTry;
  // VidDeck 1.23.1: this clip already failed on a GPU decoder. The flag is
  // on the playbin (a playbin may reuse its uridecodebin for the next file).
  bool softwareOnly = false;
  for (GstObject *object = GST_OBJECT(decodebin); object && !softwareOnly;
       object = GST_OBJECT_PARENT(object))
    softwareOnly = g_object_get_qdata(G_OBJECT(object), softwareOnlyQuark()) != nullptr;
  if (softwareOnly) {
    qInfo().noquote() << "DECODE software only; skipped"
                      << gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory));
    return kAutoplugSkip;
  }
  if (!capsAreInterlaced(caps)) return kAutoplugTry;
  qInfo().noquote() << "INTERLACED_DECODE software; skipped"
                    << gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory));
  return kAutoplugSkip;
}

// VidDeck 1.14.2: some 1080i MP4 files store every field as its own sample.
// Their caps then claim 59.94 interlaced frames per second (119.88 fields),
// so the deinterlacer outputs frames in uneven pairs (8 ms, then 25 ms).
// Real interlaced video never exceeds 30 frames per second: halve such a
// rate on the decoder output and give the buffers the matching duration.
struct FieldRateFix {
  std::atomic<GstClockTime> frameDuration{GST_CLOCK_TIME_NONE};
};

GstPadProbeReturn fixFieldRate(GstPad *, GstPadProbeInfo *info, gpointer data) {
  auto *fix = static_cast<FieldRateFix *>(data);
  if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER) {
    const GstClockTime duration = fix->frameDuration.load();
    if (!GST_CLOCK_TIME_IS_VALID(duration)) return GST_PAD_PROBE_OK;
    GstBuffer *buffer = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(info));
    GST_BUFFER_DURATION(buffer) = duration;
    GST_PAD_PROBE_INFO_DATA(info) = buffer;
    return GST_PAD_PROBE_OK;
  }
  GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
  if (!event || GST_EVENT_TYPE(event) != GST_EVENT_CAPS) return GST_PAD_PROBE_OK;
  GstCaps *caps = nullptr;
  gst_event_parse_caps(event, &caps);
  const GstStructure *s = caps && gst_caps_get_size(caps) ? gst_caps_get_structure(caps, 0) : nullptr;
  fix->frameDuration.store(GST_CLOCK_TIME_NONE);
  if (!s) return GST_PAD_PROBE_OK;
  const char *mode = gst_structure_get_string(s, "interlace-mode");
  int n = 0, d = 0, height = 0;
  if (!mode || std::strcmp(mode, "progressive") == 0
      || !gst_structure_get_fraction(s, "framerate", &n, &d) || n <= 0 || d <= 0
      || !gst_structure_get_int(s, "height", &height) || height < 480
      || double(n) / d <= 31.0)
    return GST_PAD_PROBE_OK;
  GstCaps *fixed = gst_caps_copy(caps);
  gst_caps_set_simple(fixed, "framerate", gst_fraction_get_type(), n, d * 2, nullptr);
  fix->frameDuration.store(gst_util_uint64_scale_int(GST_SECOND, d * 2, n));
  qInfo().noquote() << "INTERLACED_DECODE field rate" << n << "/" << d << "-> frame rate" << n << "/" << d * 2;
  gst_event_unref(event);
  GST_PAD_PROBE_INFO_DATA(info) = gst_event_new_caps(fixed);
  gst_caps_unref(fixed);
  return GST_PAD_PROBE_OK;
}

void watchVideoDecoder(GstBin *, GstBin *, GstElement *element, gpointer) {
  GstElementFactory *factory = element ? gst_element_get_factory(element) : nullptr;
  const char *klass = factory ? gst_element_factory_get_metadata(factory, GST_ELEMENT_METADATA_KLASS) : nullptr;
  if (!klass || !std::strstr(klass, "Decoder") || !std::strstr(klass, "Video")) return;
  GstPad *pad = gst_element_get_static_pad(element, "src");
  if (!pad) return;
  gst_pad_add_probe(pad, GstPadProbeType(GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM | GST_PAD_PROBE_TYPE_BUFFER),
                    fixFieldRate, new FieldRateFix,
                    [](gpointer data) { delete static_cast<FieldRateFix *>(data); });
  gst_object_unref(pad);
}

void attachToDecodebin(GstElement *, GstElement *element, gpointer) {
  GstElementFactory *factory = element ? gst_element_get_factory(element) : nullptr;
  const char *name = factory ? gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)) : nullptr;
  if (name && std::strcmp(name, "uridecodebin") == 0) guardInterlacedDecodebin(element);
}
} // namespace

void guardInterlacedDecodebin(GstElement *decodebin) {
  if (!decodebin) return;
  g_signal_connect(decodebin, "autoplug-select", G_CALLBACK(skipHardwareForInterlaced), nullptr);
  if (GST_IS_BIN(decodebin))
    g_signal_connect(decodebin, "deep-element-added", G_CALLBACK(watchVideoDecoder), nullptr);
}

void guardInterlacedDecoding(GstElement *playbin) {
  if (!playbin) return;
  g_signal_connect(playbin, "element-setup", G_CALLBACK(attachToDecodebin), nullptr);
}

void setSoftwareDecodingOnly(GstElement *playbin, bool softwareOnly) {
  if (playbin)
    g_object_set_qdata(G_OBJECT(playbin), softwareOnlyQuark(), softwareOnly ? GINT_TO_POINTER(1) : nullptr);
}

bool softwareDecodingOnly(GstElement *playbin) {
  return playbin && g_object_get_qdata(G_OBJECT(playbin), softwareOnlyQuark());
}

bool isHardwareVideoDecoderObject(GstObject *object) {
  for (GstObject *current = object; current; current = GST_OBJECT_PARENT(current)) {
    if (GST_IS_ELEMENT(current) && isHardwareVideoDecoder(gst_element_get_factory(GST_ELEMENT(current))))
      return true;
  }
  return false;
}

GpuPreferences readGpuPreferences(const QSettings &settings) {
  return {settings.value(QStringLiteral("video/gpuAdapterId")).toString(),
          settings.value(QStringLiteral("video/softwareDecoding"), false).toBool()};
}

bool saveGpuPreferences(QSettings &settings, const GpuPreferences &preferences) {
  settings.sync();
  if (settings.status() != QSettings::NoError || !settings.isWritable()) return false;
  const auto previous = readGpuPreferences(settings);
  settings.setValue(QStringLiteral("video/gpuAdapterId"), preferences.adapterId);
  settings.setValue(QStringLiteral("video/softwareDecoding"), preferences.softwareDecoding);
  settings.sync();
  if (settings.status() == QSettings::NoError) return true;
  settings.setValue(QStringLiteral("video/gpuAdapterId"), previous.adapterId);
  settings.setValue(QStringLiteral("video/softwareDecoding"), previous.softwareDecoding);
  settings.sync();
  return false;
}

void freezeGpuPreferences() {
  auto *app = QCoreApplication::instance();
  if (!app || app->property("gpu.preferencesFrozen").toBool()) return;
  const auto settings = makeControllerSettings();
  const auto preferences = readGpuPreferences(settings);
  app->setProperty("gpu.startupAdapterId", preferences.adapterId);
  app->setProperty("gpu.startupSoftwareDecoding", preferences.softwareDecoding);
  app->setProperty("gpu.preferencesFrozen", true);
}

GpuPreferences startupGpuPreferences() {
  freezeGpuPreferences();
  const auto *app = QCoreApplication::instance();
  if (!app) return {};
  return {app->property("gpu.startupAdapterId").toString(),
          app->property("gpu.startupSoftwareDecoding").toBool()};
}

QVector<GpuAdapter> availableGpuAdapters() {
  QVector<GpuAdapter> result;
  using Microsoft::WRL::ComPtr;
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return result;
  QHash<QString, int> occurrences;
  for (UINT index = 0;; ++index) {
    ComPtr<IDXGIAdapter1> adapter;
    const HRESULT hr = factory->EnumAdapters1(index, &adapter);
    if (hr == DXGI_ERROR_NOT_FOUND) break;
    if (FAILED(hr)) break;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
    const QString hardware = QStringLiteral("%1:%2:%3:%4")
        .arg(desc.VendorId, 4, 16, QLatin1Char('0'))
        .arg(desc.DeviceId, 4, 16, QLatin1Char('0'))
        .arg(desc.SubSysId, 8, 16, QLatin1Char('0'))
        .arg(desc.Revision, 2, 16, QLatin1Char('0'));
    const int occurrence = occurrences[hardware]++;
    const quint64 bits = (quint64(quint32(desc.AdapterLuid.HighPart)) << 32)
        | desc.AdapterLuid.LowPart;
    result.push_back({hardware + QStringLiteral(":%1").arg(occurrence),
                      QString::fromWCharArray(desc.Description), qint64(bits)});
  }
  return result;
}

GpuSelection selectGpuAdapter(const QVector<GpuAdapter> &adapters,
                              const QString &requestedId, qint64 displayLuid) {
  for (const auto &adapter : adapters)
    if (!requestedId.isEmpty() && adapter.id == requestedId) return {adapter, false, displayLuid};
  for (const auto &adapter : adapters)
    if (adapter.luid == displayLuid) return {adapter, !requestedId.isEmpty(), displayLuid};
  // Do not silently render on an unrelated GPU if the display disappeared.
  return {{}, !requestedId.isEmpty(), displayLuid};
}

void configureVideoDecoders(qint64 adapterLuid, bool softwareOnly) {
  // VidDeck 1.23.1: load the d3d11 plugin before listing decoders. Loading
  // registers the decoders of GPUs that the registry cache does not know
  // (an external GPU, a MUX switch, a different adapter order) with their
  // default ranks; listed first, they would keep those ranks and could
  // decode on a GPU other than the Program output's.
  if (GstPlugin *d3d11 = gst_plugin_load_by_name("d3d11")) gst_object_unref(d3d11);
  GList *features = gst_registry_get_feature_list(gst_registry_get(), GST_TYPE_ELEMENT_FACTORY);
  for (GList *it = features; it; it = it->next) {
    auto *factory = GST_ELEMENT_FACTORY(it->data);
    if (!gst_element_factory_list_is_type(factory,
          GstElementFactoryListType(GST_ELEMENT_FACTORY_TYPE_DECODER | GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO))) continue;
    const char *name = gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory));
    const char *klass = gst_element_factory_get_metadata(factory, GST_ELEMENT_METADATA_KLASS);
    const QString featureName = QString::fromUtf8(name);
    const bool d3d11 = featureName.startsWith(QLatin1StringView("d3d11"));
    const bool hardware = (klass && QString::fromUtf8(klass).contains(QLatin1StringView("Hardware")))
        || d3d11 || featureName.startsWith(QLatin1StringView("d3d12"))
        || featureName.startsWith(QLatin1StringView("nv"))
        || featureName.startsWith(QLatin1StringView("qsv"))
        || featureName.startsWith(QLatin1StringView("amf"))
        || featureName.startsWith(QLatin1StringView("mf"));
    if (!hardware) continue; // Software codecs remain available as fallback.
    bool compatible = false;
    if (d3d11 && !softwareOnly) {
      GstElement *decoder = gst_element_factory_create(factory, nullptr);
      if (decoder) {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(decoder), "adapter-luid")) {
          gint64 luid = 0;
          g_object_get(decoder, "adapter-luid", &luid, nullptr);
          compatible = luid == adapterLuid;
        }
        gst_object_unref(decoder);
      }
    }
    const guint rank = compatible ? GST_RANK_PRIMARY + 256 : GST_RANK_NONE;
    gst_plugin_feature_set_rank(GST_PLUGIN_FEATURE(factory), rank);
    qInfo().noquote() << "GPU_DECODER" << name << "rank=" << rank;
  }
  gst_plugin_feature_list_free(features);
}

void publishGpuStatus(const GpuSelection &selection, bool softwareOnly) {
  if (auto *app = QCoreApplication::instance()) {
    app->setProperty("gpu.activeName", selection.adapter.name);
    app->setProperty("gpu.activeAdapterId", selection.adapter.id);
    app->setProperty("gpu.activeSoftwareDecoding", softwareOnly);
    app->setProperty("gpu.requestedAdapterMissing", selection.requestedAdapterMissing);
    app->setProperty("gpu.activeLuid", selection.adapter.luid);
  }
  qInfo().noquote() << "GPU_SELECTED" << selection.adapter.name
                    << "id=" << selection.adapter.id << "luid=" << selection.adapter.luid
                    << "softwareDecoding=" << softwareOnly
                    << "missingAdapterFallback=" << selection.requestedAdapterMissing
                    << "displayLuid=" << selection.displayLuid
                    // Rendering on a GPU that does not drive the display:
                    // Windows copies every frame across GPUs.
                    << "crossAdapterPresent=" << (selection.displayLuid != selection.adapter.luid);
}

QString gpuFingerprintFromEntries(QStringList entries) {
  entries.sort();
  return entries.join(QLatin1Char('\n'));
}

bool gpuAdapterPresent(const QVector<GpuAdapter> &adapters, qint64 luid) {
  for (const auto &adapter : adapters)
    if (adapter.luid == luid) return true;
  return false;
}

namespace {
QString hexLuid(const LUID &luid) {
  return QStringLiteral("0x%1%2")
      .arg(quint32(luid.HighPart), 8, 16, QLatin1Char('0'))
      .arg(quint32(luid.LowPart), 8, 16, QLatin1Char('0'));
}

QString driverVersion(IDXGIAdapter1 *adapter) {
  LARGE_INTEGER version{};
  if (FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) return {};
  const quint64 v = quint64(version.QuadPart);
  return QStringLiteral("%1.%2.%3.%4").arg(v >> 48).arg((v >> 32) & 0xffff)
      .arg((v >> 16) & 0xffff).arg(v & 0xffff);
}

QString adapterName(IDXGIAdapter1 *adapter) {
  DXGI_ADAPTER_DESC1 desc{};
  if (!adapter || FAILED(adapter->GetDesc1(&desc))) return QStringLiteral("-");
  return QString::fromWCharArray(desc.Description) + QLatin1Char(' ') + hexLuid(desc.AdapterLuid);
}

std::mutex &lossMutex() {
  static std::mutex mutex;
  return mutex;
}
QString &deviceRemovedDetail() {
  static QString detail;
  return detail;
}
} // namespace

QString gpuHardwareFingerprint() {
  QStringList entries;
  using Microsoft::WRL::ComPtr;
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
  for (UINT index = 0;; ++index) {
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapters1(index, &adapter))) break;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
    // No LUID: it changes at every boot.
    entries << QStringLiteral("%1:%2:%3:%4 %5 driver=%6")
        .arg(desc.VendorId, 4, 16, QLatin1Char('0'))
        .arg(desc.DeviceId, 4, 16, QLatin1Char('0'))
        .arg(desc.SubSysId, 8, 16, QLatin1Char('0'))
        .arg(desc.Revision, 2, 16, QLatin1Char('0'))
        .arg(QString::fromWCharArray(desc.Description), driverVersion(adapter.Get()));
  }
  return gpuFingerprintFromEntries(entries);
}

bool refreshGstRegistryForGpuChanges(const QString &registryPath) {
  const QString current = gpuHardwareFingerprint();
  if (current.isEmpty() || registryPath.isEmpty()) return false;
  const QString stampPath = registryPath + QStringLiteral(".gpu");
  QString previous;
  bool hadStamp = false;
  {
    QFile stamp(stampPath);
    if (stamp.open(QIODevice::ReadOnly)) {
      hadStamp = true;
      previous = QString::fromUtf8(stamp.readAll()).trimmed();
    }
  }
  if (hadStamp && previous == current.trimmed()) return false;
  // Without a stamp (first start of this version) keep the cache: it was
  // most likely built for the same GPUs, and a full rescan is slow.
  bool removed = false;
  if (hadStamp && QFile::exists(registryPath)) {
    if (!QFile::remove(registryPath)) return false; // Retry at the next start.
    removed = true;
  }
  QSaveFile stamp(stampPath);
  if (stamp.open(QIODevice::WriteOnly)) {
    stamp.write(current.toUtf8());
    stamp.commit();
  }
  if (auto *app = QCoreApplication::instance())
    app->setProperty("gpu.registryRefreshed", removed);
  return removed;
}

void logGpuEnvironment() {
  static std::atomic_bool logged{false};
  if (logged.exchange(true)) return;
  using Microsoft::WRL::ComPtr;
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    qWarning().noquote() << "GPU_ENV DXGI factory unavailable";
    return;
  }
  int hardware = 0;
  for (UINT index = 0;; ++index) {
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapters1(index, &adapter))) break;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc))) continue;
    const bool software = desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE;
    if (!software) ++hardware;
    QStringList outputs;
    for (UINT outputIndex = 0;; ++outputIndex) {
      ComPtr<IDXGIOutput> output;
      if (FAILED(adapter->EnumOutputs(outputIndex, &output))) break;
      DXGI_OUTPUT_DESC outputDesc{};
      if (FAILED(output->GetDesc(&outputDesc))) continue;
      const RECT &r = outputDesc.DesktopCoordinates;
      outputs << QStringLiteral("%1 %2x%3@%4,%5").arg(QString::fromWCharArray(outputDesc.DeviceName))
                     .arg(r.right - r.left).arg(r.bottom - r.top).arg(r.left).arg(r.top);
    }
    qInfo().noquote() << QStringLiteral("GPU_ADAPTER #%1 \"%2\" vendor=0x%3 device=0x%4 luid=%5 "
                                        "vram=%6MB shared=%7MB driver=%8%9 outputs=[%10]")
        .arg(index).arg(QString::fromWCharArray(desc.Description))
        .arg(desc.VendorId, 4, 16, QLatin1Char('0')).arg(desc.DeviceId, 4, 16, QLatin1Char('0'))
        .arg(hexLuid(desc.AdapterLuid))
        .arg(quint64(desc.DedicatedVideoMemory) / (1024 * 1024))
        .arg(quint64(desc.SharedSystemMemory) / (1024 * 1024))
        .arg(driverVersion(adapter.Get()), software ? QStringLiteral(" software") : QString())
        .arg(outputs.join(QStringLiteral(", ")));
  }
  // Which GPU Windows treats as high performance / power saving. VidDeck
  // does not use this order: the Program output follows its display's GPU
  // unless one is chosen in Settings.
  QString highPerformance = QStringLiteral("-"), minimumPower = QStringLiteral("-");
  ComPtr<IDXGIFactory6> factory6;
  if (SUCCEEDED(factory.As(&factory6))) {
    ComPtr<IDXGIAdapter1> adapter;
    if (SUCCEEDED(factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                       IID_PPV_ARGS(&adapter))))
      highPerformance = adapterName(adapter.Get());
    adapter.Reset();
    if (SUCCEEDED(factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_MINIMUM_POWER,
                                                       IID_PPV_ARGS(&adapter))))
      minimumPower = adapterName(adapter.Get());
  }
  // Settings > System > Display > Graphics (per executable path).
  QString windowsPreference = QStringLiteral("none");
  wchar_t path[MAX_PATH * 2] = {};
  const DWORD length = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
  if (length > 0 && length < std::size(path)) {
    wchar_t value[256] = {};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", path,
                     RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS)
      windowsPreference = QString::fromWCharArray(value);
  }
  const auto *app = QCoreApplication::instance();
  qInfo().noquote() << "GPU_ENV hardwareAdapters=" << hardware
                    << "hybrid=" << (hardware > 1)
                    << "highPerformance=" << highPerformance
                    << "minimumPower=" << minimumPower
                    << "windowsGraphicsPreference=" << windowsPreference
                    << "registryRebuiltForGpuChange="
                    << (app && app->property("gpu.registryRefreshed").toBool());
}

QString reportGpuDeviceRemoved(long reason) {
  const QString detail = QStringLiteral(
      "The GPU used for the ON AIR output was reset or removed (0x%1). This happens after "
      "a GPU driver update or crash (TDR), or when an external GPU is disconnected. "
      "Restart VidDeck.").arg(quint32(reason), 8, 16, QLatin1Char('0'));
  qWarning().noquote() << "GPU_DEVICE_REMOVED reason=" << QStringLiteral("0x%1")
                              .arg(quint32(reason), 8, 16, QLatin1Char('0'));
  std::scoped_lock lock(lossMutex());
  if (deviceRemovedDetail().isEmpty()) deviceRemovedDetail() = detail;
  return detail;
}

QString takeGpuLossDetail() {
  auto *app = QCoreApplication::instance();
  if (!app || app->property("gpu.lossReported").toBool()) return {};
  QString detail;
  {
    std::scoped_lock lock(lossMutex());
    detail = deviceRemovedDetail();
  }
  const qint64 luid = app->property("gpu.activeLuid").toLongLong();
  if (detail.isEmpty() && luid != 0 && !gpuAdapterPresent(availableGpuAdapters(), luid)) {
    detail = QStringLiteral("The GPU used for the ON AIR output (%1) is no longer available: its "
                            "driver was updated or restarted, or the GPU was disconnected. "
                            "Restart VidDeck.").arg(app->property("gpu.activeName").toString());
    qWarning().noquote() << "GPU_ADAPTER_LOST luid=" << luid;
  }
  if (detail.isEmpty()) return {};
  app->setProperty("gpu.lossReported", true);
  return detail;
}
} // namespace vtrpon
