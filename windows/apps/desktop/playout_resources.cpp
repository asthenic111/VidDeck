#include "playout_resources.h"

#include <QDebug>
#include <QSettings>
#include <QStringList>

#include <windows.h>
#include <timeapi.h>

namespace vtrpon {
namespace {
QString g_status;
bool g_timerRaised = false;

// d3dkmthk.h is a WDK header; the call is exported by gdi32.dll.
enum KmtPriorityClass { KmtIdle, KmtBelowNormal, KmtNormal, KmtAboveNormal, KmtHigh, KmtRealtime };
using SetSchedulingPriorityClass = LONG(APIENTRY *)(HANDLE, int);

bool setGpuPriority(int priorityClass) {
  HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
  if (!gdi) gdi = LoadLibraryW(L"gdi32.dll");
  const auto call = gdi ? reinterpret_cast<SetSchedulingPriorityClass>(
                              GetProcAddress(gdi, "D3DKMTSetProcessSchedulingPriorityClass"))
                        : nullptr;
  return call && call(GetCurrentProcess(), priorityClass) >= 0;
}

bool setPowerThrottling(bool allowThrottling) {
  PROCESS_POWER_THROTTLING_STATE state{};
  state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
  state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED
      | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
  state.StateMask = 0; // 0 = never throttle
  if (allowThrottling) state.ControlMask = 0; // let Windows decide again
  return SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state,
                               sizeof(state)) != FALSE;
}

// Hard minimum working set: 1/8 of physical memory, 512 MB .. 2 GB.
bool setMemoryFloor(bool enabled, SIZE_T *floorBytes) {
  const HANDLE process = GetCurrentProcess();
  if (!enabled) {
    return SetProcessWorkingSetSizeEx(process, SIZE_T(-1), SIZE_T(-1),
                                      QUOTA_LIMITS_HARDWS_MIN_DISABLE
                                          | QUOTA_LIMITS_HARDWS_MAX_DISABLE) != FALSE;
  }
  MEMORYSTATUSEX memory{};
  memory.dwLength = sizeof(memory);
  if (!GlobalMemoryStatusEx(&memory)) return false;
  constexpr SIZE_T mb = 1024 * 1024;
  SIZE_T floor = SIZE_T(memory.ullTotalPhys / 8);
  floor = (std::max)(SIZE_T(512) * mb, (std::min)(SIZE_T(2048) * mb, floor));
  // The maximum is only a soft limit (HARDWS_MAX_DISABLE).
  const SIZE_T ceiling = (std::max)(floor * 2, SIZE_T(memory.ullTotalPhys / 2));
  *floorBytes = floor;
  return SetProcessWorkingSetSizeEx(process, floor, ceiling,
                                    QUOTA_LIMITS_HARDWS_MIN_ENABLE
                                        | QUOTA_LIMITS_HARDWS_MAX_DISABLE) != FALSE;
}
} // namespace

bool readPrioritizePlayout(const QSettings &settings) {
  return settings.value(QStringLiteral("performance/prioritizePlayout"), true).toBool();
}

void savePrioritizePlayout(QSettings &settings, bool enabled) {
  settings.setValue(QStringLiteral("performance/prioritizePlayout"), enabled);
  settings.sync();
}

QString applyPlayoutResourcePolicy(bool enabled) {
  QStringList parts;
  const bool cpu = SetPriorityClass(GetCurrentProcess(),
                                    enabled ? HIGH_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS) != FALSE;
  parts << QStringLiteral("CPU %1%2").arg(enabled ? QStringLiteral("high") : QStringLiteral("normal"),
                                          cpu ? QString() : QStringLiteral(" (failed)"));
  const bool power = setPowerThrottling(!enabled);
  if (enabled)
    parts << QStringLiteral("power throttling off%1").arg(power ? QString() : QStringLiteral(" (failed)"));
  if (enabled && !g_timerRaised) g_timerRaised = timeBeginPeriod(1) == TIMERR_NOERROR;
  if (!enabled && g_timerRaised) {
    timeEndPeriod(1);
    g_timerRaised = false;
  }
  const bool gpu = setGpuPriority(enabled ? KmtHigh : KmtNormal);
  parts << QStringLiteral("GPU %1%2").arg(enabled ? QStringLiteral("high") : QStringLiteral("normal"),
                                          gpu ? QString() : QStringLiteral(" (failed)"));
  SIZE_T floor = 0;
  const bool memory = setMemoryFloor(enabled, &floor);
  parts << (enabled ? QStringLiteral("memory %1 MB kept%2").arg(floor / (1024 * 1024))
                          .arg(memory ? QString() : QStringLiteral(" (failed)"))
                    : QStringLiteral("memory normal"));
  g_status = parts.join(QStringLiteral(", "));
  qInfo().noquote() << "PLAYOUT_RESOURCES" << (enabled ? "prioritized:" : "normal:") << g_status;
  return g_status;
}

QString playoutResourceStatus() { return g_status; }
} // namespace vtrpon
