#pragma once

#include <cstdint>
#include <string>

namespace ng4coop {

// Hot-reloadable runtime switches stored in <game>\Ng4Coop\ng4coop-unified.ini.
// Designed so every hypothesis can be A/B tested live with F7-F11 without
// rebuilding or creating X12/X13 probe directories.
struct UnifiedConfig {
    // Master toggle for installing P2 native hooks (0x62D460, 0x6AFD70, 0x60B6C0).
    bool enable_p2_hooks = true;
    // Automatically spawn P2 once entering a level (false = press F8 manually).
    bool auto_spawn_p2 = false;
    // Automatically spawn P2 once a remote peer (Steam P2P or Local UDP) sends state.
    bool auto_spawn_on_peer = true;
    // 0 = off (mirror P1 input), 1 = clear [0x48] flags only,
    // 2 = clear [0x48] + vec1 (X11 style), 3 = clear [0x48] + vec1 + vec2 (X9 style).
    int p2_isolate_mode = 2;
    // Root-cause fix for X11 item menu disappearing after ~1s:
    // skip 0x60B6C0 (per-player item HUD update) when called for P2..P4 so they
    // cannot call 0xE2E280(HudManager, 0) to close P1's open item menu.
    bool block_p2_hud = true;
    // Root-cause fix for lock-on camera twitching: save & restore P1's global
    // CameraController (0x6284F0) lock-on/camera fields around P2..P4's update.
    bool block_p2_camera = true;
    // Root-cause fix for periodic lock-on UI reticle & SFX twitching:
    // skip 0x60C650 & 0xE32C70 (HudManager event) during P2..P4 updates.
    bool block_p2_lockon_ui = true;
    // Physically lock native Title Menu campaign/challenge launch (0xEBB830)
    // when in a co-op room as Guest or before all members are Ready.
    bool enable_ui_menu_lock = true;
    // Block Guest save writes (GameData.dat / SlotData_*.dat) at SaveDataManager
    // (0x102E040) so co-op items/progress never overwrite Guest's single-player save.
    bool enable_save_guard = true;
    // Automatically pause Host on level entry via WorldGate until connected peers enter.
    bool auto_world_gate = true;
    // Dynamically keep Yakumo's original voice bank (pl0000_vo) when playing Yakumo
    // while Ayane & Seori keep Playable Ayane's voice bank.
    bool separate_yakumo_voice = true;
    // Optional solo test overrides (-1 = follow remote peer's character/costume,
    // 0=Yakumo, 1=Ryu, 2=Ayane, 3=Seori; costume 0..7).
    int force_p2_character = -1;
    int force_p2_costume = -1;
    // Single-player Mirror Test (press F9): drive P2 using a delayed ring buffer
    // of P1's PlayerStatePacket offset by mirror_offset_x meters.
    bool mirror_test = false;
    int mirror_delay_frames = 12;   // ~200 ms at 60 fps
    float mirror_offset_x = 2.0f;   // meters beside P1
    // 0 = transform_only (hard teleport every frame),
    // 1 = input_replay (inject virtual gamepad flags+stick + drift snap).
    int drive_mode = 1;
    // Distance threshold (meters) before snapping P2 position in input_replay mode.
    float drift_snap_distance = 1.5f;
    // Show non-intrusive click-through top-left HUD toast on F6-F11 hotkeys.
    bool show_hud_toast = true;
    // SteamNetworkingSockets P2P transport inside WINMM.dll.
    bool enable_p2p_sync = true;
    bool p2p_bind_to_steam_lobby = true;
    int p2p_virtual_port = 42424;
    int p2p_send_hz = 60;
    // Local UDP loopback / LAN direct transport (toggle live with F5).
    // Speaks the exact same 128B PlayerStatePacket protocol as Steam P2P.
    bool enable_local_udp = false;
    int local_bind_port = 42425;
    std::string local_peer_host = "127.0.0.1";
    int local_peer_port = 42426;
    // Part 2: Enemy registry, live damage hook, F4 radar HUD & network sync.
    bool enable_enemy_hooks = true;
    // Live top-left enemy radar banner (toggle with F4).
    bool enemy_radar_hud = false;
    // 0 = observe_only (read-only radar/telemetry + broadcast),
    // 1 = hp_sync (client syncs matched enemy HP/death from host),
    // 2 = hp_and_pos_sync (client also gently Lerps matched enemy position to host).
    int enemy_sync_mode = 0;
    int enemy_send_hz = 30;
    // Insert overlay (Steam Lobby + FlowDirector).
    bool enable_ui_overlay = true;
    // Top-right NG4-styled live Ping & Packet-Loss mini-HUD (toggleable in INS settings).
    bool show_net_metrics = true;
};

// Parse INI key=value lines into cfg (unknown keys ignored, comments ';' or '#').
void ParseUnifiedConfigText(const std::string& text, UnifiedConfig& cfg);
// Format cfg as documented human-readable INI text.
std::string FormatUnifiedConfigText(const UnifiedConfig& cfg);
// Load from path; if file does not exist, write defaults and return true.
bool LoadOrCreateUnifiedConfig(const std::wstring& path, UnifiedConfig& cfg, bool* created = nullptr);
bool SaveUnifiedConfig(const std::wstring& path, const UnifiedConfig& cfg);

const char* IsolateModeName(int mode);
const char* DriveModeName(int mode);
const char* EnemySyncModeName(int mode);

} // namespace ng4coop
