#include "hud_toast.hpp"

#include <cstdio>

namespace ng4coop {
namespace {
constexpr int kToastWidth = 680;
constexpr int kToastHeight = 40;
constexpr int kMetricsWidth = 264;
constexpr int kMetricsHeight = 32;

constexpr COLORREF kNg4Bg = RGB(16, 11, 20);
constexpr COLORREF kNg4Border = RGB(196, 28, 56);
constexpr COLORREF kNg4Accent = RGB(236, 40, 72);
constexpr COLORREF kNg4Jade = RGB(46, 232, 160);
constexpr COLORREF kNg4Amber = RGB(244, 186, 86);
constexpr COLORREF kNg4Text = RGB(248, 240, 242);
} // namespace

HudToast::HudToast(HINSTANCE instance) : instance_(instance) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"Ng4CoopToast_%lu", GetCurrentProcessId());
    className_ = buf;
}

HudToast::~HudToast() {
    Destroy();
}

bool HudToast::Create() {
    if (hwnd_) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &HudToast::WndProc;
    wc.hInstance = instance_;
    wc.lpszClassName = className_.c_str();
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    classRegistered_ = true;

    font_ = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                          WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, className_.c_str(), L"", WS_POPUP,
                            24, 24, kToastWidth, kToastHeight,
                            nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    SetLayeredWindowAttributes(hwnd_, 0, 232, LWA_ALPHA);
    return true;
}

void HudToast::Destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
    if (classRegistered_) {
        UnregisterClassW(className_.c_str(), instance_);
        classRegistered_ = false;
    }
    visible_ = false;
}

