#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B5: transform copy now uses the object returned by 0x1284070(entity)
// (entity+0x750), the same object 0x62b9f0 places right after creation.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
