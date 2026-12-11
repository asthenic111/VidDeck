#pragma once

// VidDeck 1.36.9: end the process once VidDeck has shut itself down,
// without letting Windows unload every DLL (DLL_PROCESS_DETACH).
//
// OUT 2 / 3 draw through GStreamer's OpenGL elements. On an AMD Radeon 740M
// the OpenGL driver (atio6axx.dll) crashed in its own unload in about one
// exit out of ten (0xC0000005 in LdrShutdownProcess), after everything had
// already stopped: the aux-output-deck test failed now and then, and VidDeck
// could leave a crash report on quit. Call this only when every object of
// ours is gone and the log is written; nothing after it runs.

#include <cstdio>
#include <iostream>

#include <windows.h>

namespace vtrpon {

[[noreturn]] inline void endProcessWithoutDriverTeardown(int exitCode) {
  std::cout.flush();
  std::cerr.flush();
  std::fflush(nullptr);
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
  // TerminateProcess starts the end and may return before it completes.
  for (;;) Sleep(INFINITE);
}

} // namespace vtrpon
