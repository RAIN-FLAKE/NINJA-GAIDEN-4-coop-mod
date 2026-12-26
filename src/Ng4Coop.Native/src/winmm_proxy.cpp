// NG4 Co-op basic validation: WINMM proxy + Insert overlay.
// This is NOT a finished co-op mod. It only proves that a separately managed
// winmm.dll can load, forward the game/ReShade-imported functions, and host
// the standalone Win32 UI prototype without modifying DINPUT8.dll or dxgi.dll.

#include <windows.h>

#include "ng4coop/log.hpp"
#include "ng4coop/overlay.hpp"
#include "ng4coop/c2_observer.hpp"
#include "ng4coop/local_room.hpp"
#include "ng4coop/steam_room.hpp"
#include "ng4coop/ui_hook_probe.hpp"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <string>

namespace {

constexpr wchar_t kVersion[] = L"0.1.0-probe";
HMODULE g_self = nullptr;
std::atomic<bool> g_stop{false};
std::atomic<int> g_forwardLogs{0};

using TimePeriodFn = MMRESULT(WINAPI*)(UINT);
using TimeGetDevCapsFn = MMRESULT(WINAPI*)(LPTIMECAPS, UINT);
using PlaySoundWFn = BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD);
HMODULE g_realWinmm = nullptr;
TimePeriodFn g_beginPeriod = nullptr;
TimePeriodFn g_endPeriod = nullptr;
TimeGetDevCapsFn g_getDevCaps = nullptr;
PlaySoundWFn g_playSoundW = nullptr;

bool EnsureRealWinmm() {
    if (g_realWinmm) return true;
    wchar_t sysDir[1024]{};
    const UINT n = GetSystemDirectoryW(sysDir, 1023);
    if (!n || n >= 1023) return false;
    std::wstring dll = std::wstring(sysDir) + L"\\winmm.dll";
    HMODULE mod = LoadLibraryW(dll.c_str());
    if (!mod) return false;
    g_beginPeriod = reinterpret_cast<TimePeriodFn>(GetProcAddress(mod, "timeBeginPeriod"));
    g_endPeriod = reinterpret_cast<TimePeriodFn>(GetProcAddress(mod, "timeEndPeriod"));
    g_getDevCaps = reinterpret_cast<TimeGetDevCapsFn>(GetProcAddress(mod, "timeGetDevCaps"));
    g_playSoundW = reinterpret_cast<PlaySoundWFn>(GetProcAddress(mod, "PlaySoundW"));
    if (!g_beginPeriod || !g_endPeriod || !g_getDevCaps || !g_playSoundW) return false;
    g_realWinmm = mod;
    return true;
}

void* GetRealWinmmProc(const char* name) {
    if (!EnsureRealWinmm()) return nullptr;
    return reinterpret_cast<void*>(GetProcAddress(g_realWinmm, name));
}

void ForwardLog(const char* name, unsigned value) {
    const int i = ++g_forwardLogs;
    if (i <= 8) ng4coop::LogInfo(std::string("winmm.forward ") + name + " value=" + std::to_string(value));
}

struct FindWindowContext {
    DWORD pid = 0;
    HWND result = nullptr;
};

BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindWindowContext*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 63);
    if (std::wstring(cls).find(L"Ng4CoopOverlay_") == 0) return TRUE;
    RECT r{};
    if (!GetWindowRect(hwnd, &r) || (r.right - r.left) < 320 || (r.bottom - r.top) < 200) return TRUE;
    ctx->result = hwnd;
    return FALSE;
}

