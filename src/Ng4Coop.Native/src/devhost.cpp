// Standalone win32 preview host for the C UI prototype. It is NOT the game and
// is never loaded into the game. It lets the panel, room gates and Insert
// toggle be validated on their own.

#include <windows.h>

#include "ng4coop/flow.hpp"
#include "ng4coop/log.hpp"
#include "ng4coop/overlay.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

std::unique_ptr<ng4coop::CoopOverlay> g_overlay;
HWND g_gameWindow = nullptr;

void PaintMockGame(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(17, 17, 24));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    HFONT f1 = CreateFontW(-34, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT f2 = CreateFontW(-17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HGDIOBJ old = SelectObject(dc, f1);
    SetTextColor(dc, RGB(240, 235, 240));
    const wchar_t* title = L"模拟游戏窗口（不是实际游戏）";
    DrawTextW(dc, title, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    OffsetRect(&rc, 0, 72);
    SelectObject(dc, f2);
    SetTextColor(dc, RGB(160, 150, 170));
    const wchar_t* hint = L"按 Insert 开关联机面板；F1 添加模拟好友；F2 让模拟好友下一步。\r\n此窗口仅用于 C 阶段 UI / 流程验证，不读取或修改真实游戏。";
    DrawTextW(dc, hint, -1, &rc, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(f1);
    DeleteObject(f2);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK GameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: PaintMockGame(hwnd); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_KEYDOWN:
            if (g_overlay && (wParam == VK_F1 || wParam == VK_F2)) PostMessageW(g_overlay->Handle(), WM_KEYDOWN, wParam, 0);
            return 0;
        case WM_DESTROY:
            if (g_overlay) { g_overlay->Destroy(); g_overlay.reset(); }
            PostQuitMessage(0);
            return 0;
        default: return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

HWND CreateMockGameWindow(HINSTANCE instance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = GameWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Ng4CoopDevGameWindow";
    RegisterClassExW(&wc);
    const DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc{0, 0, 1280, 800};
    AdjustWindowRect(&rc, style, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"NG4 Co-op UI 原型 · 模拟游戏窗口（非实际游戏）", style,
                                100, 80, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, instance, nullptr);
    if (hwnd) { ShowWindow(hwnd, SW_SHOW); UpdateWindow(hwnd); }
    return hwnd;
}

bool WriteBmp(const std::filesystem::path& path, int width, int height, const std::vector<std::uint8_t>& bgra) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const int rowBytes = width * 3;
    const int padded = (rowBytes + 3) & ~3;
    const int pixelsSize = padded * height;
    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + pixelsSize;
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(BITMAPINFOHEADER);
    ih.biWidth = width;
    ih.biHeight = height; // bottom-up
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    ih.biCompression = BI_RGB;
    ih.biSizeImage = pixelsSize;
    DWORD written = 0;
    WriteFile(f, &fh, sizeof(fh), &written, nullptr);
    WriteFile(f, &ih, sizeof(ih), &written, nullptr);
    std::vector<std::uint8_t> row(padded, 0);
    for (int y = height - 1; y >= 0; --y) {
        const std::uint8_t* src = bgra.data() + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x) {
            row[x * 3 + 0] = src[x * 4 + 0];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 2];
        }
        WriteFile(f, row.data(), static_cast<DWORD>(padded), &written, nullptr);
    }
    CloseHandle(f);
    return true;
}

bool SnapshotOne(HWND owner, int index, const wchar_t* name, const std::wstring& directory, ng4coop::CoopOverlay& overlay) {
    const int w = ng4coop::CoopOverlay::kWidth;
    const int h = ng4coop::CoopOverlay::kHeight;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    overlay.Render(mem, w, h);
    GdiFlush();
    std::vector<std::uint8_t> pixels(static_cast<size_t>(w) * h * 4);
    memcpy(pixels.data(), bits, pixels.size());
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    wchar_t fileName[64]{};
    swprintf(fileName, 64, L"%02d-%ls.bmp", index, name);
    const auto out = std::filesystem::path(directory) / fileName;
    const bool ok = WriteBmp(out, w, h, pixels);
    ng4coop::LogInfo("snapshot.write path=" + ng4coop::WideToUtf8(out.wstring()) + " ok=" + (ok ? "1" : "0"));
    return ok;
}

void MakeReady(ng4coop::FlowDirector& f) {
    f.CreateRoom("host", "你（房主）");
    f.AddGuest("friend", "阿绫 · 好友");
    f.SetReady("host", true);
    f.SetReady("friend", true);
}

bool RunSnapshots(HINSTANCE instance, HWND owner, const std::wstring& directory) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    int index = 1;
    {
        ng4coop::CoopOverlay overlay(instance, owner, true);
        if (!overlay.Create()) {
            ng4coop::LogError("snapshot.overlay_create_failed error=" + std::to_string(GetLastError()));
            return false;
        }
        if (!SnapshotOne(owner, index++, L"home", directory, overlay)) return false;

        auto& f = overlay.Flow();
        MakeReady(f);
        if (!SnapshotOne(owner, index++, L"waiting-room-ready", directory, overlay)) return false;

        f.HostChooseMode("host", ng4coop::GameMode::Story);
        f.ConfirmStoryCharacter("host", "ayane");
        f.ConfirmStoryCharacter("friend", "ryu");
        if (!SnapshotOne(owner, index++, L"story-save-select", directory, overlay)) return false;

        f.EndSession();
        MakeReady(f);
        f.HostChooseMode("host", ng4coop::GameMode::Challenge);
        f.HostConfirmChallengeType("host", "chapter");
        f.HostDeclineResume("host");
        f.HostConfirmChallengeSave("host", "AUTO_EX_03");
        f.HostConfirmChallengeStage("host", "chapter_01");
        f.ChooseCharacter("host", "ayane");
        f.ChooseCharacter("friend", "ryu");
        if (!SnapshotOne(owner, index++, L"challenge-character-preset", directory, overlay)) return false;

        f.HostOpenSortie("host");
        f.ConfirmLoadout("host");
        if (!SnapshotOne(owner, index++, L"sortie-waiting-confirm", directory, overlay)) return false;

        f.ConfirmLoadout("friend");
        f.HostStart("host");
        f.HostBeginCutscene("host");
        f.SetCutsceneReady("host");
        f.SetCutsceneReady("friend");
        if (!SnapshotOne(owner, index++, L"cutscene-host-controls", directory, overlay)) return false;

        f.HostLeaveCutscene("host", true);
        f.SetWorldReady("host");
        f.SetWorldSynced("host");
        f.SetWorldReady("friend");
        if (!SnapshotOne(owner, index++, L"world-gate-waiting", directory, overlay)) return false;

        f.SetWorldSynced("friend");
        f.HostReleaseWorld("host");
        if (!SnapshotOne(owner, index++, L"in-game", directory, overlay)) return false;
        overlay.Destroy();
    }
    return true;
}