void HudToast::Reposition(HWND gameWindow) {
    if (!hwnd_) return;
    int x = 24;
    int y = 24;
    RECT r{};
    if (gameWindow && IsWindow(gameWindow) && GetWindowRect(gameWindow, &r)) {
        x = r.left + 24;
        y = r.top + 48;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, kToastWidth, kToastHeight,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void HudToast::ShowMessage(HWND gameWindow, const std::wstring& text, DWORD durationMs) {
    if (!hwnd_ && !Create()) return;
    const bool wasVisible = visible_;
    text_ = text;
    hideAtTick_ = GetTickCount64() + durationMs;
    visible_ = true;
    if (!wasVisible) {
        Reposition(gameWindow);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
    UpdateWindow(hwnd_);
}

void HudToast::Tick(HWND gameWindow) {
    (void)gameWindow;
    if (!visible_ || !hwnd_) return;
    if (GetTickCount64() >= hideAtTick_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
}

void HudToast::Paint(HDC hdc) {
    RECT rc{0, 0, kToastWidth, kToastHeight};
    HBRUSH bg = CreateSolidBrush(kNg4Bg);
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    // Subtle crimson left glow wash
    RECT wash{4, 1, 140, kToastHeight - 1};
    HBRUSH wb = CreateSolidBrush(RGB(42, 13, 24));
    FillRect(hdc, &wash, wb);
    DeleteObject(wb);

    // Razor-thin NG4 crimson frame
    HPEN pen = CreatePen(PS_SOLID, 1, kNg4Border);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(hdc, 0, 0, kToastWidth, kToastHeight);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);

    // Bright crimson left bar + corner dot
    RECT bar{1, 1, 5, kToastHeight - 1};
    HBRUSH accent = CreateSolidBrush(kNg4Accent);
    FillRect(hdc, &bar, accent);
    RECT dot{kToastWidth - 8, 5, kToastWidth - 5, 8};
    FillRect(hdc, &dot, accent);
    DeleteObject(accent);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kNg4Text);
    HGDIOBJ oldFont = font_ ? SelectObject(hdc, font_) : nullptr;
    RECT textRc{16, 0, kToastWidth - 14, kToastHeight};
    DrawTextW(hdc, text_.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont) SelectObject(hdc, oldFont);
}

LRESULT CALLBACK HudToast::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<HudToast*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<HudToast*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        self->Paint(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ============================================================================
// NetMetricsHud — top-right NG4-styled live Ping & Packet-Loss mini-HUD
// ============================================================================

NetMetricsHud::NetMetricsHud(HINSTANCE instance) : instance_(instance) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"Ng4CoopNetHud_%lu", GetCurrentProcessId());
    className_ = buf;
}

NetMetricsHud::~NetMetricsHud() {
    Destroy();
}

bool NetMetricsHud::Create() {
    if (hwnd_) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &NetMetricsHud::WndProc;
    wc.hInstance = instance_;
    wc.lpszClassName = className_.c_str();
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    classRegistered_ = true;

    font_ = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                          WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwnd_ = CreateWindowExW(exStyle, className_.c_str(), L"", WS_POPUP,
                            24, 24, kMetricsWidth, kMetricsHeight,
                            nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    SetLayeredWindowAttributes(hwnd_, 0, 215, LWA_ALPHA);
    return true;
}

void NetMetricsHud::Destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
    if (classRegistered_) {
        UnregisterClassW(className_.c_str(), instance_);
        classRegistered_ = false;
    }
    visible_ = false;
}

void NetMetricsHud::Reposition(HWND gameWindow) {
    if (!hwnd_) return;
    int x = GetSystemMetrics(SM_CXSCREEN) - kMetricsWidth - 24;
    int y = 44;
    RECT r{};
    if (gameWindow && IsWindow(gameWindow) && GetWindowRect(gameWindow, &r)) {
        if (r.right - r.left >= 400) {
            x = r.right - kMetricsWidth - 24;
            y = r.top + 46;
            lastAnchor_ = r;
        }
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, kMetricsWidth, kMetricsHeight,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void NetMetricsHud::Update(HWND gameWindow, bool show, bool connected, bool isUdp,
                           std::uint32_t rttMs, float packetLossPct, int peerCount) {
    if (!show) {
        if (visible_ && hwnd_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        return;
    }
    if (!hwnd_ && !Create()) return;

    wchar_t buf[128]{};
    if (connected) {
        std::swprintf(buf, 128, L"%ls  %ums  |  丢包 %.1f%%  (%dP)",
                      isUdp ? L"UDP" : L"PING", rttMs, packetLossPct, peerCount + 1);
    } else {
        std::swprintf(buf, 128, L"PING --ms  |  丢包 0.0%%  (待机)");
    }

    const bool changed = (!visible_) || (line_ != buf) || (connected_ != connected) ||
                         (rttMs_ != rttMs) || (lossPct_ != packetLossPct);
    line_ = buf;
    connected_ = connected;
    rttMs_ = rttMs;
    lossPct_ = packetLossPct;

    RECT r{};
    const bool moved = (gameWindow && IsWindow(gameWindow) && GetWindowRect(gameWindow, &r)) &&
                       (r.right != lastAnchor_.right || r.top != lastAnchor_.top);
    if (!visible_ || moved) {
        visible_ = true;
        Reposition(gameWindow);
    }
    if (changed) {
        InvalidateRect(hwnd_, nullptr, TRUE);
        UpdateWindow(hwnd_);
    }
}

void NetMetricsHud::Paint(HDC hdc) {
    RECT rc{0, 0, kMetricsWidth, kMetricsHeight};
    HBRUSH bg = CreateSolidBrush(kNg4Bg);
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    HPEN pen = CreatePen(PS_SOLID, 1, kNg4Border);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(hdc, 0, 0, kMetricsWidth, kMetricsHeight);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);

    COLORREF statusColor = RGB(145, 118, 128);
    if (connected_) {
        if (rttMs_ <= 80 && lossPct_ < 1.5f) statusColor = kNg4Jade;
        else if (rttMs_ <= 160 && lossPct_ < 5.0f) statusColor = kNg4Amber;
        else statusColor = kNg4Accent;
    }

    // Left status strip + mini jade/crimson node dot
    RECT bar{1, 1, 4, kMetricsHeight - 1};
    HBRUSH sb = CreateSolidBrush(statusColor);
    FillRect(hdc, &bar, sb);
    RECT dot{10, kMetricsHeight / 2 - 3, 16, kMetricsHeight / 2 + 3};
    FillRect(hdc, &dot, sb);
    DeleteObject(sb);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, connected_ ? kNg4Text : RGB(192, 164, 174));
    HGDIOBJ oldFont = font_ ? SelectObject(hdc, font_) : nullptr;
    RECT textRc{22, 0, kMetricsWidth - 8, kMetricsHeight};
    DrawTextW(hdc, line_.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont) SelectObject(hdc, oldFont);
}

LRESULT CALLBACK NetMetricsHud::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<NetMetricsHud*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<NetMetricsHud*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        self->Paint(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace ng4coop
