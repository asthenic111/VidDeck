#pragma once

// VidDeck 1.23.1: process resource sampling for the many-clip ON AIR stress
// test (program-playout-transition-test --stress). Windows only.
//
// Reports private bytes, working set, handles, GDI/USER objects, threads,
// and this process's local (dedicated) GPU memory from DXGI. (Leaked
// GStreamer pipelines: run with GST_TRACERS="leaks(filters=GstPipeline)"
// and read the report at exit; querying the tracer while retired pipelines
// finalize on worker threads can resurrect them, so it is not done here.)

#include <gst/gst.h>

#include <Windows.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace vtrpon::testsupport {

struct ResourceSample {
  double privateMb = 0;
  double workingSetMb = 0;
  unsigned long handles = 0;
  unsigned long gdiObjects = 0;
  unsigned long userObjects = 0;
  int threads = 0;
  double gpuLocalMb = -1;    // DXGI local segment usage of this process
  double gpuNonLocalMb = -1; // DXGI non-local (shared) segment usage
  double gpuLocalBudgetMb = -1; // DXGI local segment budget (smallest adapter)
};

inline int currentThreadCount() {
  const DWORD pid = GetCurrentProcessId();
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return -1;
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  int count = 0;
  for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
    if (entry.th32OwnerProcessID == pid) ++count;
  }
  CloseHandle(snapshot);
  return count;
}

// Sums this process's usage over every DXGI adapter (decoders and the
// compositor may sit on different adapters).
inline void queryGpuMemory(double &localMb, double &nonLocalMb, double *budgetMb = nullptr) {
  Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
  std::uint64_t local = 0, nonLocal = 0;
  bool any = false;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  for (UINT index = 0; factory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index) {
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
    if (FAILED(adapter.As(&adapter3))) continue;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
      local += info.CurrentUsage;
      if (budgetMb && info.Budget > 0) {
        const double mb = double(info.Budget) / (1024.0 * 1024.0);
        if (*budgetMb < 0 || mb < *budgetMb) *budgetMb = mb;
      }
      any = true;
    }
    if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info)))
      nonLocal += info.CurrentUsage;
  }
  if (any) {
    localMb = double(local) / (1024.0 * 1024.0);
    nonLocalMb = double(nonLocal) / (1024.0 * 1024.0);
  }
}

inline ResourceSample sampleProcessResources() {
  ResourceSample sample;
  PROCESS_MEMORY_COUNTERS_EX memory{};
  memory.cb = sizeof(memory);
  if (GetProcessMemoryInfo(GetCurrentProcess(),
                           reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory))) {
    sample.privateMb = double(memory.PrivateUsage) / (1024.0 * 1024.0);
    sample.workingSetMb = double(memory.WorkingSetSize) / (1024.0 * 1024.0);
  }
  GetProcessHandleCount(GetCurrentProcess(), &sample.handles);
  sample.gdiObjects = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
  sample.userObjects = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
  sample.threads = currentThreadCount();
  queryGpuMemory(sample.gpuLocalMb, sample.gpuNonLocalMb, &sample.gpuLocalBudgetMb);
  return sample;
}

} // namespace vtrpon::testsupport
