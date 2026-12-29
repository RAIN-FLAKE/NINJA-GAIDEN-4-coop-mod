#pragma once

#include "ng4coop/mod_env.hpp"
#include "ng4coop/p2p_protocol.hpp"
#include "ng4coop/unified_config.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ng4coop {

constexpr std::size_t kMaxRemoteSlots = 3; // P2, P3, P4 (4 players total)

struct P2RuntimeStatus {
    bool hooksInstalled = false;
    bool enemyHooksInstalled = false;
    bool inPlayableLevel = false;
    bool p2Spawned = false;
    int remoteSpawnedCount = 0;
    bool overrideActive = false;
    bool mirrorTestOn = false;
    bool blockP2Hud = true;
    bool blockP2Camera = true;
    bool blockP2LockOnUi = true;
    bool uiMenuLocked = false;
    bool worldGatePaused = false;
    bool saveGuardInstalled = false;
    bool saveGuardActive = false;
    bool enemyRadarOn = false;
    int guestAutoEntryStage = 0; // 0=idle, 1=title_ready, 2=save_ui, 3=chapter_auto_picked, 4=equip_ui_open, 5=loadout_done_ready_to_confirm, 6=launching
    bool guestLoadoutDone = false;
    bool onTitleScreen = false;
    bool playerDowned = false;
    int reviveCountdownSec = 0;
    bool inCutscene = false;
    bool soloDeathReviveTest = false;
    std::uint64_t deathRevivesCount = 0;
    std::uint64_t cutsceneSkipsBlocked = 0;
    int isolateMode = 2;
    int driveMode = 1;
    int enemySyncMode = 0;
    std::uint32_t localCharacterId = 0;
    std::uint32_t localCostumeId = 0;
    std::uint8_t localWeaponSkinMask = 0;
    std::uint64_t pmCalls = 0;
    std::uint64_t hudSkippedP2 = 0;
    std::uint64_t camGuardedP2 = 0;
    std::uint64_t lockOnUiSkippedP2 = 0;
    std::uint64_t uiMenuBlocks = 0;
    std::uint64_t saveWritesBlocked = 0;
    std::uint64_t liveOutfitSwaps = 0;
    std::uint64_t inputHitsP2 = 0;
    std::uint64_t inputInjectedP2 = 0;
    std::uint64_t driftSnaps = 0;
    std::uint64_t wkmSwaps = 0;
    std::uint64_t mirrorApplied = 0;
    std::uint64_t remoteApplied = 0;
    std::uint64_t p1Impl = 0;
    std::uint64_t p2Impl = 0;
    // Part 2: Live enemy registry & combat telemetry
    std::uint32_t activeEnemies = 0;
    std::uint32_t aliveEnemies = 0;
    std::uint64_t enemyUpdates = 0;
    std::uint64_t enemyHitEvents = 0;
    std::uint64_t enemyTotalDamage = 0;
    std::uint64_t enemySyncApplied = 0;
    std::uint64_t remoteDamageApplied = 0;
    std::uint32_t lastHitTypeId = 0;
    std::int32_t lastHitActualDmg = 0;
    std::int32_t lastHitHpAfter = 0;
    // Phase D: Encounter wave, Rally & Arena cleanup telemetry
    bool hostInBattle = false;
    std::uint32_t encounterSeq = 0;
    std::uint32_t rallyCount = 0;
    std::uint32_t arenaCleanups = 0;
    // M1 (0.9.9): Blackboard signals & ProgressCounter sync telemetry
    std::uint64_t worldSignalsSent = 0;
    std::uint64_t worldSignalsApplied = 0;
    std::uint32_t progressMissionId = 0;
    std::int32_t progressStepIdx = -1;
    std::int32_t progressCounterId = -1;
    std::uint64_t progressSyncApplied = 0;
};

