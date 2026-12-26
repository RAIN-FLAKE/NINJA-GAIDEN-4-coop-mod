#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// Runs on the worker thread created by WINMM's DllMain.  After the existing
// read-only observer hooks are installed it calls 0x12da2b0 exactly once (B1).
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
