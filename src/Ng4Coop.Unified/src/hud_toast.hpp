#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace ng4coop {

// Ultra-lightweight click-through top-left HUD toast banner (pure Win32 GDI, NG4 crimson style).
// Never steals focus, never hooks D3D12/ReShade, auto-hides after durationMs.
class HudToast {
public:
    explicit HudToast(HINSTANCE instance);
    ~HudToast();
    HudToast(const HudToast&) = delete;
    HudToast& operator=(const HudToast&) = delete;

    bool Create();
    void Destroy();
    void ShowMessage(HWND gameWindow, const std::wstring& text, DWORD durationMs = 3000);
    void Tick(HWND gameWindow);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC hdc);
    void Reposition(HWND gameWindow);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    bool classRegistered_ = false;
    bool visible_ = false;
    ULONGLONG hideAtTick_ = 0;
    std::wstring text_;
    std::wstring className_;
};

// Persistent click-through top-right NG4-styled network metrics mini-HUD
// (PING ms + packet loss %), toggled ON/OFF live from the INS Settings menu.
class NetMetricsHud {
public:
    explicit NetMetricsHud(HINSTANCE instance);
    ~NetMetricsHud();
    NetMetricsHud(const NetMetricsHud&) = delete;
    NetMetricsHud& operator=(const NetMetricsHud&) = delete;

    bool Create();
    void Destroy();
    void Update(HWND gameWindow, bool visible, bool connected, bool isUdp,
                std::uint32_t rttMs, float packetLossPct, int peerCount);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint(HDC hdc);
    void Reposition(HWND gameWindow);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    bool classRegistered_ = false;
    bool visible_ = false;
    bool connected_ = false;
    std::uint32_t rttMs_ = 0;
    float lossPct_ = 0.0f;
    std::wstring line_;
    std::wstring className_;
    RECT lastAnchor_{};
};

} // namespace ng4coop