HWND FindGameWindow() {
    FindWindowContext ctx{GetCurrentProcessId(), nullptr};
    EnumWindows(&FindGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.result;
}

bool EnvIsSet(const wchar_t* name) {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(name, value, 15) > 0 && value[0] != L'0';
}

DWORD WINAPI WorkerThread(LPVOID) {
    const std::wstring data = ng4coop::ResolveDataDirectory(g_self);
    ng4coop::LogScope scope(data, L"ng4coop", L"WINMM");
    ng4coop::LogInfo("winmm.loaded version=" + ng4coop::WideToUtf8(kVersion) + " pid=" + std::to_string(GetCurrentProcessId()) +
                     " module=" + ng4coop::WideToUtf8(ng4coop::GetModuleDirectory(g_self)));
    // C2-read 第0层: tail the existing game helper's read-only diagnostics.
    // No game memory is read or written here.
    ng4coop::C2Observer observer(ng4coop::GetModuleDirectory(g_self) + L"\\DINPUT8.log");
    // Steam relaunches the real game process with its own environment, so env
    // vars set before Start-Process do not reach the actual game. The scripts
    // therefore also drop test-mode flag files in <exe>\\Ng4Coop.
    const bool soloFlag = GetFileAttributesW((data + L"\\solo-test.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool soloTest = EnvIsSet(L"NG4COOP_SOLO_TEST") || soloFlag;
    const bool legacyInputGuard = EnvIsSet(L"NG4COOP_LEGACY_INPUT_GUARD") ||
        GetFileAttributesW((data + L"\\legacy-guard.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool uiHookProbe = EnvIsSet(L"NG4COOP_UI_HOOK_PROBE") ||
        GetFileAttributesW((data + L"\\ui-hook-probe.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    // QA-only: lets us test the SortieSetup block without replaying the whole
    // challenge path. Not a product input; user never needs this flag.
    const bool uiHookForceSortie = GetFileAttributesW((data + L"\\ui-hook-force-sortie.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    wchar_t transport[32]{};
    const bool localTransport = GetEnvironmentVariableW(L"NG4COOP_TRANSPORT", transport, 31) > 0 &&
                                _wcsicmp(transport, L"local") == 0 ||
                                GetFileAttributesW((data + L"\\local-test.flag").c_str()) != INVALID_FILE_ATTRIBUTES;

    std::unique_ptr<ng4coop::RoomBackend> roomBackend;
    std::unique_ptr<ng4coop::CoopOverlay> overlay;
    if (!EnvIsSet(L"NG4COOP_DISABLE_UI")) {
        // The game window may not exist yet at DLL_PROCESS_ATTACH. That is fine:
        // the overlay is created hidden, and PollInsert accepts any same-process
        // foreground window once the game shows it.
        if (!g_stop.load()) {
            HWND owner = FindGameWindow();
            // The real game now uses the live Steam room backend, not the
            // F1/F2 local simulation (devMode is reserved for DevHost).
            overlay = std::make_unique<ng4coop::CoopOverlay>(g_self, owner, false);
            if (overlay->Create()) {
                roomBackend = localTransport ? ng4coop::CreateLocalRoomBackend() : ng4coop::CreateSteamRoomBackend();
                overlay->SetRoomBackend(roomBackend.get());
                if (localTransport) ng4coop::LogInfo("transport.local enabled loopback=1");
                if (soloTest) {
                    overlay->Flow().SetSoloTest(true);
                    ng4coop::LogInfo("solo_test.enabled mode=1");
                }
                ng4coop::LogInfo("overlay.created owner=" + std::to_string(reinterpret_cast<std::uintptr_t>(owner)) +
                                 " size=" + std::to_string(ng4coop::CoopOverlay::kWidth) + "x" + std::to_string(ng4coop::CoopOverlay::kHeight));
            } else {
                ng4coop::LogError("overlay.create_failed error=" + std::to_string(GetLastError()));
                overlay.reset();
            }
        }
    } else {
        ng4coop::LogInfo("overlay.disabled_by_environment");
    }

    // This worker thread owns the overlay window. It must pump window
    // messages (timer -> PollInsert, paint, mouse, keyboard). The original
    // worker only slept; the DevHost smoke passed because DevHost had its own
    // message loop. PeekMessage here is what makes the DLL-hosted overlay live.
    ULONGLONG selectorBlockDue = 0;
    ng4coop::LogInfo(std::string("c2.enforce.mode=static-probe legacy_input_guard=") + (legacyInputGuard ? "1" : "0"));
    // Drain every observation produced by the last Poll. Several lines can
    // arrive in one read batch (e.g. selector confirmation followed by picker
    // lines); checking only LastKind dropped the selector bridge in real play.
    auto handleObservations = [&]() {
        const auto events = observer.TakeObservations();
        if (!overlay) return;
        for (const auto& ev : events) {
            if (ev.kind == ng4coop::C2ObservationKind::SelectorConfirmation) {
                const auto phase = overlay->Flow().GetPhase();
                const bool expected = phase == ng4coop::Phase::StoryCharacterSelect ||
                                      phase == ng4coop::Phase::CharacterPreset;
                int selectorIndex = -1;
                const size_t at = ev.line.find(" index=");
                if (at != std::string::npos) selectorIndex = std::atoi(ev.line.c_str() + at + 7);
                const bool applied = expected && overlay->ApplyObservedSelector(selectorIndex);
                ng4coop::LogInfo("c2.crosscheck selector_confirmation phase=" + std::to_string(static_cast<int>(phase)) +
                                 " in_room=" + (overlay->Flow().InRoom() ? "1" : "0") +
                                 " expected=" + (expected ? "1" : "0") + " index=" + std::to_string(selectorIndex) +
                                 " applied=" + (applied ? "1" : "0"));
            } else if (ev.kind == ng4coop::C2ObservationKind::SelectorInitialized) {
                // C2-enforce, first real guard: at SortieSetup the original
                // "操控角色" entry opens the character selector and already
                // exits the sortie menu (user-confirmed). That screen emits
                // "selector initialized" a few hundred ms before its confirm
                // event, so ask the foreground game window to cancel it.
                if (legacyInputGuard && overlay->Flow().InRoom() && overlay->Flow().GetPhase() == ng4coop::Phase::SortieSetup) {
                    // The selector logs "initialized" before it accepts input;
                    // the first Esc attempt at +0ms was ignored in real play.
                    // 300ms was too early on the first try after this screen
                    // opened (confirmation still arrived), while it worked on
                    // the retry. Wait 500ms before sending Backspace ("返回").
                    selectorBlockDue = GetTickCount64() + 500;
                    ng4coop::LogInfo("c2.enforce.selector_block_scheduled phase=10 delay_ms=500");
                }
            } else if (ev.kind == ng4coop::C2ObservationKind::TitleProbe) {
                const auto screen = ev.screen;
                if (screen != ng4coop::C2ObservedScreen::Unknown) {
                    const auto phase = overlay->Flow().GetPhase();
                    const bool prompt = screen == ng4coop::C2ObservedScreen::ChallengeResumePrompt &&
                                        phase == ng4coop::Phase::ChallengeResumePrompt;
                    const bool slots = screen == ng4coop::C2ObservedScreen::ChallengeLoadSlots &&
                                       phase == ng4coop::Phase::ChallengeSaveSelect;
                    const bool checkpoint = screen == ng4coop::C2ObservedScreen::StoryCheckpointOverwritePrompt &&
                                            phase == ng4coop::Phase::StorySaveSelect;
                    const char* name = screen == ng4coop::C2ObservedScreen::TitleMain ? "title_main"
                        : screen == ng4coop::C2ObservedScreen::ChallengeResumePrompt ? "challenge_resume_prompt"
                        : screen == ng4coop::C2ObservedScreen::ChallengeLoadSlots ? "challenge_load_slots"
                        : screen == ng4coop::C2ObservedScreen::StoryCheckpointOverwritePrompt ? "story_checkpoint_overwrite_prompt"
                        : "unknown";
                    ng4coop::LogInfo(std::string("c2.crosscheck screen observed=") + name +
                                     " phase=" + std::to_string(static_cast<int>(phase)) +
                                     " in_room=" + (overlay->Flow().InRoom() ? "1" : "0") +
                                     " expected=" + ((prompt || slots || checkpoint) ? "1" : "0"));
                }
            }
        }
        if (selectorBlockDue && GetTickCount64() >= selectorBlockDue) {
            selectorBlockDue = 0;
            // Target the real game window, not whatever has foreground focus:
            // the visible Ng4CoopOverlay itself was foreground during the
            // previous test, so Backspace went to the overlay and was lost.
            const HWND game = FindGameWindow();
            bool sent = false;
            if (game) {
                const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(VK_BACK, MAPVK_VK_TO_VSC));
                const LPARAM down = 1 | (scan << 16);
                const LPARAM up = down | (1LL << 30) | (1LL << 31);
                sent = PostMessageW(game, WM_KEYDOWN, VK_BACK, down) &&
                       PostMessageW(game, WM_CHAR, VK_BACK, down) &&
                       PostMessageW(game, WM_KEYUP, VK_BACK, up);
            }
            ng4coop::LogInfo(std::string("c2.enforce.selector_block phase=10 backspace_sent=") + (sent ? "1" : "0") +
                             " target_game_window=" + (game ? "1" : "0"));
        }
    };

    if (overlay) {
        if (EnvIsSet(L"NG4COOP_AUTO_SHOW")) {
            overlay->Show();
            ng4coop::LogInfo("overlay.auto_shown_for_test");
        }
        MSG msg{};
        bool running = true;
        while (!g_stop.load() && running) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { running = false; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!running) break;
            if (uiHookProbe) {
                ng4coop::UiHookProbeSetFlow(
                    uiHookForceSortie ? 10 : (overlay ? static_cast<int>(overlay->Flow().GetPhase()) : 0),
                    uiHookForceSortie || (overlay && overlay->Flow().InRoom()));
                ng4coop::UiHookProbeTick();
            }
            observer.Poll();
            handleObservations();
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        }
    } else {
        while (!g_stop.load()) {
            observer.Poll();
            handleObservations(); // drain so an observer without UI cannot grow forever
            Sleep(50);
        }
    }
    if (overlay) {
        overlay->Destroy();
        overlay.reset();
        ng4coop::LogInfo("overlay.destroyed_on_unload");
    }
    ng4coop::LogInfo("winmm.unloading");
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) MMRESULT WINAPI timeBeginPeriod(UINT period) {
    ForwardLog("timeBeginPeriod", period);
    if (!EnsureRealWinmm() || !g_beginPeriod) return 97; // TIMERR_NOCANDO
    return g_beginPeriod(period);
}

extern "C" __declspec(dllexport) MMRESULT WINAPI timeEndPeriod(UINT period) {
    ForwardLog("timeEndPeriod", period);
    if (!EnsureRealWinmm() || !g_endPeriod) return 97;
    return g_endPeriod(period);
}

extern "C" __declspec(dllexport) MMRESULT WINAPI timeGetDevCaps(LPTIMECAPS caps, UINT size) {
    ForwardLog("timeGetDevCaps", size);
    if (!EnsureRealWinmm() || !g_getDevCaps) return 97;
    return g_getDevCaps(caps, size);
}

// ReShade's app-local dxgi.dll imports PlaySoundW from WINMM.dll. If a minimal
// proxy omits this export, Windows cannot resolve dxgi's imports and the game
// exits during loader startup before any game/DINPUT log is written.
extern "C" __declspec(dllexport) BOOL WINAPI PlaySoundW(LPCWSTR sound, HMODULE module, DWORD flags) {
    ForwardLog("PlaySoundW", flags);
    if (!EnsureRealWinmm() || !g_playSoundW) return FALSE;
    return g_playSoundW(sound, module, flags);
}

// The game's exe, ReShade's dxgi.dll, DirectStorage and the Steam client
// (steamclient64.dll, loaded later by the game's SteamAPI) import more WINMM
// entry points than the time helpers + PlaySoundW. Missing exports make
// Windows loader refuse the importing module: dxgi caused "game does not
// start", steamclient64 caused "SteamAPI Initialize Error: Failed to load
// module ...\steamclient64.dll". Export the full set observed in those
// modules and forward each call to the system winmm.dll. x64 has one calling
// convention, but exact C signatures are still used so the asm stays here.
#define NG4_PROXY_MMRESULT(name, params, args) \
    extern "C" __declspec(dllexport) MMRESULT WINAPI name params { \
        using Fn = MMRESULT(WINAPI*) params; \
        static Fn fn = nullptr; \
        if (!fn) { fn = reinterpret_cast<Fn>(GetRealWinmmProc(#name)); if (!fn) return MMSYSERR_NODRIVER; } \
        return fn args; \
    }

// --- time / multimedia timer (steamwebrtc64.dll uses timeGetTime, timeSetEvent, timeKillEvent) ---
extern "C" __declspec(dllexport) DWORD WINAPI timeGetTime(void) {
    using Fn = DWORD(WINAPI*)();
    static Fn fn = nullptr;
    if (!fn) fn = reinterpret_cast<Fn>(GetRealWinmmProc("timeGetTime"));
    return fn ? fn() : 0;
}
NG4_PROXY_MMRESULT(timeSetEvent, (UINT uDelay, UINT uResolution, LPTIMECALLBACK fptc, DWORD_PTR dwUser, UINT fuEvent), (uDelay, uResolution, fptc, dwUser, fuEvent))
NG4_PROXY_MMRESULT(timeKillEvent, (UINT uTimerID), (uTimerID))

// --- Steam client wave/mixer imports (steamclient64.dll) ---
NG4_PROXY_MMRESULT(mixerOpen, (LPHMIXER phmx, UINT uMxId, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phmx, uMxId, dwCallback, dwInstance, fdwOpen))
NG4_PROXY_MMRESULT(mixerClose, (HMIXER hmx), (hmx))
NG4_PROXY_MMRESULT(mixerGetID, (HMIXEROBJ hmxobj, UINT* puMxId, DWORD fdwId), (hmxobj, puMxId, fdwId))
NG4_PROXY_MMRESULT(mixerGetDevCapsA, (UINT_PTR uMxId, LPMIXERCAPSA pmxcaps, UINT cbmxcaps), (uMxId, pmxcaps, cbmxcaps))
NG4_PROXY_MMRESULT(mixerGetDevCapsW, (UINT_PTR uMxId, LPMIXERCAPSW pmxcaps, UINT cbmxcaps), (uMxId, pmxcaps, cbmxcaps))
NG4_PROXY_MMRESULT(mixerGetControlDetailsA, (HMIXEROBJ hmxobj, LPMIXERCONTROLDETAILS pmxcd, DWORD fdwDetails), (hmxobj, pmxcd, fdwDetails))
NG4_PROXY_MMRESULT(mixerGetLineControlsA, (HMIXEROBJ hmxobj, LPMIXERLINECONTROLSA pmxlc, DWORD fdwControls), (hmxobj, pmxlc, fdwControls))
NG4_PROXY_MMRESULT(mixerGetLineInfoA, (HMIXEROBJ hmxobj, LPMIXERLINEA pmxl, DWORD fdwInfo), (hmxobj, pmxl, fdwInfo))
NG4_PROXY_MMRESULT(mixerGetLineInfoW, (HMIXEROBJ hmxobj, LPMIXERLINEW pmxl, DWORD fdwInfo), (hmxobj, pmxl, fdwInfo))
NG4_PROXY_MMRESULT(mixerSetControlDetails, (HMIXEROBJ hmxobj, LPMIXERCONTROLDETAILS pmxcd, DWORD fdwDetails), (hmxobj, pmxcd, fdwDetails))
NG4_PROXY_MMRESULT(waveOutOpen, (LPHWAVEOUT phwo, UINT uDeviceID, LPCWAVEFORMATEX pwfx, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phwo, uDeviceID, pwfx, dwCallback, dwInstance, fdwOpen))
NG4_PROXY_MMRESULT(waveOutClose, (HWAVEOUT hwo), (hwo))
NG4_PROXY_MMRESULT(waveOutMessage, (HWAVEOUT hwo, UINT uMsg, DWORD_PTR dw1, DWORD_PTR dw2), (hwo, uMsg, dw1, dw2))
NG4_PROXY_MMRESULT(waveOutGetDevCapsW, (UINT_PTR uDeviceID, LPWAVEOUTCAPSW pwoc, UINT cbwoc), (uDeviceID, pwoc, cbwoc))
NG4_PROXY_MMRESULT(waveOutGetDevCapsA, (UINT_PTR uDeviceID, LPWAVEOUTCAPSA pwoc, UINT cbwoc), (uDeviceID, pwoc, cbwoc))
NG4_PROXY_MMRESULT(waveOutGetID, (HWAVEOUT hwo, LPUINT puDeviceID), (hwo, puDeviceID))
NG4_PROXY_MMRESULT(waveOutPrepareHeader, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_PROXY_MMRESULT(waveOutUnprepareHeader, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_PROXY_MMRESULT(waveOutWrite, (HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh), (hwo, pwh, cbwh))
NG4_PROXY_MMRESULT(waveOutReset, (HWAVEOUT hwo), (hwo))
NG4_PROXY_MMRESULT(waveInOpen, (LPHWAVEIN phwi, UINT uDeviceID, LPCWAVEFORMATEX pwfx, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen), (phwi, uDeviceID, pwfx, dwCallback, dwInstance, fdwOpen))
NG4_PROXY_MMRESULT(waveInClose, (HWAVEIN hwi), (hwi))
NG4_PROXY_MMRESULT(waveInMessage, (HWAVEIN hwi, UINT uMsg, DWORD_PTR dw1, DWORD_PTR dw2), (hwi, uMsg, dw1, dw2))
NG4_PROXY_MMRESULT(waveInPrepareHeader, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_PROXY_MMRESULT(waveInUnprepareHeader, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_PROXY_MMRESULT(waveInAddBuffer, (HWAVEIN hwi, LPWAVEHDR pwh, UINT cbwh), (hwi, pwh, cbwh))
NG4_PROXY_MMRESULT(waveInStart, (HWAVEIN hwi), (hwi))
NG4_PROXY_MMRESULT(waveInStop, (HWAVEIN hwi), (hwi))
NG4_PROXY_MMRESULT(waveInReset, (HWAVEIN hwi), (hwi))
NG4_PROXY_MMRESULT(waveInGetDevCapsA, (UINT_PTR uDeviceID, LPWAVEINCAPSA pwic, UINT cbwic), (uDeviceID, pwic, cbwic))
NG4_PROXY_MMRESULT(waveInGetDevCapsW, (UINT_PTR uDeviceID, LPWAVEINCAPSW pwic, UINT cbwic), (uDeviceID, pwic, cbwic))

extern "C" __declspec(dllexport) BOOL WINAPI PlaySoundA(LPCSTR sound, HMODULE module, DWORD flags) {
    using Fn = BOOL(WINAPI*)(LPCSTR, HMODULE, DWORD);
    static Fn fn = nullptr;
    if (!fn) fn = reinterpret_cast<Fn>(GetRealWinmmProc("PlaySoundA"));
    return fn ? fn(sound, module, flags) : FALSE;
}

#undef NG4_PROXY_MMRESULT

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        g_stop.store(false);
        HANDLE thread = CreateThread(nullptr, 0, &WorkerThread, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stop.store(true);
    }
    return TRUE;
}
