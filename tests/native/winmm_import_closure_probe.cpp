// Link-time/runtime import closure probe: references every WINMM export required
// by the game exe, ReShade dxgi.dll, DirectStorage, and steamclient64.dll.
// Put this exe beside the project WINMM.dll and run: the Windows loader must
// resolve all 18 imports. Missing exports produced the two real launch errors
// (PlaySoundW for dxgi; mixer/wave functions for steamclient64.dll).
#include <windows.h>
#include <mmsystem.h>
#include <cstdio>

int main() {
    Sleep(250);
    void* required[] = {
        reinterpret_cast<void*>(&PlaySoundW),
        reinterpret_cast<void*>(&mixerClose), reinterpret_cast<void*>(&mixerGetControlDetailsA),
        reinterpret_cast<void*>(&mixerGetDevCapsA), reinterpret_cast<void*>(&mixerGetID),
        reinterpret_cast<void*>(&mixerGetLineControlsA), reinterpret_cast<void*>(&mixerGetLineInfoA),
        reinterpret_cast<void*>(&mixerOpen), reinterpret_cast<void*>(&mixerSetControlDetails),
        reinterpret_cast<void*>(&timeBeginPeriod), reinterpret_cast<void*>(&timeEndPeriod),
        reinterpret_cast<void*>(&timeGetDevCaps),
        reinterpret_cast<void*>(&waveInClose), reinterpret_cast<void*>(&waveInMessage),
        reinterpret_cast<void*>(&waveInOpen),
        reinterpret_cast<void*>(&waveOutClose), reinterpret_cast<void*>(&waveOutMessage),
        reinterpret_cast<void*>(&waveOutOpen),
        // Extras Steam client/overlay media components import later.
        reinterpret_cast<void*>(&timeGetTime), reinterpret_cast<void*>(&timeSetEvent),
        reinterpret_cast<void*>(&timeKillEvent), reinterpret_cast<void*>(&waveOutGetDevCapsW),
        reinterpret_cast<void*>(&waveOutWrite), reinterpret_cast<void*>(&waveOutReset),
        reinterpret_cast<void*>(&waveOutGetID), reinterpret_cast<void*>(&waveOutPrepareHeader),
        reinterpret_cast<void*>(&waveOutUnprepareHeader), reinterpret_cast<void*>(&waveInPrepareHeader),
        reinterpret_cast<void*>(&waveInUnprepareHeader), reinterpret_cast<void*>(&waveInAddBuffer),
        reinterpret_cast<void*>(&waveInStart), reinterpret_cast<void*>(&waveInReset),
    };
    // Print every imported function-pointer slot. Printing only a couple of
    // them lets the optimizer drop the other array elements and their imports.
    const size_t count = sizeof(required) / sizeof(required[0]);
    std::printf("winmm_import_closure=%zu\n", count);
    for (size_t i = 0; i < count; ++i) {
        std::printf("%02zu=%p\n", i, required[i]);
        if (required[i] == nullptr) return 1;
    }
    return 0;
}
