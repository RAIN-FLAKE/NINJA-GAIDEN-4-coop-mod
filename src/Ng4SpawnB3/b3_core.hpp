#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B3: same in-level one-shot builder as B2, followed by copying the current
// player's transform to the new Entity via the engine transform setters.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
