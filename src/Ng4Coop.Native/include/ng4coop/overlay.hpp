#pragma once

#include "ng4coop/flow.hpp"

#include <windows.h>
#include <string>
#include <vector>

namespace ng4coop {

class RoomBackend;

// Custom-drawn in-process Win32 panel. It has no dependency on D3D12 or the
// game's renderer, so it can be validated independently of ReShade.
class CoopOverlay {
public:
    static constexpr int kWidth = 1040;
    static constexpr int kHeight = 700;

    CoopOverlay(HINSTANCE instance, HWND owner, bool devMode);
    ~CoopOverlay();
    CoopOverlay(const CoopOverlay&) = delete;
    CoopOverlay& operator=(const CoopOverlay&) = delete;

    bool Create();
    void Destroy();
    void Show();
    void Hide();
    void Toggle();
    bool IsVisible() const { return visible_; }
    HWND Handle() const { return hwnd_; }
    void SetRoomBackend(RoomBackend* backend);
    bool HasRoomBackend() const { return backend_ != nullptr; }
    // Optional live runtime telemetry string rendered in the panel footer.
    void SetRuntimeStatusLine(const std::wstring& status);
    // Pure vanilla vs modded environment info (disables unowned mod characters cleanly).
    void SetModEnvironment(bool hasPlayableAyane, bool hasSeoriUnlocker);
    // Interactive runtime toggles controlled from INS Settings tab:
    void SetShowNetMetrics(bool enabled);
    bool ShowNetMetrics() const { return showNetMetrics_; }
    bool ConsumeShowNetMetricsChanged(bool& outValue);
    void SetSoloSaveGuardTest(bool enabled);
    bool SoloSaveGuardTest() const { return soloSaveGuardTest_; }
    bool SoloDeathReviveTest() const { return soloDeathReviveTest_; }
    void SetSaveGuardTelemetry(bool installed, bool active, std::uint64_t blockedCount);
    // Solo Guest Auto-Entry Test Mode & Direct Native-UI Guest Rail.
    bool IsGuestSimMode() const { return guestSimMode_; }
    bool IsGuestSimLaunchAuthorized() const { return guestSimLaunchAuthorized_; }
    bool ShouldRunGuestAutoEntry() const { return guestSimMode_ || IsInRoomAsGuest(); }
    void SetGuestSimStage(int stage);
    void SetGuestFlowTelemetry(int stage, bool loadoutDone, bool onTitleScreen);
    bool ConsumeGuestStartFlowRequest();
    bool ConsumeGuestReopenEquipRequest();
    bool ConsumeHostRallyRequest();
    // Live physical native-menu lock query: true when in a co-op room as Guest
    // or as Host before all teammates have picked a character & clicked Ready.
    bool IsNativeCampaignMenuLocked(std::wstring* reasonOut = nullptr) const;
    // Selected character id ("yakumo"/"ryu"/"ayane"/"seori") or empty.
    std::string GetLocalSelectedCharacter() const;
    // True when currently in a room as non-host (used to auto-enable Guest Save Guard).
    bool IsInRoomAsGuest() const;
    // C2-read bridge: apply a character-selector confirmation observed in the
    // original game's read-only helper log. Only valid while Flow is in a
    // character-select phase and in a room; never called outside the room.
    bool ApplyObservedSelector(int index);
    FlowDirector& Flow() { return flow_; }
    const FlowDirector& Flow() const { return flow_; }
    bool DevMode() const { return devMode_; }

    void SimulateAddFriend();
    void SimulateFriendNext();
    void Render(HDC hdc, int width, int height);

private:
    struct HitArea {
        RECT rect{};
        int id = 0;
        bool enabled = true;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateFonts();
    void DestroyFonts();
    void DestroyBgCache();
    void EnsureBgCache(HDC refDc, int width, int height);
    void MarkDirty();
    std::uint64_t ComputeRenderStateHash() const;
    void PollInsert();
    void OnClick(int x, int y);
    void Activate(int actionId, bool enabled);
    void OnAction(int actionId);
    void SetNotice(const std::string& text);

