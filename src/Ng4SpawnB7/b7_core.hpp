#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B7: B5-pinned spawn; after transform copy, invoke only the new clone's
// BehaviorComponent vtable slot10 (0x15dc700) to end/clear its current behavior.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
