#include <QCoreApplication>
#include "system_load_widget.h"
#include "controller_scaling.h"
#include "language_text.h"
#include "footer_tooltip.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QThread>
#include <QHash>
#include <QMap>
#include <QStringList>
#include <QElapsedTimer>
#include <QStyle>
#include <array>
#include <algorithm>
#include <cmath>
#include <vector>

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>

namespace {
// CPU, GPU, RAM, VRAM, DISK. System DISK is the busiest physical disk's
// active time (%); process DISK is this app's read + write rate (MB/s).
constexpr size_t kMetricCount = 5;
constexpr size_t kDiskMetric = 4;
using Values = std::array<double, kMetricCount>;
struct LoadSnapshot {
  Values system{-1, -1, -1, -1, -1};
  Values process{-1, -1, -1, -1, -1};
  QString diskDetail; // one line per physical disk
};

void setLoadWarning(QLabel *label, bool warning) {
  if (label->property("loadWarning").toBool() == warning) return;
  label->setProperty("loadWarning", warning);
  label->style()->unpolish(label);
  label->style()->polish(label);
  label->update();
}

// VidDeck 1.39.5: a footer value keeps one width whatever its number.
void fixWidth(QLabel *label, const QString &widest) {
  const int width = label->fontMetrics().horizontalAdvance(widest) + vtrpon::scalePx(4);
  if (label->minimumWidth() != width || label->maximumWidth() != width) label->setFixedWidth(width);
}

void setTip(QLabel *label, const QString &tip) {
  if (label->toolTip() != tip) label->setToolTip(tip);
}

// VidDeck 1.36.1: one compact label per metric, "CPU 12/3%" = whole PC /
// VidDeck (DISK: PC active time; VidDeck's MB/s is in the tooltip). A PC
// value of 90% or more turns that metric red (cleared below 85%).
void renderLoadSnapshot(const std::array<QLabel *, kMetricCount> &labels,
                        const std::array<QString, kMetricCount> &names,
                        const LoadSnapshot &snapshot) {
  const auto number = [](double value) {
    return value >= 0 && std::isfinite(value)
        ? QString::number(std::clamp(value, 0.0, 100.0), 'f', 0) : QStringLiteral("--");
  };
  for (size_t metric = 0; metric < kMetricCount; ++metric) {
    QLabel *label = labels[metric];
    const double pc = snapshot.system[metric];
    const double app = snapshot.process[metric];
    const bool available = pc >= 0 && std::isfinite(pc);
    setLoadWarning(label, available &&
        (pc >= 90.0 || (label->property("loadWarning").toBool() && pc >= 85.0)));
    fixWidth(label, names[metric] + (metric == kDiskMetric ? QStringLiteral(" 100%")
                                                           : QStringLiteral(" 100/100%")));
    if (metric == kDiskMetric) {
      label->setText(names[metric] + QLatin1Char(' ') + number(pc) + QLatin1Char('%'));
      const QString appRate = app >= 0 && std::isfinite(app)
          ? QString::number(app, 'f', 1) : QStringLiteral("--");
      // VidDeck 1.39.5: the same pop-up layout as the rest of the footer.
      const QString tip = vtrpon::footerTooltip(
          names[metric],
          {vtrpon::uiText("system_load.pc") + QStringLiteral(" %1%").arg(number(pc)),
           vtrpon::uiText("system_load.process_disk_tooltip")
               + QStringLiteral(": %1 MB/s").arg(appRate),
           snapshot.diskDetail},
          vtrpon::uiText("system_load.disk_tooltip"));
      if (label->toolTip() != tip) label->setToolTip(tip);
      continue;
    }
    label->setText(names[metric] + QLatin1Char(' ') + number(pc) + QLatin1Char('/')
                   + number(app) + QLatin1Char('%'));
    const QString tip = vtrpon::footerTooltip(
        names[metric], {vtrpon::uiText("footer.tip.pair").arg(number(pc), number(app))},
        vtrpon::uiText("system_load.description") + QLatin1Char('\n')
            + vtrpon::uiText("system_load.pair_note").arg(QCoreApplication::applicationVersion()));
    if (label->toolTip() != tip) label->setToolTip(tip);
  }
}

class Sampler {
public:
  Sampler() {
    sampleProcessCpu();
    if (PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS) {
      PdhAddEnglishCounterW(query_, L"\\Processor(_Total)\\% Processor Time", 0, &cpu_);
      PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpu_);
      PdhAddEnglishCounterW(query_, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &memory_);
      PdhAddEnglishCounterW(query_, L"\\GPU Adapter Memory(*)\\Shared Usage", 0, &sharedMemory_);
      PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(*)\\% Idle Time", 0, &diskIdle_);
      PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(*)\\Disk Read Bytes/sec", 0, &diskRead_);
      PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(*)\\Disk Write Bytes/sec", 0, &diskWrite_);
      PdhCollectQueryData(query_);
    }
  }
  ~Sampler() { if (query_) PdhCloseQuery(query_); }

