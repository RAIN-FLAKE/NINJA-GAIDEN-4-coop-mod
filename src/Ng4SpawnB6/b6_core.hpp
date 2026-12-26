#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// B6: B5 works; additionally hook Pl0000Impl::update and skip it only for the
// newly spawned clone after a short warmup, leaving the original player normal.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
