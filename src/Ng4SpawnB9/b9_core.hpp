#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B9: B5 spawn + before/after global read-only scan for qwords equal to the
// PlayerControlBehavior vtable pointer.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
