#include "gui_stall_watchdog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

namespace vtrpon {
namespace {

std::int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Watchdog {
  std::atomic<std::int64_t> heartbeat{0};
  std::atomic<bool> stopping{false};
  std::mutex mutex;
  std::condition_variable wake;
  std::thread worker;
  QTimer *timer = nullptr;
  DWORD guiThreadId = 0;
  QString directory;
  int stallMs = 8000;
  bool symbolsReady = false;
};

Watchdog *g_watchdog = nullptr;

struct ThreadStack {
  DWORD id = 0;
  bool gui = false;
  std::vector<DWORD64> frames;
};

// Suspends the thread only to copy its registers; the stack is walked after
// it runs again (a frozen thread does not move).
bool captureContext(DWORD threadId, CONTEXT &context) {
  HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                             FALSE, threadId);
  if (!thread) return false;
  bool ok = false;
  if (SuspendThread(thread) != DWORD(-1)) {
    context = {};
    context.ContextFlags = CONTEXT_FULL;
    ok = GetThreadContext(thread, &context) != FALSE;
    ResumeThread(thread);
  }
  CloseHandle(thread);
  return ok;
}

std::vector<DWORD64> walk(DWORD threadId, CONTEXT context) {
  std::vector<DWORD64> frames;
  HANDLE process = GetCurrentProcess();
  HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION | THREAD_GET_CONTEXT, FALSE, threadId);
  STACKFRAME64 frame{};
  frame.AddrPC.Offset = context.Rip;
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrFrame.Offset = context.Rbp;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrStack.Offset = context.Rsp;
  frame.AddrStack.Mode = AddrModeFlat;
  for (int i = 0; i < 48; ++i) {
    if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread ? thread : GetCurrentThread(), &frame,
                     &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
      break;
    if (frame.AddrPC.Offset == 0) break;
    frames.push_back(frame.AddrPC.Offset);
  }
  if (thread) CloseHandle(thread);
  return frames;
}

QString describe(DWORD64 address) {
  HANDLE process = GetCurrentProcess();
  alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)] = {};
  auto *symbol = reinterpret_cast<SYMBOL_INFOW *>(buffer);
  symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
  symbol->MaxNameLen = 511;
  DWORD64 displacement = 0;
  QString module;
  IMAGEHLP_MODULEW64 moduleInfo{};
  moduleInfo.SizeOfStruct = sizeof(moduleInfo);
  if (SymGetModuleInfoW64(process, address, &moduleInfo))
    module = QString::fromWCharArray(moduleInfo.ModuleName);
  QString text = module.isEmpty() ? QStringLiteral("?") : module;
  if (SymFromAddrW(process, address, &displacement, symbol)) {
    text += QLatin1Char('!') + QString::fromWCharArray(symbol->Name, int(symbol->NameLen))
            + QStringLiteral("+0x%1").arg(displacement, 0, 16);
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD lineDisplacement = 0;
    if (SymGetLineFromAddrW64(process, address, &lineDisplacement, &line))
      text += QStringLiteral(" (%1:%2)").arg(QFileInfo(QString::fromWCharArray(line.FileName)).fileName())
                  .arg(line.LineNumber);
  } else {
    text += QStringLiteral("+0x%1").arg(address - moduleInfo.BaseOfImage, 0, 16);
  }
  return text;
}

