// Non-game smoke/self-test helper: LoadLibrary an explicit DLL path, give its
// worker time to reach the AOB-miss abort path, then exit.  Never launches a
// game and never edits code or data.
#include <windows.h>

#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        wprintf(L"usage: diag_a1_failprobe.exe <absolute WINMM.dll>\n");
        return 2;
    }
    HMODULE mod = LoadLibraryW(argv[1]);
    if (!mod) {
        std::printf("LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }
    using CapsFn = UINT(WINAPI*)(LPTIMECAPS, UINT);
    auto caps_fn = reinterpret_cast<CapsFn>(GetProcAddress(mod, "timeGetDevCaps"));
    TIMECAPS caps{};
    const UINT caps_result = caps_fn ? caps_fn(&caps, sizeof(caps)) : 0xffffffffu;
    std::printf("loaded=%p timeGetDevCaps=%u min=%u\n", mod, caps_result, caps.wPeriodMin);
    Sleep(28000);  // kAobScanTimeoutMs is 25 s; this lets the fail-safe path finish logging.
    return 0;
}