namespace p2_runtime {

void Start(const UnifiedConfig& initialConfig, const std::wstring& configPath);
void Stop();

void ApplyConfig(const UnifiedConfig& cfg);
UnifiedConfig GetConfig();

// Poll F3-F11 hotkeys from the worker thread (only acts when game window is focused).
void PollHotkeys(void* gameHwnd);

// Trigger P2 clone spawn in slot 0 on next PlayerManager::update (equivalent to F8).
void RequestSpawnP2();

// Thread-safe state handoff with P2PTransport / LocalUdpTransport:
bool TryTakeLocalPlayerState(PlayerStatePacket& out);
void SetNetworkRole(bool inRealP2P, bool isHost, int connectedPeers = 0);
void SetLocalUdpActive(bool active);
void SetModEnvironment(const ModEnvironment& env);
void SetSaveGuardState(bool activeForCoopGuest, bool soloTestOverride);
void SetDeathReviveTestMode(bool enabled);
void SetGuestAutoEntryMode(bool active, bool launchAuthorized, int targetChapterIndex = 0);
void RequestGuestStartNativeFlow();
void RequestGuestReopenEquipMenu();
bool ConsumeGuestShowOverlayRequest();
void SetLocalSeoriActive(bool isSeori);
void SetNativeMenuLock(bool locked, const std::wstring& reason);
void SetPreferredLobbyCharacter(int charId);
void NotifyTitleScreenObserved();
void SetRemotePlayerStates(const std::vector<PlayerStatePacket>& states);
void PushRemotePlayerState(const PlayerStatePacket& state);
void ClearRemotePlayerState();
bool BuildLocalStageSync(StageSyncPacket& out);
bool ConsumeUrgentStageSyncFlag();
void ApplyRemoteStageSync(const StageSyncPacket& sync);
void RequestHostRallyPeers();
bool TryPopLocalWorldSignal(WorldSignalPacket& out);
void PushRemoteWorldSignal(const WorldSignalPacket& sig);

// Part 2: Enemy registry snapshot, bidirectional damage events & F4 radar formatting:
bool BuildLocalEnemyBatch(EnemyBatchPacket& out);
bool ConsumeUrgentEnemyBatchFlag();
bool TryPopLocalEnemyDamage(EnemyDamagePacket& out);
void PushRemoteEnemyBatch(const EnemyBatchPacket& batch);
void ClearRemoteEnemyBatch();
void PushRemoteEnemyDamage(const EnemyDamagePacket& dmg);
std::wstring FormatEnemyRadarLine();

// Pop one pending user-visible toast string (from F3-F11 hotkeys / P2..P4 spawn).
bool TakeToastMessage(std::wstring& out);

P2RuntimeStatus GetStatus();

// Verified unique AOB signatures for build 22187166 (all 12 asserted count == 1 in unified_tests).
struct VerifiedAobRule {
    const char* id;
    std::uint32_t expectedRva;
    const char* pattern;
};

inline constexpr VerifiedAobRule kVerifiedAobRules[] = {
    {"player_manager_update", 0x62D460u,
     "40 57 48 83 EC 60 80 79 20 00 48 8B F9 48 89 5C 24 78 C6 41 21 00 0F 84 ?? ?? ?? ?? 83 B9 BC 14 00 00 06 75 ??"},
    {"spawn_builder_12da2b0", 0x12DA2B0u,
     "4C 8B DC 48 83 EC 68 48 8B 05 02 2C 3E 01 48 33"},
    {"spawn_context_f17ea0", 0xF17EA0u,
     "48 83 EC 28 E8 E7 94 35 00 48 85 C0 75 05 48 83"},
    {"spawn_template_12bf3c0", 0x12BF3C0u,
     "48 8B 01 48 85 C0 74 07 48 05 90 00 00 00 C3 E9"},
    {"spawn_transform_position", 0x1273990u,
     "40 53 48 83 EC 20 48 8B DA E8 72 F0"},
    {"spawn_transform_rotation", 0x1273930u,
     "40 53 48 83 EC 20 48 8B DA E8 D2 F0"},
    {"input_flags_update", 0x6AFD70u,
     "48 8B C4 53 55 56 57 41 54 41 56 41 57 48 83 EC 50 C5 F8 29 70 B8"},
    {"player_item_hud_update", 0x60B6C0u,
     "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 20 48 8B F9 48 8B 89 10 0B 00 00 E8 4D"},
    {"pl0000_impl_update", 0x571E50u,
     "48 8B C4 48 89 58 18 48 89 70 20 57 41 54 41 55 41 56 41 57 48 81 EC 80 02 00 00 C5 F8 29 70 C8"},
    {"embase_update", 0x144790u,
     "48 89 5C 24 20 55 56 57 41 55 41 56 48 81 EC 90 00 00 00 C5 F8 29 7C 24 70 4C 8B F1"},
    {"embase_apply_damage", 0x144500u,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 40 41 0F B6 F9"},
    {"embase_dtor", 0x13E3F0u,
     "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 48 8D 05 A7 A7 F9 01 48 89 01"},
    {"pl_input_update_613950", 0x613950u,
     "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 50 48 8B F9 C5 F8 29 74 24"},
    {"pl_lockon_60c650", 0x60C650u,
     "48 8B C4 53 48 83 EC 70 80 B9 99 8F 00 00 00 48 8B D9 0F 84 D4 03 00 00 80 B9 9C 8F"},
    {"hud_event_e32c70", 0xE32C70u,
     "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 8B FA 48 8B D9 8B 15 9E 62 AF 01 41 8B"},
    {"title_menu_item_action_ebb830", 0xEBB830u,
     "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8D 99 C8 02 00 00 48 8B F1 48 8D BB C8 0A 00 00"},
    {"pause_set_ba7900", 0xBA7900u,
     "83 FA 1D 0F 83 6A 02 00 00 48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41"},
    {"pause_get_ba7660", 0xBA7660u,
     "48 89 5C 24 10 48 89 4C 24 08 57 48 83 EC 20 48 8D 4C 24 30 E8 E7 52 44"},
    {"pl_lockon_cursor_576c10", 0x576C10u,
     "40 55 41 56 48 83 EC 48 48 8B E9 48 8B 89 10 0B 00 00 E8 09 1E D1 00 48"},
    {"save_data_write_102e040", 0x102E040u,
     "48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 48 83 EC 70 48 8B 05 63 EE 68"},
    {"on_costume_loaded_62ab90", 0x62AB90u,
     "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 81 EC D0 00 00 00 48 8B 05 14 23 09 02"},
    {"title_chapter_challenge_ed2950", 0xED2950u,
     "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8D AC 24 80 AE FF FF B8 80 52 00 00 E8"},
    {"chapter_select_update_eb0150", 0xEB0150u,
     "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8B EC 48 81 EC 80 00 00 00 48 8B F1 45"},
    {"title_scene_owner_update_896c10", 0x896C10u,
     "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 F0 FE FF FF"},
    {"gameover_trigger_ad3dd0", 0xAD3DD0u,
     "48 89 5C 24 10 55 56 57 48 83 EC 40 0F B7 FA 48"},
    {"event_skip_update_e72790", 0xE72790u,
     "4C 8B DC 49 89 5B 10 49 89 73 18 57 48 81 EC 80 00 00 00 C5"},
    {"sortie_menu_update_ec0450", 0xEC0450u,
     "48 89 5C 24 20 55 48 8D 6C 24 A9 48 81 EC A0 00 00 00 4C 63 81 0C"},
    {"pl_apply_hp_damage_571d30", 0x571D30u,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 41 0F B6 F8 8B EA"},
    {"em_delimb_visual_e5e50", 0xE5E50u,
     "48 89 5C 24 08 57 48 83 EC 20 8B DA 48 8B F9 E8 3C B7 FB FF 48 8B C8 E8"},
    {"pm_finalize_62bd20", 0x62BD20u,
     "40 53 48 83 EC 20 48 8B D9 48 81 C1 20 01 00 00 E8 4B 37 C3 00 48 8D 93 90 02"},
    {"pm_scene_unload_62d130", 0x62D130u,
     "4C 8B DC 49 89 5B 18 55 56 57 41 56 41 57 48 83 EC 60 48 8B E9 41 C6 43 08 00"},
    {"bb_send_signal_a1d960", 0xA1D960u,
     "48 89 5C 24 08 48 89 74 24 18 57 48 83 EC 40 48 8B FA 48 8B F1 48 83 7A 10 00"},
    {"bb_try_get_a1d5e0", 0xA1D5E0u,
     "48 89 4C 24 08 48 83 EC 28 48 8D 4C 24 30 E8 6D F3 5C 00 48 85 C0"},
    {"pcm_get_c0a3f0", 0xC0A3F0u,
     "48 89 5C 24 10 48 89 4C 24 08 57 48 83 EC 20 48 8D 4C 24 30 E8 57 25 3E 00 48"},
};
inline constexpr std::size_t kVerifiedAobRuleCount =
    sizeof(kVerifiedAobRules) / sizeof(kVerifiedAobRules[0]);

inline constexpr const char* kPlayerItemHudUpdateAob = kVerifiedAobRules[7].pattern;
inline constexpr std::uint32_t kPlayerItemHudUpdateExpectedRva = kVerifiedAobRules[7].expectedRva;
inline constexpr const char* kInputFlagsUpdateAob = kVerifiedAobRules[6].pattern;
inline constexpr std::uint32_t kInputFlagsUpdateExpectedRva = kVerifiedAobRules[6].expectedRva;

} // namespace p2_runtime
} // namespace ng4coop