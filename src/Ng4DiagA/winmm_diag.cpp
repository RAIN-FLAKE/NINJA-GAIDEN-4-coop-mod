// NG4 Stage-A read-only diagnostic mod.
// WINMM is only the managed loader entry: it forwards every export to the
// system winmm and runs the diagnostic on one worker thread.  It links no
// Steam/room/UI code and does not generate, modify, or delete game objects.

#include <windows.h>
#include <mmsystem.h>

#include "diag_core.hpp"
#include "ng4coop/log.hpp"

#include <atomic>
#include <string>

namespace {

constexpr wchar_t kVersion[] = L"1.0.5-a15";
HMODULE g_self = nullptr;
std::atomic<bool> g_stop{false};

using TimePeriodFn = MMRESULT(WINAPI*)(UINT);
using TimeGetDevCapsFn = MMRESULT(WINAPI*)(LPTIMECAPS, UINT);
using PlaySoundWFn = BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD);
HMODULE g_real_winmm = nullptr;
TimePeriodFn g_begin_period = nullptr;
TimePeriodFn g_end_period = nullptr;
TimeGetDevCapsFn g_get_dev_caps = nullptr;
PlaySoundWFn g_play_sound_w = nullptr;

bool EnsureRealWinmm() {
    if (g_real_winmm) return true;
    wchar_t system_dir[1024]{};
    const UINT n = GetSystemDirectoryW(system_dir, 1023);
    if (!n || n >= 1023) return false;
    const std::wstring path = std::wstring(system_dir) + L"\\winmm.dll";
    HMODULE mod = LoadLibraryW(path.c_str());
    if (!mod) return false;
    g_begin_period = reinterpret_cast<TimePeriodFn>(GetProcAddress(mod, "timeBeginPeriod"));
    g_end_period = reinterpret_cast<TimePeriodFn>(GetProcAddress(mod, "timeEndPeriod"));
    g_get_dev_caps = reinterpret_cast<TimeGetDevCapsFn>(GetProcAddress(mod, "timeGetDevCaps"));
    g_play_sound_w = reinterpret_cast<PlaySoundWFn>(GetProcAddress(mod, "PlaySoundW"));
    if (!g_begin_period || !g_end_period || !g_get_dev_caps || !g_play_sound_w) return false;
    g_real_winmm = mod;
    return true;
}

void* GetRealWinmmProc(const char* name) {
    if (!EnsureRealWinmm()) return nullptr;
    return reinterpret_cast<void*>(GetProcAddress(g_real_winmm, name));
}

DWORD WINAPI DiagnosticWorker(LPVOID) {
    const std::wstring data = ng4coop::ResolveDataDirectory(g_self);
    ng4coop::LogScope scope(data, L"ng4-diag-a1", L"diag-a1");
    ng4coop::LogInfo("winmm.diag.loaded version=" + ng4coop::WideToUtf8(kVersion) +
                     " pid=" + std::to_string(GetCurrentProcessId()) +
                     " module_dir=" + ng4coop::WideToUtf8(ng4coop::GetModuleDirectory(g_self)));
    ng4diag::RunDiagnostic(g_self, &g_stop);
    ng4coop::LogInfo("winmm.diag.worker.exit");
    return 0;
}

}  // namespace

extern "C" __declspec(dllexport) MMRESULT WINAPI timeBeginPeriod(UINT period) {
    if (!EnsureRealWinmm() || !g_begin_period) return TIMERR_NOCANDO;
    return g_begin_period(period);
}

extern "C" __declspec(dllexport) MMRESULT WINAPI timeEndPeriod(UINT period) {
    if (!EnsureRealWinmm() || !g_end_period) return TIMERR_NOCANDO;
    return g_end_period(period);
}

extern "C" __declspec(dllexport) MMRESULT WINAPI timeGetDevCaps(LPTIMECAPS caps, UINT size) {
    if (!EnsureRealWinmm() || !g_get_dev_caps) return TIMERR_NOCANDO;
    return g_get_dev_caps(caps, size);
}

extern "C" __declspec(dllexport) BOOL WINAPI PlaySoundW(LPCWSTR sound, HMODULE module, DWORD flags) {
    if (!EnsureRealWinmm() || !g_play_sound_w) return FALSE;
    return g_play_sound_w(sound, module, flags);
}

extern "C" __declspec(dllexport) BOOL WINAPI PlaySoundA(LPCSTR sound, HMODULE module, DWORD flags) {
    using Fn = BOOL(WINAPI*)(LPCSTR, HMODULE, DWORD);
    static Fn fn = nullptr;
    if (!fn) fn = reinterpret_cast<Fn>(GetRealWinmmProc("PlaySoundA"));
    return fn ? fn(sound, module, flags) : FALSE;
}

extern "C" __declspec(dllexport) DWORD WINAPI timeGetTime(void) {
    using Fn = DWORD(WINAPI*)();
    static Fn fn = nullptr;
    if (!fn) fn = reinterpret_cast<Fn>(GetRealWinmmProc("timeGetTime"));
    return fn ? fn() : 0;
}

