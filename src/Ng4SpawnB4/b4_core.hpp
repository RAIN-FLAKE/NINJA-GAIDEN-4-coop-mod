#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B4: B3's transform copy but the transform state is reached via the static
// pointer chain instead of scanning a tiny helper whose runtime bytes differ.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
