#pragma once

// VidDeck: print a symbolised stack trace when a test process crashes, so an
// intermittent access violation leaves the faulting function and line in the
// ctest output. Install once at the start of main().
#include <windows.h>
#include <dbghelp.h>

#include <cstdio>
#include <cstring>

#pragma comment(lib, "dbghelp.lib")

namespace vtrpon::testsupport {

inline LONG WINAPI printCrashBacktrace(EXCEPTION_POINTERS *info) {
  HANDLE process = GetCurrentProcess();
  HANDLE thread = GetCurrentThread();
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  SymInitialize(process, nullptr, TRUE);
  CONTEXT context = *info->ContextRecord;
  STACKFRAME64 frame{};
  frame.AddrPC.Offset = context.Rip;
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrFrame.Offset = context.Rbp;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrStack.Offset = context.Rsp;
  frame.AddrStack.Mode = AddrModeFlat;
  std::fprintf(stderr, "CRASH code=0x%08lx address=%p thread=%lu\n",
               info->ExceptionRecord->ExceptionCode,
               info->ExceptionRecord->ExceptionAddress, GetCurrentThreadId());
  if (info->ExceptionRecord->NumberParameters >= 2)
    std::fprintf(stderr, "CRASH access=%llu target=%p\n",
                 static_cast<unsigned long long>(info->ExceptionRecord->ExceptionInformation[0]),
                 reinterpret_cast<void *>(info->ExceptionRecord->ExceptionInformation[1]));
  for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame,
                                        &context, nullptr, SymFunctionTableAccess64,
                                        SymGetModuleBase64, nullptr);
       ++i) {
    char buffer[sizeof(SYMBOL_INFO) + 512] = {};
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 511;
    DWORD64 displacement = 0;
    IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD lineDisplacement = 0;
    char module[MAX_PATH] = "?";
    HMODULE moduleHandle = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(frame.AddrPC.Offset), &moduleHandle))
      GetModuleFileNameA(moduleHandle, module, MAX_PATH);
    const char *moduleName = std::strrchr(module, '\\') ? std::strrchr(module, '\\') + 1 : module;
    const bool hasSymbol = SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol);
    const bool hasLine =
        SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line);
    std::fprintf(stderr, "  #%02d %s!%s %s:%lu\n", i, moduleName,
                 hasSymbol ? symbol->Name : "?", hasLine ? line.FileName : "",
                 hasLine ? line.LineNumber : 0ul);
  }
  std::fflush(stderr);
  return EXCEPTION_CONTINUE_SEARCH;
}

inline void installCrashBacktrace() { SetUnhandledExceptionFilter(printCrashBacktrace); }

} // namespace vtrpon::testsupport