#define NG4_DIAG_MMRESULT(name, params, args) \
    extern "C" __declspec(dllexport) MMRESULT WINAPI name params { \
        using Fn = MMRESULT(WINAPI*) params; \
        static Fn fn = nullptr; \
        if (!fn) { fn = reinterpret_cast<Fn>(GetRealWinmmProc(#name)); if (!fn) return MMSYSERR_NODRIVER; } \
        return fn args; \
    }

// Match the export closure already proven necessary for ReShade's app-local
// dxgi.dll and steamclient64.dll, plus the game's own three time imports.
NG4_DIAG_MMRESULT(timeSetEvent, (UINT uDelay, UINT uResolution, LPTIMECALLBACK fptc, DWORD_PTR dwUser, UINT fuEvent), (uDelay, uResolution, fptc, dwUser, fuEvent))
NG4_DIAG_MMRESULT(timeKillEvent, (UINT uTimerID), (uTimerID))
NG4_DIAG_MMRESULT(mixerOpen, (LPHMIXER phmx, UINT uMxId, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phmx, uMxId, dwCallback, dwInstance, fdwOpen))
NG4_DIAG_MMRESULT(mixerClose, (HMIXER hmx), (hmx))
NG4_DIAG_MMRESULT(mixerGetID, (HMIXEROBJ hmxobj, UINT* puMxId, DWORD fdwId), (hmxobj, puMxId, fdwId))
NG4_DIAG_MMRESULT(mixerGetDevCapsA, (UINT_PTR uMxId, LPMIXERCAPSA pmxcaps, UINT cbmxcaps), (uMxId, pmxcaps, cbmxcaps))
NG4_DIAG_MMRESULT(mixerGetDevCapsW, (UINT_PTR uMxId, LPMIXERCAPSW pmxcaps, UINT cbmxcaps), (uMxId, pmxcaps, cbmxcaps))
NG4_DIAG_MMRESULT(mixerGetControlDetailsA, (HMIXEROBJ hmxobj, LPMIXERCONTROLDETAILS pmxcd, DWORD fdwDetails), (hmxobj, pmxcd, fdwDetails))
NG4_DIAG_MMRESULT(mixerGetLineControlsA, (HMIXEROBJ hmxobj, LPMIXERLINECONTROLSA pmxlc, DWORD fdwControls), (hmxobj, pmxlc, fdwControls))
NG4_DIAG_MMRESULT(mixerGetLineInfoA, (HMIXEROBJ hmxobj, LPMIXERLINEA pmxl, DWORD fdwInfo), (hmxobj, pmxl, fdwInfo))
NG4_DIAG_MMRESULT(mixerGetLineInfoW, (HMIXEROBJ hmxobj, LPMIXERLINEW pmxl, DWORD fdwInfo), (hmxobj, pmxl, fdwInfo))
NG4_DIAG_MMRESULT(mixerSetControlDetails, (HMIXEROBJ hmxobj, LPMIXERCONTROLDETAILS pmxcd, DWORD fdwDetails), (hmxobj, pmxcd, fdwDetails))
NG4_DIAG_MMRESULT(waveOutOpen, (LPHWAVEOUT phwo, UINT uDeviceID, LPCWAVEFORMATEX pwfx, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phwo, uDeviceID, pwfx, dwCallback, dwInstance, fdwOpen))
NG4_DIAG_MMRESULT(waveOutClose, (HWAVEOUT hwo), (hwo))
NG4_DIAG_MMRESULT(waveOutMessage, (HWAVEOUT hwo, UINT uMsg, DWORD_PTR dw1, DWORD_PTR dw2), (hwo, uMsg, dw1, dw2))
NG4_DIAG_MMRESULT(waveOutGetDevCapsW, (UINT_PTR uDeviceID, LPWAVEOUTCAPSW pwoc, UINT cbwoc), (uDeviceID, pwoc, cbwoc))
NG4_DIAG_MMRESULT(waveOutGetDevCapsA, (UINT_PTR uDeviceID, LPWAVEOUTCAPSA pwoc, UINT cbwoc), (uDeviceID, pwoc, cbwoc))
NG4_DIAG_MMRESULT(waveOutGetID, (HWAVEOUT hwo, LPUINT puDeviceID), (hwo, puDeviceID))
NG4_DIAG_MMRESULT(waveOutPrepareHeader, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_DIAG_MMRESULT(waveOutUnprepareHeader, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_DIAG_MMRESULT(waveOutWrite, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_DIAG_MMRESULT(waveOutReset, (HWAVEOUT hwo), (hwo))
NG4_DIAG_MMRESULT(waveInOpen, (LPHWAVEIN phwi, UINT uDeviceID, LPCWAVEFORMATEX pwfx, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phwi, uDeviceID, pwfx, dwCallback, dwInstance, fdwOpen))
NG4_DIAG_MMRESULT(waveInClose, (HWAVEIN hwi), (hwi))
NG4_DIAG_MMRESULT(waveInMessage, (HWAVEIN hwi, UINT uMsg, DWORD_PTR dw1, DWORD_PTR dw2), (hwi, uMsg, dw1, dw2))
NG4_DIAG_MMRESULT(waveInPrepareHeader, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_DIAG_MMRESULT(waveInUnprepareHeader, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_DIAG_MMRESULT(waveInAddBuffer, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_DIAG_MMRESULT(waveInStart, (HWAVEIN hwi), (hwi))
NG4_DIAG_MMRESULT(waveInStop, (HWAVEIN hwi), (hwi))
NG4_DIAG_MMRESULT(waveInReset, (HWAVEIN hwi), (hwi))
NG4_DIAG_MMRESULT(waveInGetDevCapsA, (UINT_PTR uDeviceID, LPWAVEINCAPSA pwic, UINT cbwic), (uDeviceID, pwic, cbwic))
NG4_DIAG_MMRESULT(waveInGetDevCapsW, (UINT_PTR uDeviceID, LPWAVEINCAPSW pwic, UINT cbwic), (uDeviceID, pwic, cbwic))

#undef NG4_DIAG_MMRESULT

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        g_stop.store(false);
        HANDLE thread = CreateThread(nullptr, 0, &DiagnosticWorker, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stop.store(true);
    }
    return TRUE;
}
