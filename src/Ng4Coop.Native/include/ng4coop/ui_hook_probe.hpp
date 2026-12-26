#pragma once

namespace ng4coop {

// Read-mostly probe for the DINPUT8 selector-confirmation routine at
// DINPUT8.dll+0x7a3e0. Installs an INT3 breakpoint through a vectored
// exception handler (VEH) and logs the object pointer / return address of
// calls. No game logic is changed; the breakpoint is single-stepped and
// re-armed around each original instruction.
void UiHookProbeTick();
void UiHookProbeSetFlow(int phase, bool inRoom);

} // namespace ng4coop
