// A 闸门的独立加载探针：和游戏/ReShade 一样从 WINMM.dll 导入三时间函数 + PlaySoundW。
// 放在含本项目 WINMM.dll 的目录中运行，即可验证同目录优先加载与四个导出转发。
#include <windows.h>
#include <mmsystem.h>
#include <cstdio>
#include <string>

namespace {

bool EnvIsSet(const wchar_t* name) {
    wchar_t value[16]{};
    return GetEnvironmentVariableW(name, value, 15) > 0 && value[0] != L'0';
}

BOOL CALLBACK FindOverlayProc(HWND hwnd, LPARAM state) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, 127);
    if (std::wstring(cls).find(L"Ng4CoopOverlay_") == 0) {
        *reinterpret_cast<HWND*>(state) = hwnd;
        return FALSE;
    }
    return TRUE;
}

HWND FindVisibleOverlay() {
    HWND result = nullptr;
    EnumWindows(&FindOverlayProc, reinterpret_cast<LPARAM>(&result));
    return result;
}

} // namespace

int main() {
    // Give the proxy's worker thread time to open its log before the first call.
    Sleep(250);
    TIMECAPS caps{};
    const MMRESULT capsResult = timeGetDevCaps(&caps, sizeof(caps));
    const MMRESULT beginResult = timeBeginPeriod(1);
    const MMRESULT endResult = timeEndPeriod(1);
    // The game's ReShade dxgi.dll imports this from the same WINMM.dll. Call
    // SND_PURGE (null handle, flags 0) so the probe only checks export binding
    // and forwarding without playing audio.
    const BOOL soundResult = PlaySoundW(nullptr, nullptr, 0);
    std::printf("timeGetDevCaps=%u min=%u max=%u begin=%u end=%u sound=%d\n",
                static_cast<unsigned>(capsResult), caps.wPeriodMin, caps.wPeriodMax,
                static_cast<unsigned>(beginResult), static_cast<unsigned>(endResult), static_cast<int>(soundResult));
    bool ok = capsResult == TIMERR_NOERROR && beginResult == TIMERR_NOERROR && endResult == TIMERR_NOERROR &&
              soundResult != FALSE && caps.wPeriodMin > 0 && caps.wPeriodMax >= caps.wPeriodMin;
    if (EnvIsSet(L"NG4COOP_AUTO_SHOW")) {
        HWND overlay = nullptr;
        for (int i = 0; i < 120 && !overlay; ++i) {
            overlay = FindVisibleOverlay();
            if (!overlay) Sleep(50);
        }
        std::printf("ui_overlay_visible=%d\n", overlay ? 1 : 0);
        bool hidden = false;
        if (overlay) {
            PostMessageW(overlay, WM_KEYDOWN, VK_ESCAPE, 0);
            for (int i = 0; i < 30; ++i) {
                Sleep(20);
                if (!IsWindowVisible(overlay)) { hidden = true; break; }
            }
        }
        std::printf("ui_overlay_hidden_after_esc=%d\n", hidden ? 1 : 0);
        ok = ok && overlay != nullptr && hidden;
    }
    return ok ? 0 : 1;
}
