#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B8: B5 spawn + transform copy, then read-only pointer-field scan for the
// real app::PlayerControlBehavior (vtable 0x220DE98) instances.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