void writeDump(const Watchdog &dog) {
  QDir dir(dog.directory);
  if (!dir.mkpath(QStringLiteral("."))) return;
  // Keep the newest 5 dumps.
  const QFileInfoList old = dir.entryInfoList({QStringLiteral("viddeck-stall-*.dmp")}, QDir::Files, QDir::Time);
  for (int i = 4; i < old.size(); ++i) QFile::remove(old.at(i).absoluteFilePath());
  const QString path = dir.filePath(QStringLiteral("viddeck-stall-%1.dmp")
      .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
  HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  const auto type = MINIDUMP_TYPE(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                    nullptr, nullptr, nullptr);
  CloseHandle(file);
  qWarning().noquote() << "GUI_STALL dump" << (ok ? path : QStringLiteral("failed"));
}

void recordStall(Watchdog &dog, std::int64_t stalledMs) {
  qWarning().noquote() << QStringLiteral("GUI_STALL GUI thread not responding for %1 ms").arg(stalledMs);
  // Registers first (threads suspended one at a time, briefly), then the
  // symbols: loading them could need a lock a frozen thread holds.
  std::vector<std::pair<ThreadStack, CONTEXT>> captured;
  const DWORD self = GetCurrentThreadId();
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot != INVALID_HANDLE_VALUE) {
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
      if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == self) continue;
      CONTEXT context;
      if (!captureContext(entry.th32ThreadID, context)) continue;
      ThreadStack stack;
      stack.id = entry.th32ThreadID;
      stack.gui = entry.th32ThreadID == dog.guiThreadId;
      captured.emplace_back(stack, context);
    }
    CloseHandle(snapshot);
  }
  if (!dog.symbolsReady) {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    const std::wstring path = QCoreApplication::applicationDirPath().toStdWString();
    dog.symbolsReady = SymInitializeW(GetCurrentProcess(), path.c_str(), TRUE) != FALSE;
  } else {
    SymRefreshModuleList(GetCurrentProcess());
  }
  // The GUI thread first.
  std::stable_partition(captured.begin(), captured.end(), [](const auto &item) { return item.first.gui; });
  for (auto &[stack, context] : captured) {
    stack.frames = walk(stack.id, context);
    QStringList lines;
    for (DWORD64 address : stack.frames) lines << QStringLiteral("  ") + describe(address);
    qWarning().noquote() << QStringLiteral("GUI_STALL thread %1%2\n%3")
        .arg(stack.id).arg(stack.gui ? QStringLiteral(" (GUI)") : QString()).arg(lines.join(QLatin1Char('\n')));
  }
  writeDump(dog);
}

} // namespace

void startGuiStallWatchdog(const QString &dumpDirectory, int stallMs) {
  if (g_watchdog || !QCoreApplication::instance()) return;
  auto *dog = new Watchdog;
  dog->directory = dumpDirectory;
  dog->stallMs = std::max(2000, stallMs);
  dog->guiThreadId = GetCurrentThreadId();
  // 0 = the event loop has not run yet (startup): not watched until then.
  dog->heartbeat.store(0);
  dog->timer = new QTimer(QCoreApplication::instance());
  dog->timer->setInterval(250);
  QObject::connect(dog->timer, &QTimer::timeout, [dog] { dog->heartbeat.store(nowMs()); });
  dog->timer->start();
  dog->worker = std::thread([dog] {
    bool reported = false;
    std::unique_lock lock(dog->mutex);
    while (!dog->stopping.load()) {
      dog->wake.wait_for(lock, std::chrono::milliseconds(500));
      if (dog->stopping.load()) break;
      const std::int64_t beat = dog->heartbeat.load();
      if (beat == 0) continue;
      const std::int64_t stalled = nowMs() - beat;
      if (stalled < dog->stallMs) {
        reported = false;
        continue;
      }
      if (reported) continue;
      reported = true;
      lock.unlock();
      recordStall(*dog, stalled);
      lock.lock();
    }
  });
  g_watchdog = dog;
  qInfo() << "GUI_STALL watchdog on, threshold ms=" << dog->stallMs;
}

void stopGuiStallWatchdog() {
  Watchdog *dog = g_watchdog;
  if (!dog) return;
  g_watchdog = nullptr;
  dog->stopping.store(true);
  dog->wake.notify_all();
  if (dog->worker.joinable()) dog->worker.join();
  delete dog->timer;
  if (dog->symbolsReady) SymCleanup(GetCurrentProcess());
  delete dog;
}

} // namespace vtrpon
