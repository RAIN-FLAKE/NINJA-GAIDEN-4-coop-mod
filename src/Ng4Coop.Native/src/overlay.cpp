#include "ng4coop/overlay.hpp"

#include "ng4coop/log.hpp"
#include "ng4coop/room_backend.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>

namespace ng4coop {

namespace {

enum : int {
    A_TAB_ROOM = 1, A_TAB_JOIN, A_TAB_SETTINGS,
    A_CREATE_ROOM, A_READY_TOGGLE, A_LEAVE_ROOM, A_ABORT_TO_LOBBY,
    A_INVITE, A_COPY_ID,
    A_DEV_ADD_FRIEND,
    A_JOIN_LOBBY,
    A_MODE_STORY = 20, A_MODE_CHALLENGE, A_MODE_TRAINING,
    A_CHAR_BASE = 40,
    A_STORY_NEW = 60, A_STORY_CONTINUE, A_STORY_SLOT1, A_STORY_SLOT2,
    A_CHALLENGE_TYPE_BASE = 80,
    A_RESUME_NO = 100, A_RESUME_YES,
    A_CHALLENGE_SAVE_BASE = 120,
    A_STAGE_BASE = 140,
    A_TRAINING_BASE = 170,
    A_OPEN_SORTIE = 190, A_EDIT_LOADOUT, A_CONFIRM_LOADOUT, A_START_SORTIE,
    A_SIM_CUTSCENE = 210, A_SIM_WORLD, A_SKIP_CUTSCENE, A_FINISH_CUTSCENE,
    A_HOST_WORLD_READY = 230, A_HOST_WORLD_SYNC, A_RELEASE_WORLD,
    A_BACK_TO_ROOM = 250,
    A_SOLO_TEST_TOGGLE = 260,
    A_TOGGLE_NET_METRICS = 261,
    A_TOGGLE_SOLO_SAVE_GUARD = 262,
    A_GUEST_SIM_TOGGLE = 263,
    A_GUEST_START_NATIVE_FLOW = 264,
    A_GUEST_REOPEN_EQUIP = 265,
    A_TOGGLE_SOLO_DEATH_TEST = 266,
    A_HOST_RALLY_PEERS = 267
};

struct CharacterDef {
    const wchar_t* name;
    const wchar_t* subtitle;
    const char* id;
};
const CharacterDef kCharacters[] = {
    {L"八云", L"YAKUMO", "yakumo"},
    {L"隼龙", L"HAYABUSA", "ryu"},
    {L"绫音", L"AYANE", "ayane"},
    {L"濑织", L"SEORI", "seori"},
};

const wchar_t* CharacterName(const std::string& id) {
    for (const auto& c : kCharacters) {
        if (id == c.id) return c.name;
    }
    return L"—";
}

COLORREF Blend(COLORREF a, COLORREF b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    const auto r = static_cast<int>(GetRValue(a) * (1 - t) + GetRValue(b) * t);
    const auto g = static_cast<int>(GetGValue(a) * (1 - t) + GetGValue(b) * t);
    const auto bl = static_cast<int>(GetBValue(a) * (1 - t) + GetBValue(b) * t);
    return RGB(r, g, bl);
}

// Authentic NINJA GAIDEN 4 Crimson Cyber-Ninja Palette (matched to game Title & Dialog UI)
constexpr COLORREF kBg = RGB(15, 10, 19);           // Deep obsidian-plum backdrop
constexpr COLORREF kGrid = RGB(26, 18, 33);         // Subtle cyber micro-grid
constexpr COLORREF kPanel = RGB(22, 15, 29);        // Inner card fill
constexpr COLORREF kPanel2 = RGB(31, 20, 39);       // Elevated / hover card fill
constexpr COLORREF kBorder = RGB(128, 24, 44);      // Razor crimson hairline
constexpr COLORREF kBorderDim = RGB(74, 24, 38);    // Muted crimson divider
constexpr COLORREF kText = RGB(248, 240, 243);      // Warm ivory text
constexpr COLORREF kMuted = RGB(182, 146, 158);     // Rose-muted secondary text
constexpr COLORREF kAccent = RGB(230, 36, 66);      // NG4 signature scarlet-crimson
constexpr COLORREF kAccentHi = RGB(255, 58, 88);    // Bright crimson highlight bar
constexpr COLORREF kAccentDim = RGB(78, 16, 30);    // Deep crimson wash
constexpr COLORREF kGreen = RGB(46, 232, 160);      // Glowing jade cyber-hex (from CHALLENGE icon)
constexpr COLORREF kAmber = RGB(244, 188, 92);      // Warning gold
constexpr COLORREF kDim = RGB(104, 82, 94);         // Disabled / mod-locked muted text
constexpr COLORREF kBlue = RGB(108, 188, 240);      // Guest / info cyan

bool Contains(const RECT& r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

void SetClipboardText(HWND hwnd, const std::wstring& value) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    const SIZE_T bytes = (value.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* target = GlobalLock(mem);
        if (target) {
            memcpy(target, value.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

std::string GetClipboardText(HWND hwnd) {
    std::string result;
    if (!OpenClipboard(hwnd)) return result;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data))) {
            result = WideToUtf8(text);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return result;
}

} // namespace

CoopOverlay::CoopOverlay(HINSTANCE instance, HWND owner, bool devMode)
    : instance_(instance), owner_(owner), devMode_(devMode) {
    wchar_t classBuf[96]{};
    swprintf(classBuf, 96, L"Ng4CoopOverlay_%lu_%p", GetCurrentProcessId(), static_cast<void*>(this));
    windowClass_ = classBuf;
}

CoopOverlay::~CoopOverlay() {
    Destroy();
}

void CoopOverlay::SetRoomBackend(RoomBackend* backend) {
    backend_ = backend;
    if (backend_) {
        const std::string id = backend_->LocalId();
        if (!id.empty()) localId_ = id;
    } else {
        localId_ = "host";
    }
}

bool CoopOverlay::Create() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &CoopOverlay::WndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = windowClass_.c_str();
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    classRegistered_ = true;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + (work.right - work.left - kWidth) / 2;
    int y = work.top + (work.bottom - work.top - kHeight) / 2;

    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, windowClass_.c_str(), L"NG4 Co-op · 多人联机",
                            WS_POPUP, x, y, kWidth, kHeight, owner_, nullptr, instance_, this);
    if (!hwnd_) return false;
    CreateFonts();
    SetTimer(hwnd_, 1, 30, nullptr);
    return true;
}

void CoopOverlay::Destroy() {
    if (hwnd_) {
        KillTimer(hwnd_, 1);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    DestroyBgCache();
    DestroyFonts();
    if (classRegistered_) {
        UnregisterClassW(windowClass_.c_str(), instance_);
        classRegistered_ = false;
    }
}

void CoopOverlay::DestroyBgCache() {
    if (bgCache_) {
        DeleteObject(bgCache_);
        bgCache_ = nullptr;
    }
    bgCacheW_ = 0;
    bgCacheH_ = 0;
}

void CoopOverlay::EnsureBgCache(HDC refDc, int width, int height) {
    if (bgCache_ && bgCacheW_ == width && bgCacheH_ == height) return;
    DestroyBgCache();
    HDC mem = CreateCompatibleDC(refDc);
    HBITMAP bmp = CreateCompatibleBitmap(refDc, width, height);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    FillRect(mem, 0, 0, width, height, kBg);
    DrawMicroGrid(mem, 0, 0, width, height, 22, kGrid);
    HPEN outPen = CreatePen(PS_SOLID, 1, kBorder);
    HGDIOBJ oldP = SelectObject(mem, outPen);
    HGDIOBJ oldB = SelectObject(mem, GetStockObject(HOLLOW_BRUSH));
    Rectangle(mem, 6, 6, width - 6, height - 6);
    SelectObject(mem, oldB);
    SelectObject(mem, oldP);
    DeleteObject(outPen);
    DrawCornerTicks(mem, 14, 14, width - 28, height - 28, 7, kAccent);
    DrawDiamond(mem, width / 2, 7, 5, kAccent, kAccentHi);
    DrawDiamond(mem, width / 2, height - 7, 5, kAccent, kAccentHi);

    SelectObject(mem, oldBmp);
    DeleteDC(mem);
    bgCache_ = bmp;
    bgCacheW_ = width;
    bgCacheH_ = height;
}

void CoopOverlay::MarkDirty() {
    dirty_ = true;
    if (hwnd_ && visible_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

std::uint64_t CoopOverlay::ComputeRenderStateHash() const {
    auto fnv = [](std::uint64_t h, std::uint64_t v) {
        return (h ^ v) * 1099511628211ull;
    };
    std::uint64_t h = 14695981039346656037ull;
    h = fnv(h, static_cast<std::uint64_t>(flow_.GetPhase()));
    h = fnv(h, flow_.InRoom() ? 1ull : 0ull);
    h = fnv(h, static_cast<std::uint64_t>(flow_.MemberCount()));
    h = fnv(h, static_cast<std::uint64_t>(flow_.ReadyCount()));
    h = fnv(h, flow_.SoloTest() ? 1ull : 0ull);
    h = fnv(h, guestSimMode_ ? 1ull : 0ull);
    h = fnv(h, static_cast<std::uint64_t>(guestSimStage_));
    h = fnv(h, guestLoadoutDone_ ? 1ull : 0ull);
    h = fnv(h, onTitleScreen_ ? 1ull : 0ull);
    h = fnv(h, guestSimLaunchAuthorized_ ? 1ull : 0ull);
    h = fnv(h, showNetMetrics_ ? 1ull : 0ull);
    h = fnv(h, soloSaveGuardTest_ ? 1ull : 0ull);
    h = fnv(h, soloDeathReviveTest_ ? 1ull : 0ull);
    h = fnv(h, saveGuardInstalled_ ? 1ull : 0ull);
    h = fnv(h, saveGuardActive_ ? 1ull : 0ull);
    h = fnv(h, saveWritesBlocked_);
    h = fnv(h, hasPlayableAyane_ ? 1ull : 0ull);
    h = fnv(h, hasSeoriUnlocker_ ? 1ull : 0ull);
    h = fnv(h, static_cast<std::uint64_t>(homeTab_));
    h = fnv(h, static_cast<std::uint64_t>(hoverId_));
    for (const auto& m : flow_.Snapshot()) {
        h = fnv(h, m.ready ? 1ull : 0ull);
        for (char c : m.characterId) h = fnv(h, static_cast<unsigned char>(c));
    }
    for (wchar_t c : notice_) h = fnv(h, static_cast<std::uint64_t>(c));
    for (wchar_t c : runtimeStatus_) h = fnv(h, static_cast<std::uint64_t>(c));
    return h;
}

void CoopOverlay::CreateFonts() {
    DestroyFonts();
    const wchar_t* face = L"Microsoft YaHei UI";
    fontTitle_ = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontHero_ = CreateFontW(-31, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontH1_ = CreateFontW(-21, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontH2_ = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontBody_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontSmall_ = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontButton_ = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    fontTiny_ = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

void CoopOverlay::DestroyFonts() {
    for (HFONT* f : {&fontTitle_, &fontHero_, &fontH1_, &fontH2_, &fontBody_, &fontSmall_, &fontButton_, &fontTiny_}) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

LRESULT CALLBACK CoopOverlay::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    CoopOverlay* self = nullptr;
    if (message == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<CoopOverlay*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<CoopOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT CoopOverlay::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd_, &ps);
            RECT client{};
            GetClientRect(hwnd_, &client);
            Render(dc, client.right - client.left, client.bottom - client.top);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: {
            RECT client{};
            GetClientRect(hwnd_, &client);
            Render(reinterpret_cast<HDC>(wParam), client.right - client.left, client.bottom - client.top);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!visible_) return 0;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            const int x = static_cast<short>(LOWORD(lParam));
            const int y = static_cast<short>(HIWORD(lParam));
            int hit = 0;
            for (const auto& h : hits_) {
                if (h.enabled && Contains(h.rect, x, y)) { hit = h.id; break; }
            }
            if (hit != hoverId_) {
                hoverId_ = hit;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (hoverId_ != 0) { hoverId_ = 0; InvalidateRect(hwnd_, nullptr, FALSE); }
            return 0;
        case WM_LBUTTONUP: {
            if (!visible_) return 0;
            const int x = static_cast<short>(LOWORD(lParam));
            const int y = static_cast<short>(HIWORD(lParam));
            OnClick(x, y);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (!visible_) return 0;
            const int y = static_cast<short>(HIWORD(lParam));
            if (y < 60) {
                ReleaseCapture();
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { Hide(); return 0; }
            if (devMode_ && !backend_ && wParam == VK_F1) { SimulateAddFriend(); return 0; }
            if (devMode_ && !backend_ && wParam == VK_F2) { SimulateFriendNext(); return 0; }
            return 0;
        case WM_TIMER:
            if (wParam == 1) {
                PollInsert();
                if (guestSimMode_) {
                    if (guestSimLaunchAtMs_ != 0 && GetTickCount64() >= guestSimLaunchAtMs_) {
                        guestSimLaunchAtMs_ = 0;
                        guestSimLaunchAuthorized_ = true;
                        LogInfo("guest_sim.auto_launch_authorized");
                        MarkDirty();
                        Hide();
                    }
                } else if (backend_) {
                    const std::string id = backend_->LocalId();
                    if (!id.empty() && id != localId_) localId_ = id;
                    backend_->Tick(flow_);
                    const std::string message = backend_->TakeNotice();
                    if (!message.empty()) SetNotice(message);
                }
                UpdateC2GateDryRun();
                if (visible_) {
                    const std::uint64_t h = ComputeRenderStateHash();
                    if (dirty_ || h != lastRenderStateHash_) {
                        dirty_ = false;
                        lastRenderStateHash_ = h;
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            return 0;
        case WM_CLOSE:
            Hide();
            return 0;
        default:
            return DefWindowProcW(hwnd_, message, wParam, lParam);
    }
}

void CoopOverlay::PollInsert() {
    const bool down = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (down && !insertWasDown_) {
        const HWND fg = GetForegroundWindow();
        DWORD foregroundPid = 0;
        if (fg) GetWindowThreadProcessId(fg, &foregroundPid);
        // Inside the game process the foreground window may be a different
        // top-level window than the one sampled as owner at startup (or the
        // owner may be null when the game window appeared late). Same-process
        // foreground is enough and still avoids toggling while another app is
        // in the foreground.
        const bool allowed = (fg == hwnd_) || (fg == owner_) || foregroundPid == GetCurrentProcessId();
        if (allowed) Toggle();
    }
    insertWasDown_ = down;
}

void CoopOverlay::Show() {
    if (!hwnd_ || visible_) return;
    previousForeground_ = GetForegroundWindow();
    int x = 0, y = 0;
    RECT anchor{};
    if (owner_ && IsWindow(owner_) && GetWindowRect(owner_, &anchor)) {
        x = anchor.left + ((anchor.right - anchor.left) - kWidth) / 2;
        y = anchor.top + ((anchor.bottom - anchor.top) - kHeight) / 2;
    } else if (!GetWindowRect(hwnd_, &anchor)) {
        x = (GetSystemMetrics(SM_CXSCREEN) - kWidth) / 2;
        y = (GetSystemMetrics(SM_CYSCREEN) - kHeight) / 2;
    } else {
        x = anchor.left;
        y = anchor.top;
    }
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    x = std::clamp(x, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - kWidth));
    y = std::clamp(y, static_cast<int>(work.top), std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - kHeight));
    visible_ = true;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, kWidth, kHeight, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    LogInfo("overlay.shown");
}

void CoopOverlay::Hide() {
    if (!hwnd_ || !visible_) return;
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    insertWasDown_ = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    // Avoid synchronous cross-thread SetForegroundWindow when unowned: hiding
    // the topmost popup already returns focus smoothly to the game window
    // without racing the game's D3D12/InputManager WM_ACTIVATE handler.
    if (owner_ && previousForeground_ && IsWindow(previousForeground_)) {
        SetForegroundWindow(previousForeground_);
    }
    previousForeground_ = nullptr;
    LogInfo("overlay.hidden");
}

void CoopOverlay::Toggle() {
    if (visible_) Hide(); else Show();
}

void CoopOverlay::SetNotice(const std::string& text) {
    notice_ = Utf8ToWide(text);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

MemberView CoopOverlay::LocalMember() const {
    if (const auto* m = flow_.FindMember(localId_.empty() ? "host" : localId_)) return *m;
    MemberView v;
    v.id = localId_.empty() ? "host" : localId_;
    v.name = "你";
    v.isHost = flow_.HostId().empty() ? (localId_ == "host") : (localId_ == flow_.HostId());
    return v;
}

MemberView CoopOverlay::FriendMember() const {
    if (const auto* m = flow_.FindMember("friend")) return *m;
    return {};
}

bool CoopOverlay::HasFriend() const {
    return flow_.FindMember("friend") != nullptr;
}

void CoopOverlay::SimulateAddFriend() {
    if (!devMode_ || backend_) return;
    if (flow_.GetPhase() == Phase::RoomWaiting && !HasFriend()) {
        if (flow_.AddGuest("friend", "阿绫 · 好友")) {
            SetNotice("UI 原型：已模拟好友“阿绫”加入房间（F2 可模拟好友的下一步）。");
        } else {
            SetNotice(flow_.LastError());
        }
    } else if (flow_.GetPhase() == Phase::RoomWaiting) {
        SetNotice("等待房间里已有模拟好友。");
    }
}

void CoopOverlay::SimulateFriendNext() {
    if (!devMode_ || backend_ || !flow_.InRoom()) return;
    if (!HasFriend()) {
        SetNotice("先按 F1（或点“添加模拟好友”）把好友放进房间。");
        return;
    }
    const auto friendView = FriendMember();
    const auto localView = LocalMember();
    bool acted = false;
    switch (flow_.GetPhase()) {
        case Phase::RoomWaiting:
            if (!friendView.ready) acted = flow_.SetReady("friend", true);
            else SetNotice("模拟好友已准备，等待你在底部点“我准备好了”。");
            break;
        case Phase::StoryCharacterSelect:
            if (friendView.characterId.empty()) {
                const std::string pick = localView.characterId == "ryu" ? "seori" : "ryu";
                acted = flow_.ConfirmStoryCharacter("friend", pick);
            } else {
                SetNotice("模拟好友已选角，等待你选好。");
            }
            break;
        case Phase::CharacterPreset:
            if (friendView.characterId.empty()) {
                const std::string pick = localView.characterId == "ayane" ? "ryu" : "ayane";
                acted = flow_.ChooseCharacter("friend", pick);
            } else {
                SetNotice("模拟好友已选角。全员选好后，房主点“进入出击设置”。");
            }
            break;
        case Phase::SortieSetup:
            if (!friendView.loadoutConfirmed) acted = flow_.ConfirmLoadout("friend");
            else SetNotice("模拟好友已确认配装，等待你确认并由房主开始。");
            break;
        case Phase::Cutscene:
            if (!friendView.cutsceneReady) acted = flow_.SetCutsceneReady("friend");
            else SetNotice("模拟好友的过场资源已就绪。");
            break;
        case Phase::WorldGate:
            if (!friendView.worldReady) acted = flow_.SetWorldReady("friend");
            else if (!friendView.worldSynced) acted = flow_.SetWorldSynced("friend");
            else SetNotice("模拟好友已加载并同步世界。");
            break;
        case Phase::StorySaveSelect:
        case Phase::ChallengeTypeSelect:
            SetNotice("这一步由房主选择；模拟好友只读跟随。");
            break;
        case Phase::ChallengeResumePrompt:
            SetNotice("这一步只由房主回答；模拟好友本地的中断询问被抑制。");
            break;
        case Phase::ChallengeSaveSelect:
        case Phase::ChallengeStageSelect:
        case Phase::TrainingSetup:
            SetNotice("这一步由房主选择；模拟好友只读跟随。");
            break;
        default:
            SetNotice("当前阶段没有模拟好友可执行的动作。");
            break;
    }
    if (acted) {
        SetNotice(flow_.LastMessage());
        LogInfo("ui.dev.friend_step phase=" + std::to_string(static_cast<int>(flow_.GetPhase())));
    }
}

void CoopOverlay::OnClick(int x, int y) {
    for (const auto& h : hits_) {
        if (Contains(h.rect, x, y)) {
            Activate(h.id, h.enabled);
            return;
        }
    }
}

void CoopOverlay::Activate(int actionId, bool enabled) {
    if (!enabled) {
        if (actionId == A_RESUME_YES) SetNotice("“是”的中断续战落点尚未动态验证；当前原型只开放选“否”的路径。");
        else if (actionId == A_CHAR_BASE + 2 && !hasPlayableAyane_) {
            SetNotice("当前为纯原版环境（未检测到 Playable Ayane Mod），无法选择绫音；八云与隼龙可正常游玩。");
        } else if (actionId == A_CHAR_BASE + 3 && !hasSeoriUnlocker_) {
            SetNotice("未检测到 Seori Mode Unlocker Mod，无法选择濑织；八云与隼龙可正常游玩。");
        }
        return;
    }
    OnAction(actionId);
}

void CoopOverlay::OnAction(int actionId) {
    auto noticeFromFlow = [&]() {
        if (!flow_.LastError().empty()) SetNotice(flow_.LastError());
        else if (!flow_.LastMessage().empty()) SetNotice(flow_.LastMessage());
    };
    if (actionId == A_TAB_ROOM || actionId == A_TAB_JOIN || actionId == A_TAB_SETTINGS) {
        if (!flow_.InRoom()) {
            homeTab_ = actionId - A_TAB_ROOM;
            notice_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    const std::string hostId = flow_.HostId().empty() ? "host" : flow_.HostId();
    const bool isHost = localId_ == hostId;
    const bool hostOnly =
        actionId == A_ABORT_TO_LOBBY || actionId == A_BACK_TO_ROOM ||
        actionId == A_MODE_STORY || actionId == A_MODE_CHALLENGE || actionId == A_MODE_TRAINING ||
        actionId == A_STORY_NEW || actionId == A_STORY_CONTINUE || actionId == A_STORY_SLOT1 || actionId == A_STORY_SLOT2 ||
        (actionId >= A_CHALLENGE_TYPE_BASE && actionId < A_CHALLENGE_TYPE_BASE + 4) ||
        actionId == A_RESUME_NO || actionId == A_RESUME_YES ||
        (actionId >= A_CHALLENGE_SAVE_BASE && actionId < A_CHALLENGE_SAVE_BASE + 3) ||
        (actionId >= A_STAGE_BASE && actionId < A_STAGE_BASE + 4) ||
        (actionId >= A_TRAINING_BASE && actionId < A_TRAINING_BASE + 2) ||
        actionId == A_OPEN_SORTIE || actionId == A_START_SORTIE ||
        actionId == A_SIM_CUTSCENE || actionId == A_SIM_WORLD ||
        actionId == A_SKIP_CUTSCENE || actionId == A_FINISH_CUTSCENE ||
        actionId == A_HOST_WORLD_READY || actionId == A_HOST_WORLD_SYNC || actionId == A_RELEASE_WORLD;
    if (hostOnly && !isHost) {
        SetNotice("这一步由房主操作；你的面板只读跟随。");
        return;
    }
    if (actionId == A_CREATE_ROOM) {
        LogInfo(std::string("ui.create_room_clicked backend=") + (backend_ ? "1" : "0"));
        if (backend_) {
            homeTab_ = 0;
            backend_->CreateRoom(flow_);
            return;
        }
        flow_.CreateRoom("host", "你（房主）");
        homeTab_ = 0;
        noticeFromFlow();
        return;
    }
    if (actionId == A_JOIN_LOBBY) {
        if (!backend_) {
            SetNotice("加入房间需要 Steam 房间后端（当前是本地 UI 原型）。");
            return;
        }
        std::string code = GetClipboardText(hwnd_);
        while (!code.empty() && std::isspace(static_cast<unsigned char>(code.front()))) code.erase(code.begin());
        while (!code.empty() && std::isspace(static_cast<unsigned char>(code.back()))) code.pop_back();
        if (code.empty()) {
            SetNotice("剪贴板为空。先复制好友发来的房间 ID 或 Steam 邀请。");
            return;
        }
        if (backend_->JoinRoom(flow_, code)) homeTab_ = 0;
        return;
    }
    if (actionId == A_DEV_ADD_FRIEND) { SimulateAddFriend(); return; }
    if (actionId == A_INVITE) {
        if (backend_) {
            backend_->Invite(flow_);
            return;
        }
        SetNotice("Steam 原生好友邀请框将在 B 验证通过后接入；现在这是本地 UI 原型。");
        return;
    }
    if (actionId == A_COPY_ID) {
        if (backend_ && !backend_->RoomCode().empty()) {
            SetClipboardText(hwnd_, Utf8ToWide(backend_->RoomCode()));
            SetNotice("已复制 Steam 房间 ID：" + backend_->RoomCode());
            return;
        }
        SetClipboardText(hwnd_, L"NG4COOP-LOCAL-UI-PROTOTYPE");
        SetNotice("已复制原型房间 ID（仅用于界面验证）。");
        return;
    }
    if (actionId == A_READY_TOGGLE) {
        const auto local = LocalMember();
        // Only non-host (Guest) is required to pick 1 of 4 characters in INS before Ready;
        // Host chooses character directly in the game's native menu before entering the stage.
        if (!local.isHost && !local.ready) {
            if (local.characterId.empty()) {
                SetNotice("客机请先从上方 4 名角色（八云 / 隼龙 / 绫音 / 濑织）中选择本局角色，再继续。");
                return;
            }
            if ((guestSimMode_ || onTitleScreen_) && !guestLoadoutDone_) {
                SetNotice("请先点击「下一步：自动选档与配装」，在游戏原生界面选存档并退出配装后，再点准备。");
                return;
            }
        }
        if (guestSimMode_) {
            const bool nextReady = !local.ready;
            flow_.SetReady("sim_guest", nextReady);
            if (nextReady) {
                guestSimLaunchAtMs_ = GetTickCount64() + 1500ull;
                SetNotice("你已准备！1.5 秒后模拟房主放行并自动隐藏面板、进入【血海东京摩天楼】...");
            } else {
                guestSimLaunchAtMs_ = 0;
                guestSimLaunchAuthorized_ = false;
                SetNotice("已取消准备，继续等待。");
            }
            MarkDirty();
            return;
        }
        if (backend_) {
            backend_->SetLocalReady(flow_, !local.ready);
            return;
        }
        flow_.SetReady(localId_, !local.ready);
        noticeFromFlow();
        return;
    }
    if (actionId == A_HOST_RALLY_PEERS) {
        if (!IsLocalHost()) return;
        hostRallyRequested_ = true;
        SetNotice("已发送全员集合指令（Home）：正在将远离的队友传送至房主身旁。");
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (actionId == A_SOLO_TEST_TOGGLE) {
        if (!IsLocalHost()) return;
        const bool next = !flow_.SoloTest();
        flow_.SetSoloTest(next);
        if (next) {
            SetNotice("已开启单人门禁验锁模式：点右下角「我准备好了」即可测试从【锁定】切换为【解锁】。");
        } else {
            SetNotice("已关闭单人验锁模式：恢复为必须全员（至少 2 人）准备才解锁房主战役入口。");
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (actionId == A_TOGGLE_NET_METRICS) {
        showNetMetrics_ = !showNetMetrics_;
        showNetMetricsDirty_ = true;
        SetNotice(showNetMetrics_
            ? "已开启右上角网络监控 HUD（实时显示 PING 延迟与丢包率），并已保存到配置。"
            : "已关闭右上角网络监控 HUD，并已保存到配置。");
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (actionId == A_TOGGLE_SOLO_SAVE_GUARD) {
        soloSaveGuardTest_ = !soloSaveGuardTest_;
        LogInfo(std::string("ui.solo_save_guard=") + (soloSaveGuardTest_ ? "1" : "0"));
        SetNotice(soloSaveGuardTest_
            ? "已开启【单人存档保护测试】：请去游戏菜单点【系统 -> 保存】或过检查点自动存档，即可看到拦截次数 +1（吃药本身不写盘）。"
            : "已关闭单人存档保护测试：恢复为仅在联机作为客机时自动保护个人存档。");
        MarkDirty();
        return;
    }
    if (actionId == A_TOGGLE_SOLO_DEATH_TEST) {
        soloDeathReviveTest_ = !soloDeathReviveTest_;
        LogInfo(std::string("ui.solo_death_test=") + (soloDeathReviveTest_ ? "1" : "0"));
        SetNotice(soloDeathReviveTest_
            ? "已开启【单人死亡/观战/5秒复活测试】：无回生香阵亡不跳结算菜单，自动观战队友并在5秒后复活（局内也可直接按 F12 模拟阵亡）。"
            : "已关闭单人死亡复活测试：恢复为仅在联机/客机测试模式生效。");
        MarkDirty();
        return;
    }
    if (actionId == A_GUEST_SIM_TOGGLE) {
        if (!guestSimMode_ && !flow_.InRoom()) {
            flow_.CreateRoom("sim_host", "房主（模拟 · 血海摩天楼）");
            flow_.SetReady("sim_host", true);
            flow_.AddGuest("sim_guest", "你（客机测试）");
            localId_ = "sim_guest";
            guestSimMode_ = true;
            guestSimLaunchAuthorized_ = false;
            guestSimLaunchAtMs_ = 0;
            guestSimStage_ = 1;
            guestLoadoutDone_ = false;
            guestStartFlowReq_ = false;
            guestReopenEquipReq_ = false;
            homeTab_ = 0;
            LogInfo("guest_sim.entered");
            SetNotice("已进入【客机模拟测试】：1. 先在上方选角色 → 2. 点「下一步：自动选档与配装」→ 3. 退出配装后点准备！");
            MarkDirty();
            return;
        }
    }
    if (actionId == A_GUEST_START_NATIVE_FLOW) {
        const auto local = LocalMember();
        if (local.isHost) return;
        if (local.characterId.empty()) {
            SetNotice("请先从上方 4 名角色中选择本局角色，再启动自动选档与配装。");
            return;
        }
        if (!onTitleScreen_) {
            SetNotice("请先返回游戏主菜单后再执行自动选档与配装。");
            return;
        }
        guestLoadoutDone_ = false;
        guestStartFlowReq_ = true;
        LogInfo("ui.guest_start_native_flow");
        MarkDirty();
        Hide();
        return;
    }
    if (actionId == A_GUEST_REOPEN_EQUIP) {
        const auto local = LocalMember();
        if (local.isHost) return;
        guestReopenEquipReq_ = true;
        LogInfo("ui.guest_reopen_equip");
        MarkDirty();
        Hide();
        return;
    }
    if (actionId == A_LEAVE_ROOM) {
        if (guestSimMode_) {
            flow_.LeaveRoom("sim_host");
            guestSimMode_ = false;
            guestSimLaunchAuthorized_ = false;
            guestSimLaunchAtMs_ = 0;
            guestSimStage_ = 0;
            guestLoadoutDone_ = false;
            guestStartFlowReq_ = false;
            guestReopenEquipReq_ = false;
            localId_ = backend_ ? backend_->LocalId() : "host";
            if (localId_.empty()) localId_ = "host";
            homeTab_ = 0;
            LogInfo("guest_sim.exited");
            SetNotice("已退出客机模拟测试。");
            MarkDirty();
            return;
        }
        if (backend_) {
            backend_->LeaveRoom(flow_);
            localId_ = backend_->LocalId();
            if (localId_.empty()) localId_ = "host";
            localPreferredChar_.clear();
            homeTab_ = 0;
            return;
        }
        if (flow_.InRoom()) {
            flow_.LeaveRoom(hostId);
            localPreferredChar_.clear();
            homeTab_ = 0;
            noticeFromFlow();
        }
        return;
    }
    if (actionId == A_ABORT_TO_LOBBY || actionId == A_BACK_TO_ROOM) {
        flow_.HostAbortToLobby(hostId);
        noticeFromFlow();
        return;
    }
    if (actionId == A_MODE_STORY || actionId == A_MODE_CHALLENGE || actionId == A_MODE_TRAINING) {
        const GameMode mode = actionId == A_MODE_STORY ? GameMode::Story : actionId == A_MODE_CHALLENGE ? GameMode::Challenge : GameMode::Training;
        flow_.HostChooseMode(hostId, mode);
        noticeFromFlow();
        return;
    }
    if (actionId >= A_CHAR_BASE && actionId < A_CHAR_BASE + 4) {
        const std::string charId = kCharacters[actionId - A_CHAR_BASE].id;
        localPreferredChar_ = charId;
        if (guestSimMode_) {
            flow_.SetLobbyCharacter("sim_guest", charId);
            noticeFromFlow();
            MarkDirty();
            return;
        }
        if (backend_) {
            backend_->LocalChooseCharacter(flow_, charId);
            return;
        }
        if (flow_.GetPhase() == Phase::RoomWaiting) flow_.SetLobbyCharacter(localId_, charId);
        else if (flow_.GetPhase() == Phase::StoryCharacterSelect) flow_.ConfirmStoryCharacter(localId_, charId);
        else if (flow_.GetPhase() == Phase::CharacterPreset) flow_.ChooseCharacter(localId_, charId);
        noticeFromFlow();
        return;
    }
    if (actionId == A_STORY_NEW) { flow_.HostConfirmStorySave(hostId, StoryStartKind::NewGame, "NEW"); noticeFromFlow(); return; }
    if (actionId == A_STORY_CONTINUE) { flow_.HostConfirmStorySave(hostId, StoryStartKind::Continue, "CONTINUE"); noticeFromFlow(); return; }
    if (actionId == A_STORY_SLOT1) { flow_.HostConfirmStorySave(hostId, StoryStartKind::LoadGame, "SLOT_01"); noticeFromFlow(); return; }
    if (actionId == A_STORY_SLOT2) { flow_.HostConfirmStorySave(hostId, StoryStartKind::LoadGame, "SLOT_02_CHECKPOINT"); noticeFromFlow(); return; }
    if (actionId >= A_CHALLENGE_TYPE_BASE && actionId < A_CHALLENGE_TYPE_BASE + 4) {
        static const char* types[] = {"chapter", "boss", "mission", "abyss"};
        flow_.HostConfirmChallengeType(hostId, types[actionId - A_CHALLENGE_TYPE_BASE]);
        noticeFromFlow();
        return;
    }
    if (actionId == A_RESUME_NO) { flow_.HostDeclineResume(hostId); noticeFromFlow(); return; }
    if (actionId == A_RESUME_YES) { flow_.HostAcceptResume(hostId); noticeFromFlow(); return; }
    if (actionId >= A_CHALLENGE_SAVE_BASE && actionId < A_CHALLENGE_SAVE_BASE + 3) {
        static const char* slots[] = {"AUTO_EX_03", "CHECKPOINT_01", "MANUAL_19"};
        flow_.HostConfirmChallengeSave(hostId, slots[actionId - A_CHALLENGE_SAVE_BASE]);
        noticeFromFlow();
        return;
    }
    if (actionId >= A_STAGE_BASE && actionId < A_STAGE_BASE + 4) {
        static const char* stages[] = {"chapter_01", "chapter_02", "chapter_19", "chapter_17"};
        flow_.HostConfirmChallengeStage(hostId, stages[actionId - A_STAGE_BASE]);
        noticeFromFlow();
        return;
    }
    if (actionId >= A_TRAINING_BASE && actionId < A_TRAINING_BASE + 2) {
        static const char* settings[] = {"training_basic", "training_free"};
        flow_.HostConfirmTraining(hostId, settings[actionId - A_TRAINING_BASE]);
        noticeFromFlow();
        return;
    }
    if (actionId == A_OPEN_SORTIE) { flow_.HostOpenSortie(hostId); noticeFromFlow(); return; }
    if (actionId == A_EDIT_LOADOUT) {
        if (backend_) { backend_->LocalLoadoutDirty(flow_); return; }
        flow_.MarkLoadoutDirty(localId_); noticeFromFlow(); return;
    }
    if (actionId == A_CONFIRM_LOADOUT) {
        if (backend_) { backend_->LocalLoadoutConfirmed(flow_); return; }
        flow_.ConfirmLoadout(localId_); noticeFromFlow(); return;
    }
    if (actionId == A_START_SORTIE) { flow_.HostStart(hostId); noticeFromFlow(); return; }
    if (actionId == A_SIM_CUTSCENE) {
        if (flow_.HostBeginCutscene(hostId)) {
            flow_.SetCutsceneReady(hostId);
            SetNotice("模拟：入场过场开始；本机过场已就绪，等待好友（F2）。");
        } else noticeFromFlow();
        return;
    }
    if (actionId == A_SIM_WORLD) {
        flow_.HostEnterWorldGate(hostId);
        noticeFromFlow();
        return;
    }
    if (actionId == A_SKIP_CUTSCENE || actionId == A_FINISH_CUTSCENE) {
        flow_.HostLeaveCutscene(hostId, actionId == A_SKIP_CUTSCENE);
        noticeFromFlow();
        return;
    }
    if (actionId == A_HOST_WORLD_READY) { flow_.SetWorldReady(hostId); noticeFromFlow(); return; }
    if (actionId == A_HOST_WORLD_SYNC) { flow_.SetWorldSynced(hostId); noticeFromFlow(); return; }
    if (actionId == A_RELEASE_WORLD) { flow_.HostReleaseWorld(hostId); noticeFromFlow(); return; }
}

bool CoopOverlay::ApplyObservedSelector(int index) {
    if (index < 0 || index >= 4 || !flow_.InRoom()) return false;
    const Phase phase = flow_.GetPhase();
    if (phase != Phase::StoryCharacterSelect && phase != Phase::CharacterPreset) return false;
    const std::string characterId = kCharacters[index].id;
    if (backend_) {
        backend_->LocalChooseCharacter(flow_, characterId);
    } else if (phase == Phase::StoryCharacterSelect) {
        flow_.ConfirmStoryCharacter(localId_, characterId);
    } else {
        flow_.ChooseCharacter(localId_, characterId);
    }
    LogInfo("c2.bridge.selector index=" + std::to_string(index) + " character=" + characterId +
            " phase=" + std::to_string(static_cast<int>(flow_.GetPhase())));
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void CoopOverlay::UpdateC2GateDryRun() {
    const MenuPermissions p = flow_.PermissionsFor(localId_);
    const std::string key = std::to_string(static_cast<int>(flow_.GetPhase())) + ":" +
        std::to_string(static_cast<int>(flow_.GetMode())) + ":" + (flow_.InRoom() ? "1" : "0") + ":" +
        (p.nativeCharacterSelectAllowed ? "1" : "0") + (p.nativeCharacterSelectLocked ? "1" : "0") +
        (p.equipmentEditAllowed ? "1" : "0") + (p.stageAndRulesEditAllowed ? "1" : "0") +
        (p.loadoutConfirmAllowed ? "1" : "0") + (p.startAllowed ? "1" : "0") +
        (p.storyCutsceneSkipAllowed ? "1" : "0");
    if (key == lastGateKey_) return;
    lastGateKey_ = key;
    LogInfo("c2.gate.dryrun phase=" + std::to_string(static_cast<int>(flow_.GetPhase())) +
            " mode=" + std::to_string(static_cast<int>(flow_.GetMode())) +
            " in_room=" + (flow_.InRoom() ? "1" : "0") +
            " native_char_allowed=" + (p.nativeCharacterSelectAllowed ? "1" : "0") +
            " native_char_locked=" + (p.nativeCharacterSelectLocked ? "1" : "0") +
            " equipment_edit=" + (p.equipmentEditAllowed ? "1" : "0") +
            " stage_rules_edit=" + (p.stageAndRulesEditAllowed ? "1" : "0") +
            " loadout_confirm=" + (p.loadoutConfirmAllowed ? "1" : "0") +
            " start_allowed=" + (p.startAllowed ? "1" : "0") +
            " cutscene_skip=" + (p.storyCutsceneSkipAllowed ? "1" : "0"));
}

void CoopOverlay::FillRect(HDC dc, int x, int y, int w, int h, COLORREF color) {
    RECT r{x, y, x + w, y + h};
    HBRUSH b = CreateSolidBrush(color);
    ::FillRect(dc, &r, b);
    DeleteObject(b);
}

void CoopOverlay::FillHGradient(HDC dc, int x, int y, int w, int h, COLORREF left, COLORREF right) {
    if (w <= 0 || h <= 0) return;
    const int steps = std::min(w, 48);
    for (int i = 0; i < steps; ++i) {
        const int x0 = x + (w * i) / steps;
        const int x1 = x + (w * (i + 1)) / steps;
        if (x1 <= x0) continue;
        const double t = steps > 1 ? static_cast<double>(i) / static_cast<double>(steps - 1) : 0.0;
        FillRect(dc, x0, y, x1 - x0, h, Blend(left, right, t));
    }
}

void CoopOverlay::DrawMicroGrid(HDC dc, int x, int y, int w, int h, int step, COLORREF color) {
    if (step < 8) step = 16;
    HPEN p = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldP = SelectObject(dc, p);
    for (int gx = x + step; gx < x + w; gx += step) {
        MoveToEx(dc, gx, y, nullptr);
        LineTo(dc, gx, y + h);
    }
    for (int gy = y + step; gy < y + h; gy += step) {
        MoveToEx(dc, x, gy, nullptr);
        LineTo(dc, x + w, gy);
    }
    SelectObject(dc, oldP);
    DeleteObject(p);
}

void CoopOverlay::DrawCornerTicks(HDC dc, int x, int y, int w, int h, int len, COLORREF color) {
    HPEN p = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldP = SelectObject(dc, p);
    // Extended NG4 crosshair corner ticks (matches confirmation dialog screenshot!)
    const int r = x + w - 1;
    const int b = y + h - 1;
    MoveToEx(dc, x - len, y, nullptr); LineTo(dc, x + len, y);
    MoveToEx(dc, x, y - len, nullptr); LineTo(dc, x, y + len);
    MoveToEx(dc, r - len, y, nullptr); LineTo(dc, r + len, y);
    MoveToEx(dc, r, y - len, nullptr); LineTo(dc, r, y + len);
    MoveToEx(dc, x - len, b, nullptr); LineTo(dc, x + len, b);
    MoveToEx(dc, x, b - len, nullptr); LineTo(dc, x, b + len);
    MoveToEx(dc, r - len, b, nullptr); LineTo(dc, r + len, b);
    MoveToEx(dc, r, b - len, nullptr); LineTo(dc, r, b + len);
    SelectObject(dc, oldP);
    DeleteObject(p);
    // Tiny crimson telemetry dots near corners
    FillRect(dc, x + 5, y + 5, 2, 2, color);
    FillRect(dc, r - 7, y + 5, 2, 2, color);
}

void CoopOverlay::DrawDiamond(HDC dc, int cx, int cy, int r, COLORREF fill, COLORREF border) {
    POINT pts[4]{{cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}};
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(dc, b);
    HGDIOBJ oldP = SelectObject(dc, p);
    Polygon(dc, pts, 4);
    SelectObject(dc, oldB);
    SelectObject(dc, oldP);
    DeleteObject(b);
    DeleteObject(p);
}

void CoopOverlay::DrawCyberHexDot(HDC dc, int cx, int cy, COLORREF color) {
    // Glowing jade cyber-dot inspired by the green CHALLENGE icon in NG4's Title Menu
    const COLORREF halo = Blend(kPanel, color, 0.30);
    DrawDiamond(dc, cx, cy, 6, halo, halo);
    DrawDiamond(dc, cx, cy, 4, color, Blend(color, RGB(255, 255, 255), 0.35));
    FillRect(dc, cx - 1, cy - 1, 2, 2, RGB(240, 255, 248));
}

void CoopOverlay::Panel(HDC dc, int x, int y, int w, int h, COLORREF fill, COLORREF border, int) {
    // Sharp NG4 tactical frame (zero rounded bubble corners, crisp 1px border)
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(dc, b);
    HGDIOBJ oldP = SelectObject(dc, p);
    Rectangle(dc, x, y, x + w, y + h);
    SelectObject(dc, oldB);
    SelectObject(dc, oldP);
    DeleteObject(b);
    DeleteObject(p);
}

void CoopOverlay::Text(HDC dc, int x, int y, int w, int h, const std::wstring& text, HFONT font, COLORREF color,
                       UINT format, HBRUSH*) {
    HGDIOBJ oldFont = SelectObject(dc, font);
    const COLORREF oldColor = SetTextColor(dc, color);
    RECT r{x, y, x + w, y + h};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, format | DT_NOPREFIX);
    SetTextColor(dc, oldColor);
    SelectObject(dc, oldFont);
}

int CoopOverlay::TextWidth(HDC dc, const std::wstring& text, HFONT font) {
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    return size.cx;
}

void CoopOverlay::Button(HDC dc, int id, int x, int y, int w, int h, const std::wstring& text, int style, bool enabled) {
    hits_.push_back(HitArea{{x, y, x + w, y + h}, id, enabled});
    const bool hover = enabled && hoverId_ == id;
    COLORREF fill = kPanel2;
    COLORREF border = kBorderDim;
    COLORREF txt = kText;
    if (!enabled) {
        fill = RGB(20, 14, 25);
        border = RGB(52, 30, 40);
        txt = kDim;
        Panel(dc, x, y, w, h, fill, border, 0);
    } else if (style == 1) {
        // Primary NG4 crimson active bar (matched to STORY / 是 highlight in screenshots!)
        const COLORREF leftC = hover ? RGB(108, 18, 38) : RGB(78, 14, 30);
        const COLORREF rightC = hover ? RGB(204, 32, 62) : RGB(166, 24, 48);
        FillHGradient(dc, x, y, w, h, leftC, rightC);
        // Subtle horizontal scanline shimmer
        for (int sy = y + 3; sy < y + h - 2; sy += 4) {
            FillRect(dc, x + 2, sy, w - 4, 1, Blend(leftC, RGB(255, 80, 110), 0.10));
        }
        HPEN p = CreatePen(PS_SOLID, 1, hover ? kAccentHi : kAccent);
        HGDIOBJ oldP = SelectObject(dc, p);
        HGDIOBJ oldB = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Rectangle(dc, x, y, x + w, y + h);
        SelectObject(dc, oldB);
        SelectObject(dc, oldP);
        DeleteObject(p);
        // Signature bright scarlet edge strips
        FillRect(dc, x + 1, y + 1, 4, h - 2, kAccentHi);
        FillRect(dc, x + w - 4, y + 1, 3, h - 2, kAccentHi);
        txt = RGB(255, 248, 250);
    } else {
        if (style == 2) { fill = RGB(20, 14, 26); border = kBorderDim; txt = kMuted; }
        else if (style == 3) { fill = RGB(36, 15, 26); border = kBorder; txt = kText; }
        if (hover) {
            fill = Blend(fill, kAccent, 0.22);
            border = kAccent;
            txt = kText;
        }
        Panel(dc, x, y, w, h, fill, border, 0);
        // Subtle corner brackets on interactive tactical buttons
        FillRect(dc, x + 1, y + 1, 3, h - 2, hover ? kAccentHi : kBorder);
        FillRect(dc, x + w - 5, y + 4, 2, 2, hover ? kAccentHi : kBorderDim);
    }
    HFONT f = h >= 58 ? fontH2_ : fontButton_;
    HGDIOBJ old = SelectObject(dc, f);
    const COLORREF oldColor = SetTextColor(dc, txt);
    SetBkMode(dc, TRANSPARENT);
    RECT r{x + 10, y + 2, x + w - 10, y + h - 2};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
    SetTextColor(dc, oldColor);
    SelectObject(dc, old);
}

void CoopOverlay::Pill(HDC dc, int x, int y, int w, const std::wstring& text, COLORREF fill, COLORREF textColor) {
    Panel(dc, x, y, w, 24, fill, Blend(fill, textColor, 0.45), 0);
    FillRect(dc, x + 1, y + 1, 2, 22, textColor);
    HGDIOBJ old = SelectObject(dc, fontSmall_);
    SetTextColor(dc, textColor);
    RECT r{x + 4, y, x + w - 2, y + 24};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

void CoopOverlay::Tab(HDC dc, int id, int x, int y, int w, const std::wstring& text, bool active, bool enabled) {
    if (enabled) hits_.push_back(HitArea{{x, y, x + w, y + 34}, id, true});
    if (active) {
        FillHGradient(dc, x, y, w, 34, RGB(64, 14, 28), RGB(144, 22, 46));
        HPEN p = CreatePen(PS_SOLID, 1, kAccent);
        HGDIOBJ oldP = SelectObject(dc, p);
        HGDIOBJ oldB = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Rectangle(dc, x, y, x + w, y + 34);
        SelectObject(dc, oldB);
        SelectObject(dc, oldP);
        DeleteObject(p);
        FillRect(dc, x, y + 31, w, 3, kAccentHi);
        Text(dc, x, y, w, 32, text, fontButton_, RGB(255, 248, 250), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    COLORREF fill = (enabled && hoverId_ == id) ? RGB(38, 18, 30) : kPanel;
    COLORREF border = (enabled && hoverId_ == id) ? kAccent : kBorderDim;
    COLORREF txt = enabled ? ((hoverId_ == id) ? kText : kMuted) : kDim;
    Panel(dc, x, y, w, 34, fill, border, 0);
    Text(dc, x, y, w, 34, text, fontButton_, txt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

std::wstring CoopOverlay::PhaseTitle() const {
    switch (flow_.GetPhase()) {
        case Phase::RoomWaiting: return L"等待房间";
        case Phase::StoryCharacterSelect: return L"剧情 · 角色选择";
        case Phase::StorySaveSelect: return L"剧情 · 选择存档";
        case Phase::ChallengeTypeSelect: return L"挑战 · 选择类型";
        case Phase::ChallengeResumePrompt: return L"挑战 · 中断数据确认";
        case Phase::ChallengeSaveSelect: return L"挑战 · 选择存档";
        case Phase::ChallengeStageSelect: return L"挑战 · 选择关卡与难度";
        case Phase::TrainingSetup: return L"训练场 · 选择项目";
        case Phase::CharacterPreset: return L"联机选角";
        case Phase::SortieSetup: return L"出击设置 · 配装确认";
        case Phase::StartAuthorized: return L"全员就绪 · 房主先进入";
        case Phase::Cutscene: return L"入场过场同步";
        case Phase::WorldGate: return L"世界入场门 · 等待同步";
        case Phase::InGame: return L"已进入游戏";
        default: return L"多人联机";
    }
}

std::wstring CoopOverlay::StepLine() const {
    const int n = flow_.MemberCount();
    const int ready = flow_.ReadyCount();
    if (flow_.GetPhase() == Phase::RoomWaiting) {
        const auto local = LocalMember();
        if (local.isHost) {
            return L"准备进度 " + std::to_wstring(ready) + L"/" + std::to_wstring(n) +
                   L" · 房主无需在此选角，全员就绪后直接使用游戏原生 UI 选存档/角色/关卡/配装";
        }
        return L"客机流程：1. 必选 4 角色  →  2. 自动直达原生存档与配装  →  3. 退出配装后解锁准备";
    }
    return L"联机进行中 · 播片仅房主可跳过 · 章节结束由房主决定存档或续战";
}

std::wstring CoopOverlay::MemberStatus(const MemberView& m) const {
    const std::wstring ch = m.isHost
        ? L"房主(原生选角)"
        : (m.characterId.empty() ? L"未选角" : std::wstring(CharacterName(m.characterId)));
    if (flow_.GetPhase() == Phase::RoomWaiting) {
        return ch + (m.ready ? L"  ·  ✔ 已准备" : L"  ·  未准备");
    }
    return ch + L"  ·  联机中";
}

bool CoopOverlay::IsInRoomAsGuest() const {
    if (backend_) return backend_->InActiveRoom() && !backend_->IsHost();
    return flow_.InRoom() && !IsLocalHost();
}

bool CoopOverlay::IsNativeCampaignMenuLocked(std::wstring* reasonOut) const {
    if (!flow_.InRoom()) return false;
    const auto local = LocalMember();
    if (!local.isHost) {
        if (reasonOut) *reasonOut = L"客机已锁定选关，请先在 Insert 大厅完成选角与准备，等待房主开局";
        return true;
    }
    bool allGuestsReady = true;
    for (const auto& m : flow_.Snapshot()) {
        if (m.isHost) continue;
        if (m.characterId.empty() || !m.ready) {
            allGuestsReady = false;
            break;
        }
    }
    const bool unlocked = flow_.AllReady() && allGuestsReady;
    if (!unlocked) {
        if (reasonOut) {
            *reasonOut = (flow_.MemberCount() < 2 && !flow_.SoloTest())
                ? L"房主战役入口已封锁：等待好友入房并准备（单人验锁可点 Insert 面板内「单人验锁」）"
                : L"房主战役入口已封锁：等待全部成员选角并点击「我准备好了」";
        }
        return true;
    }
    return false;
}

std::string CoopOverlay::GetLocalSelectedCharacter() const {
    const std::string fromFlow = LocalMember().characterId;
    return !fromFlow.empty() ? fromFlow : localPreferredChar_;
}

std::wstring CoopOverlay::StatusLine() const {
    if (!flow_.InRoom()) return L"";
    const auto local = LocalMember();
    const bool locked = IsNativeCampaignMenuLocked();
    if (local.isHost) {
        if (flow_.MemberCount() < 2 && !flow_.SoloTest()) {
            return L"🔒 原生战役入口已物理封锁：邀请好友进房（或点下方单人验锁），全员准备后自动解锁。";
        }
        if (locked) {
            return L"🔒 原生战役入口已物理封锁：等待所有队友选好角色并全员点击「准备」。";
        }
        return L"✔ 全员已就绪！原生战役入口已解锁，按 Insert 隐藏面板直接用游戏原生 UI 选存档/角色/关卡/配装进入。";
    }
    if (local.characterId.empty()) {
        return L"🔒 客机已锁定原生选关入口：请先从下方 4 名角色中选择你的本局角色。";
    }
    if ((guestSimMode_ || onTitleScreen_) && !guestLoadoutDone_) {
        return L"下一步：点击下方「下一步：自动选档与配装」，将直接弹出原生存档界面与配装界面。";
    }
    if (!local.ready) {
        return L"✔ 存档与配装已完成！请点击右下角「我准备好了」，等待房主开局。";
    }
    return !locked
        ? L"✔ 全员已就绪！等待房主进入关卡并拉所有人同步（播片仅房主可跳过）。"
        : L"你已准备就绪，正在等待其余队友与房主准备…";
}

void CoopOverlay::DrawHeader(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    // Backdrop grid/border/corner-ticks/diamonds are pre-rendered in bgCache_ by Render().

    // Title block with vertical crimson spine
    FillRect(dc, 28, 17, 4, 34, kAccentHi);
    FillRect(dc, 34, 17, 1, 34, kBorder);
    Text(dc, 46, 13, 430, 32, L"NG4 CO-OP · 多人联机大厅", fontTitle_, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    Text(dc, 46, 43, 560, 18, L"NINJA GAIDEN 4 · 0.9.6 · 阶段D：战区波次/门禁清场/过场同步/Home集合/章节收尾", fontTiny_, kMuted);

    // Environment badge (Pure Vanilla vs Mod-Enhanced) + Connection badge
    const bool pureVanilla = !hasPlayableAyane_ && !hasSeoriUnlocker_;
    const std::wstring envBadge = pureVanilla ? L"纯原版模式 · 八云/隼龙"
        : (hasSeoriUnlocker_ ? L"Mod增强 · 全4角色" : L"Mod增强 · 含绫音");
    const int envW = TextWidth(dc, envBadge, fontSmall_) + 24;
    const std::wstring modeBadge = guestSimMode_ ? L"GUEST SIM · 客机测试"
        : flow_.SoloTest() ? L"SOLO TEST · 单人验锁"
        : (backend_ && backend_->IsLocalTest()) ? L"LOCAL LOOPBACK"
        : backend_ ? L"STEAM 好友房 · 4P"
        : devMode_ ? L"本地 UI 预览" : L"未联网";
    const int badgeW = TextWidth(dc, modeBadge, fontSmall_) + 26;
    const int modeX = kWidth - 28 - badgeW - 96;
    Pill(dc, modeX - envW - 10, 19, envW, envBadge,
         pureVanilla ? RGB(34, 24, 38) : RGB(44, 16, 28), pureVanilla ? kBlue : kAccentHi);
    Pill(dc, modeX, 19, badgeW, modeBadge,
         backend_ ? RGB(15, 44, 34) : RGB(48, 22, 30), backend_ ? kGreen : kAmber);
    if (backend_) DrawCyberHexDot(dc, modeX - 2, 31, kGreen);
    Text(dc, kWidth - 122, 19, 94, 24, L"Insert 隐藏", fontSmall_, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Razor crimson divider with glowing crimson anchor bar + telemetry dots
    FillRect(dc, 28, 62, kWidth - 56, 1, kBorderDim);
    FillRect(dc, 28, 61, 168, 2, kAccent);
    FillRect(dc, kWidth - 36, 61, 3, 3, kAccentHi);
    FillRect(dc, kWidth - 44, 61, 3, 3, kBorder);
}

void CoopOverlay::DrawHome(HDC dc) {
    if (homeTab_ == 0) {
        Panel(dc, 28, 122, kWidth - 56, 502, kPanel, kBorder, 0);
        DrawCornerTicks(dc, 28, 122, kWidth - 56, 502, 6, kAccent);
        FillHGradient(dc, 29, 123, kWidth - 58, 4, kAccentHi, kAccentDim);
        // Decorative diamond watermark on right side (nod to NG4 shuriken crest)
        DrawDiamond(dc, kWidth - 130, 232, 46, RGB(34, 13, 24), kBorderDim);
        DrawDiamond(dc, kWidth - 130, 232, 26, RGB(46, 14, 28), kBorder);
        DrawDiamond(dc, kWidth - 130, 232, 8, kAccent, kAccentHi);

        Text(dc, 64, 158, 720, 44, L"和好友一起，完成同一条忍者之路。", fontHero_, kText);
        Text(dc, 64, 212, 760, 50, L"纯原版与 Mod 环境均可直接联机。房间内由房主掌控开局与播片；客机存档受底层拦截保护，不污染个人进度，局内换装与武器切换全员实时可见。", fontBody_, kMuted);
        Button(dc, A_CREATE_ROOM, 64, 284, 270, 52,
               (backend_ && backend_->IsLocalTest()) ? L"创建本地回环房间" : backend_ ? L"创建 Steam 好友房间" : L"创建房间（本地 UI 原型）", 1);
        Button(dc, A_TAB_JOIN, 348, 284, 290, 52, backend_ ? L"加入房间 · 房间 ID / Steam 邀请" : L"加入房间 · Steam 阶段开放", 3, backend_ != nullptr);
        Button(dc, A_GUEST_SIM_TOGGLE, 652, 284, 324, 52, L"客机模拟测试 · 血海摩天楼", 0);
        FillRect(dc, 64, 366, 912, 1, kBorderDim);
        const wchar_t* cols[] = {L"01  房主权威与门禁", L"02  实时换装与配装", L"03  客机存档零污染"};
        const wchar_t* sub[] = {L"全员准备解锁开局，进关自动暂停等齐队友同步释放", L"局内更换服装、武器皮肤与配装，队友视野即时刷新", L"拦截客机 SaveData 写入，消耗道具与进度不覆盖原档"};
        for (int i = 0; i < 3; ++i) {
            const int x = 64 + i * 306;
            DrawDiamond(dc, x + 5, 404, 4, i == 1 ? kGreen : i == 0 ? kAccentHi : kBlue, kBorder);
            Text(dc, x + 16, 392, 276, 26, cols[i], fontH2_, i == 1 ? kGreen : i == 0 ? kAccentHi : kBlue);
            Text(dc, x, 424, 282, 54, sub[i], fontBody_, kMuted);
        }
        Panel(dc, 64, 506, 912, 86, RGB(18, 12, 24), kBorderDim, 0);
        FillRect(dc, 64, 506, 3, 86, hasPlayableAyane_ ? kGreen : kBlue);
        const std::wstring envLine = (!hasPlayableAyane_ && !hasSeoriUnlocker_)
            ? L"当前检测：纯原版《忍者龙剑传 4》（未安装角色 Mod）— 已自动启用原版兼容，八云与隼龙可完整联机，Mod 角色已安全置灰。"
            : (hasSeoriUnlocker_
                ? L"当前检测：Mod 增强环境（Playable Ayane + Seori Unlocker）— 已启用全 4 角色独立联机与八云/绫音濑织语音自动分离。"
                : L"当前检测：Mod 增强环境（Playable Ayane）— 已启用八云 / 隼龙 / 绫音联机与语音自动分离。");
        Text(dc, 82, 518, 876, 30, envLine, fontSmall_, kText);
        Text(dc, 82, 552, 876, 28, L"提示：可在顶部「设置」标签随时开关右上角 PING/丢包 HUD，或开启单人存档保护测试。", fontSmall_, kMuted);
    } else if (homeTab_ == 1) {
        Panel(dc, 28, 122, kWidth - 56, 502, kPanel, kBorder, 0);
        DrawCornerTicks(dc, 28, 122, kWidth - 56, 502, 6, kAccent);
        FillHGradient(dc, 29, 123, kWidth - 58, 4, kAccentHi, kAccentDim);
        Text(dc, 64, 160, 800, 36, L"加入 Steam 好友房间", fontHero_, kText);
        Text(dc, 64, 212, 890, 26, backend_ ? L"方式：接受 Steam 好友邀请自动入房；或复制好友发来的 64 位房间 ID，再点下方按钮加入。"
            : L"本地 UI 原型未连接 Steam。", fontBody_, kMuted);
        Panel(dc, 64, 276, 520, 48, RGB(14, 10, 18), kBorderDim, 0);
        Text(dc, 82, 276, 480, 48, backend_ ? L"请先复制好友发来的 Lobby ID，再点右侧「从剪贴板加入」"
            : L"房间 ID / Steam 邀请将在联网阶段填入", fontBody_, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        Button(dc, A_JOIN_LOBBY, 600, 276, 360, 48, L"从剪贴板加入房间", 1, backend_ != nullptr);
        Button(dc, A_TAB_ROOM, 64, 348, 190, 42, L"返回房间页", 0);
        Text(dc, 64, 420, 900, 50, L"支持最多 4 人同屏联机（房主 + 3 位客机）。入房后客机需在面板中选择角色，房主使用游戏原生界面选存档/关卡。", fontSmall_, kMuted);
    } else {
        Panel(dc, 28, 122, kWidth - 56, 502, kPanel, kBorder, 0);
        DrawCornerTicks(dc, 28, 122, kWidth - 56, 502, 6, kAccent);
        FillHGradient(dc, 29, 123, kWidth - 58, 4, kAccentHi, kAccentDim);
        Text(dc, 64, 152, 800, 36, L"联机设置与实时工具", fontHero_, kText);

        // Interactive Setting 1: Ping / Packet-Loss HUD Toggle
        Panel(dc, 64, 206, 912, 74, RGB(28, 18, 35), kBorderDim, 0);
        FillRect(dc, 64, 206, 4, 74, showNetMetrics_ ? kGreen : kDim);
        Text(dc, 84, 218, 560, 26, L"右上角网络监控 HUD（实时显示 PING 延迟与丢包率）", fontH2_, kText);
        Text(dc, 84, 246, 560, 24, L"独立透明浮层，不遮挡战斗画面，修改后自动写入 ng4coop-unified.ini。", fontSmall_, kMuted);
        Button(dc, A_TOGGLE_NET_METRICS, 690, 221, 264, 44,
               showNetMetrics_ ? L"延迟/丢包显示：已开启" : L"延迟/丢包显示：已关闭",
               showNetMetrics_ ? 1 : 2);

        // Interactive Setting 2: Save Guard Solo Test Toggle + Telemetry
        Panel(dc, 64, 294, 912, 82, RGB(28, 18, 35), kBorderDim, 0);
        FillRect(dc, 64, 294, 4, 82, saveGuardActive_ ? kGreen : kAmber);
        Text(dc, 84, 304, 580, 26, L"客机存档写入隔离保护（SaveDataManager 底层拦截）", fontH2_, kText);
        wchar_t sgBuf[256]{};
        std::swprintf(sgBuf, 256,
                      L"挂钩：%ls | 状态：%ls | 已拦截：%llu 次（请点游戏内【保存】或过检查点触发，吃药不写盘）",
                      saveGuardInstalled_ ? L"正常" : L"待初始化",
                      saveGuardActive_ ? L"拦截中" : L"客机自动生效",
                      static_cast<unsigned long long>(saveWritesBlocked_));
        Text(dc, 84, 336, 580, 28, sgBuf, fontSmall_, saveGuardActive_ ? kGreen : kMuted);
        Button(dc, A_TOGGLE_SOLO_SAVE_GUARD, 690, 313, 264, 44,
               soloSaveGuardTest_ ? L"单人测试拦截：开启中" : L"单人测试存档拦截：关",
               soloSaveGuardTest_ ? 1 : 0);

        // Interactive Setting 3: Co-op Death / Spectator / 5s Auto-Revive Solo Test Toggle
        Panel(dc, 64, 388, 912, 82, RGB(28, 18, 35), kBorderDim, 0);
        FillRect(dc, 64, 388, 4, 82, soloDeathReviveTest_ ? kGreen : kBlue);
        Text(dc, 84, 398, 580, 26, L"联机死亡保护 / 观战队友 / 5 秒自动复活（回生香原生优先）", fontH2_, kText);
        Text(dc, 84, 430, 580, 28, L"有回生香自动原处复活；无回生香屏蔽结算菜单、自动观战队友并5秒后复活（局内按 F12 可直接模拟阵亡）。", fontSmall_, kMuted);
        Button(dc, A_TOGGLE_SOLO_DEATH_TEST, 690, 407, 264, 44,
               soloDeathReviveTest_ ? L"单人死亡测试：开启中" : L"单人死亡测试：关",
               soloDeathReviveTest_ ? 1 : 0);

        // Static Reference Rows
        struct Row { const wchar_t* k; const wchar_t* v; };
        const Row rows[] = {
            {L"播片/章节同步", L"客机自动同步房主章节与开局；过场仅房主可跳过，房主跳过后全员同步跳过。"},
            {L"常用快捷键", L"Insert 大厅 | F2 暂停门 | F3 敌人同步 | F4 雷达 | F5 UDP | F8 生成P2 | F9 镜像 | F12 模拟阵亡"},
        };
        int y = 488;
        for (const auto& row : rows) {
            Text(dc, 64, y, 150, 26, row.k, fontH2_, kAccentHi);
            Text(dc, 220, y, 756, 36, row.v, fontSmall_, kText);
            y += 46;
        }
    }
}

void CoopOverlay::DrawCharacters(HDC dc, int top, int width, bool) {
    const int gap = 14;
    const int cardW = (width - gap * 3) / 4;
    const auto local = LocalMember();
    for (int i = 0; i < 4; ++i) {
        const int x = 28 + i * (cardW + gap);
        const int id = A_CHAR_BASE + i;
        const bool allowed = (i == 0 || i == 1) ||
                             (i == 2 && hasPlayableAyane_) ||
                             (i == 3 && hasSeoriUnlocker_);
        hits_.push_back(HitArea{{x, top, x + cardW, top + 104}, id, allowed});
        const bool selected = allowed && local.characterId == kCharacters[i].id;
        const bool hover = allowed && hoverId_ == id;
        if (!allowed) {
            Panel(dc, x, top, cardW, 104, RGB(18, 13, 22), RGB(50, 32, 42), 0);
            FillRect(dc, x + 1, top + 1, 3, 102, RGB(58, 38, 48));
            Text(dc, x + 18, top + 18, cardW - 36, 34, kCharacters[i].name, fontH1_, kDim);
            Text(dc, x + 18, top + 54, cardW - 36, 20, kCharacters[i].subtitle, fontSmall_, RGB(84, 66, 76));
            Pill(dc, x + cardW - 108, top + 72, 94, i == 2 ? L"需 Ayane Mod" : L"需 Seori Mod",
                 RGB(32, 20, 28), kDim);
            continue;
        }
        if (selected) {
            FillHGradient(dc, x, top, cardW, 104, RGB(64, 14, 28), RGB(124, 20, 42));
            HPEN p = CreatePen(PS_SOLID, 1, kAccentHi);
            HGDIOBJ oldP = SelectObject(dc, p);
            HGDIOBJ oldB = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            Rectangle(dc, x, top, x + cardW, top + 104);
            SelectObject(dc, oldB);
            SelectObject(dc, oldP);
            DeleteObject(p);
            FillRect(dc, x + 1, top + 1, 4, 102, kAccentHi);
            DrawCyberHexDot(dc, x + cardW - 20, top + 20, kGreen);
        } else {
            COLORREF fill = hover ? RGB(42, 18, 32) : kPanel;
            COLORREF border = hover ? kAccent : kBorderDim;
            Panel(dc, x, top, cardW, 104, fill, border, 0);
            FillRect(dc, x + 1, top + 1, 3, 102, hover ? kAccent : kBorderDim);
        }
        Text(dc, x + 18, top + 20, cardW - 44, 34, kCharacters[i].name, fontH1_, selected ? RGB(255, 248, 250) : kText);
        Text(dc, x + 18, top + 56, cardW - 36, 22, kCharacters[i].subtitle, fontSmall_, selected ? kAccentHi : kMuted);
        if (selected) Pill(dc, x + cardW - 84, top + 70, 70, L"✔ 已选", RGB(16, 46, 34), kGreen);
    }
}

void CoopOverlay::DrawRoomWaiting(HDC dc, int y, int w) {
    const auto local = LocalMember();
    const bool menuLocked = IsNativeCampaignMenuLocked();

    if (!local.isHost) {
        // Guest View: Mandatory 4-Character Selector + Locked Stage + Save Isolation Warning!
        Text(dc, 28, y, w, 24,
             local.characterId.empty()
                 ? L"步骤 1（客机必选）：请先从以下 4 名角色中选择你的本局角色（兼容服装与角色 Mod）"
                 : (std::wstring(L"步骤 1（已选 ") + CharacterName(local.characterId) + L"）：随时可切换角色（切换后需重新点准备）"),
             fontH2_, local.characterId.empty() ? kAmber : kText);
        DrawCharacters(dc, y + 30, w, true);

        const int boxY = y + 148;
        const int boxH = 128;
        const bool showGuestRail = guestSimMode_ || !local.isHost;
        if (showGuestRail) {
            const COLORREF boxBorder = guestLoadoutDone_ ? kGreen : (guestSimMode_ ? kBlue : kAccentDim);
            Panel(dc, 28, boxY, w, boxH, RGB(24, 18, 34), boxBorder, 0);
            FillRect(dc, 28, boxY, 5, boxH, boxBorder);
            const std::wstring headerText = guestSimMode_
                ? L"客机直通流程（模拟测试 · 目标：Chapter 01 血海东京摩天楼 | 存档保护已开启）"
                : L"🔒 客机直通流程（已锁定手动选关 · 房主统一开局与跳过播片）";
            Text(dc, 48, boxY + 10, w - 44, 24, headerText, fontH2_, guestLoadoutDone_ ? kGreen : (guestSimMode_ ? kBlue : kText));

            const std::wstring s1 = (local.characterId.empty() ? L"[1/3 待选]" : L"[1/3 完成]") +
                std::wstring(L" 选择角色 → ") +
                (guestLoadoutDone_ ? L"[2/3 完成] 已选存档并退出配装 → [3/3] 点击右下角「我准备好了」！"
                                   : (guestSimStage_ >= 4 ? L"[2/3 配装中] 改完装备按 B(关闭) 返回自动解锁准备"
                                      : (guestSimStage_ >= 2 ? L"[2/3 选档中] 在游戏原生界面选择你的存档槽"
                                         : L"[2/3 待进行] 点右侧按钮直接弹出【≡ 加载 ≡】→【≡ 更改装备 ≡】")));
            Text(dc, 48, boxY + 38, w - 340, 26, s1, fontSmall_,
                 guestLoadoutDone_ ? kGreen : (local.characterId.empty() ? kAmber : kText),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            if (!guestLoadoutDone_) {
                const bool canStartFlow = !local.characterId.empty() && onTitleScreen_;
                const std::wstring btnText = local.characterId.empty()
                    ? L"请先在上方选择角色"
                    : (!onTitleScreen_ ? L"请先返回游戏主菜单" : L"下一步：自动选档与配装");
                Button(dc, A_GUEST_START_NATIVE_FLOW, 28 + w - 284, boxY + 36, 264, 40, btnText, 1, canStartFlow);
            } else {
                Button(dc, A_GUEST_REOPEN_EQUIP, 28 + w - 284, boxY + 36, 264, 40, L"重新打开原生配装界面", 0, true);
            }

            Panel(dc, 48, boxY + 84, w - 68, 34, RGB(54, 38, 18), RGB(140, 96, 36), 0);
            Text(dc, 62, boxY + 84, w - 96, 34,
                 L"⚠ 存档隔离保护：联机道具消耗与关卡进度不计入客机个人存档；配装完按 B(关闭) 自动弹出本面板。",
                 fontSmall_, kAmber, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        return;
    }

    // Host View: NO character picker needed here (Host picks character directly in game UI before stage!).
    if (menuLocked) {
        Panel(dc, 28, y, w, 176, RGB(32, 26, 24), RGB(120, 82, 44), 10);
        FillRect(dc, 28, y, 5, 176, kAmber);
        const std::wstring title = (flow_.MemberCount() < 2 && !flow_.SoloTest())
            ? L"🔒 房主战役入口已物理封锁 · 等待好友进房并准备"
            : L"🔒 房主战役入口已物理封锁 · 等待全部成员点击「我准备好了」";
        Text(dc, 48, y + 16, w - 40, 30, title, fontH1_, kAmber);
        Text(dc, 48, y + 54, w - 40, 44,
             L"房主无需在联机面板选角色——全员准备完毕后，原生游戏入口将立即解锁，你可直接使用游戏原生 UI 正常选择存档、角色（含各角色服装）、关卡与配装开局！",
             fontBody_, kText);
        Text(dc, 48, y + 106, w - 40, 26,
             L"当前准备进度：" + std::to_wstring(flow_.ReadyCount()) + L"/" + std::to_wstring(flow_.MemberCount()) +
             L"（此时按 Insert 退回主菜单点「继续/故事/挑战」会被物理拦截并弹出锁定提示）",
             fontSmall_, kMuted);
        if (flow_.MemberCount() < 2) {
            Button(dc, A_SOLO_TEST_TOGGLE, 48, y + 136, 340, 32,
                   flow_.SoloTest() ? L"单人验锁模式：已开（点此恢复多人要求）" : L"单人验锁：开启单人解锁测试（今晚可单测）",
                   flow_.SoloTest() ? 0 : 3);
        }
    } else {
        Panel(dc, 28, y, w, 176, RGB(20, 42, 33), RGB(58, 150, 102), 10);
        FillRect(dc, 28, y, 5, 176, kGreen);
        Text(dc, 48, y + 16, w - 40, 32,
             L"✔ 全员准备完毕！原生战役入口已解锁 — 请直接用游戏 UI 开局", fontH1_, kGreen);
        Text(dc, 48, y + 56, w - 40, 44,
             L"1. 按 Insert 隐藏面板，直接使用游戏原生菜单选择存档、人物与服装、关卡与配装，正常进入关卡。\n"
             L"2. 进入关卡后自动拉队友同步（支持独立 4 人角色/服装模型），过场仅房主可跳，章节结束后房主决定存档或续战。",
             fontBody_, kText);
        if (flow_.MemberCount() < 2 && flow_.SoloTest()) {
            Button(dc, A_SOLO_TEST_TOGGLE, 48, y + 132, 300, 34, L"单人验锁：重新封锁入口（对比测试）", 0);
            Button(dc, A_HOST_RALLY_PEERS, 362, y + 132, 260, 34, L"集合：拉全员到房主身边 (Home)", 3);
        } else {
            Button(dc, A_HOST_RALLY_PEERS, 48, y + 132, 260, 34, L"集合：拉全员到房主身边 (Home)", 3);
        }
    }

    // Bottom info strip for Host
    Panel(dc, 28, y + 190, w, 84, kPanel, kBorderDim, 0);
    FillRect(dc, 28, y + 190, 3, 84, kAccent);
    Text(dc, 48, y + 200, w - 40, 24, L"本局联机同步机制（0.9.6）", fontH2_, kText);
    Text(dc, 48, y + 228, w - 40, 38,
         L"• 实时换装与配装同步：局内切换服装、武器皮肤与配装，全员即时刷新；纯原版无 Mod 也能安全游玩。\n"
         L"• 进关自动暂停同步：房主进关自动冻结等齐队友；客机底层拦截存档写入，绝不污染原档（F2 手动解除暂停）。",
         fontSmall_, kMuted);
}

void CoopOverlay::DrawStoryCharacter(HDC dc, int y, int w) {
    Text(dc, 28, y, w, 24, L"实际游戏中：所有人进入原版「改变角色」；此原型用按钮模拟。先选好的人保持等待。", fontBody_, kMuted);
    DrawCharacters(dc, y + 40, w, false);
    const int selected = flow_.CharactersSelectedCount();
    Text(dc, 28, y + 164, w, 24, selected == flow_.MemberCount() ? L"全员已选好 → 房主选择存档" : L"已选角 " + std::to_wstring(selected) + L"/" + std::to_wstring(flow_.MemberCount()) + L"；等待其余玩家，不会自行进入游戏。", fontSmall_, kMuted);
}

void CoopOverlay::DrawStorySave(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Text(dc, 28, y, w, 24, L"剧情 · 房主选择本次故事的起点（客人只读跟随，不选择自己的剧情槽）", fontBody_, kMuted);
    const int bw = (w - 16) / 2;
    Button(dc, A_STORY_NEW, 28, y + 34, bw, 62, L"新游戏 · 从开头开始", 1, host);
    Button(dc, A_STORY_CONTINUE, 28 + bw + 16, y + 34, bw, 62, L"CONTINUE · 上次剧情进度", 0, host);
    Button(dc, A_STORY_SLOT1, 28, y + 108, bw, 62, L"房主存档 01 · Chapter 01 · 血海东京摩天楼", 0, host);
    Button(dc, A_STORY_SLOT2, 28 + bw + 16, y + 108, bw, 62, L"房主存档 02 · CHECK POINT · 幻影之暴都", 0, host);
    Text(dc, 28, y + 184, w, 24, L"对应实机：选角 → 加载槽 → 直接从头或按房主存档位置开始。选档后由房主先进入。", fontSmall_, kMuted);
}

void CoopOverlay::DrawChallengeType(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Text(dc, 28, y, w, 24, L"房主选择挑战类型；之后的续战确认、选档、选关都由房主操作。", fontBody_, kMuted);
    const int bw = (w - 14) / 2;
    const wchar_t* labels[] = {L"章节挑战\n章节 / 难度选关", L"炼狱挑战\nBoss 连战类挑战", L"挑战任务\n指定任务条件", L"深渊之路\n连续关卡挑战"};
    for (int i = 0; i < 4; ++i) Button(dc, A_CHALLENGE_TYPE_BASE + i, 28 + (i % 2) * (bw + 14), y + 36 + (i / 2) * 72, bw, 62, labels[i], i == 0 ? 1 : 0, host);
    Text(dc, 28, y + 192, w, 24, L"截图中的原版挑战类型：章节挑战 / 炼狱挑战 / 挑战任务 / 深渊之路。", fontSmall_, kMuted);
}

void CoopOverlay::DrawResumePrompt(HDC dc, int y, int) {
    Panel(dc, 170, y + 4, 700, 214, kPanel, kBorder, 12);
    FillRect(dc, 170, y + 4, 700, 3, kAccent);
    Text(dc, 194, y + 30, 652, 38, L"是否从中断数据开始重启游戏？", fontHero_, kText, DT_CENTER | DT_SINGLELINE);
    Button(dc, A_RESUME_NO, 210, y + 100, 280, 54, L"否 · 选择存档", 1, IsLocalHost());
    Button(dc, A_RESUME_YES, 550, y + 100, 280, 54, L"是 · 待动态验证（暂不可选）", 2, false);
    Text(dc, 196, y + 166, 648, 34, L"只有房主回答；客人本地自己的中断数据不参与。当前原型只开放“否”路径。", fontSmall_, kMuted, DT_CENTER | DT_WORDBREAK);
}

void CoopOverlay::DrawChallengeSave(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Text(dc, 28, y, w, 24, L"房主选择自己的挑战存档槽；客人只读跟随。", fontBody_, kMuted);
    Button(dc, A_CHALLENGE_SAVE_BASE, 28, y + 36, w, 54, L"自动存档 · EX 03 · 开膛 · 追加章节03 · 44:01:36", 1, host);
    Button(dc, A_CHALLENGE_SAVE_BASE + 1, 28, y + 102, w, 54, L"检查点 · Chapter 01 · 血海东京摩天楼", 0, host);
    Button(dc, A_CHALLENGE_SAVE_BASE + 2, 28, y + 168, w, 54, L"手动存档 · Chapter 19 · 极黑之翼", 0, host);
}

void CoopOverlay::DrawChallengeStage(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Text(dc, 28, y, w, 24, L"章节挑战 · 房主选择难度与关卡；客人只读跟随。", fontBody_, kMuted);
    const wchar_t* diffs[] = {L"英雄", L"普通", L"困难", L"极难"};
    for (int i = 0; i < 4; ++i) Pill(dc, 28 + i * 76, y + 30, 66, diffs[i], i == 1 ? kAccent : kPanel2, i == 1 ? kText : kMuted);
    const int bw = (w - 14) / 2;
    const wchar_t* stages[] = {L"血海东京摩天楼\nCHAPTER 01 · 最高分 77670", L"幻影之暴都\nCHAPTER 02 · 章节挑战", L"极黑之翼\nCHAPTER 19 · 章节挑战", L"深渊之风\nCHAPTER 17 · 章节挑战"};
    for (int i = 0; i < 4; ++i) Button(dc, A_STAGE_BASE + i, 28 + (i % 2) * (bw + 14), y + 68 + (i / 2) * 72, bw, 62, stages[i], i == 0 ? 1 : 0, host);
    Text(dc, 28, y + 216, w, 24, L"选好后进入联机选角：所有人先选择本局角色，不在原版出击设置里换角。", fontSmall_, kMuted);
}

void CoopOverlay::DrawTrainingSetup(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Text(dc, 28, y, w, 24, L"训练场 · 房主选择训练项目（真实菜单待后续截图映射，此处为原型）。", fontBody_, kMuted);
    Button(dc, A_TRAINING_BASE, 28, y + 38, (w - 14) / 2, 78, L"基础训练\n房主决定训练项目", 1, host);
    Button(dc, A_TRAINING_BASE + 1, 28 + (w - 14) / 2 + 14, y + 38, (w - 14) / 2, 78, L"自由训练\n面板选角后等待全员", 0, host);
    Text(dc, 28, y + 150, w, 40, L"原版训练菜单的具体顺序尚未提供；采用同一原则：房主选项目，所有人面板选角与确认，入场门等齐再开始。", fontSmall_, kMuted);
}

void CoopOverlay::DrawCharacterPreset(HDC dc, int y, int w) {
    Text(dc, 28, y, w, 24, L"先在联机面板选定本局角色，再进入原版出击设置：这样就绕开了“换角色会退出菜单”。", fontBody_, kMuted);
    DrawCharacters(dc, y + 38, w, true);
    const auto local = LocalMember();
    Text(dc, 28, y + 160, 620, 46, local.characterId.empty() ? L"你还没有选角；模拟好友可按 F2 选择。" : L"你已选择：" + std::wstring(CharacterName(local.characterId)), fontBody_, kText);
    Button(dc, A_OPEN_SORTIE, 704, y + 160, 308, 52, L"进入出击设置（房主）", 1, local.isHost && flow_.AllCharactersSelected());
    Text(dc, 28, y + 218, w, 24, flow_.AllCharactersSelected() ? L"全员选角完成：进入出击设置后角色锁定，只能编辑装备。" : L"已选角 " + std::to_wstring(flow_.CharactersSelectedCount()) + L"/" + std::to_wstring(flow_.MemberCount()) + L"；未全员选好时不能进入出击设置。", fontSmall_, kMuted);
}

void CoopOverlay::DrawSortie(HDC dc, int y, int w) {
    Panel(dc, 28, y, w, 260, kPanel, kBorder, 12);
    const auto local = LocalMember();
    const int lx = 54;
    Text(dc, lx, y + 18, 180, 28, L"操控角色", fontH2_, kText);
    Text(dc, lx + 184, y + 18, 420, 28, local.characterId.empty() ? L"未选角" : (std::wstring(L"已选：") + CharacterName(local.characterId)), fontBody_, kMuted);
    Pill(dc, 28 + w - 180, y + 18, 152, L"房间内锁定", kAccentDim, kAccent);
    FillRect(dc, lx, y + 56, w - 52, 1, kBorder);
    Text(dc, lx, y + 68, 180, 28, L"疯狂模式", fontH2_, kText);
    Text(dc, lx + 184, y + 68, 420, 28, L"OFF · 只由房主控制（影响成长初始化）", fontBody_, kMuted);
    Pill(dc, 28 + w - 180, y + 68, 152, L"客人只读", kPanel2, kMuted);
    FillRect(dc, lx, y + 106, w - 52, 1, kBorder);
    Text(dc, lx, y + 118, 180, 28, L"更改装备", fontH2_, kText);
    Text(dc, lx + 184, y + 118, 430, 46, L"前往自己的武器 / 装备界面；改动后取消已确认状态。", fontBody_, kMuted);
    Button(dc, A_EDIT_LOADOUT, 28 + w - 276, y + 118, 248, 44, L"更改装备（模拟）", 0);
    FillRect(dc, lx, y + 176, w - 52, 1, kBorder);
    Button(dc, A_CONFIRM_LOADOUT, lx, y + 194, 260, 46, local.loadoutConfirmed ? L"已确认配装" : L"确认配装", local.loadoutConfirmed ? 2 : 0, !local.loadoutConfirmed);
    Text(dc, lx + 278, y + 198, 420, 36, flow_.AllLoadoutConfirmed() ? L"全员确认，房主可以开始出击。" : L"全部玩家确认前，房主不能开始。", fontSmall_, flow_.AllLoadoutConfirmed() ? kGreen : kMuted);
    Button(dc, A_START_SORTIE, 28 + w - 276, y + 194, 248, 46, L"开始出击（仅房主）", 1, local.isHost && flow_.AllLoadoutConfirmed());
}

void CoopOverlay::DrawStartAuthorized(HDC dc, int y, int w) {
    const bool host = IsLocalHost();
    Panel(dc, 28, y, w, 110, kPanel, kBorder, 10);
    Text(dc, 54, y + 18, w - 54, 32, L"全部前置条件已满足，房主获得唯一的“先进入”权限。", fontH2_, kText);
    Text(dc, 54, y + 54, w - 54, 36, L"客人此时收到开始命令，才跟随同一入口；下面两个按钮只是在 UI 原型中模拟“有无入场过场”的两种游戏路径。", fontSmall_, kMuted);
    Button(dc, A_SIM_CUTSCENE, 28, y + 132, (w - 16) / 2, 76, L"模拟：入口有过场\n房主先看；只有房主可跳过", 1, host);
    Button(dc, A_SIM_WORLD, 28 + (w - 16) / 2 + 16, y + 132, (w - 16) / 2, 76, L"模拟：入口无过场\n世界出现即冻结 → 等待同步", 0, host);
    Text(dc, 28, y + 224, w, 24, L"真实游戏里方向由任务入口适配器判断，不是玩家可选；这里的按钮仅做状态机演示。", fontSmall_, kMuted);
}

void CoopOverlay::DrawCutscene(HDC dc, int y, int w) {
    Panel(dc, 28, y, w, 260, kPanel, kBorder, 12);
    FillRect(dc, 28, y, w, 4, kAccent);
    Text(dc, 54, y + 24, w - 54, 36, L"入场过场正在进行", fontHero_, kText);
    Text(dc, 54, y + 76, w - 54, 34, L"各端本地播放同一过场；房主开始前先确认客人的过场资源就绪。", fontBody_, kMuted);
    Text(dc, 54, y + 118, w - 54, 34, L"客人的跳过输入被屏蔽：只能等待房主；房主自然看完或跳过也都会广播，客人看/跳完后也不能自行推进。", fontSmall_, kMuted);
    const bool ready = flow_.AllCutsceneReady();
    Button(dc, A_SKIP_CUTSCENE, 54, y + 184, 280, 50, L"房主跳过（记录落点）", 1, ready && IsLocalHost());
    Button(dc, A_FINISH_CUTSCENE, 350, y + 184, 260, 50, L"自然看完（房主）", 0, ready && IsLocalHost());
    Text(dc, 630, y + 190, w - 610, 44, ready ? L"就绪 " + std::to_wstring(flow_.CutsceneReadyCount()) + L"/" + std::to_wstring(flow_.MemberCount()) + L" · 可由房主决定" : L"等待客人过场就绪（F2 模拟）", fontSmall_, ready ? kGreen : kAmber);
}

void CoopOverlay::DrawWorldGate(HDC dc, int y, int w) {
    Panel(dc, 28, y, w, 260, kPanel, kBorder, 12);
    FillRect(dc, 28, y, w, 4, kGreen);
    const auto local = LocalMember();
    Text(dc, 54, y + 22, w - 54, 36, L"世界已加载 · 立即暂停等待全员就绪", fontHero_, kText);
    Text(dc, 54, y + 68, w - 54, 40, L"每个玩家在本地世界一建好就冻结：玩家先不能动、AI/过场后逻辑先不推进；全员 WorldReady 并应用房主基线后，房主统一 GO。", fontBody_, kMuted);
    const bool hostReady = local.worldReady;
    const bool hostSynced = local.worldSynced;
    Button(dc, A_HOST_WORLD_READY, 54, y + 132, 250, 46, hostReady ? L"本机世界已暂停" : L"模拟：本机世界加载完成", 0, !hostReady);
    Button(dc, A_HOST_WORLD_SYNC, 318, y + 132, 250, 46, hostSynced ? L"本机世界已同步" : L"模拟：应用房主世界基线", 0, hostReady && !hostSynced);
    Button(dc, A_RELEASE_WORLD, 28 + w - 286, y + 176, 260, 48, L"释放世界 GO（仅房主）", 1, local.isHost && flow_.AllWorldReady() && flow_.AllWorldSynced());
    Text(dc, 54, y + 186, 480, 42, flow_.AllWorldReady() && flow_.AllWorldSynced() ? L"全员已加载并同步。房主现在可以放行。" : L"不齐不放行。F2 让模拟好友依次：加载完成 → 已同步。", fontSmall_, flow_.AllWorldReady() && flow_.AllWorldSynced() ? kGreen : kMuted);
    Text(dc, 54, y + 230, w - 54, 22, L"对应真实游戏必须找到“世界已初始化、尚未首帧推进”的边界；目前这是 UI 流程模拟，不是已 Hook 成功。", fontTiny_, kDim);
}

void CoopOverlay::DrawInGame(HDC dc, int y, int w) {
    Panel(dc, 28, y, w, 196, kPanel, kBorder, 12);
    FillRect(dc, 28, y, w, 4, kGreen);
    Text(dc, 54, y + 28, w - 54, 40, L"已进入游戏 · C 流程状态机验证通过", fontHero_, kText);
    Text(dc, 54, y + 84, w - 54, 40, L"下一阶段 E 才处理真实第二名 Player 实体、主机战斗路径、敌人同步、Boss 全员到位门与血杀判定。", fontBody_, kMuted);
    Button(dc, A_BACK_TO_ROOM, 54, y + 140, 250, 44, L"返回等待房间（继续演示）", 0);
    Button(dc, A_LEAVE_ROOM, 318, y + 140, 180, 44, L"离开房间", 0);
}

void CoopOverlay::SetRuntimeStatusLine(const std::wstring& status) {
    if (runtimeStatus_ == status) return;
    runtimeStatus_ = status;
    if (hwnd_ && visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void CoopOverlay::SetModEnvironment(bool hasPlayableAyane, bool hasSeoriUnlocker) {
    if (hasPlayableAyane_ == hasPlayableAyane && hasSeoriUnlocker_ == hasSeoriUnlocker) return;
    hasPlayableAyane_ = hasPlayableAyane;
    hasSeoriUnlocker_ = hasSeoriUnlocker;
    if (hwnd_ && visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void CoopOverlay::SetShowNetMetrics(bool enabled) {
    showNetMetrics_ = enabled;
    showNetMetricsDirty_ = false;
    if (hwnd_ && visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

bool CoopOverlay::ConsumeShowNetMetricsChanged(bool& outValue) {
    if (!showNetMetricsDirty_) return false;
    showNetMetricsDirty_ = false;
    outValue = showNetMetrics_;
    return true;
}

void CoopOverlay::SetSoloSaveGuardTest(bool enabled) {
    if (soloSaveGuardTest_ == enabled) return;
    soloSaveGuardTest_ = enabled;
    if (hwnd_ && visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void CoopOverlay::SetSaveGuardTelemetry(bool installed, bool active, std::uint64_t blockedCount) {
    if (saveGuardInstalled_ == installed && saveGuardActive_ == active &&
        saveWritesBlocked_ == blockedCount) {
        return;
    }
    saveGuardInstalled_ = installed;
    saveGuardActive_ = active;
    saveWritesBlocked_ = blockedCount;
    MarkDirty();
}

void CoopOverlay::SetGuestSimStage(int stage) {
    if (guestSimStage_ == stage) return;
    guestSimStage_ = stage;
    MarkDirty();
}

void CoopOverlay::SetGuestFlowTelemetry(int stage, bool loadoutDone, bool onTitleScreen) {
    if (guestSimStage_ == stage && guestLoadoutDone_ == loadoutDone &&
        onTitleScreen_ == onTitleScreen) {
        return;
    }
    guestSimStage_ = stage;
    guestLoadoutDone_ = loadoutDone;
    onTitleScreen_ = onTitleScreen;
    MarkDirty();
}

bool CoopOverlay::ConsumeGuestStartFlowRequest() {
    if (!guestStartFlowReq_) return false;
    guestStartFlowReq_ = false;
    return true;
}

bool CoopOverlay::ConsumeGuestReopenEquipRequest() {
    if (!guestReopenEquipReq_) return false;
    guestReopenEquipReq_ = false;
    return true;
}

bool CoopOverlay::ConsumeHostRallyRequest() {
    if (!hostRallyRequested_) return false;
    hostRallyRequested_ = false;
    return true;
}

void CoopOverlay::DrawFooter(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, 28, 646, kWidth - 56, 1, kBorderDim);
    if (!flow_.InRoom()) {
        if (!runtimeStatus_.empty()) {
            Text(dc, 28, 656, kWidth - 230, 26, runtimeStatus_, fontSmall_, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            Text(dc, 28, 656, 500, 26, L"Insert 关闭面板 · Esc 隐藏 · 不暂停其他玩家", fontSmall_, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        Button(dc, A_TOGGLE_NET_METRICS, kWidth - 196, 653, 168, 30,
               showNetMetrics_ ? L"延迟/丢包 HUD：开" : L"延迟/丢包 HUD：关",
               showNetMetrics_ ? 3 : 2);
        return;
    }
    const auto local = LocalMember();
    const Phase phase = flow_.GetPhase();
    if (phase == Phase::RoomWaiting) {
        Button(dc, A_INVITE, 28, 654, 96, 32, L"邀请好友", 0, IsLocalHost());
        Button(dc, A_COPY_ID, 132, 654, 118, 32, L"复制房间 ID", 0);
        Button(dc, A_LEAVE_ROOM, 258, 654, 88, 32, L"离开房间", 2);
        Button(dc, A_TOGGLE_NET_METRICS, 354, 654, 148, 32,
               showNetMetrics_ ? L"延迟HUD：开" : L"延迟HUD：关",
               showNetMetrics_ ? 3 : 2);
        if (!runtimeStatus_.empty()) {
            Text(dc, 512, 658, 314, 24, runtimeStatus_, fontTiny_, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        const bool needGuestLoadout = !local.isHost && (guestSimMode_ || onTitleScreen_) && !guestLoadoutDone_;
        const bool canReady = local.ready || local.isHost || (!local.characterId.empty() && !needGuestLoadout);
        const std::wstring readyLabel = local.ready ? L"取消准备"
            : (local.isHost ? L"我准备好了"
               : (local.characterId.empty() ? L"请先选角色"
                  : (needGuestLoadout ? L"请先选档配装" : L"我准备好了")));
        Button(dc, A_READY_TOGGLE, kWidth - 206, 654, 178, 32, readyLabel, local.ready ? 0 : 1, canReady);
    } else {
        if (IsLocalHost()) Button(dc, A_ABORT_TO_LOBBY, 28, 654, 238, 32, L"取消本次并回到等待房间", 2);
        Button(dc, A_LEAVE_ROOM, 276, 654, 100, 32, L"离开房间", 2);
        if (devMode_) Text(dc, kWidth - 446, 658, 418, 24, L"UI 原型 · F1 模拟好友加入 · F2 模拟好友下一步", fontTiny_, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

void CoopOverlay::DrawRoom(HDC dc) {
    hits_.clear();
    const int w = kWidth - 56;
    const int memberCount = flow_.MemberCount();
    Text(dc, 28, 120, 700, 34, PhaseTitle(), fontH1_, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (flow_.GetMode() != GameMode::None) {
        const wchar_t* modeText = flow_.GetMode() == GameMode::Story ? L"剧情" : flow_.GetMode() == GameMode::Challenge ? L"挑战" : L"训练场";
        Pill(dc, kWidth - 28 - 100, 125, 100, modeText, kAccentDim, kAccent);
    }
    Text(dc, 28, 154, w, 26, StatusLine(), fontBody_, kText, DT_LEFT | DT_TOP | DT_WORDBREAK);
    Text(dc, 28, 181, w, 22, StepLine(), fontSmall_, kMuted, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);

    Panel(dc, 28, 210, w, 136, kPanel, kBorder, 10);
    Text(dc, 48, 218, 300, 22, L"房间成员  " + std::to_wstring(memberCount) + L"/4", fontTiny_, kMuted);
    int rowY = 244;
    for (const auto& m : flow_.Snapshot()) {
        const int rowH = 30;
        FillRect(dc, 40, rowY, w - 24, 1, kBorderDim);
        if (m.ready) {
            DrawCyberHexDot(dc, 50, rowY + 15, kGreen);
        } else {
            DrawDiamond(dc, 50, rowY + 15, 4, m.isHost ? kAccent : kBlue, kBorder);
        }
        if (m.isHost) Pill(dc, 62, rowY + 3, 48, L"房主", kAccentDim, kAccentHi);
        Text(dc, m.isHost ? 116 : 64, rowY + 4, 340, 24, Utf8ToWide(m.name), fontBody_, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const std::wstring status = MemberStatus(m);
        bool good = false, warn = false;
        switch (flow_.GetPhase()) {
            case Phase::RoomWaiting: good = m.ready; warn = !m.ready; break;
            case Phase::StoryCharacterSelect:
            case Phase::CharacterPreset: good = !m.characterId.empty(); warn = m.characterId.empty(); break;
            case Phase::SortieSetup: good = m.loadoutConfirmed; warn = !m.loadoutConfirmed; break;
            case Phase::Cutscene: good = m.cutsceneReady; warn = !m.cutsceneReady; break;
            case Phase::WorldGate: good = m.worldSynced; warn = m.worldReady && !m.worldSynced; break;
            case Phase::InGame: good = true; break;
            default: good = !m.characterId.empty(); break;
        }
        const COLORREF statusColor = good ? kGreen : (warn ? kAmber : kMuted);
        Text(dc, 520, rowY + 4, w - 510, 24, status, fontSmall_, statusColor, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        rowY += rowH;
    }
    Text(dc, 48, 316, w - 40, 22, notice_.empty() ? (backend_ ? L"Steam 房间已接入；C2 菜单门控尚未实机验证。" : L"UI 原型：只验证界面与流程状态；没有网络请求、没有实际游戏菜单 Hook。") : notice_, fontSmall_, notice_.empty() ? kDim : kAmber, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const int y = 360;
    switch (flow_.GetPhase()) {
        case Phase::RoomWaiting: DrawRoomWaiting(dc, y, w); break;
        case Phase::StoryCharacterSelect: DrawStoryCharacter(dc, y, w); break;
        case Phase::StorySaveSelect: DrawStorySave(dc, y, w); break;
        case Phase::ChallengeTypeSelect: DrawChallengeType(dc, y, w); break;
        case Phase::ChallengeResumePrompt: DrawResumePrompt(dc, y, w); break;
        case Phase::ChallengeSaveSelect: DrawChallengeSave(dc, y, w); break;
        case Phase::ChallengeStageSelect: DrawChallengeStage(dc, y, w); break;
        case Phase::TrainingSetup: DrawTrainingSetup(dc, y, w); break;
        case Phase::CharacterPreset: DrawCharacterPreset(dc, y, w); break;
        case Phase::SortieSetup: DrawSortie(dc, y, w); break;
        case Phase::StartAuthorized: DrawStartAuthorized(dc, y, w); break;
        case Phase::Cutscene: DrawCutscene(dc, y, w); break;
        case Phase::WorldGate: DrawWorldGate(dc, y, w); break;
        case Phase::InGame: DrawInGame(dc, y, w); break;
        default: break;
    }
}

void CoopOverlay::Render(HDC target, int width, int height) {
    EnsureBgCache(target, width, height);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    // Copy pre-rendered NG4 obsidian micro-grid + scarlet frame + corner crosshairs
    if (bgCache_) {
        HDC bgDc = CreateCompatibleDC(target);
        HGDIOBJ oldBg = SelectObject(bgDc, bgCache_);
        BitBlt(dc, 0, 0, width, height, bgDc, 0, 0, SRCCOPY);
        SelectObject(bgDc, oldBg);
        DeleteDC(bgDc);
    }
    hits_.clear();
    SetBkMode(dc, TRANSPARENT);
    DrawHeader(dc);
    const int tabY = 72;
    Tab(dc, A_TAB_ROOM, 28, tabY, 118, L"房间", !flow_.InRoom() ? homeTab_ == 0 : true, !flow_.InRoom() || flow_.GetPhase() == Phase::RoomWaiting);
    Tab(dc, A_TAB_JOIN, 156, tabY, 154, L"Steam 加入", !flow_.InRoom() && homeTab_ == 1, !flow_.InRoom());
    Tab(dc, A_TAB_SETTINGS, 320, tabY, 104, L"设置", !flow_.InRoom() && homeTab_ == 2, !flow_.InRoom());
    if (!flow_.InRoom()) {
        DrawHome(dc);
    } else {
        DrawRoom(dc);
    }
    DrawFooter(dc);
    BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

} // namespace ng4coop