    // Drawing helpers
    void FillRect(HDC dc, int x, int y, int w, int h, COLORREF color);
    void FillHGradient(HDC dc, int x, int y, int w, int h, COLORREF left, COLORREF right);
    void DrawMicroGrid(HDC dc, int x, int y, int w, int h, int step, COLORREF color);
    void DrawCornerTicks(HDC dc, int x, int y, int w, int h, int len, COLORREF color);
    void DrawDiamond(HDC dc, int cx, int cy, int r, COLORREF fill, COLORREF border);
    void DrawCyberHexDot(HDC dc, int cx, int cy, COLORREF color);
    void Panel(HDC dc, int x, int y, int w, int h, COLORREF fill, COLORREF border, int radius = 0);
    void Text(HDC dc, int x, int y, int w, int h, const std::wstring& text, HFONT font, COLORREF color,
              UINT format = DT_LEFT | DT_TOP | DT_WORDBREAK, HBRUSH* outBrush = nullptr);
    int TextWidth(HDC dc, const std::wstring& text, HFONT font);
    void Button(HDC dc, int id, int x, int y, int w, int h, const std::wstring& text, int style, bool enabled = true);
    void Pill(HDC dc, int x, int y, int w, const std::wstring& text, COLORREF fill, COLORREF textColor);
    void Tab(HDC dc, int id, int x, int y, int w, const std::wstring& text, bool active, bool enabled);
    void CharacterCard(HDC dc, int id, int x, int y, int w, int h, const std::wstring& name,
                       const std::wstring& subtitle, const std::string& characterId);

    void DrawHeader(HDC dc);
    void DrawHome(HDC dc);
    void DrawRoom(HDC dc);
    void DrawRoomWaiting(HDC dc, int y, int w);
    void DrawStoryCharacter(HDC dc, int y, int w);
    void DrawStorySave(HDC dc, int y, int w);
    void DrawChallengeType(HDC dc, int y, int w);
    void DrawResumePrompt(HDC dc, int y, int w);
    void DrawChallengeSave(HDC dc, int y, int w);
    void DrawChallengeStage(HDC dc, int y, int w);
    void DrawTrainingSetup(HDC dc, int y, int w);
    void DrawCharacterPreset(HDC dc, int y, int w);
    void DrawSortie(HDC dc, int y, int w);
    void DrawStartAuthorized(HDC dc, int y, int w);
    void DrawCutscene(HDC dc, int y, int w);
    void DrawWorldGate(HDC dc, int y, int w);
    void DrawInGame(HDC dc, int y, int w);
    void DrawFooter(HDC dc);

    std::wstring PhaseTitle() const;
    std::wstring StatusLine() const;
    std::wstring StepLine() const;
    std::wstring MemberStatus(const MemberView& m) const;
    MemberView LocalMember() const;
    MemberView FriendMember() const;
    bool HasFriend() const;
    void DrawCharacters(HDC dc, int top, int width, bool preset);
    void MarkHostCutsceneReady();

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    HWND previousForeground_ = nullptr;
    HWND hwnd_ = nullptr;
    bool devMode_ = false;
    bool visible_ = false;
    bool insertWasDown_ = false;
    bool classRegistered_ = false;
    bool dragging_ = false;
    POINT dragStart_{};
    POINT windowStart_{};
    FlowDirector flow_;
    std::wstring windowClass_;
    RoomBackend* backend_ = nullptr;
    std::string localId_ = "host";
    std::string localPreferredChar_;
    std::string lastGateKey_;
    void UpdateC2GateDryRun();
    bool IsLocalHost() const { return !localId_.empty() && localId_ == flow_.HostId(); }
    int hoverId_ = 0;
    int pressedId_ = 0;
    int homeTab_ = 0;
    bool hasPlayableAyane_ = true;
    bool hasSeoriUnlocker_ = true;
    bool showNetMetrics_ = true;
    bool showNetMetricsDirty_ = false;
    bool soloSaveGuardTest_ = false;
    bool soloDeathReviveTest_ = false;
    bool saveGuardInstalled_ = false;
    bool saveGuardActive_ = false;
    std::uint64_t saveWritesBlocked_ = 0;
    bool guestSimMode_ = false;
    bool guestSimLaunchAuthorized_ = false;
    ULONGLONG guestSimLaunchAtMs_ = 0;
    int guestSimStage_ = 0;
    bool guestLoadoutDone_ = false;
    bool guestStartFlowReq_ = false;
    bool guestReopenEquipReq_ = false;
    bool hostRallyRequested_ = false;
    bool onTitleScreen_ = true;
    bool dirty_ = true;
    std::uint64_t lastRenderStateHash_ = 0;
    HBITMAP bgCache_ = nullptr;
    int bgCacheW_ = 0;
    int bgCacheH_ = 0;
    std::wstring notice_;
    std::wstring runtimeStatus_;
    std::vector<HitArea> hits_;
    int nextHitId_ = 0;

    HFONT fontTitle_ = nullptr;
    HFONT fontHero_ = nullptr;
    HFONT fontH1_ = nullptr;
    HFONT fontH2_ = nullptr;
    HFONT fontBody_ = nullptr;
    HFONT fontSmall_ = nullptr;
    HFONT fontButton_ = nullptr;
    HFONT fontTiny_ = nullptr;
};

} // namespace ng4coop