  // Busiest physical disk (Task Manager "active time") and per-disk detail.
  void sampleDisks(bool collected, LoadSnapshot &snapshot) {
    if (!collected) return;
    QMap<QString, double> active, readRate, writeRate;
    const auto physical = [](const QString &name) { return name != QStringLiteral("_Total"); };
    const bool available = read(diskIdle_, [&](const QString &name, double idle) {
      if (physical(name)) active[name] = std::clamp(100.0 - idle, 0.0, 100.0);
    });
    read(diskRead_, [&](const QString &name, double v) { if (physical(name)) readRate[name] = v; });
    read(diskWrite_, [&](const QString &name, double v) { if (physical(name)) writeRate[name] = v; });
    if (!available || active.isEmpty()) return;
    QStringList lines;
    double busiest = 0;
    for (auto it = active.cbegin(); it != active.cend(); ++it) {
      busiest = std::max(busiest, it.value());
      lines << QStringLiteral("%1: %2%  R %3 MB/s  W %4 MB/s")
                   .arg(it.key())
                   .arg(it.value(), 0, 'f', 1)
                   .arg(readRate.value(it.key()) / 1.0e6, 0, 'f', 1)
                   .arg(writeRate.value(it.key()) / 1.0e6, 0, 'f', 1);
    }
    snapshot.system[kDiskMetric] = busiest;
    snapshot.diskDetail = lines.join(QLatin1Char('\n'));
  }

  // This process: read + write bytes per second (files and devices).
  double sampleProcessDisk() {
    IO_COUNTERS io{};
    if (!GetProcessIoCounters(GetCurrentProcess(), &io)) {
      ioClock_.invalidate();
      return -1;
    }
    const quint64 bytes = io.ReadTransferCount + io.WriteTransferCount;
    double result = -1;
    if (ioClock_.isValid()) {
      const qint64 elapsed = ioClock_.nsecsElapsed();
      if (elapsed > 0 && bytes >= previousIoBytes_)
        result = (bytes - previousIoBytes_) / 1.0e6 * 1.0e9 / elapsed;
    }
    ioClock_.start();
    previousIoBytes_ = bytes;
    return result;
  }