int RunNormal(HINSTANCE instance, int showCmd) {
    g_gameWindow = CreateMockGameWindow(instance);
    if (!g_gameWindow) return 2;
    g_overlay = std::make_unique<ng4coop::CoopOverlay>(instance, g_gameWindow, true);
    if (!g_overlay->Create()) return 3;
    g_overlay->Show();
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

bool ClickAt(HWND hwnd, int x, int y) {
    UpdateWindow(hwnd);
    const LPARAM pt = MAKELPARAM(x, y);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, pt);
    UpdateWindow(hwnd);
    return true;
}

void PumpFor(DWORD milliseconds) {
    const ULONGLONG deadline = GetTickCount64() + milliseconds;
    MSG msg{};
    while (GetTickCount64() < deadline) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
}

bool RunSmoke(HINSTANCE instance) {
    g_gameWindow = CreateMockGameWindow(instance);
    if (!g_gameWindow) return false;
    g_overlay = std::make_unique<ng4coop::CoopOverlay>(instance, g_gameWindow, true);
    if (!g_overlay->Create()) return false;
    g_overlay->Show();
    UpdateWindow(g_overlay->Handle());
    auto& f = g_overlay->Flow();
    auto step = [&](const char* name, bool ok) {
        ng4coop::LogInfo(std::string("ui.smoke ") + name + " ok=" + (ok ? "1" : "0") + " phase=" + std::to_string(static_cast<int>(f.GetPhase())));
        return ok;
    };
    bool ok = true;
    // Exercise the same show/hide path used by the hotkey. The physical
    // Insert polling itself needs a foreground desktop and is checked live.
    g_overlay->Hide();
    ok &= step("hide_overlay", !g_overlay->IsVisible());
    g_overlay->Show();
    PumpFor(160);
    ok &= step("show_overlay", g_overlay->IsVisible());
    SetForegroundWindow(g_overlay->Handle());
    UpdateWindow(g_overlay->Handle());
    // Click "创建房间" on the home panel.
    ClickAt(g_overlay->Handle(), 200, 326);
    ok &= step("create_room", f.GetPhase() == ng4coop::Phase::RoomWaiting && f.MemberCount() == 1);
    // Click "我准备好了", then use dev keys for the friend.
    ClickAt(g_overlay->Handle(), 923, 672);
    ok &= step("host_ready", f.ReadyCount() == 1);
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F1, 0);
    UpdateWindow(g_overlay->Handle());
    ok &= step("friend_join", f.MemberCount() == 2);
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F2, 0);
    UpdateWindow(g_overlay->Handle());
    ok &= step("friend_ready", f.AllReady());
    // Choose the story mode card (first card on the waiting room screen).
    ClickAt(g_overlay->Handle(), 170, 450);
    ok &= step("story_mode", f.GetPhase() == ng4coop::Phase::StoryCharacterSelect);
    // Pick Ayane card (third card), friend picks Ryu via F2.
    ClickAt(g_overlay->Handle(), 630, 450);
    ok &= step("host_character", f.FindMember("host") && f.FindMember("host")->characterId == "ayane");
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F2, 0);
    UpdateWindow(g_overlay->Handle());
    ok &= step("friend_character", f.GetPhase() == ng4coop::Phase::StorySaveSelect);
    // Pick New Game, then simulate an entrance cutscene.
    ClickAt(g_overlay->Handle(), 200, 425);
    ok &= step("story_save", f.GetPhase() == ng4coop::Phase::StartAuthorized);
    ClickAt(g_overlay->Handle(), 220, 520);
    ok &= step("cutscene_begin", f.GetPhase() == ng4coop::Phase::Cutscene && f.CutsceneReadyCount() == 1);
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F2, 0);
    UpdateWindow(g_overlay->Handle());
    ok &= step("friend_cutscene_ready", f.AllCutsceneReady());
    ClickAt(g_overlay->Handle(), 200, 560); // host skip
    ok &= step("host_skip", f.GetPhase() == ng4coop::Phase::WorldGate && f.WasLastCutsceneSkipped());
    ClickAt(g_overlay->Handle(), 150, 515); // host world ready
    ok &= step("host_world_ready", f.WorldReadyCount() == 1);
    ClickAt(g_overlay->Handle(), 410, 515); // host world sync
    ok &= step("host_world_sync", f.WorldSyncedCount() == 1);
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F2, 0);
    UpdateWindow(g_overlay->Handle());
    SendMessageW(g_overlay->Handle(), WM_KEYDOWN, VK_F2, 0);
    UpdateWindow(g_overlay->Handle());
    ok &= step("friend_world_sync", f.AllWorldReady() && f.AllWorldSynced());
    ClickAt(g_overlay->Handle(), 820, 555); // release GO
    ok &= step("release_go", f.GetPhase() == ng4coop::Phase::InGame);

    g_overlay->Hide();
    g_overlay->Destroy();
    g_overlay.reset();
    DestroyWindow(g_gameWindow);
    g_gameWindow = nullptr;
    ng4coop::LogInfo(std::string("ui.smoke.result ") + (ok ? "PASS" : "FAIL"));
    return ok;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int showCmd) {
    SetProcessDPIAware();
    const std::wstring data = ng4coop::ResolveDataDirectory(nullptr);
    ng4coop::LogScope log(data, L"ng4coop-dev", L"DEVHOST");
    ng4coop::LogInfo("devhost.start");

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring snapshotDir;
    bool smoke = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--snapshot" && i + 1 < argc) {
            snapshotDir = argv[i + 1];
            ++i;
        } else if (std::wstring(argv[i]) == L"--smoke") smoke = true;
    }
    if (argv) LocalFree(argv);

    if (!snapshotDir.empty()) {
        const bool ok = RunSnapshots(instance, nullptr, snapshotDir);
        ng4coop::LogInfo(std::string("devhost.snapshots ") + (ok ? "ok" : "failed"));
        return ok ? 0 : 4;
    }
    if (smoke) {
        const bool ok = RunSmoke(instance);
        ng4coop::LogInfo(std::string("devhost.smoke ") + (ok ? "ok" : "failed"));
        return ok ? 0 : 5;
    }
    return RunNormal(instance, showCmd);
}
