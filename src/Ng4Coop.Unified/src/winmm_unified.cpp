// NG4 Co-op Unified WINMM.dll entry point (v0.1.0-unified).
// Single managed DLL combining:
//   - All 39 system WINMM proxy exports (safe with game, ReShade, DirectStorage, Steam)
//   - Insert overlay + FlowDirector + Steam Lobby backend (with invite fix)
//   - SteamNetworkingSockets P2P transport (auto-bound to Steam Lobby)
//   - P2 actor runtime (B5 spawn, X6 binder/HP, configurable X9-X11 isolation,
//     0x60B6C0 HUD guard root-cause fix, and F7-F11 live A/B hotkeys + Mirror Test)

#include <windows.h>

#include "ng4coop/c2_observer.hpp"
#include "ng4coop/local_room.hpp"
#include "ng4coop/local_udp_transport.hpp"
#include "ng4coop/log.hpp"
#include "ng4coop/mod_env.hpp"
#include "ng4coop/overlay.hpp"
#include "ng4coop/p2p_transport.hpp"
#include "ng4coop/steam_room.hpp"
#include "ng4coop/unified_config.hpp"
#include "hud_toast.hpp"
#include "p2_runtime.hpp"
#include "voice_bank_switcher.hpp"

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>

namespace {

constexpr wchar_t kVersion[] = L"0.9.9-unified";

uint64_t NowMicros() {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    if (freq.QuadPart <= 0) return GetTickCount64() * 1000ull;
    const uint64_t f = static_cast<uint64_t>(freq.QuadPart);
    const uint64_t q = static_cast<uint64_t>(c.QuadPart);
    return (q / f) * 1000000ull + ((q % f) * 1000000ull) / f;
}
HMODULE g_self = nullptr;
std::atomic<bool> g_stop{false};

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
    if (std::wstring(cls).find(L"Ng4CoopOverlay_") == 0 ||
        std::wstring(cls).find(L"Ng4CoopToast_") == 0 ||
        std::wstring(cls).find(L"Ng4CoopNetHud_") == 0) {
        return TRUE;
    }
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
    ng4coop::LogScope scope(data, L"ng4coop-unified", L"WINMM");
    ng4coop::LogInfo("unified.loaded version=" + ng4coop::WideToUtf8(kVersion) +
                     " pid=" + std::to_string(GetCurrentProcessId()));

    const std::wstring cfgPath = data + L"\\ng4coop-unified.ini";
    ng4coop::UnifiedConfig cfg{};
    bool created = false;
    ng4coop::LoadOrCreateUnifiedConfig(cfgPath, cfg, &created);
    ng4coop::LogInfo(std::string("unified.config ") + (created ? "created" : "loaded") +
                     " p2_hooks=" + (cfg.enable_p2_hooks ? "1" : "0") +
                     " isolate_mode=" + std::to_string(cfg.p2_isolate_mode) +
                     " block_p2_hud=" + (cfg.block_p2_hud ? "1" : "0") +
                     " p2p=" + (cfg.enable_p2p_sync ? "1" : "0") +
                     " mirror=" + (cfg.mirror_test ? "1" : "0"));

    // Detect Pure Vanilla vs Modded (Playable Ayane / Seori Unlocker) environment!
    const std::wstring gameDir = ng4coop::GetModuleDirectory(g_self);
    const ng4coop::ModEnvironment modEnv = ng4coop::DetectModEnvironment(gameDir);
    ng4coop::LogInfo(std::string("unified.mod_env mode=") + (modEnv.IsPureVanilla() ? "vanilla" : "modded") +
                     " ayane=" + (modEnv.hasPlayableAyane ? "1" : "0") +
                     " seori=" + (modEnv.hasSeoriUnlocker ? "1" : "0") +
                     " voice_snap=" + (modEnv.hasVoiceSnapshots ? "1" : "0"));
    ng4coop::p2_runtime::SetModEnvironment(modEnv);

    // Start P2 runtime hooks on its own background thread (safe delay for Playable Ayane).
    ng4coop::p2_runtime::Start(cfg, cfgPath);

    // Optional read-only C2 observer for existing DINPUT8.log signals (quiet on pure vanilla).
    ng4coop::C2Observer observer(gameDir + L"\\DINPUT8.log");

