#include <QCoreApplication>
#include "system_load_widget.h"
#include "controller_scaling.h"
#include "language_text.h"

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

void renderLoadSnapshot(const std::array<QLabel *, kMetricCount * 2> &labels,
                        const std::array<QString, kMetricCount> &names,
                        QLabel *systemTitle, const LoadSnapshot &snapshot) {
  bool anyWarning = false;
  for (size_t i = 0; i < labels.size(); ++i) {
    const bool system = i < kMetricCount;
    const size_t metric = i % kMetricCount;
    const double value = system ? snapshot.system[metric] : snapshot.process[metric];
    const bool available = value >= 0 && std::isfinite(value);
    const bool warning = system && available &&
        (value >= 90.0 || (labels[i]->property("loadWarning").toBool() && value >= 85.0));
    setLoadWarning(labels[i], warning);
    anyWarning = anyWarning || warning;
    if (!system && metric == kDiskMetric) {
      labels[i]->setText(names[metric] + QLatin1Char(' ')
          + (available ? QString::number(value, 'f', 1) : QStringLiteral("--"))
          + QStringLiteral(" MB/s"));
      continue;
    }
    const QString percentage = available
        ? QString::number(std::clamp(value, 0.0, 100.0), 'f', 1) : QStringLiteral("--");
    labels[i]->setText(names[metric] + QLatin1Char(' ') + percentage + QLatin1Char('%'));
  }
  labels[kDiskMetric]->setToolTip(vtrpon::uiText("system_load.disk_tooltip")
      + (snapshot.diskDetail.isEmpty() ? QString() : QStringLiteral("\n\n") + snapshot.diskDetail));
  labels[kMetricCount + kDiskMetric]->setToolTip(vtrpon::uiText("system_load.process_disk_tooltip"));
  const QString normal = vtrpon::uiText("system_load.pc");
  const QString warning = vtrpon::uiText("system_load.pc_warning");
  // Reserve the warning width so entering/leaving a warning never moves the metrics.
  systemTitle->setMinimumWidth(std::max(systemTitle->fontMetrics().horizontalAdvance(normal),
                                      systemTitle->fontMetrics().horizontalAdvance(warning)));
  systemTitle->setText(anyWarning ? warning : normal);
  setLoadWarning(systemTitle, anyWarning);
}

