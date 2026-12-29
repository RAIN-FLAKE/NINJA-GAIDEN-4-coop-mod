#include "ng4coop/unified_config.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace ng4coop {
namespace {

std::string Trim(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool ParseBool(const std::string& v, bool fallback) {
    const std::string l = ToLower(v);
    if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
    if (l == "0" || l == "false" || l == "no" || l == "off") return false;
    return fallback;
}

int ParseInt(const std::string& v, int lo, int hi, int fallback) {
    char* end = nullptr;
    const long x = std::strtol(v.c_str(), &end, 10);
    if (!end || end == v.c_str()) return fallback;
    if (x < lo) return lo;
    if (x > hi) return hi;
    return static_cast<int>(x);
}

float ParseFloat(const std::string& v, float lo, float hi, float fallback) {
    char* end = nullptr;
    const float x = std::strtof(v.c_str(), &end);
    if (!end || end == v.c_str()) return fallback;
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

} // namespace

const char* IsolateModeName(int mode) {
    switch (mode) {
    case 0: return "off";
    case 1: return "flags_only";
    case 2: return "flags_plus_vec1";
    case 3: return "flags_plus_vec1_vec2";
    default: return "unknown";
    }
}

const char* DriveModeName(int mode) {
    return mode == 1 ? "input_replay" : "transform_only";
}

const char* EnemySyncModeName(int mode) {
    switch (mode) {
    case 0: return "observe_only";
    case 1: return "hp_sync";
    case 2: return "hp_and_pos_sync";
    default: return "unknown";
    }
}

void ParseUnifiedConfigText(const std::string& text, UnifiedConfig& cfg) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        // Strip UTF-8 BOM if present on the first line.
        if (line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = ToLower(Trim(line.substr(0, eq)));
        std::string val = line.substr(eq + 1);
        const size_t comment = val.find_first_of(";#");
        if (comment != std::string::npos) val.erase(comment);
        val = Trim(val);

        if (key == "enable_p2_hooks") cfg.enable_p2_hooks = ParseBool(val, cfg.enable_p2_hooks);
        else if (key == "auto_spawn_p2") cfg.auto_spawn_p2 = ParseBool(val, cfg.auto_spawn_p2);
        else if (key == "auto_spawn_on_peer") cfg.auto_spawn_on_peer = ParseBool(val, cfg.auto_spawn_on_peer);
        else if (key == "p2_isolate_mode") cfg.p2_isolate_mode = ParseInt(val, 0, 3, cfg.p2_isolate_mode);
        else if (key == "block_p2_hud") cfg.block_p2_hud = ParseBool(val, cfg.block_p2_hud);
        else if (key == "block_p2_camera") cfg.block_p2_camera = ParseBool(val, cfg.block_p2_camera);
        else if (key == "block_p2_lockon_ui") cfg.block_p2_lockon_ui = ParseBool(val, cfg.block_p2_lockon_ui);
        else if (key == "enable_ui_menu_lock") cfg.enable_ui_menu_lock = ParseBool(val, cfg.enable_ui_menu_lock);
        else if (key == "enable_save_guard") cfg.enable_save_guard = ParseBool(val, cfg.enable_save_guard);
        else if (key == "auto_world_gate") cfg.auto_world_gate = ParseBool(val, cfg.auto_world_gate);
        else if (key == "separate_yakumo_voice") cfg.separate_yakumo_voice = ParseBool(val, cfg.separate_yakumo_voice);
        else if (key == "force_p2_character") cfg.force_p2_character = ParseInt(val, -1, 3, cfg.force_p2_character);
        else if (key == "force_p2_costume") cfg.force_p2_costume = ParseInt(val, -1, 15, cfg.force_p2_costume);
        else if (key == "mirror_test") cfg.mirror_test = ParseBool(val, cfg.mirror_test);
        else if (key == "mirror_delay_frames") cfg.mirror_delay_frames = ParseInt(val, 0, 120, cfg.mirror_delay_frames);
        else if (key == "mirror_offset_x") cfg.mirror_offset_x = ParseFloat(val, -20.0f, 20.0f, cfg.mirror_offset_x);
        else if (key == "drive_mode") cfg.drive_mode = ParseInt(val, 0, 1, cfg.drive_mode);
        else if (key == "drift_snap_distance") cfg.drift_snap_distance = ParseFloat(val, 0.2f, 20.0f, cfg.drift_snap_distance);
        else if (key == "show_hud_toast") cfg.show_hud_toast = ParseBool(val, cfg.show_hud_toast);
        else if (key == "enable_p2p_sync") cfg.enable_p2p_sync = ParseBool(val, cfg.enable_p2p_sync);
        else if (key == "p2p_bind_to_steam_lobby") cfg.p2p_bind_to_steam_lobby = ParseBool(val, cfg.p2p_bind_to_steam_lobby);
        else if (key == "p2p_virtual_port") cfg.p2p_virtual_port = ParseInt(val, 1, 65535, cfg.p2p_virtual_port);
        else if (key == "p2p_send_hz") cfg.p2p_send_hz = ParseInt(val, 5, 120, cfg.p2p_send_hz);
        else if (key == "enable_local_udp") cfg.enable_local_udp = ParseBool(val, cfg.enable_local_udp);
        else if (key == "local_bind_port") cfg.local_bind_port = ParseInt(val, 1024, 65535, cfg.local_bind_port);
        else if (key == "local_peer_host" && !val.empty()) cfg.local_peer_host = val;
        else if (key == "local_peer_port") cfg.local_peer_port = ParseInt(val, 1024, 65535, cfg.local_peer_port);
        else if (key == "enable_enemy_hooks") cfg.enable_enemy_hooks = ParseBool(val, cfg.enable_enemy_hooks);
        else if (key == "enemy_radar_hud") cfg.enemy_radar_hud = ParseBool(val, cfg.enemy_radar_hud);
        else if (key == "enemy_sync_mode") cfg.enemy_sync_mode = ParseInt(val, 0, 2, cfg.enemy_sync_mode);
        else if (key == "enemy_send_hz") cfg.enemy_send_hz = ParseInt(val, 5, 60, cfg.enemy_send_hz);
        else if (key == "enable_ui_overlay") cfg.enable_ui_overlay = ParseBool(val, cfg.enable_ui_overlay);
        else if (key == "show_net_metrics") cfg.show_net_metrics = ParseBool(val, cfg.show_net_metrics);
    }
}

std::string FormatUnifiedConfigText(const UnifiedConfig& cfg) {
    char offsetBuf[32]{};
    char driftBuf[32]{};
    std::snprintf(offsetBuf, sizeof(offsetBuf), "%.2f", cfg.mirror_offset_x);
    std::snprintf(driftBuf, sizeof(driftBuf), "%.2f", cfg.drift_snap_distance);
    std::ostringstream out;
    out << "; NG4 Co-op Unified Runtime Configuration\n"
        << "; Live hotkeys (when game window is focused):\n"
        << ";   Insert = Toggle Steam Lobby panel\n"
        << ";   F2     = Toggle WorldGate Pause (sync gate test)\n"
        << ";   F3     = Cycle enemy_sync_mode (0=observe, 1=hp_sync, 2=hp+pos)\n"
        << ";   F4     = Toggle Enemy Radar HUD (live active enemy HP & damage)\n"
        << ";   F5     = Toggle Local UDP Loopback/LAN transport\n"
        << ";   F6     = Toggle drive_mode (1=input_replay, 0=transform_only)\n"
        << ";   F7     = Cycle p2_isolate_mode (0=off, 1=flags, 2=flags+vec1, 3=full)\n"
        << ";   F8     = Spawn P2 clone in level\n"
        << ";   F9     = Toggle Mirror Test (P2 follows P1 with delay & offset)\n"
        << ";   F10    = Toggle block_p2_hud (item menu fix A/B toggle)\n"
        << ";   F11    = Reload this INI file\n\n"
        << "[p2]\n"
        << "enable_p2_hooks=" << (cfg.enable_p2_hooks ? 1 : 0) << "\n"
        << "auto_spawn_p2=" << (cfg.auto_spawn_p2 ? 1 : 0) << "\n"
        << "auto_spawn_on_peer=" << (cfg.auto_spawn_on_peer ? 1 : 0) << "\n"
        << "p2_isolate_mode=" << cfg.p2_isolate_mode << "\n"
        << "block_p2_hud=" << (cfg.block_p2_hud ? 1 : 0) << "\n"
        << "block_p2_camera=" << (cfg.block_p2_camera ? 1 : 0) << "\n"
        << "block_p2_lockon_ui=" << (cfg.block_p2_lockon_ui ? 1 : 0) << "\n"
        << "enable_ui_menu_lock=" << (cfg.enable_ui_menu_lock ? 1 : 0) << "\n"
        << "enable_save_guard=" << (cfg.enable_save_guard ? 1 : 0) << "\n"
        << "auto_world_gate=" << (cfg.auto_world_gate ? 1 : 0) << "\n"
        << "separate_yakumo_voice=" << (cfg.separate_yakumo_voice ? 1 : 0) << "\n"
        << "force_p2_character=" << cfg.force_p2_character << "\n"
        << "force_p2_costume=" << cfg.force_p2_costume << "\n"
        << "drive_mode=" << cfg.drive_mode << "\n"
        << "drift_snap_distance=" << driftBuf << "\n\n"
        << "[mirror]\n"
        << "mirror_test=" << (cfg.mirror_test ? 1 : 0) << "\n"
        << "mirror_delay_frames=" << cfg.mirror_delay_frames << "\n"
        << "mirror_offset_x=" << offsetBuf << "\n\n"
        << "[p2p]\n"
        << "enable_p2p_sync=" << (cfg.enable_p2p_sync ? 1 : 0) << "\n"
        << "p2p_bind_to_steam_lobby=" << (cfg.p2p_bind_to_steam_lobby ? 1 : 0) << "\n"
        << "p2p_virtual_port=" << cfg.p2p_virtual_port << "\n"
        << "p2p_send_hz=" << cfg.p2p_send_hz << "\n\n"
        << "[local_udp]\n"
        << "enable_local_udp=" << (cfg.enable_local_udp ? 1 : 0) << "\n"
        << "local_bind_port=" << cfg.local_bind_port << "\n"
        << "local_peer_host=" << cfg.local_peer_host << "\n"
        << "local_peer_port=" << cfg.local_peer_port << "\n\n"
        << "[enemy]\n"
        << "enable_enemy_hooks=" << (cfg.enable_enemy_hooks ? 1 : 0) << "\n"
        << "enemy_radar_hud=" << (cfg.enemy_radar_hud ? 1 : 0) << "\n"
        << "enemy_sync_mode=" << cfg.enemy_sync_mode << "\n"
        << "enemy_send_hz=" << cfg.enemy_send_hz << "\n\n"
        << "[ui]\n"
        << "enable_ui_overlay=" << (cfg.enable_ui_overlay ? 1 : 0) << "\n"
        << "show_hud_toast=" << (cfg.show_hud_toast ? 1 : 0) << "\n"
        << "show_net_metrics=" << (cfg.show_net_metrics ? 1 : 0) << "\n";
    return out.str();
}

bool SaveUnifiedConfig(const std::wstring& path, const UnifiedConfig& cfg) {
    const std::string text = FormatUnifiedConfigText(cfg);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(h);
    return ok && written == text.size();
}

bool LoadOrCreateUnifiedConfig(const std::wstring& path, UnifiedConfig& cfg, bool* created) {
    if (created) *created = false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const bool ok = SaveUnifiedConfig(path, cfg);
        if (ok && created) *created = true;
        return ok;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 65536) {
        CloseHandle(h);
        return false;
    }
    std::string text(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const BOOL ok = size.QuadPart == 0 ? TRUE : ReadFile(h, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    text.resize(read);
    ParseUnifiedConfigText(text, cfg);
    // Auto-upgrade legacy 30Hz INI configs to 60Hz for smooth online play.
    const bool upgradedHz = (cfg.p2p_send_hz == 30);
    if (upgradedHz) cfg.p2p_send_hz = 60;
    // Auto-migrate older INI files so newly added 0.8.x keys appear on disk without losing user edits.
    if (upgradedHz ||
        text.find("force_p2_character") == std::string::npos ||
        text.find("force_p2_costume") == std::string::npos ||
        text.find("block_p2_lockon_ui") == std::string::npos ||
        text.find("enable_ui_menu_lock") == std::string::npos ||
        text.find("enable_save_guard") == std::string::npos ||
        text.find("auto_world_gate") == std::string::npos ||
        text.find("show_net_metrics") == std::string::npos ||
        text.find("separate_yakumo_voice") == std::string::npos ||
        text.find("enable_local_udp") == std::string::npos) {
        SaveUnifiedConfig(path, cfg);
    }
    return true;
}

} // namespace ng4coop