  LoadSnapshot sample() {
    LoadSnapshot snapshot;
    auto &values = snapshot.system;
    auto &process = snapshot.process;
    process[0] = sampleProcessCpu();
    process[kDiskMetric] = sampleProcessDisk();
    MEMORYSTATUSEX ram{};
    ram.dwLength = sizeof(ram);
    if (GlobalMemoryStatusEx(&ram) && ram.ullTotalPhys) {
      values[2] = 100.0 * (ram.ullTotalPhys - ram.ullAvailPhys) / ram.ullTotalPhys;
      PROCESS_MEMORY_COUNTERS counters{};
      if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        process[2] = 100.0 * counters.WorkingSetSize / ram.ullTotalPhys;
    }
    const bool collected = query_ && PdhCollectQueryData(query_) == ERROR_SUCCESS;
    PDH_FMT_COUNTERVALUE cpu{};
    if (collected && cpu_ && PdhGetFormattedCounterValue(cpu_, PDH_FMT_DOUBLE, nullptr, &cpu) == ERROR_SUCCESS
        && valid(cpu.CStatus)) values[0] = cpu.doubleValue;
    sampleDisks(collected, snapshot);

    // Sum processes sharing the same physical engine, then take the busiest engine.
    QHash<QString, double> engines;
    QHash<QString, double> processEngines;
    const QString processPrefix = QStringLiteral("pid_%1_").arg(GetCurrentProcessId());
    const bool gpuAvailable = collected && read(gpu_, [&](const QString &name, double value) {
      const auto luid = name.indexOf(QStringLiteral("luid_"));
      if (luid >= 0) {
        engines[name.mid(luid)] += value;
        if (name.startsWith(processPrefix)) processEngines[name.mid(luid)] += value;
      }
    });
    for (double value : engines) values[1] = std::max(values[1], value);
    if (gpuAvailable) {
      process[1] = 0;
      for (double value : processEngines) process[1] = std::max(process[1], value);
    }

    // Match dedicated usage to DXGI adapters; shared system RAM is not VRAM.
    // VidDeck 1.36.2: except on integrated GPUs (Intel Iris Xe: 128 MB
    // "dedicated"), where video memory is the shared system RAM. There the
    // dedicated size made VidDeck's own VRAM read 100% while it used well
    // under a GB; count dedicated + shared usage against dedicated + shared.
    QHash<QString, double> usage, sharedUsage;
    if (collected) {
      read(memory_, [&usage](const QString &name, double value) { usage[name.toLower()] = value; });
      read(sharedMemory_, [&sharedUsage](const QString &name, double value) {
        sharedUsage[name.toLower()] = value;
      });
    }
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    double total = 0, used = 0, processUsed = 0;
    bool complete = true;
    bool processComplete = true;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
      for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        const HRESULT result = factory->EnumAdapters1(i, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(result)) { complete = processComplete = false; break; }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) { complete = processComplete = false; break; }
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || !desc.DedicatedVideoMemory) continue;
        const QString key = QStringLiteral("luid_0x%1_0x%2_phys_0")
            .arg(static_cast<quint32>(desc.AdapterLuid.HighPart), 8, 16, QLatin1Char('0'))
            .arg(desc.AdapterLuid.LowPart, 8, 16, QLatin1Char('0'));
        // DXGI reports the calling process, not all processes on the adapter.
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        DXGI_QUERY_VIDEO_MEMORY_INFO memoryInfo{};
        const bool processKnown = SUCCEEDED(adapter.As(&adapter3)) &&
            SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memoryInfo));
        // Integrated: the OS gives far more "local" memory than is dedicated.
        const bool integrated = processKnown
            && double(memoryInfo.Budget) > 1.5 * double(desc.DedicatedVideoMemory);
        total += double(desc.DedicatedVideoMemory) + (integrated ? double(desc.SharedSystemMemory) : 0.0);
        if (!usage.contains(key)) complete = false;
        else used += usage.value(key) + (integrated ? sharedUsage.value(key) : 0.0);
        if (processKnown) processUsed += double(memoryInfo.CurrentUsage);
        else processComplete = false;
      }
      if (complete && total > 0) values[3] = 100.0 * used / total;
      if (processComplete && total > 0) process[3] = 100.0 * processUsed / total;
    }
    return snapshot;
  }

private:
  double sampleProcessCpu() {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
      cpuClock_.invalidate();
      return -1;
    }
    const auto ticks = [](const FILETIME &time) {
      return (static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    const quint64 current = ticks(kernel) + ticks(user);
    double result = -1;
    const DWORD processors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (cpuClock_.isValid()) {
      const qint64 elapsed = cpuClock_.nsecsElapsed();
      if (elapsed > 0 && processors && current >= previousCpuTicks_)
        result = 100.0 * (current - previousCpuTicks_) * 100.0 / elapsed / processors;
    }
    cpuClock_.start();
    previousCpuTicks_ = current;
    return result;
  }
  static bool valid(DWORD status) {
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
  }
  template<typename Callback> bool read(PDH_HCOUNTER counter, Callback callback) {
    if (!counter) return false;
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA)
      return false;
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> buffer(
        (bytes + sizeof(PDH_FMT_COUNTERVALUE_ITEM_W) - 1) / sizeof(PDH_FMT_COUNTERVALUE_ITEM_W));
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, buffer.data()) != ERROR_SUCCESS)
      return false;
    bool available = false;
    for (DWORD i = 0; i < count; ++i) {
      const auto &item = buffer[i];
      if (valid(item.FmtValue.CStatus) && std::isfinite(item.FmtValue.doubleValue)) {
        available = true;
        callback(QString::fromWCharArray(item.szName), std::max(0.0, item.FmtValue.doubleValue));
      }
    }
    return available;
  }
  QElapsedTimer cpuClock_;
  quint64 previousCpuTicks_ = 0;
  QElapsedTimer ioClock_;
  quint64 previousIoBytes_ = 0;
  PDH_HQUERY query_ = nullptr;
  PDH_HCOUNTER cpu_ = nullptr, gpu_ = nullptr, memory_ = nullptr, sharedMemory_ = nullptr;
  PDH_HCOUNTER diskIdle_ = nullptr, diskRead_ = nullptr, diskWrite_ = nullptr;
};
} // namespace

