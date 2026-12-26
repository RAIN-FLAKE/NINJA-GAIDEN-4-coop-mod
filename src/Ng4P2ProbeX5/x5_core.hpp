#pragma once

#include <windows.h>

#include <atomic>

namespace ng4diag {

// N1: use NpcManager's registered NpcSpawnerComponent list and call its native
// 0x507780/0x507760 spawn-state methods instead of cloning a player.
void RunDiagnostic(HMODULE self, std::atomic<bool>* stop);

}  // namespace ng4diag
