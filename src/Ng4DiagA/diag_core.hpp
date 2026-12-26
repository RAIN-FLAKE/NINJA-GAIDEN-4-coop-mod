#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// Runs on the worker thread created by WINMM's DllMain.  It only scans code
// bytes, installs the three reversible read-only observer trampolines after
// all AOB checks pass, and logs observations.  It never writes game objects.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