    // Yakumo vs Ayane/Seori runtime Wwise voice bank separator (only active if Ayane mod installed).
    ng4coop::VoiceBankSwitcher voiceSwitcher;
    if (modEnv.hasPlayableAyane) {
        voiceSwitcher.Init(gameDir, cfg.separate_yakumo_voice);
    }

    // Steam P2P + Local UDP Loopback/LAN transport + click-through HUD toast & top-right Net Metrics HUD.
    ng4coop::P2PTransport p2p;
    ng4coop::LocalUdpTransport localUdp;
    ng4coop::HudToast toast(g_self);
    ng4coop::NetMetricsHud netHud(g_self);
    const bool uiDisabled = EnvIsSet(L"NG4COOP_DISABLE_UI");
    if (cfg.show_hud_toast && !uiDisabled) {
        toast.Create();
    }
    if (cfg.show_net_metrics && !uiDisabled) {
        netHud.Create();
    }

    // Insert overlay + Steam Lobby backend.
    std::unique_ptr<ng4coop::RoomBackend> roomBackend;
    std::unique_ptr<ng4coop::CoopOverlay> overlay;
    if (cfg.enable_ui_overlay && !uiDisabled) {
        // Deliberately pass owner = nullptr so the worker thread's window never
        // implicitly triggers AttachThreadInput with the game's D3D12/Input main thread.
        overlay = std::make_unique<ng4coop::CoopOverlay>(g_self, nullptr, false);
        if (overlay->Create()) {
            const bool localTest = EnvIsSet(L"NG4COOP_LOCAL_TEST") ||
                GetFileAttributesW((data + L"\\local-test.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
            roomBackend = localTest ? ng4coop::CreateLocalRoomBackend() : ng4coop::CreateSteamRoomBackend();
            overlay->SetRoomBackend(roomBackend.get());
            overlay->SetModEnvironment(modEnv.hasPlayableAyane, modEnv.hasSeoriUnlocker);
            overlay->SetShowNetMetrics(cfg.show_net_metrics);
            ng4coop::LogInfo("unified.overlay_ready local_test=" + std::string(localTest ? "1" : "0"));
        } else {
            ng4coop::LogError("unified.overlay_create_failed error=" + std::to_string(GetLastError()));
            overlay.reset();
        }
    }

    uint64_t lastSendUs = 0;
    uint64_t lastEnemySendUs = 0;
    ULONGLONG lastStageSyncTick = 0;
    ULONGLONG lastRadarTick = 0;
    ULONGLONG lastStatusTick = 0;
    ULONGLONG lastUiRefreshTick = 0;
    ULONGLONG lastHwndProbeTick = 0;
    HWND cachedGameHwnd = nullptr;
    ULONGLONG toastHoldUntil = 0;
    int prevP2PPeers = 0;
    bool prevUdpAlive = false;
    std::vector<ng4coop::PlayerStatePacket> p2pStates;
    const bool highResTimer = (EnsureRealWinmm() && g_beginPeriod && g_beginPeriod(1) == TIMERR_NOERROR);
    MSG msg{};
    bool running = true;
    while (!g_stop.load() && running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        if (modEnv.hasPlayableAyane) {
            observer.Poll();
            const auto obsList = observer.TakeObservations();
            for (const auto& obs : obsList) {
                if (obs.kind == ng4coop::C2ObservationKind::TitleProbe) {
                    ng4coop::p2_runtime::NotifyTitleScreenObserved();
                }
            }
            ng4coop::p2_runtime::SetLocalSeoriActive(observer.IsSeoriActive());
        } else {
            ng4coop::p2_runtime::SetLocalSeoriActive(false);
        }

        const ULONGLONG loopTick = GetTickCount64();
        if (!cachedGameHwnd || !IsWindow(cachedGameHwnd) || !IsWindowVisible(cachedGameHwnd)) {
            if (!cachedGameHwnd || loopTick - lastHwndProbeTick >= 2000) {
                cachedGameHwnd = FindGameWindow();
                lastHwndProbeTick = loopTick;
            }
        }
        HWND game = cachedGameHwnd;
        ng4coop::p2_runtime::PollHotkeys(game);

        auto liveCfg = ng4coop::p2_runtime::GetConfig();
        // Drive live physical Title-Menu gate, Save Guard, Guest Auto-Entry, Net HUD toggle & lobby char from CoopOverlay!
        if (overlay) {
            bool newNetMetrics = liveCfg.show_net_metrics;
            if (overlay->ConsumeShowNetMetricsChanged(newNetMetrics)) {
                liveCfg.show_net_metrics = newNetMetrics;
                ng4coop::p2_runtime::ApplyConfig(liveCfg);
                ng4coop::SaveUnifiedConfig(cfgPath, liveCfg);
                ng4coop::LogInfo(std::string("ui.show_net_metrics=") + (newNetMetrics ? "1" : "0"));
            }
            std::wstring lockReason;
            const bool locked = liveCfg.enable_ui_menu_lock && overlay->IsNativeCampaignMenuLocked(&lockReason);
            ng4coop::p2_runtime::SetNativeMenuLock(locked, lockReason);
            ng4coop::p2_runtime::SetSaveGuardState(overlay->IsInRoomAsGuest(), overlay->SoloSaveGuardTest());
            ng4coop::p2_runtime::SetDeathReviveTestMode(overlay->SoloDeathReviveTest());
            ng4coop::p2_runtime::SetGuestAutoEntryMode(
                overlay->ShouldRunGuestAutoEntry(),
                overlay->IsGuestSimMode() && overlay->IsGuestSimLaunchAuthorized(),
                0);
            if (overlay->ConsumeGuestStartFlowRequest()) {
                ng4coop::p2_runtime::RequestGuestStartNativeFlow();
            }
            if (overlay->ConsumeGuestReopenEquipRequest()) {
                ng4coop::p2_runtime::RequestGuestReopenEquipMenu();
            }
            if (overlay->ConsumeHostRallyRequest()) {
                ng4coop::p2_runtime::RequestHostRallyPeers();
            }
            if (ng4coop::p2_runtime::ConsumeGuestShowOverlayRequest()) {
                overlay->Show();
            }
            const std::string ch = overlay->GetLocalSelectedCharacter();
            int chId = -1;
            if (ch == "yakumo") chId = 0;
            else if (ch == "ryu") chId = 1;
            else if (ch == "ayane") chId = 2;
            else if (ch == "seori") chId = 3;
            ng4coop::p2_runtime::SetPreferredLobbyCharacter(chId);
        } else {
            ng4coop::p2_runtime::SetNativeMenuLock(false, L"");
            ng4coop::p2_runtime::SetSaveGuardState(false, false);
            ng4coop::p2_runtime::SetDeathReviveTestMode(false);
            ng4coop::p2_runtime::SetGuestAutoEntryMode(false, false, 0);
        }
        std::wstring toastMsg;
        while (ng4coop::p2_runtime::TakeToastMessage(toastMsg)) {
            if (liveCfg.show_hud_toast && !EnvIsSet(L"NG4COOP_DISABLE_UI")) {
                toast.ShowMessage(game, toastMsg, 3200);
                toastHoldUntil = GetTickCount64() + 3000;
            }
        }
        toast.Tick(game);

        if (liveCfg.enable_p2p_sync && roomBackend && liveCfg.p2p_bind_to_steam_lobby) {
            p2p.UpdateDesiredSession(true, roomBackend->InActiveRoom(),
                                     roomBackend->IsHost(), roomBackend->HostSteamId(),
                                     liveCfg.p2p_virtual_port);
        } else {
            p2p.UpdateDesiredSession(false, false, false, 0, liveCfg.p2p_virtual_port);
        }
        p2p.Tick();

        localUdp.Configure(liveCfg.enable_local_udp, liveCfg.local_bind_port,
                           liveCfg.local_peer_host, liveCfg.local_peer_port);
        localUdp.Tick();

        // Pump P1 -> active transport(s) and remote peers (up to 3) -> P2..P4.
        const auto p2pStatsNow = p2p.GetStats();
        ng4coop::p2_runtime::SetNetworkRole(p2pStatsNow.connected, p2pStatsNow.isHost, p2pStatsNow.connectedPeers);
        ng4coop::p2_runtime::SetLocalUdpActive(liveCfg.enable_local_udp);

        const ULONGLONG now = GetTickCount64();
        const uint64_t nowUs = NowMicros();
        const uint64_t sendIntervalUs = liveCfg.p2p_send_hz > 0
            ? (1000000ull / static_cast<uint64_t>(liveCfg.p2p_send_hz)) : 16666ull;
        if (nowUs - lastSendUs >= sendIntervalUs) {
            ng4coop::PlayerStatePacket localPkt{};
            if (ng4coop::p2_runtime::TryTakeLocalPlayerState(localPkt)) {
                p2p.SendPlayerState(localPkt);
                if (liveCfg.enable_local_udp) localUdp.SendPlayerState(localPkt);
                lastSendUs = nowUs;
            }
        }
        ng4coop::PlayerStatePacket udpRemotePkt{};
        if (liveCfg.enable_local_udp && localUdp.TryGetLatestRemoteState(udpRemotePkt)) {
            ng4coop::p2_runtime::PushRemotePlayerState(udpRemotePkt);
        } else if (p2p.GetLatestRemoteStates(p2pStates) > 0) {
            ng4coop::p2_runtime::SetRemotePlayerStates(p2pStates);
        } else {
            ng4coop::p2_runtime::ClearRemotePlayerState();
        }

        // Pump EnemyBatch (Host -> all Guests at >=30Hz QPC, or immediately on death/urgent flag) & immediate EnemyDamage (Guest -> Host).
        const uint64_t cfgEnemyIntervalUs = liveCfg.enemy_send_hz > 0
            ? (1000000ull / static_cast<uint64_t>(liveCfg.enemy_send_hz)) : 33333ull;
        const uint64_t enemyIntervalUs = (p2pStatsNow.connected && cfgEnemyIntervalUs > 33333ull)
            ? 33333ull : cfgEnemyIntervalUs;
        const bool urgentBatch = ng4coop::p2_runtime::ConsumeUrgentEnemyBatchFlag();
        if (urgentBatch || (nowUs - lastEnemySendUs >= enemyIntervalUs)) {
            ng4coop::EnemyBatchPacket batch{};
            if (ng4coop::p2_runtime::BuildLocalEnemyBatch(batch)) {
                if (p2pStatsNow.connected && p2pStatsNow.isHost) p2p.SendEnemyBatch(batch);
                if (liveCfg.enable_local_udp) localUdp.SendEnemyBatch(batch);
                lastEnemySendUs = nowUs;
            }
        }
        ng4coop::EnemyDamagePacket outDmg{};
        while (ng4coop::p2_runtime::TryPopLocalEnemyDamage(outDmg)) {
            // In Steam P2P, Guests forward local damage hits to Host; LocalUDP also logs them.
            if (p2pStatsNow.connected && !p2pStatsNow.isHost) p2p.SendEnemyDamage(outDmg);
            if (liveCfg.enable_local_udp) localUdp.SendEnemyDamage(outDmg);
        }

        ng4coop::EnemyBatchPacket remoteBatch{};
        if (liveCfg.enable_local_udp && localUdp.TryGetLatestRemoteEnemyBatch(remoteBatch)) {
            ng4coop::p2_runtime::PushRemoteEnemyBatch(remoteBatch);
        } else if (p2p.TryGetLatestRemoteEnemyBatch(remoteBatch)) {
            ng4coop::p2_runtime::PushRemoteEnemyBatch(remoteBatch);
        } else {
            ng4coop::p2_runtime::ClearRemoteEnemyBatch();
        }
        ng4coop::EnemyDamagePacket inDmg{};
        while (localUdp.TryPopRemoteEnemyDamage(inDmg)) {
            ng4coop::p2_runtime::PushRemoteEnemyDamage(inDmg);
        }
        while (p2p.TryPopRemoteEnemyDamage(inDmg)) {
            ng4coop::p2_runtime::PushRemoteEnemyDamage(inDmg);
        }

        // Pump immediate Blackboard WorldSignalPacket (Host <-> Guest, reliable).
        ng4coop::WorldSignalPacket outSig{};
        while (ng4coop::p2_runtime::TryPopLocalWorldSignal(outSig)) {
            if (p2pStatsNow.connected) p2p.SendWorldSignal(outSig);
            if (liveCfg.enable_local_udp) localUdp.SendWorldSignal(outSig);
        }
        ng4coop::WorldSignalPacket inSig{};
        while (localUdp.TryPopRemoteWorldSignal(inSig)) {
            ng4coop::p2_runtime::PushRemoteWorldSignal(inSig);
        }
        while (p2p.TryPopRemoteWorldSignal(inSig)) {
            ng4coop::p2_runtime::PushRemoteWorldSignal(inSig);
        }

        // Pump Host -> Guest StageSyncPacket (WorldGate/Encounter/Cutscene/Rally/Progress/ChapterEnd at 10 Hz or urgent).
        const bool urgentStage = ng4coop::p2_runtime::ConsumeUrgentStageSyncFlag();
        if (urgentStage || (now - lastStageSyncTick >= 100)) {
            lastStageSyncTick = now;
            if (p2pStatsNow.connected && p2pStatsNow.isHost) {
                ng4coop::StageSyncPacket ss{};
                if (ng4coop::p2_runtime::BuildLocalStageSync(ss)) {
                    p2p.SendStageSync(ss);
                }
            }
            if (liveCfg.enable_local_udp) {
                ng4coop::StageSyncPacket ss{};
                if (ng4coop::p2_runtime::BuildLocalStageSync(ss)) {
                    localUdp.SendStageSync(ss);
                }
            }
            ng4coop::StageSyncPacket rxStage{};
            if (liveCfg.enable_local_udp && localUdp.TryGetLatestStageSync(rxStage)) {
                ng4coop::p2_runtime::ApplyRemoteStageSync(rxStage);
            } else if (p2p.TryGetLatestStageSync(rxStage)) {
                ng4coop::p2_runtime::ApplyRemoteStageSync(rxStage);
            }
        }

        // Live F4 Enemy Radar refresh (~2.5 Hz when enabled and no priority toast active).
        if (liveCfg.enemy_radar_hud && liveCfg.show_hud_toast && !EnvIsSet(L"NG4COOP_DISABLE_UI") &&
            now >= toastHoldUntil && (now - lastRadarTick >= 400)) {
            lastRadarTick = now;
            toast.ShowMessage(game, ng4coop::p2_runtime::FormatEnemyRadarLine(), 1200);
        }

        // Update overlay footer status strip & Net Metrics mini-HUD ~4 times/sec.
        if (now - lastUiRefreshTick >= 250) {
            lastUiRefreshTick = now;
            const auto ps = ng4coop::p2_runtime::GetStatus();
            if (modEnv.hasPlayableAyane) {
                voiceSwitcher.SetEnabled(liveCfg.separate_yakumo_voice);
                voiceSwitcher.Tick(ps.localCharacterId, observer.IsSeoriActive(), ps.p1Impl, ps.inPlayableLevel);
            }
            const auto ns = p2p.GetStats();
            const auto us = localUdp.GetStats();
            if (!uiDisabled) {
                const bool useUdp = us.active;
                const bool netConn = useUdp ? us.peerAlive : ns.connected;
                const uint32_t netRtt = useUdp ? us.lastRttMs : ns.lastRttMs;
                const float netLoss = useUdp ? us.packetLossPct : ns.packetLossPct;
                const int netPeers = useUdp ? (us.peerAlive ? 1 : 0) : ns.connectedPeers;
                netHud.Update(game, liveCfg.show_net_metrics, netConn, useUdp, netRtt, netLoss, netPeers);
            }
            if (ns.connectedPeers != prevP2PPeers) {
                const int prev = prevP2PPeers;
                prevP2PPeers = ns.connectedPeers;
                if (liveCfg.show_hud_toast && !EnvIsSet(L"NG4COOP_DISABLE_UI")) {
                    wchar_t tbuf[192]{};
                    if (ns.connectedPeers > prev) {
                        std::swprintf(tbuf, 192,
                                      L"NG4 Co-op · Steam P2P 已连接(%d位队友)！自动同步角色与战斗血量",
                                      ns.connectedPeers);
                        toast.ShowMessage(game, tbuf, 3800);
                    } else if (ns.connectedPeers == 0) {
                        toast.ShowMessage(game, L"NG4 Co-op · Steam P2P 队友已断开", 3500);
                    } else {
                        std::swprintf(tbuf, 192, L"NG4 Co-op · Steam P2P 当前在线队友：%d人",
                                      ns.connectedPeers);
                        toast.ShowMessage(game, tbuf, 3200);
                    }
                    toastHoldUntil = now + 3500;
                }
            }
            if (us.peerAlive != prevUdpAlive) {
                prevUdpAlive = us.peerAlive;
                if (liveCfg.show_hud_toast && !EnvIsSet(L"NG4COOP_DISABLE_UI")) {
                    toast.ShowMessage(game, us.peerAlive
                        ? L"NG4 Co-op · 本地 UDP 队友已连通！将自动生成并同步 P2"
                        : L"NG4 Co-op · 本地 UDP 队友已断开", 3500);
                    toastHoldUntil = now + 3500;
                }
            }
            if (overlay) {
                wchar_t statusBuf[256]{};
                wchar_t netBuf[48]{};
                if (us.active) {
                    std::swprintf(netBuf, 48, L"%ls", us.peerAlive ? L"UDP已连" : L"UDP等待");
                } else if (ns.connected) {
                    std::swprintf(netBuf, 48, L"P2P:%d人", ns.connectedPeers + 1);
                } else if (ns.listening) {
                    std::swprintf(netBuf, 48, L"P2P监听");
                } else {
                    std::swprintf(netBuf, 48, L"待机");
                }
                const unsigned rtt = us.active ? us.lastRttMs : ns.lastRttMs;
                const float loss = us.active ? us.packetLossPct : ns.packetLossPct;
                std::swprintf(statusBuf, 256,
                              L"v0.9.9 | %ls | 存档:%ls(%llu) | 角色:%u/服:%u | 换装:%llu | %ls(%ums/%.1f%%)",
                              ps.inPlayableLevel ? L"关卡中" : L"主菜单",
                              ps.saveGuardActive ? L"保护" : L"正常",
                              static_cast<unsigned long long>(ps.saveWritesBlocked),
                              ps.localCharacterId,
                              ps.localCostumeId,
                              static_cast<unsigned long long>(ps.liveOutfitSwaps),
                              netBuf, rtt, loss);
                overlay->SetRuntimeStatusLine(statusBuf);
                overlay->SetSaveGuardTelemetry(ps.saveGuardInstalled, ps.saveGuardActive, ps.saveWritesBlocked);
                overlay->SetGuestFlowTelemetry(ps.guestAutoEntryStage, ps.guestLoadoutDone, ps.onTitleScreen);
            }
        }

        // Periodic concise status heartbeat (every 10 seconds).
        if (now - lastStatusTick >= 10000) {
            lastStatusTick = now;
            const auto ps = ng4coop::p2_runtime::GetStatus();
            const auto ns = p2p.GetStats();
            const auto us = localUdp.GetStats();
            ng4coop::LogInfo("unified.status hooks=" + std::string(ps.hooksInstalled ? "1" : "0") +
                             " peers_spawned=" + std::to_string(ps.remoteSpawnedCount) +
                             " drive=" + std::to_string(ps.driveMode) +
                             " iso=" + std::to_string(ps.isolateMode) +
                             " hud_skip=" + std::to_string(ps.hudSkippedP2) +
                             " cam_guard=" + std::to_string(ps.camGuardedP2) +
                             " lockui_skip=" + std::to_string(ps.lockOnUiSkippedP2) +
                             " ui_lock=" + std::string(ps.uiMenuLocked ? "1" : "0") +
                             " ui_blocks=" + std::to_string(ps.uiMenuBlocks) +
                             " save_guard=" + std::string(ps.saveGuardInstalled ? "1" : "0") +
                             " save_blocked=" + std::to_string(ps.saveWritesBlocked) +
                             " outfit_swaps=" + std::to_string(ps.liveOutfitSwaps) +
                             " char=" + std::to_string(ps.localCharacterId) +
                             " costume=" + std::to_string(ps.localCostumeId) +
                             " voice=" + std::string(modEnv.hasPlayableAyane ? voiceSwitcher.ActiveProfileName() : "vanilla") +
                             " mirror=" + (ps.mirrorTestOn ? "1" : "0") +
                             " inj=" + std::to_string(ps.inputInjectedP2) +
                             " snaps=" + std::to_string(ps.driftSnaps) +
                             " wkm=" + std::to_string(ps.wkmSwaps) +
                             " p2p_peers=" + std::to_string(ns.connectedPeers) +
                             " udp=" + (us.active ? (us.peerAlive ? "alive" : "wait") : "off") +
                             " udp_tx=" + std::to_string(us.txPackets) +
                             " udp_rx=" + std::to_string(us.rxPackets) +
                             " em_sync=" + std::to_string(ps.enemySyncMode) +
                             " em_alive=" + std::to_string(ps.aliveEnemies) + "/" + std::to_string(ps.activeEnemies) +
                             " em_hits=" + std::to_string(ps.enemyHitEvents) +
                             " em_dmg=" + std::to_string(ps.enemyTotalDamage) +
                             " em_rmt_dmg=" + std::to_string(ps.remoteDamageApplied) +
                             " em_applied=" + std::to_string(ps.enemySyncApplied) +
                             " enc=" + std::to_string(ps.encounterSeq) + (ps.hostInBattle ? "(B)" : "(C)") +
                             " rally=" + std::to_string(ps.rallyCount) +
                             " wsig_tx=" + std::to_string(ps.worldSignalsSent) +
                             " wsig_rx=" + std::to_string(ps.worldSignalsApplied) +
                             " prog=" + std::to_string(ps.progressMissionId) + ":" +
                                        std::to_string(ps.progressStepIdx) + "/" +
                                        std::to_string(ps.progressCounterId) +
                             " tx=" + std::to_string(ns.txPackets) +
                             " rx=" + std::to_string(ns.rxPackets) +
                             " rtt=" + std::to_string(us.active ? us.lastRttMs : ns.lastRttMs));
        }

        const DWORD waitMs = (liveCfg.enable_local_udp || prevP2PPeers > 0) ? 2 : 16;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
    }

    if (highResTimer && g_endPeriod) {
        g_endPeriod(1);
    }
    localUdp.Stop();
    p2p.Disconnect();
    ng4coop::p2_runtime::Stop();
    netHud.Destroy();
    toast.Destroy();
    if (overlay) {
        overlay->Destroy();
        overlay.reset();
    }
    ng4coop::LogInfo("unified.unloading");
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) MMRESULT WINAPI timeBeginPeriod(UINT period) {
    if (!EnsureRealWinmm() || !g_beginPeriod) return 97;
    return g_beginPeriod(period);
}
extern "C" __declspec(dllexport) MMRESULT WINAPI timeEndPeriod(UINT period) {
    if (!EnsureRealWinmm() || !g_endPeriod) return 97;
    return g_endPeriod(period);
}
extern "C" __declspec(dllexport) MMRESULT WINAPI timeGetDevCaps(LPTIMECAPS caps, UINT size) {
    if (!EnsureRealWinmm() || !g_getDevCaps) return 97;
    return g_getDevCaps(caps, size);
}
extern "C" __declspec(dllexport) BOOL WINAPI PlaySoundW(LPCWSTR sound, HMODULE module, DWORD flags) {
    if (!EnsureRealWinmm() || !g_playSoundW) return FALSE;
    return g_playSoundW(sound, module, flags);
}

#define NG4_PROXY_MMRESULT(name, params, args) \
    extern "C" __declspec(dllexport) MMRESULT WINAPI name params { \
        using Fn = MMRESULT(WINAPI*) params; \
        static Fn fn = nullptr; \
        if (!fn) { fn = reinterpret_cast<Fn>(GetRealWinmmProc(#name)); if (!fn) return MMSYSERR_NODRIVER; } \
        return fn args; \
    }

extern "C" __declspec(dllexport) DWORD WINAPI timeGetTime(void) {
    using Fn = DWORD(WINAPI*)();
    static Fn fn = nullptr;
    if (!fn) fn = reinterpret_cast<Fn>(GetRealWinmmProc("timeGetTime"));
    return fn ? fn() : 0;
}
NG4_PROXY_MMRESULT(timeSetEvent, (UINT uDelay, UINT uResolution, LPTIMECALLBACK fptc, DWORD_PTR dwUser, UINT fuEvent), (uDelay, uResolution, fptc, dwUser, fuEvent))
NG4_PROXY_MMRESULT(timeKillEvent, (UINT uTimerID), (uTimerID))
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
