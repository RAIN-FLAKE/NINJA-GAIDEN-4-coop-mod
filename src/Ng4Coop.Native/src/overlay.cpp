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
    A_BACK_TO_ROOM = 250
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

constexpr COLORREF kBg = RGB(14, 14, 20);
constexpr COLORREF kPanel = RGB(24, 24, 33);
constexpr COLORREF kPanel2 = RGB(32, 31, 43);
constexpr COLORREF kBorder = RGB(54, 50, 66);
constexpr COLORREF kText = RGB(242, 239, 245);
constexpr COLORREF kMuted = RGB(156, 150, 168);
constexpr COLORREF kAccent = RGB(233, 70, 87);
constexpr COLORREF kAccentDim = RGB(87, 33, 46);
constexpr COLORREF kGreen = RGB(83, 214, 143);
constexpr COLORREF kAmber = RGB(242, 190, 102);
constexpr COLORREF kDim = RGB(96, 91, 106);
constexpr COLORREF kBlue = RGB(106, 176, 234);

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
    DestroyFonts();
    if (classRegistered_) {
        UnregisterClassW(windowClass_.c_str(), instance_);
        classRegistered_ = false;
    }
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
            const int x = static_cast<short>(LOWORD(lParam));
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
                if (backend_) {
                    const std::string id = backend_->LocalId();
                    if (!id.empty() && id != localId_) localId_ = id;
                    backend_->Tick(flow_);
                    const std::string message = backend_->TakeNotice();
                    if (!message.empty()) SetNotice(message);
                }
                UpdateC2GateDryRun();
                if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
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
    if (previousForeground_ && IsWindow(previousForeground_)) SetForegroundWindow(previousForeground_);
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
        if (backend_) {
            backend_->SetLocalReady(flow_, !local.ready);
            return;
        }
        flow_.SetReady(hostId, !local.ready);
        noticeFromFlow();
        return;
    }
    if (actionId == A_LEAVE_ROOM) {
        if (backend_) {
            backend_->LeaveRoom(flow_);
            localId_ = backend_->LocalId();
            if (localId_.empty()) localId_ = "host";
            homeTab_ = 0;
            return;
        }
        if (flow_.InRoom()) {
            flow_.LeaveRoom(hostId);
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
        if (backend_) {
            backend_->LocalChooseCharacter(flow_, charId);
            return;
        }
        if (flow_.GetPhase() == Phase::StoryCharacterSelect) flow_.ConfirmStoryCharacter(localId_, charId);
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

void CoopOverlay::Panel(HDC dc, int x, int y, int w, int h, COLORREF fill, COLORREF border, int radius) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(dc, b);
    HGDIOBJ oldP = SelectObject(dc, p);
    RoundRect(dc, x, y, x + w, y + h, radius * 2, radius * 2);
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
    COLORREF border = kBorder;
    COLORREF txt = kText;
    if (style == 1) { fill = kAccent; border = Blend(kAccent, RGB(255, 255, 255), 0.15); txt = RGB(255, 250, 250); }
    else if (style == 2) { fill = kPanel; border = kBorder; txt = kMuted; }
    else if (style == 3) { fill = kPanel; border = kAccentDim; txt = kText; }
    if (!enabled) {
        fill = RGB(24, 23, 31);
        border = RGB(43, 40, 52);
        txt = kDim;
    } else if (hover) {
        fill = Blend(fill, RGB(255, 255, 255), style == 1 ? 0.15 : 0.08);
        border = Blend(border, RGB(255, 255, 255), 0.25);
    }
    Panel(dc, x, y, w, h, fill, border, h >= 56 ? 10 : 8);
    HFONT f = h >= 58 ? fontH2_ : fontButton_;
    HGDIOBJ old = SelectObject(dc, f);
    const COLORREF oldColor = SetTextColor(dc, txt);
    SetBkMode(dc, TRANSPARENT);
    RECT r{x + 8, y + 3, x + w - 8, y + h - 3};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
    SetTextColor(dc, oldColor);
    SelectObject(dc, old);
}

void CoopOverlay::Pill(HDC dc, int x, int y, int w, const std::wstring& text, COLORREF fill, COLORREF textColor) {
    Panel(dc, x, y, w, 24, fill, fill, 7);
    HGDIOBJ old = SelectObject(dc, fontSmall_);
    SetTextColor(dc, textColor);
    RECT r{x, y, x + w, y + 24};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

void CoopOverlay::Tab(HDC dc, int id, int x, int y, int w, const std::wstring& text, bool active, bool enabled) {
    if (enabled) hits_.push_back(HitArea{{x, y, x + w, y + 34}, id, true});
    COLORREF fill = active ? kAccent : kPanel;
    COLORREF border = active ? kAccent : kBorder;
    COLORREF txt = active ? RGB(255, 250, 250) : enabled ? kMuted : kDim;
    if (enabled && !active && hoverId_ == id) { fill = kPanel2; txt = kText; }
    Panel(dc, x, y, w, 34, fill, border, 8);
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
    const auto charCount = flow_.CharactersSelectedCount();
    switch (flow_.GetPhase()) {
        case Phase::RoomWaiting: return L"步骤 1/4 · 等待全员准备";
        case Phase::StoryCharacterSelect: return L"步骤 2/4 · 每人选自己的角色 " + std::to_wstring(charCount) + L"/" + std::to_wstring(n);
        case Phase::StorySaveSelect: return L"步骤 3/4 · 房主选择存档 / 检查点（客人只读）";
        case Phase::StartAuthorized: return L"步骤 4/4 · 房主先进入 → 过场 → 世界入场门";
        case Phase::ChallengeTypeSelect: return L"挑战 1/5 · 房主选择挑战类型";
        case Phase::ChallengeResumePrompt: return L"挑战 2/5 · 仅房主回答是否从中断数据继续";
        case Phase::ChallengeSaveSelect: return L"挑战 3/5 · 房主选择存档（客人只读）";
        case Phase::ChallengeStageSelect: return L"挑战 4/5 · 房主选择章节 / 难度";
        case Phase::TrainingSetup: return L"步骤 2/4 · 房主选择训练项目";
        case Phase::CharacterPreset: return L"选角 " + std::to_wstring(charCount) + L"/" + std::to_wstring(n) + L" · 在联机面板完成，避免原版换角退出菜单";
        case Phase::SortieSetup: return L"挑战 5/5 · 配装确认 " + std::to_wstring(flow_.LoadoutConfirmedCount()) + L"/" + std::to_wstring(n) + L" · 仅装备可编辑";
        case Phase::Cutscene: return L"入场门 1/2 · 过场资源就绪 " + std::to_wstring(flow_.CutsceneReadyCount()) + L"/" + std::to_wstring(n);
        case Phase::WorldGate: return L"入场门 2/2 · 世界已加载 " + std::to_wstring(flow_.WorldReadyCount()) + L"/" + std::to_wstring(n) + L" · 已同步 " + std::to_wstring(flow_.WorldSyncedCount()) + L"/" + std::to_wstring(n);
        case Phase::InGame: return L"全员同步完成 · 游戏开始";
        default: return L"";
    }
}

std::wstring CoopOverlay::MemberStatus(const MemberView& m) const {
    const Phase phase = flow_.GetPhase();
    if (phase == Phase::RoomWaiting) return m.ready ? L"READY · 已准备" : L"未准备";
    if (phase == Phase::StoryCharacterSelect || phase == Phase::CharacterPreset) {
        return m.characterId.empty() ? L"等待选角" : std::wstring(L"角色 · ") + CharacterName(m.characterId);
    }
    if (phase == Phase::SortieSetup) return m.loadoutConfirmed ? L"配装已确认" : L"编辑中 / 待确认";
    if (phase == Phase::Cutscene) return m.cutsceneReady ? L"过场已就绪" : L"过场资源载入中";
    if (phase == Phase::WorldGate) {
        if (m.worldSynced) return L"世界已同步";
        if (m.worldReady) return L"世界已暂停 · 待同步";
        return L"等待世界加载";
    }
    if (phase == Phase::InGame) return L"游戏中";
    if (phase == Phase::StorySaveSelect || phase == Phase::StartAuthorized) {
        return m.characterId.empty() ? L"已选角" : std::wstring(L"角色 · ") + CharacterName(m.characterId);
    }
    if (!m.characterId.empty()) return std::wstring(L"角色 · ") + CharacterName(m.characterId);
    return m.isHost ? L"房主操作中" : L"等待房主";
}

std::wstring CoopOverlay::StatusLine() const {
    if (!flow_.InRoom()) return L"";
    const auto local = LocalMember();
    const Phase phase = flow_.GetPhase();
    const int n = flow_.MemberCount();
    switch (phase) {
        case Phase::RoomWaiting:
            if (n < 2) return L"正在等队友。邀请他们，或按 F1 添加模拟好友（仅 UI 原型）。";
            if (!flow_.AllReady()) return local.ready ? L"你已准备好，正在等队友准备。" : L"全员准备后，房主才能选择 剧情 / 挑战 / 训练场。";
            return L"全员已准备。请房主选择一种模式。";
        case Phase::StoryCharacterSelect:
            return flow_.AllCharactersSelected() ? L"全员已选好角色，正在等待房主选择存档…" : L"每人可选不同角色；先选好的人只会等待，不会自行进入游戏。";
        case Phase::StorySaveSelect:
            return L"全员已选角。房主选择新游戏 / 继续 / 读取房主存档；客人不选自己的剧情槽。";
        case Phase::ChallengeTypeSelect:
            return L"房主选择挑战类型；客人不能在本地另起一套挑战入口。";
        case Phase::ChallengeResumePrompt:
            return L"游戏先询问是否从“中断数据”继续。只有房主回答；客人自己的中断数据不参与。";
        case Phase::ChallengeSaveSelect:
            return L"房主选择用于本次挑战的存档槽；客人只读跟随，不写自己的存档。";
        case Phase::ChallengeStageSelect:
            return L"房主选择章节与难度；客人只读跟随。选好后所有人再选本局角色。";
        case Phase::TrainingSetup:
            return L"先按挑战场同样原则映射；真实训练菜单待后续截图补齐。";
        case Phase::CharacterPreset:
            return flow_.AllCharactersSelected() ? L"全员选好本局角色。房主可以进入出击设置。" : L"所有人在联机面板选自己的本局角色；全齐后房主才能进入出击设置。";
        case Phase::SortieSetup: {
            if (flow_.AllLoadoutConfirmed()) return L"全员已确认配装。房主可以开始出击，客人开始入口被屏蔽。";
            if (local.loadoutConfirmed) return L"你已确认配装，正在等其他玩家确认。";
            return L"角色已锁定，只能编辑自己的装备；确认后再由房主开始出击。";
        }
        case Phase::StartAuthorized: return L"全部条件满足，房主先进入；客人收到开始命令后跟随同一入口。";
        case Phase::Cutscene: return flow_.AllCutsceneReady() ? L"全员过场已就绪：只有房主可以跳过或自然看完；客人看/跳完也会等待下一次统一推进。" : L"房主先等所有客人的过场资源就绪，再开始并允许跳过。";
        case Phase::WorldGate: return flow_.AllWorldReady() && flow_.AllWorldSynced() ? L"全员世界已加载并应用基线。房主可以发放 GO。" : L"世界出现后立即冻结，等待所有人加载并应用世界基线；不齐不放行。";
        case Phase::InGame: return L"入场门已通过；后续才进入角色/战斗同步与 Boss 等人齐的 E 闸门。";
        default: return L"";
    }
}

void CoopOverlay::DrawHeader(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, 0, 0, kWidth, kHeight, kBg);
    FillRect(dc, 28, 18, 4, 30, kAccent);
    Text(dc, 44, 13, 500, 34, L"多人联机", fontTitle_, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    Text(dc, 44, 43, 600, 20, L"NINJA GAIDEN 4 · NG4 CO-OP · 基础验证 0.1", fontTiny_, kMuted);
    const std::wstring modeBadge = flow_.SoloTest() ? L"SOLO TEST · 单人流程联调"
        : (backend_ && backend_->IsLocalTest()) ? L"LOCAL LOOPBACK · 本地测试"
        : backend_ ? L"Steam 好友房 · B2/C2"
        : devMode_ ? L"C · UI 原型 · 本地模拟" : L"基础验证版 · 未联网";
    const int badgeW = TextWidth(dc, modeBadge, fontSmall_) + 26;
    Pill(dc, kWidth - 28 - badgeW - 100, 18, badgeW, modeBadge,
         backend_ ? RGB(23, 45, 37) : RGB(48, 35, 38), backend_ ? kGreen : kAmber);
    Text(dc, kWidth - 128, 18, 100, 24, L"Insert 关闭", fontSmall_, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    FillRect(dc, 28, 60, kWidth - 56, 1, kBorder);
    FillRect(dc, 28, 60, 120, 2, kAccent);
}

void CoopOverlay::DrawHome(HDC dc) {
    if (homeTab_ == 0) {
        Panel(dc, 28, 126, kWidth - 56, 494, kPanel, kBorder, 12);
        FillRect(dc, 28, 126, kWidth - 56, 4, kAccent);
        Text(dc, 64, 166, 800, 44, L"和好友一起，完成同一条忍者之路。", fontHero_, kText);
        Text(dc, 64, 222, 890, 54, L"不修改游戏主菜单，只增加一个按 Insert 开关的联机面板。房间内由房主决定模式与关卡；客人的原存档只读，自己的角色与装备仍归自己。", fontBody_, kMuted);
        Button(dc, A_CREATE_ROOM, 64, 300, 272, 52,
               (backend_ && backend_->IsLocalTest()) ? L"创建本地回环房间" : backend_ ? L"创建 Steam 好友房间" : L"创建房间（本地 UI 原型）", 1);
        Button(dc, A_TAB_JOIN, 350, 300, 290, 52, backend_ ? L"加入房间 · 房间 ID / Steam 邀请" : L"加入房间 · Steam 阶段开放", 2, backend_ != nullptr);
        FillRect(dc, 64, 382, 912, 1, kBorder);
        const wchar_t* cols[] = {L"01  房主权威", L"02  不锁单人", L"03  原档隔离"};
        const wchar_t* sub[] = {L"关卡、过场与开始时机由房主决定", L"未进入房间时原版菜单完全不锁", L"客人原档只读；新奖励默认不保存"};
        for (int i = 0; i < 3; ++i) {
            const int x = 64 + i * 308;
            Text(dc, x, 408, 280, 26, cols[i], fontH2_, i == 1 ? kGreen : i == 0 ? kAccent : kBlue);
            Text(dc, x, 440, 270, 48, sub[i], fontBody_, kMuted);
        }
        Text(dc, 64, 550, 900, 40, backend_ ? L"B2：Steam 真实好友房 + 成员/准备同步。C2：房间内流程与真实菜单门控正在接入；未进房时绝不改原版菜单。"
            : L"本次交付的是基础验证版：WINMM 受管入口 + UI/流程原型。它尚未接入真实菜单 Hook、游戏战斗或 Steam 房间。", fontSmall_, kMuted);
    } else if (homeTab_ == 1) {
        Panel(dc, 28, 126, kWidth - 56, 494, kPanel, kBorder, 12);
        Text(dc, 64, 164, 800, 36, L"加入 Steam 好友房间", fontHero_, kText);
        Text(dc, 64, 216, 890, 26, backend_ ? L"方式：Steam 原生邀请自动进入；或复制好友给的 64 位房间 ID，再点下面的按钮。"
            : L"本地 UI 原型未连接 Steam。B2 接入后这里读取 Steam 好友邀请或房间 ID。", fontBody_, kMuted);
        Panel(dc, 64, 280, 520, 48, RGB(17, 17, 24), kBorder, 8);
        Text(dc, 82, 280, 480, 48, backend_ ? L"请先从好友消息复制 Lobby ID，再点右侧“从剪贴板加入”"
            : L"房间 ID / Steam 邀请将在联网阶段填入", fontBody_, kDim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        Button(dc, A_JOIN_LOBBY, 600, 280, 360, 48, L"从剪贴板加入房间", 1, backend_ != nullptr);
        Button(dc, A_TAB_ROOM, 64, 350, 190, 42, L"返回房间页", 0);
        Text(dc, 64, 420, 900, 50, backend_ ? L"B2：真实 Steam 好友房（最多 4 人）。房主创建后点“邀请好友”打开 Steam 原生邀请；成员变更与准备状态会同步到面板。"
            : L"B 探针负责验证：Steam 初始化、大厅创建/加入、原生好友邀请、P2P 握手。当前界面按钮不发送网络请求。", fontSmall_, kMuted);
    } else {
        Panel(dc, 28, 126, kWidth - 56, 494, kPanel, kBorder, 12);
        Text(dc, 64, 162, 800, 36, L"设置与边界", fontHero_, kText);
        struct Row { const wchar_t* k; const wchar_t* v; };
        const Row rows[] = {
            {L"面板开关", L"Insert 打开/关闭；Esc 仅关面板，不暂停其他玩家的游戏。"},
            {L"锁定规则", L"只有已进入房间并处于对应流程时，才锁定角色选择等控件。"},
            {L"挑战角色", L"在联机面板先选角；原版出击设置锁“操控角色”，只允许“更改装备”。"},
            {L"存档规则", L"客人原档完全不动；本次联机新奖励默认不保存（已确认）。"},
            {L"渲染", L"进程内 Win32 覆盖窗；不碰 dxgi / ReShade，不修改主菜单。"},
        };
        int y = 224;
        for (const auto& row : rows) {
            Text(dc, 64, y, 160, 28, row.k, fontH2_, kAccent);
            Text(dc, 228, y, 700, 36, row.v, fontBody_, kText);
            y += 56;
        }
        Text(dc, 64, 560, 900, 26, L"原型阶段：界面与流程状态机构建在独立模块中；游戏菜单的实际锁定尚待动态验证。", fontSmall_, kMuted);
    }
}

void CoopOverlay::DrawCharacters(HDC dc, int top, int width, bool preset) {
    const int gap = 14;
    const int cardW = (width - gap * 3) / 4;
    const auto local = LocalMember();
    for (int i = 0; i < 4; ++i) {
        const int x = 28 + i * (cardW + gap);
        const int id = A_CHAR_BASE + i;
        hits_.push_back(HitArea{{x, top, x + cardW, top + 104}, id, true});
        const bool selected = local.characterId == kCharacters[i].id;
        const bool hover = hoverId_ == id;
        COLORREF fill = selected ? RGB(70, 27, 39) : (hover ? RGB(42, 37, 53) : RGB(26, 25, 35));
        COLORREF border = selected ? kAccent : (hover ? RGB(110, 89, 108) : kBorder);
        Panel(dc, x, top, cardW, 104, fill, border, 9);
        if (selected) FillRect(dc, x + 1, top + 1, cardW - 2, 3, kAccent);
        Text(dc, x + 18, top + 22, cardW - 36, 34, preset ? kCharacters[i].name : kCharacters[i].name, fontH1_, selected ? kText : RGB(224, 219, 228));
        Text(dc, x + 18, top + 58, cardW - 36, 22, kCharacters[i].subtitle, fontSmall_, selected ? kAccent : kMuted);
        if (selected) Pill(dc, x + cardW - 86, top + 68, 68, L"已选", kAccentDim, kAccent);
    }
}

void CoopOverlay::DrawRoomWaiting(HDC dc, int y, int w) {
    const auto local = LocalMember();
    if (flow_.MemberCount() < 2 && !flow_.SoloTest()) {
        Panel(dc, 28, y, w, 94, kPanel, kBorder, 10);
        Text(dc, 54, y + 20, 620, 30, L"先邀请一位好友进入房间", fontH2_, kText);
        Text(dc, 54, y + 52, 620, 24, L"至少 2 人，全员准备后由房主选择 剧情 / 挑战 / 训练场。", fontBody_, kMuted);
        if (devMode_) Button(dc, A_DEV_ADD_FRIEND, 724, y + 22, 252, 48, L"＋ 添加模拟好友（F1）", 0);
        else if (backend_) Button(dc, A_INVITE, 724, y + 22, 252, 48, L"邀请 Steam 好友", 0);
        return;
    }
    if (!flow_.AllReady()) {
        Panel(dc, 28, y, w, 94, kPanel, kBorder, 10);
        const std::wstring msg = local.ready ? L"你已准备，等待好友按下准备。" : L"全员准备后，房主选择模式；现在仍可在单人菜单自由操作，未加任何锁。";
        Text(dc, 54, y + 20, 900, 30, msg, fontH2_, kText);
        Text(dc, 54, y + 52, 900, 24, L"底部右侧可切换“我准备好了”。先准备的人只会等待，不会自行启动。", fontBody_, kMuted);
        return;
    }
    Text(dc, 28, y, w, 24, local.isHost ? L"全员已准备 · 请房主选择模式" : L"全员已准备 · 等待房主选择模式（你只读跟随）", fontH2_, kText);
    const int bw = (w - 28) / 3;
    Button(dc, A_MODE_STORY, 28, y + 36, bw, 126, L"剧情模式\n选角 → 选存档 → 从头 / 按存档点开始", 3, local.isHost);
    Button(dc, A_MODE_CHALLENGE, 28 + bw + 14, y + 36, bw, 126, L"挑战模式\n类型 → 续战确认 → 选档 → 选关 → 出击设置", 3, local.isHost);
    Button(dc, A_MODE_TRAINING, 28 + 2 * (bw + 14), y + 36, bw, 126, L"训练场\n面板选角 → 房主开始 → 入场门", 3, local.isHost);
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

void CoopOverlay::DrawResumePrompt(HDC dc, int y, int w) {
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

void CoopOverlay::DrawFooter(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, 28, 648, kWidth - 56, 1, kBorder);
    if (!flow_.InRoom()) {
        Text(dc, 28, 660, 500, 24, L"Insert 关闭面板 · 不暂停其他玩家 · Esc 只隐藏", fontSmall_, kMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        Text(dc, kWidth - 300, 660, 272, 24, L"基础验证版 0.1 · UI/WINMM", fontSmall_, kDim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    const auto local = LocalMember();
    const Phase phase = flow_.GetPhase();
    if (phase == Phase::RoomWaiting) {
        Button(dc, A_INVITE, 28, 656, 104, 32, L"邀请好友", 0);
        Button(dc, A_COPY_ID, 142, 656, 134, 32, L"复制房间 ID", 0);
        Button(dc, A_LEAVE_ROOM, 286, 656, 96, 32, L"离开房间", 2);
        Button(dc, A_READY_TOGGLE, kWidth - 206, 656, 178, 32, local.ready ? L"取消准备" : L"我准备好了", local.ready ? 0 : 1);
    } else {
        if (IsLocalHost()) Button(dc, A_ABORT_TO_LOBBY, 28, 656, 238, 32, L"取消本次并回到等待房间", 2);
        Button(dc, A_LEAVE_ROOM, 276, 656, 100, 32, L"离开房间", 2);
        if (devMode_) Text(dc, kWidth - 446, 660, 418, 24, L"UI 原型 · F1 模拟好友加入 · F2 模拟好友下一步", fontTiny_, kMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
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
        FillRect(dc, 40, rowY, w - 24, 1, RGB(39, 36, 50));
        const COLORREF dotColor = m.isHost ? kAccent : kBlue;
        FillRect(dc, 48, rowY + 12, 6, 6, dotColor);
        if (m.isHost) Pill(dc, 60, rowY + 3, 48, L"房主", kAccentDim, kAccent);
        Text(dc, m.isHost ? 114 : 62, rowY + 4, 340, 24, Utf8ToWide(m.name), fontBody_, kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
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
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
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