SystemLoadWidget::SystemLoadWidget(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("systemLoadWidget"));
  auto *layout = new QHBoxLayout(this);
  layout->setContentsMargins(vtrpon::scalePx(8), 0, vtrpon::scalePx(12), 0);
  layout->setSpacing(vtrpon::scalePx(10));
  const std::array<QString, kMetricCount> names{QStringLiteral("CPU"), QStringLiteral("GPU"),
                                   QStringLiteral("RAM"), QStringLiteral("VRAM"),
                                   QStringLiteral("DISK")};
  std::array<QLabel *, kMetricCount> labels{};
  for (size_t i = 0; i < labels.size(); ++i) {
    labels[i] = new QLabel(this);
    labels[i]->setObjectName(QStringLiteral("systemLoad") + names[i]);
    // VidDeck 1.39.5: fixed widths, so a changing number never moves the
    // items beside it.
    fixWidth(labels[i], names[i] + (i == kDiskMetric ? QStringLiteral(" 100%")
                                                     : QStringLiteral(" 100/100%")));
    vtrpon::installFooterTooltip(labels[i]);
    layout->addWidget(labels[i]);
  }
  layout->addSpacing(vtrpon::scalePx(6));
  layout->addWidget(new QLabel(QStringLiteral("|"), this));
  layout->addSpacing(vtrpon::scalePx(6));
  fullscreenOutput_ = new QLabel(this);
  fullscreenOutput_->setObjectName(QStringLiteral("fullscreenOutputStatus"));
  layout->addWidget(fullscreenOutput_);
  layout->addSpacing(vtrpon::scalePx(8));
  previewOutput_ = new QLabel(this);
  previewOutput_->setObjectName(QStringLiteral("previewOutputStatus"));
  layout->addWidget(previewOutput_);
  // VidDeck 1.39.5: IO Δ last, and its place kept while it is hidden, so
  // showing it moves nothing.
  for (QLabel **label : {&avSync_, &frameDrops_, &ioSync_}) {
    layout->addSpacing(vtrpon::scalePx(8));
    *label = new QLabel(this);
    layout->addWidget(*label);
  }
  avSync_->setObjectName(QStringLiteral("avSyncStatus"));
  ioSync_->setObjectName(QStringLiteral("ioSyncStatus"));
  frameDrops_->setObjectName(QStringLiteral("frameDropStatus"));
  QSizePolicy keepPlace = ioSync_->sizePolicy();
  keepPlace.setRetainSizeWhenHidden(true);
  ioSync_->setSizePolicy(keepPlace);
  for (QLabel *label : {fullscreenOutput_, previewOutput_, avSync_, ioSync_, frameDrops_})
    vtrpon::installFooterTooltip(label);
  setPlayoutHealth({});
  setFullscreenOutput(0, {});
  renderLoadSnapshot(labels, names, LoadSnapshot{});
  sampler_ = QThread::create([this, labels, names] {
    Sampler sampler;
    while (!QThread::currentThread()->isInterruptionRequested()) {
      for (int i = 0; i < 10 && !QThread::currentThread()->isInterruptionRequested(); ++i)
        QThread::msleep(100);
      if (QThread::currentThread()->isInterruptionRequested()) break;
      LoadSnapshot snapshot;
      snapshot = sampler.sample();
      QMetaObject::invokeMethod(this, [labels, names, snapshot] {
        renderLoadSnapshot(labels, names, snapshot);
      }, Qt::QueuedConnection);
    }
  });
  sampler_->start();
}

void SystemLoadWidget::setFullscreenOutput(quint64 presentedFrames,
                                           const QSize &resolution) {
  double fps = -1;
  if (!resolution.isEmpty()) {
    if (fullscreenClock_.isValid() && resolution == fullscreenResolution_
        && presentedFrames >= previousPresentedFrames_) {
      const qint64 elapsed = fullscreenClock_.nsecsElapsed();
      if (elapsed > 0)
        fps = static_cast<double>(presentedFrames - previousPresentedFrames_)
            * 1.0e9 / elapsed;
    }
    fullscreenClock_.start();
  } else {
    fullscreenClock_.invalidate();
  }
  previousPresentedFrames_ = presentedFrames;
  fullscreenResolution_ = resolution;

  const QString format = vtrpon::uiText("system_load.fullscreen");
  const QString unavailable = QStringLiteral("--");
  const QString fpsText = fps >= 0 ? locale().toString(fps, 'f', 1) : unavailable;
  const QString resolutionText = resolution.isEmpty() ? unavailable
      : QStringLiteral("%1\u00d7%2").arg(resolution.width()).arg(resolution.height());
  // VidDeck 1.36.1: the resolution moved to the tooltip.
  fullscreenOutput_->setText(format.arg(fpsText));
  // Reserve stable metric width across FPS updates, skins and UI languages.
  fixWidth(fullscreenOutput_, format.arg(locale().toString(9999.9, 'f', 1)));
  setTip(fullscreenOutput_, vtrpon::footerTooltip(
      vtrpon::uiText("footer.tip.out"),
      {format.arg(fpsText), vtrpon::uiText("footer.tip.resolution").arg(resolutionText)},
      vtrpon::uiText("system_load.fullscreen_description")));
}