class Sampler {
public:
  Sampler() {
    sampleProcessCpu();
    if (PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS) {
      PdhAddEnglishCounterW(query_, L"\\Processor(_Total)\\% Processor Time", 0, &cpu_);
      PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpu_);
      PdhAddEnglishCounterW(query_, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &memory_);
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
    QHash<QString, double> usage;
    if (collected)
      read(memory_, [&usage](const QString &name, double value) { usage[name.toLower()] = value; });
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
        total += desc.DedicatedVideoMemory;
        if (!usage.contains(key)) complete = false;
        else used += usage.value(key);
        // DXGI reports the calling process, not all processes on the adapter.
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        DXGI_QUERY_VIDEO_MEMORY_INFO memoryInfo{};
        if (SUCCEEDED(adapter.As(&adapter3)) &&
            SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memoryInfo)))
          processUsed += memoryInfo.CurrentUsage;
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
  PDH_HCOUNTER cpu_ = nullptr, gpu_ = nullptr, memory_ = nullptr;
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
  auto *systemTitle = new QLabel(vtrpon::uiText("system_load.pc"), this);
  systemTitle->setObjectName(QStringLiteral("systemLoadTitle"));
  layout->addWidget(systemTitle);
  std::array<QLabel *, kMetricCount * 2> labels{};
  for (size_t i = 0; i < labels.size(); ++i) {
    if (i == kMetricCount) {
      layout->addSpacing(vtrpon::scalePx(6));
      layout->addWidget(new QLabel(QStringLiteral("|"), this));
      layout->addSpacing(vtrpon::scalePx(6));
      // VidDeck: the version is shown with the product name.
      auto *processTitle = new QLabel(
          QStringLiteral("VidDeck %1").arg(QCoreApplication::applicationVersion()), this);
      layout->addWidget(processTitle);
    }
    const QString name = names[i % kMetricCount];
    const bool processDisk = i == kMetricCount + kDiskMetric;
    labels[i] = new QLabel(name + (processDisk ? QStringLiteral(" -- MB/s") : QStringLiteral(" --%")), this);
    labels[i]->setObjectName((i < kMetricCount ? QStringLiteral("systemLoad") : QStringLiteral("processLoad")) + name);
    labels[i]->setMinimumWidth(labels[i]->fontMetrics().horizontalAdvance(
        name + (processDisk ? QStringLiteral(" 999.9 MB/s") : QStringLiteral(" 100.0%"))));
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
  for (QLabel **label : {&avSync_, &ioSync_, &frameDrops_}) {
    layout->addSpacing(vtrpon::scalePx(8));
    *label = new QLabel(this);
    layout->addWidget(*label);
  }
  avSync_->setObjectName(QStringLiteral("avSyncStatus"));
  ioSync_->setObjectName(QStringLiteral("ioSyncStatus"));
  frameDrops_->setObjectName(QStringLiteral("frameDropStatus"));
  setPlayoutHealth({});
  setFullscreenOutput(0, {});
  renderLoadSnapshot(labels, names, systemTitle, LoadSnapshot{});
  setToolTip(vtrpon::uiText("system_load.description"));
  sampler_ = QThread::create([this, labels, names, systemTitle] {
    Sampler sampler;
    while (!QThread::currentThread()->isInterruptionRequested()) {
      for (int i = 0; i < 10 && !QThread::currentThread()->isInterruptionRequested(); ++i)
        QThread::msleep(100);
      if (QThread::currentThread()->isInterruptionRequested()) break;
      LoadSnapshot snapshot;
      snapshot = sampler.sample();
      QMetaObject::invokeMethod(this, [this, labels, names, snapshot, systemTitle] {
        setToolTip(vtrpon::uiText("system_load.description"));
        renderLoadSnapshot(labels, names, systemTitle, snapshot);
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
  fullscreenOutput_->setText(format.arg(fpsText, resolutionText));
  // Reserve stable metric width across FPS updates, skins and UI languages.
  fullscreenOutput_->setMinimumWidth(fullscreenOutput_->fontMetrics().horizontalAdvance(
      format.arg(locale().toString(999.9, 'f', 1), QStringLiteral("9999\u00d79999"))));
  fullscreenOutput_->setToolTip(vtrpon::uiText("system_load.fullscreen_description"));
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
  previewOutput_->setText(format.arg(fps >= 0 ? locale().toString(fps, 'f', 1) : QStringLiteral("--")));
  previewOutput_->setMinimumWidth(previewOutput_->fontMetrics().horizontalAdvance(
      format.arg(locale().toString(99.9, 'f', 1))));
  previewOutput_->setToolTip(vtrpon::uiText("system_load.preview_description"));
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
  avSync_->setToolTip(vtrpon::uiText("system_load.av_tooltip") +
                      (health.detail.isEmpty() ? QString() : QStringLiteral("\n") + health.detail));
  ioSync_->setVisible(health.outputSpreadMs.has_value());
  if (health.outputSpreadMs) {
    ioSync_->setText(vtrpon::uiText("system_load.io").arg(*health.outputSpreadMs));
    setState(ioSync_, *health.outputSpreadMs <= 5 ? "ok" : "warn");
    ioSync_->setToolTip(vtrpon::uiText("system_load.io_tooltip"));
  }
  frameDrops_->setText(vtrpon::uiText("system_load.drop")
                           .arg(health.onAir ? QString::number(health.droppedFrames) : QStringLiteral("--")));
  setState(frameDrops_, !health.onAir ? "idle" : health.droppedFrames == 0 ? "ok" : "bad");
  frameDrops_->setToolTip(vtrpon::uiText("system_load.drop_tooltip"));
}

SystemLoadWidget::~SystemLoadWidget() {
  sampler_->requestInterruption();
  sampler_->wait();
  delete sampler_;
}
