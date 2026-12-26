#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B10: after-only full private-memory scan without B9's 2GB truncation.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