void SystemLoadWidget::setPreviewFrames(quint64 shownFrames, bool onAir) {
  double fps = -1;
  if (onAir && previewClock_.isValid() && shownFrames >= previousPreviewFrames_) {
    const qint64 elapsed = previewClock_.nsecsElapsed();
    if (elapsed > 0) fps = double(shownFrames - previousPreviewFrames_) * 1.0e9 / double(elapsed);
  }
  if (onAir) previewClock_.start(); else previewClock_.invalidate();
  previousPreviewFrames_ = shownFrames;
  const QString format = vtrpon::uiText("system_load.preview");
  const QString text = format.arg(fps >= 0 ? locale().toString(fps, 'f', 1) : QStringLiteral("--"));
  previewOutput_->setText(text);
  fixWidth(previewOutput_, format.arg(locale().toString(9999.9, 'f', 1)));
  setTip(previewOutput_, vtrpon::footerTooltip(vtrpon::uiText("footer.tip.preview"), {text},
                                               vtrpon::uiText("system_load.preview_description")));
}

void SystemLoadWidget::setPlayoutHealth(const PlayoutHealth &health) {
  const auto setState = [](QLabel *label, const char *state) {
    if (label->property("healthState").toByteArray() == state) return;
    label->setProperty("healthState", QByteArray(state));
    label->style()->unpolish(label);
    label->style()->polish(label);
  };
  // EBU R37: audio may lead by up to 40 ms and lag by up to 60 ms.
  if (health.avOffsetMs) {
    const int ms = *health.avOffsetMs;
    avSync_->setText(vtrpon::uiText("system_load.av")
                         .arg((ms > 0 ? QStringLiteral("+") : QString()) + QString::number(ms)));
    setState(avSync_, ms >= -40 && ms <= 60 ? "ok" : "warn");
  } else {
    avSync_->setText(vtrpon::uiText("system_load.av").arg(QStringLiteral("--")));
    setState(avSync_, "idle");
  }
  // VidDeck 1.39.5: room for a sign and 4 digits.
  fixWidth(avSync_, vtrpon::uiText("system_load.av").arg(QStringLiteral("+9999")));
  setTip(avSync_, vtrpon::footerTooltip(vtrpon::uiText("footer.tip.av"),
                                        {avSync_->text(), health.detail},
                                        vtrpon::uiText("system_load.av_tooltip")));
  ioSync_->setVisible(health.outputSpreadMs.has_value());
  fixWidth(ioSync_, vtrpon::uiText("system_load.io").arg(9999));
  if (health.outputSpreadMs) {
    ioSync_->setText(vtrpon::uiText("system_load.io").arg(*health.outputSpreadMs));
    setState(ioSync_, *health.outputSpreadMs <= 5 ? "ok" : "warn");
    setTip(ioSync_, vtrpon::footerTooltip(vtrpon::uiText("footer.tip.io"), {ioSync_->text()},
                                          vtrpon::uiText("system_load.io_tooltip")));
  }
  frameDrops_->setText(vtrpon::uiText("system_load.drop")
                           .arg(health.onAir ? QString::number(health.droppedFrames) : QStringLiteral("--")));
  fixWidth(frameDrops_, vtrpon::uiText("system_load.drop").arg(QStringLiteral("99999")));
  setState(frameDrops_, !health.onAir ? "idle" : health.droppedFrames == 0 ? "ok" : "bad");
  setTip(frameDrops_, vtrpon::footerTooltip(vtrpon::uiText("footer.tip.drop"), {frameDrops_->text()},
                                            vtrpon::uiText("system_load.drop_tooltip")));
}

SystemLoadWidget::~SystemLoadWidget() {
  sampler_->requestInterruption();
  sampler_->wait();
  delete sampler_;
}
