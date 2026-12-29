#include "p2_runtime.hpp"

#include "aob_scan.hpp"
#include "ng4coop/log.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace ng4coop {
namespace p2_runtime {
namespace {

constexpr size_t kRuleCount = kVerifiedAobRuleCount;

constexpr uint32_t kRvaEntityVtable = 0x22E1E40u;
constexpr uint32_t kRvaPl0000WrapperVtable = 0x216E688u;
constexpr uint32_t kRvaGetBehavior = 0x84840u;
constexpr uint32_t kRvaCastPl0000 = 0x84BB0u;
constexpr uint32_t kRvaEidFromWrapper = 0x1288A40u;
constexpr uint32_t kRvaInputBinder = 0x613860u;
constexpr uint32_t kRvaGetContextFromImpl = 0xA15A0u;
constexpr uint32_t kRvaWeaponKeybindIdx = 0x29286C0u;
constexpr uint32_t kRvaGetCameraFromPm = 0x6284F0u;
constexpr uint32_t kRvaGetSceneRootFromCtx = 0x50AC30u;
constexpr uint32_t kRvaResourceByName = 0x12BF830u;
constexpr uint32_t kRvaResSlotAssign = 0x12BF460u;
constexpr uint32_t kRvaResSlotRequestLoad = 0x12BF570u;
constexpr uint32_t kRvaResSlotRelease = 0x12BF630u;
constexpr uint32_t kRvaTempHandleRelease = 0x12BF050u;
constexpr uint32_t kRvaPcGetActive = 0xC0A390u;
constexpr uint32_t kRvaPcGetCurrentId = 0x9A04D0u;
constexpr uint32_t kRvaResolveEntityHandle = 0x1272880u;
constexpr uint32_t kRvaGetComponent = 0x1283CF0u;
constexpr uint32_t kRvaEntitySetVisible = 0x1284470u;
constexpr uint32_t kRvaPlReturnIdle = 0x5F5760u;
constexpr uint32_t kRvaModelCompType = 0x20CD610u;
constexpr uint32_t kRvaDynaJointCompType = 0x20CD020u;
constexpr uint32_t kRvaDynaJointDestroySim = 0x12D2E30u;
constexpr uint32_t kRvaModelSubClear = 0x12BB100u;
constexpr uint32_t kRvaModelSubSetGuid = 0x12BA650u;
constexpr uint32_t kRvaModelSubRebuild = 0x12B98A0u;
constexpr uint32_t kRvaModelCompApplyGuid = 0x12C88A0u;
constexpr uint32_t kRvaPlGetFacialHandle = 0x6170E0u;
constexpr uint32_t kRvaPlRefreshVisuals = 0x6171F0u;
constexpr uint32_t kRvaTitleMenuVtable = 0x2241678u;

constexpr size_t kMaxStolen = 32;
constexpr size_t kStealPm = 18;
constexpr size_t kStealInputFlags = 22;
constexpr size_t kStealItemHud = 16;
constexpr size_t kStealPlUpdate = 16;
constexpr size_t kStealEmUpdate = 19;
constexpr size_t kStealEmDamage = 20;
constexpr size_t kStealEmDtor = 18;
constexpr size_t kStealPlInput = 16;
constexpr size_t kStealPlLockOn = 18;
constexpr size_t kStealPlLockOnCursor = 18;
constexpr size_t kStealHudEvent = 17;
constexpr size_t kStealTitleAction = 15;
constexpr size_t kStealSaveWrite = 22;
constexpr size_t kStealCostumeLoaded = 21;
constexpr size_t kStealChapterChallenge = 22;
constexpr size_t kStealChapterSelect = 24;
constexpr size_t kStealTitleSceneOwner = 15;
constexpr size_t kStealGameOver = 15;
constexpr size_t kStealEventSkip = 19;
constexpr size_t kStealSortieMenu = 18;
constexpr size_t kStealPlApplyHpDamage = 20;
constexpr size_t kStealPmFinalize = 16;
constexpr size_t kStealPmSceneUnload = 18;
constexpr size_t kStealBbSendSignal = 15;
constexpr size_t kMaxTrackedEnemies = 64;

// Never inject Action 0xC (item menu button) into remote players.
constexpr uint64_t kBlockedP2ActionMask = ~(1ull << 0xCu);

struct HookState {
    uint8_t* target = nullptr;
    uint8_t* trampoline = nullptr;
    uint8_t original[kMaxStolen]{};
    size_t stolen = 0;
    bool installed = false;
};

struct InputFrame {
    uint64_t actionMasks[4]{0, 0, 0, 0};
    float moveStick[3]{0.0f, 0.0f, 0.0f};
    uint8_t moveBlock[52]{};
    bool hasMoveBlock = false;
    uint32_t seq = 0;
    bool valid = false;
};

// Independent state per remote player slot (P2, P3, P4).
struct RemoteSlot {
    std::atomic<uint64_t> peerId{0};
    std::atomic<uint64_t> entity{0};
    std::atomic<uint64_t> wrapper{0};
    std::atomic<uint64_t> impl{0};
    std::atomic<uint64_t> spawnedForP1{0};
    std::atomic<uint64_t> peerAutoArmAt{0};
    std::atomic<bool> spawnAttempted{false};
    std::atomic<bool> bootDone{false};
    std::atomic<bool> overrideOn{false};
    std::atomic<uint64_t> overrideAtCall{0};
    std::atomic<bool> needInitialSnap{true};
    std::atomic<bool> weaponSyncPending{true};
    // Authoritative remote player HP / downed state (never killed by local enemies!):
    std::atomic<int32_t> remoteAuthHp{4000};
    std::atomic<int32_t> remoteAuthMaxHp{4000};
    std::atomic<bool> remoteDowned{false};
    bool appliedDownedHidden = false;
    // Live appearance tracking for seamless in-place ModelComp costume & char sync:
    uint32_t spawnedBaseChar = 0; // 0=NewPlayer (Yakumo/Ayane/Seori), 1=Player_Ryu
    uint32_t spawnedCharId = 0;
    uint32_t appliedCharId = 0xFFFFFFFFu;
    uint8_t spawnedCostumeId = 0;
    uint8_t appliedCostumeId = 0xFFu; // 0xFF = needs initial costume sync after spawn
    uint64_t appliedPmCostumeSeq = 0;
    uint8_t spawnedWeaponSkinMask = 0;
    uint64_t outfitChangeSinceMs = 0;
    uint64_t respawnAfterCall = 0;
    int clothRefreshCountdown = 0;
    uint32_t pendingCharId = 0;
    uint8_t pendingCostumeId = 0;
    uint8_t pendingWeaponSkinMask = 0;
    // Persistent per-slot async ResourceSlots (16B each) for true cross-char entity spawning:
    uint64_t customCharRes[2]{0, 0};     // "Player_Ryu" / "NewPlayer"
    uint64_t customCharFaceRes[2]{0, 0}; // "Pl0500_NormalFace" / "NormalFace"
    uint32_t charStreamTargetBase = 0xFFFFFFFFu;
    uint32_t charStreamLoadedBase = 0xFFFFFFFFu;
    uint64_t charStreamStartCall = 0;
    bool charStreamPendingSpawn = false;
    bool charStreamToasted = false;
    // Dedicated per-slot async ResourceSlots (16B each, matching pm+0x388 & pm+0x488)
    // for loading costumes different from P1's currently worn costume!
    uint64_t customBodyRes[2]{0, 0};
    uint64_t customFacialRes[2]{0, 0};
    uint8_t streamingCostumeId = 0xFFu;
    uint32_t streamingCharId = 0xFFFFFFFFu;
    uint64_t streamStartedAtCall = 0;
    uint64_t streamReadyAtCall = 0;
    uint8_t lastRemoteWkmPage = 0xFFu;
    uint32_t lastRemoteWkmSlot = 0xFFFFFFFFu;
    uint32_t lastRemoteWeaponId = 0u;
    // Phase B: velocity extrapolation, redundant input dedupe & anti-infinite-fall recovery:
    uint32_t lastConsumedInputSeq = 0;
    uint32_t lastPacketSeq = 0;
    uint64_t lastPacketRxUs = 0;
    float lastRemoteVel[3]{0.0f, 0.0f, 0.0f};
    float prevP2PosY = 0.0f;
    uint64_t prevP2PosUs = 0;
    uint64_t fallDesyncSinceMs = 0;
    uint64_t lastFallRecoverMs = 0;
    uint64_t lastHardSnapMs = 0;
    float lastHardSnapDist = 0.0f;
    uint64_t wallStuckSinceMs = 0;
    float wallStuckRefDist = 0.0f;
    // Protected by g_wkmLock:
    uint8_t weaponPage = 0;
    uint32_t weaponSlot = 0xDu;
    // Protected by g_inputLock:
    InputFrame activeDriveInput{};
    // Protected by g_stateMu:
    bool hasRemoteState = false;
    PlayerStatePacket remoteState{};
};

struct TrackedEnemy {
    bool used = false;
    uint64_t impl = 0;
    uint64_t entity = 0;
    uint32_t enemyKey = 0;
    uint32_t typeId = 0;
    int32_t hp = 0;
    int32_t maxHp = 0;
    uint32_t actionState = 0;
    uint8_t extraBars = 0;
    bool hasPos = false;
    bool alive = false;
    bool destroyed = false;
    float pos[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float rot[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float vel[3]{0.0f, 0.0f, 0.0f};
    uint64_t prevPosUs = 0;
    bool hasPrevPos = false;
    uint8_t delimbMask = 0;
    uint8_t appliedDelimbMask = 0;
    uint64_t deadSinceMs = 0;
    bool forcedDeathTriggered = false;
    // Guest persistent 1-to-1 Host enemyNetId binding & anti-rubberband window:
    uint32_t boundHostKey = 0;
    uint64_t lastHostSeenMs = 0;
    uint64_t lastLocalHitMs = 0;
    int32_t localHitExpectedHp = 0;
    uint64_t heldAt1HpSinceMs = 0;
    uint64_t last1HpLethalTxMs = 0;
    // Host anti-double-damage dedupe when P2 clone also strikes locally:
    uint64_t lastP2CloseHitMs = 0;
    int32_t lastP2CloseHitDmg = 0;
    uint64_t firstSeenMs = 0;
    uint64_t lastSeenMs = 0;
    uint32_t hitsTaken = 0;
};

struct CameraLockOnSnapshot {
    bool valid = false;
    uint8_t lockHandles[0x50]{};  // cam + 0xB0 .. 0xFF
    uint32_t camMode = 0;         // cam + 0x37C
    uint8_t camVecs[0x60]{};      // cam + 0x400 .. 0x45F
    uint8_t camTimers[0x14]{};    // cam + 0x568 .. 0x57B
    uint8_t camFlag820 = 0;       // cam + 0x820
    uint32_t camVal928 = 0;       // cam + 0x928
};

// MSVC x64 std::string SSO layout (32 bytes) matching NG4's 0x12BF830 ABI.
struct MsvcSmallString {
    char buf[16]{};
    uint64_t size = 0;
    uint64_t cap = 15;
    explicit MsvcSmallString(const char* s) {
        const size_t len = s ? std::strlen(s) : 0;
        const size_t n = len < 15 ? len : 15;
        if (n) std::memcpy(buf, s, n);
        buf[n] = '\0';
        size = n;
        cap = 15;
    }
};
static_assert(sizeof(MsvcSmallString) == 32, "MsvcSmallString must match MSVC std::string");

// Read-only MSVC x64 std::string view backed by caller-owned stack storage
// so NG4's 0xA1D960 / 0xA1B810 copies from it without touching our allocator.
struct MsvcReadOnlyString {
    union {
        char sso[16];
        const char* ptr;
    } data{};
    uint64_t size = 0;
    uint64_t cap = 15;
};
static_assert(sizeof(MsvcReadOnlyString) == 32, "MsvcReadOnlyString must match MSVC std::string");
static_assert(offsetof(MsvcReadOnlyString, size) == 16, "MsvcReadOnlyString size offset");
static_assert(offsetof(MsvcReadOnlyString, cap) == 24, "MsvcReadOnlyString cap offset");

struct StackMsvcString {
    MsvcReadOnlyString str{};
    char backing[64]{};
    explicit StackMsvcString(const char* s) {
        const size_t len = s ? std::strlen(s) : 0;
        const size_t n = len < 63 ? len : 63;
        if (n < 16) {
            if (n) std::memcpy(str.data.sso, s, n);
            str.data.sso[n] = '\0';
            str.size = n;
            str.cap = 15;
        } else {
            std::memcpy(backing, s, n);
            backing[n] = '\0';
            str.data.ptr = backing;
            str.size = n;
            str.cap = 63;
        }
    }
};

using BbSendSignalFn = void (*)(void*, const void*, const void*, uint64_t,
                                const void*, const void*, int32_t, int32_t);
using BbTryGetFn = void* (*)(void*);
using PcmGetFn = void* (*)(void*);
using PcGetActiveFn = void* (*)(void*);
using PcGetCurrentIdFn = int32_t (*)(void*);

using PmUpdateFn = void (*)(void*);
using PlUpdateFn = void (*)(void*);
using InputFlagsFn = void (*)(void*, float);
using ItemHudFn = void (*)(void*);
using EmUpdateFn = void (*)(void*);
using EmApplyDamageFn = int32_t (*)(void*, int32_t, int32_t, uint8_t);
using EmDtorFn = void (*)(void*);
using PlInputUpdateFn = void (*)(void*, float);
using PlLockOnFn = void (*)(void*);
using HudEventFn = void (*)(void*, int32_t, int32_t);
using TitleMenuActionFn = int32_t (*)(void*);
using SaveDataWriteFn = void (*)(void*);
using OnCostumeLoadedFn = void (*)(void*);
using TitleChapterChallengeFn = void (*)(void*);
using ChapterSelectUpdateFn = uint8_t (*)(void*);
using ChapterSetStateFn = void (*)(void*, uint32_t);
using TitleSceneOwnerUpdateFn = void (*)(void*);
using GameOverTriggerFn = void (*)(void*, uint16_t);
using EventSkipUpdateFn = uint8_t (*)(void*);
using SortieMenuUpdateFn = uint8_t (*)(void*);
using PlApplyHpDamageFn = void (*)(void*, int32_t, uint8_t);
using EmSetActionStateFn = void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t);
using EmDelimbVisualFn = void (*)(void*, uint32_t);
using ResIsLoadedFn = uint8_t (*)(void*);
using EntitySetVisibleFn = void (*)(void*, uint8_t);
using PlReturnIdleFn = void (*)(void*, uint32_t);
using PlSetHpFn = void (*)(void*, int32_t);
using DestroyEntityFn = void (*)(void*);
using PauseGetFn = void* (*)(void*);
using PauseSetFn = void (*)(void*, uint32_t, uint8_t);
using SceneRootFn = void** (*)(void*, void*);
using ResourceByNameFn = void* (*)(void*, void*, const char*);
using ResSlotAssignFn = bool (*)(void*, const void*, uint8_t);
using ResSlotVoidFn = void (*)(void*);
using ResolveEntityHandleFn = void* (*)(void*, uint8_t);
using GetComponentFn = void* (*)(void*, const void*, uint32_t);
using ModelSubVoidFn = void (*)(void*);
using ModelSubSetGuidFn = void (*)(void*, const void*);
using PlGetFacialHandleFn = void* (*)(void*, void*);
using PlRefreshVisualsFn = void (*)(void*, uint32_t);
using ContextFn = void* (*)(void*);
using TemplateFn = void* (*)(void*);
using BuilderFn = void* (*)(void*, void*);
using SetVecFn = void (*)(void*, const void*);
using GetBehaviorFn = void* (*)(void*, int);
using CastPlFn = void* (*)(void*);
using EidFn = uint64_t (*)(void*);
using BinderFn = void (*)(void*, void*);
using GetCameraFn = void* (*)(void*);

// Module state
std::mutex g_cfgMu;
UnifiedConfig g_cfg{};
std::wstring g_cfgPath;

std::mutex g_toastMu;
std::deque<std::wstring> g_toasts;

std::atomic<bool> g_stop{false};
std::atomic<bool> g_started{false};
std::atomic<bool> g_hooksInstalled{false};
std::atomic<bool> g_enemyHooksInstalled{false};
HANDLE g_initThread = nullptr;

uintptr_t g_moduleBase = 0;
uint8_t* g_textPtr = nullptr;
size_t g_textSize = 0;

HookState g_pmHook{};
HookState g_inputHook{};
HookState g_hudHook{};
HookState g_plUpdateHook{};
HookState g_emUpdateHook{};
HookState g_emDamageHook{};
HookState g_emDtorHook{};
HookState g_plInputHook{};
HookState g_plLockOnHook{};
HookState g_plLockOnCursorHook{};
HookState g_hudEventHook{};
HookState g_titleActionHook{};
HookState g_saveWriteHook{};
HookState g_costumeLoadedHook{};
HookState g_chapterChallengeHook{};
HookState g_chapterSelectHook{};
HookState g_titleSceneOwnerHook{};
HookState g_gameOverHook{};
HookState g_eventSkipHook{};
HookState g_sortieMenuHook{};
HookState g_plApplyHpDamageHook{};
HookState g_pmFinalizeHook{};
HookState g_pmSceneUnloadHook{};
HookState g_bbSendSignalHook{};
PmUpdateFn g_pmTramp = nullptr;
InputFlagsFn g_inputTramp = nullptr;
ItemHudFn g_hudTramp = nullptr;
PlUpdateFn g_plUpdateTramp = nullptr;
EmUpdateFn g_emUpdateTramp = nullptr;
EmApplyDamageFn g_emDamageTramp = nullptr;
EmDtorFn g_emDtorTramp = nullptr;
PlInputUpdateFn g_plInputTramp = nullptr;
PlLockOnFn g_plLockOnTramp = nullptr;
PlLockOnFn g_plLockOnCursorTramp = nullptr;
HudEventFn g_hudEventTramp = nullptr;
TitleMenuActionFn g_titleActionTramp = nullptr;
SaveDataWriteFn g_saveWriteTramp = nullptr;
OnCostumeLoadedFn g_costumeLoadedTramp = nullptr;
TitleChapterChallengeFn g_chapterChallengeTramp = nullptr;
ChapterSelectUpdateFn g_chapterSelectTramp = nullptr;
TitleSceneOwnerUpdateFn g_titleSceneOwnerTramp = nullptr;
GameOverTriggerFn g_gameOverTramp = nullptr;
EventSkipUpdateFn g_eventSkipTramp = nullptr;
SortieMenuUpdateFn g_sortieMenuTramp = nullptr;
PlApplyHpDamageFn g_plApplyHpDamageTramp = nullptr;
PmUpdateFn g_pmFinalizeTramp = nullptr;
PmUpdateFn g_pmSceneUnloadTramp = nullptr;
BbSendSignalFn g_bbSendSignalTramp = nullptr;
BbTryGetFn g_bbTryGetFn = nullptr;
PcmGetFn g_pcmGetFn = nullptr;
EmDelimbVisualFn g_emDelimbVisualFn = nullptr;
std::atomic<uintptr_t> g_lastPlayerManager{0};
PauseGetFn g_pauseGetFn = nullptr;
PauseSetFn g_pauseSetFn = nullptr;

thread_local bool g_inRemotePlUpdate = false;
thread_local bool g_replayingWorldSignal = false;

// Per-player virtualized weapon keybind state (wkm+0x218 page, wkm+0x21C slot).
SRWLOCK g_wkmLock = SRWLOCK_INIT;
uint8_t g_p1WeaponPage = 0;
uint32_t g_p1WeaponSlot = 0xDu;
std::atomic<uint64_t> g_wkmSwaps{0};

void* g_ctxFn = nullptr;
void* g_tmplFn = nullptr;
void* g_builderFn = nullptr;
void* g_setPosFn = nullptr;
void* g_setRotFn = nullptr;

// Hot-path atomic flags
std::atomic<int> g_isolateMode{2};
std::atomic<int> g_driveMode{1};
std::atomic<bool> g_blockP2Hud{true};
std::atomic<bool> g_blockP2Camera{true};
std::atomic<bool> g_blockP2LockOnUi{true};
std::atomic<bool> g_enableUiMenuLock{true};
std::atomic<bool> g_enableSaveGuard{true};
std::atomic<bool> g_autoWorldGate{true};
std::atomic<bool> g_saveGuardCoopGuest{false};
std::atomic<bool> g_saveGuardSoloTest{false};
std::atomic<bool> g_saveGuardInstalled{false};
std::atomic<uint64_t> g_saveWritesBlocked{0};
std::atomic<uint64_t> g_lastSaveGuardToastMs{0};
std::atomic<uint64_t> g_liveOutfitSwaps{0};
std::atomic<uint64_t> g_pmCostumeReadySeq{1};
std::atomic<bool> g_localUdpActive{false};
std::atomic<bool> g_guestAutoEntryActive{false};
std::atomic<bool> g_guestAutoLaunchNow{false};
std::atomic<int> g_guestTargetChapter{0};
std::atomic<int> g_guestSelectedChapter{-1};
std::atomic<int> g_guestSelectedDifficulty{-1};
std::atomic<int> g_remoteHostDifficulty{-1};
std::atomic<bool> g_guestModLaunchCommitted{false};
std::atomic<bool> g_guestCharAppliedLogged{false};
std::atomic<uint64_t> g_lastManualSortieBlockToastMs{0};
std::atomic<int> g_guestAutoEntryStage{0};
std::atomic<int> g_chapterState2Frames{0};
std::atomic<bool> g_guestSaveUiToasted{false};
std::atomic<bool> g_guestEquipUiToasted{false};
std::atomic<bool> g_guestLaunchToasted{false};
std::atomic<bool> g_guestPushToSaveUi{false};
std::atomic<bool> g_guestReopenEquipReq{false};
std::atomic<bool> g_guestEquipOpenDispatched{false};
std::atomic<bool> g_guestWasInEquipMenu{false};
std::atomic<bool> g_guestLoadoutDone{false};
std::atomic<bool> g_guestRequestShowOverlay{false};
std::atomic<uint64_t> g_guestInTitleSceneMs{0};
std::atomic<int> g_state3Phase3Frames{0};
std::atomic<int> g_hostSelectedChapter{0};
std::atomic<uint32_t> g_hostSelectedDifficulty{1};
std::atomic<bool> g_hostLaunchBroadcast{false};
std::atomic<bool> g_remoteHostLaunching{false};
std::atomic<int> g_remoteHostChapter{0};
std::atomic<bool> g_wasEverInLevel{false};
// Stage 2: Death / Rebirth / Spectator / 5s Auto-Revive state
std::atomic<bool> g_soloDeathReviveTest{false};
std::atomic<bool> g_playerDowned{false};
std::atomic<uint64_t> g_downedStartMs{0};
std::atomic<int> g_downedLastSecToasted{-1};
std::atomic<uint64_t> g_deathRevivesCount{0};
std::atomic<bool> g_hasCheckpointPos{false};
std::atomic<int> g_levelEntryCaptureFrames{0};
std::mutex g_revivePosMu;
float g_checkpointPos[4]{0.0f, 0.0f, 0.0f, 1.0f};
float g_checkpointRot[4]{0.0f, 0.0f, 0.0f, 1.0f};
float g_deathPos[4]{0.0f, 0.0f, 0.0f, 1.0f};
float g_deathRot[4]{0.0f, 0.0f, 0.0f, 1.0f};
// Stage 2: Cutscene Skip Sync state
std::atomic<uint64_t> g_lastCutsceneTickMs{0};
std::atomic<uint32_t> g_hostCutsceneSkipSeq{0};
std::atomic<uint32_t> g_remoteCutsceneSkipSeq{0};
std::atomic<uint32_t> g_guestAppliedCutsceneSkipSeq{0};
std::atomic<uint32_t> g_prevHostEsgState{0};
std::atomic<uint8_t> g_prevHostEsgSkipFlag{0};
std::atomic<uint64_t> g_cutsceneSkipsBlocked{0};
std::atomic<uint64_t> g_lastCutsceneBlockToastMs{0};
// Phase D: Encounter Wave / Arena Gate / Rally / Checkpoint / Chapter-End Sync state
std::atomic<bool> g_hostInBattle{false};
std::atomic<uint64_t> g_hostZeroEnemiesSinceMs{0};
std::atomic<uint64_t> g_hostBattleClearUntilMs{0};
std::atomic<uint32_t> g_hostEncounterSeq{0};
std::atomic<uint32_t> g_hostAliveEnemiesCount{0};
std::atomic<uint32_t> g_hostRallySeq{0};
std::atomic<uint64_t> g_hostForceRallyUntilMs{0};
std::atomic<uint64_t> g_lastAutoRallyMs{0};
std::atomic<bool> g_hostWasInLevel{false};
std::atomic<bool> g_hostChapterEnded{false};
std::atomic<bool> g_prevHostInCutscene{false};
std::atomic<uint16_t> g_guestAppliedRallySeq{0};
std::mutex g_rallyMu;
float g_guestPendingRallyPos[3]{0.0f, 0.0f, 0.0f};
bool g_guestPendingRallyForce = false;
std::atomic<bool> g_guestHasPendingRally{false};
std::atomic<uint64_t> g_guestAutoRallyArmedMs{0};
std::atomic<int> g_guestAutoRallyLastSec{-1};
std::atomic<uint64_t> g_lastAheadLockToastMs{0};
std::atomic<uint64_t> g_lastEmptyBatchMs{0};
std::atomic<bool> g_remoteBattleCleared{false};
std::atomic<uint8_t> g_remoteBattleClearSeq{0};
std::atomic<uint64_t> g_remoteBattleClearedAtMs{0};
std::atomic<uint8_t> g_remoteEncounterSeq{0};
std::atomic<uint8_t> g_remoteHostAliveEnemies{0};
std::mutex g_remoteHostPosMu;
float g_remoteHostPos[3]{0.0f, 0.0f, 0.0f};
std::atomic<bool> g_remoteHasHostPos{false};
std::atomic<bool> g_guestAppliedChapterEnd{false};
std::atomic<uint32_t> g_arenaStragglerCleanups{0};
std::atomic<uint32_t> g_rallyCount{0};
std::atomic<uint64_t> g_lastFarSnapLogMs{0};
// M1 (0.9.9): Blackboard signal & ProgressCounter sync state
std::atomic<bool> g_stageSyncUrgent{false};
std::atomic<uint32_t> g_worldSigSeq{0};
std::atomic<uint64_t> g_worldSignalsSent{0};
std::atomic<uint64_t> g_worldSignalsApplied{0};
std::atomic<uint64_t> g_worldSignalsLogged{0};
std::atomic<uint32_t> g_localProgressMissionId{0};
std::atomic<int32_t> g_localProgressStepIdx{-1};
std::atomic<int32_t> g_localProgressCounterId{-1};
std::atomic<bool> g_localHasProgress{false};
std::atomic<bool> g_remoteHasProgress{false};
std::atomic<uint32_t> g_remoteProgressMissionId{0};
std::atomic<int32_t> g_remoteProgressStepIdx{-1};
std::atomic<int32_t> g_remoteProgressCounterId{-1};
std::atomic<uint64_t> g_progressSyncApplied{0};
std::atomic<uint64_t> g_lastProgressToastMs{0};
SRWLOCK g_worldSigLock = SRWLOCK_INIT;
std::deque<WorldSignalPacket> g_outboundWorldSignals;
std::deque<WorldSignalPacket> g_inboundWorldSignals;
struct WorldSigDedupeEntry {
    uint64_t hash = 0;
    int32_t value = 0;
    uint64_t tickMs = 0;
};
constexpr size_t kWorldSigDedupeSize = 32;
WorldSigDedupeEntry g_worldSigDedupe[kWorldSigDedupeSize]{};
size_t g_worldSigDedupeWrite = 0;
std::atomic<bool> g_uiMenuLocked{false};
std::atomic<int> g_forceP2Char{-1};
std::atomic<int> g_forceP2Costume{-1};
std::atomic<int> g_preferredLobbyChar{-1};
std::atomic<uint32_t> g_localCharId{0};
std::atomic<uint32_t> g_localCostumeId{0};
std::atomic<uint8_t> g_localWeaponSkinMask{0};
std::atomic<bool> g_localSeoriActive{false};
std::atomic<uint8_t> g_localOutfitRev{0};
std::atomic<bool> g_worldGatePauseDesired{false};
std::atomic<bool> g_worldGatePauseApplied{false};
std::atomic<bool> g_autoWorldGateWaiting{false};
std::atomic<bool> g_guestPauseManualOverride{false};
std::atomic<uint32_t> g_currentStageToken{0};
std::atomic<int> g_connectedPeerCount{0};
ModEnvironment g_modEnv{};
std::mutex g_modEnvMu;
std::atomic<uint64_t> g_lockOnUiSkippedP2{0};
std::atomic<uint64_t> g_uiMenuBlocks{0};
std::atomic<uint64_t> g_lastUiLockToastMs{0};
std::mutex g_uiLockReasonMu;
std::wstring g_uiLockReason;
std::atomic<bool> g_mirrorTest{false};
std::atomic<bool> g_autoSpawn{false};
std::atomic<bool> g_autoSpawnOnPeer{true};
std::atomic<int> g_mirrorDelay{12};
std::atomic<float> g_mirrorOffsetX{2.0f};
std::atomic<float> g_driftSnapDist{1.5f};
std::atomic<bool> g_enableEnemyHooks{true};
std::atomic<bool> g_enemyRadarHud{false};
std::atomic<int> g_enemySyncMode{0};
std::atomic<bool> g_enemySyncUserOverride{false};
std::atomic<bool> g_inRealP2P{false};
std::atomic<bool> g_isNetHost{false};

// P1 + 3 Remote player slots (P2..P4) + cached global CameraController
std::atomic<uint64_t> g_p1Entity{0};
std::atomic<uint64_t> g_p1Impl{0};
std::atomic<uint64_t> g_cameraCtrl{0};
RemoteSlot g_slots[kMaxRemoteSlots]{};

std::atomic<bool> g_spawnRequested{false};
std::atomic<uint32_t> g_baselineToken{0};
std::atomic<uint64_t> g_baselineCtx{0};
std::atomic<uint64_t> g_autoArmAt{0};
std::atomic<bool> g_inPlayableLevel{false};
std::atomic<uint64_t> g_lastTitleProbeMs{0};
std::atomic<bool> g_haveBootPos{false};
float g_bootPos[3]{0.0f, 0.0f, 0.0f};

// Persistent enemyNetId binding lives inside TrackedEnemy (boundHostKey).

// Telemetry counters
std::atomic<uint64_t> g_pmCalls{0};
std::atomic<uint64_t> g_hudSkippedP2{0};
std::atomic<uint64_t> g_camGuardedP2{0};
std::atomic<uint64_t> g_inputHitsP2{0};
std::atomic<uint64_t> g_inputInjectedP2{0};
std::atomic<uint64_t> g_driftSnaps{0};
std::atomic<uint64_t> g_mirrorApplied{0};
std::atomic<uint64_t> g_remoteApplied{0};
std::atomic<uint64_t> g_enemyUpdates{0};
std::atomic<uint64_t> g_enemyHitEvents{0};
std::atomic<uint64_t> g_enemyTotalDamage{0};
std::atomic<uint64_t> g_enemySyncApplied{0};
std::atomic<uint64_t> g_remoteDamageApplied{0};
std::atomic<uint32_t> g_lastHitTypeId{0};
std::atomic<int32_t> g_lastHitActualDmg{0};
std::atomic<int32_t> g_lastHitHpAfter{0};
std::atomic<bool> g_applyingRemoteDamage{false};
std::atomic<bool> g_enemyBatchUrgent{false};

// Fast SRWLOCK-protected input frames exchanged between 0x6AFD70 and 0x62D460
SRWLOCK g_inputLock = SRWLOCK_INIT;
InputFrame g_latestP1Input{};
uint64_t g_pendingNetActionMasks[4]{0, 0, 0, 0};
InputHistoryFrame g_p1InputHistory[3]{};
uint32_t g_p1InputSeq = 0;
float g_p1PrevPos[3]{0.0f, 0.0f, 0.0f};
uint64_t g_p1PrevPosUs = 0;
bool g_p1HavePrevPos = false;
float g_p1Velocity[3]{0.0f, 0.0f, 0.0f};

// Thread-safe state handoff with P2P worker thread
std::mutex g_stateMu;
bool g_hasLocalState = false;
PlayerStatePacket g_localState{};
MirrorBuffer g_mirrorBuf(128);

// Part 2: Tracked active enemies table + remote host enemy batch/damage queues
SRWLOCK g_enemyLock = SRWLOCK_INIT;
TrackedEnemy g_enemies[kMaxTrackedEnemies]{};
uint32_t g_nextEnemyKey = 1;
bool g_hasRemoteEnemyBatch = false;
uint64_t g_remoteEnemyBatchTickMs = 0;
uint64_t g_remoteEnemyBatchRxUs = 0;
EnemyBatchPacket g_remoteEnemyBatch{};
std::deque<EnemyDamagePacket> g_outboundEnemyDamages;
std::deque<EnemyDamagePacket> g_inboundEnemyDamages;
float g_lastP1Pos[3]{0.0f, 0.0f, 0.0f};
bool g_hasP1Pos = false;

bool g_prevF2 = false;
bool g_prevF3 = false;
bool g_prevF4 = false;
bool g_prevF5 = false;
bool g_prevF6 = false;
bool g_prevF7 = false;
bool g_prevF8 = false;
bool g_prevF9 = false;
bool g_prevF10 = false;
bool g_prevF11 = false;
bool g_prevF12 = false;
bool g_prevHome = false;

void PostToast(const std::wstring& msg) {
    std::lock_guard<std::mutex> lock(g_toastMu);
    if (g_toasts.size() >= 6) g_toasts.pop_front();
    g_toasts.push_back(msg);
}

int EffectiveEnemySyncMode() {
    const int cfgMode = g_enemySyncMode.load(std::memory_order_relaxed);
    if (g_enemySyncUserOverride.load(std::memory_order_relaxed)) return cfgMode;
    if (g_inRealP2P.load(std::memory_order_relaxed)) {
        // Default real Steam P2P to mode 2 (Host-authoritative Pos + Yaw + HP + Death)!
        return cfgMode > 0 ? cfgMode : 2;
    }
    return cfgMode;
}

float QuatToYaw(const float q[4]) {
    const float siny = 2.0f * (q[3] * q[1] + q[0] * q[2]);
    const float cosy = 1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2]);
    return std::atan2(siny, cosy);
}

void YawToQuat(float yaw, float out[4]) {
    const float half = yaw * 0.5f;
    out[0] = 0.0f;
    out[1] = std::sin(half);
    out[2] = 0.0f;
    out[3] = std::cos(half);
}

void NlerpQuat(const float a[4], const float b[4], float t, float out[4]) {
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    for (int i = 0; i < 4; ++i) out[i] = a[i] + ((b[i] * sign) - a[i]) * t;
    const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
    if (len > 1e-5f) {
        const float inv = 1.0f / len;
        for (int i = 0; i < 4; ++i) out[i] *= inv;
    } else {
        for (int i = 0; i < 4; ++i) out[i] = b[i];
    }
}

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

// Direct-mapped 256-entry O(1) page permission cache (500ms TTL) to eliminate
// redundant VirtualQuery kernel transitions on the game's main thread.
struct PageCacheEntry {
    uintptr_t page = 0;
    bool writable = false;
    uint64_t expireTick = 0;
};
constexpr size_t kPageCacheSize = 256;
thread_local PageCacheEntry g_pageCache[kPageCacheSize]{};

bool QueryPageCached(uintptr_t page, bool needWritable) {
    const uint64_t now = GetTickCount64();
    const size_t slot = ((page >> 12) ^ (page >> 20)) & (kPageCacheSize - 1);
    auto& entry = g_pageCache[slot];
    if (entry.page == page && now < entry.expireTick) {
        return needWritable ? entry.writable : true;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(page), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD p = mbi.Protect;
    if ((p & PAGE_GUARD) || (p & PAGE_NOACCESS)) return false;
    const DWORD base = p & 0xFFu;
    const bool isWr = (base == PAGE_READWRITE || base == PAGE_WRITECOPY ||
                       base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY);
    entry = PageCacheEntry{page, isWr, now + 500ull};
    return needWritable ? isWr : true;
}

bool ReadableRange(uintptr_t addr, size_t len) {
    if (!addr || !len) return false;
    const uintptr_t end = addr + len;
    if (end < addr) return false;
    const uintptr_t firstPage = addr & ~static_cast<uintptr_t>(0xFFFu);
    const uintptr_t lastPage = (end - 1) & ~static_cast<uintptr_t>(0xFFFu);
    if (firstPage == lastPage) {
        return QueryPageCached(firstPage, false);
    }
    uintptr_t cur = addr;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        const DWORD p = mbi.Protect;
        if ((p & PAGE_GUARD) || (p & PAGE_NOACCESS)) return false;
        const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= cur) return false;
        cur = next;
    }
    return true;
}

bool WritableRange(uintptr_t addr, size_t len) {
    if (!addr || !len) return false;
    const uintptr_t end = addr + len;
    if (end < addr) return false;
    const uintptr_t firstPage = addr & ~static_cast<uintptr_t>(0xFFFu);
    const uintptr_t lastPage = (end - 1) & ~static_cast<uintptr_t>(0xFFFu);
    if (firstPage == lastPage) {
        return QueryPageCached(firstPage, true);
    }
    uintptr_t cur = addr;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        const DWORD p = mbi.Protect & 0xFFu;
        if (p != PAGE_READWRITE && p != PAGE_WRITECOPY &&
            p != PAGE_EXECUTE_READWRITE && p != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= cur) return false;
        cur = next;
    }
    return true;
}

template <typename T>
bool SafeRead(uintptr_t addr, T& out) {
    if (!ReadableRange(addr, sizeof(T))) return false;
    std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
    return true;
}

bool SafeWriteU32(uintptr_t addr, uint32_t value) {
    if (!WritableRange(addr, sizeof(value))) return false;
    std::memcpy(reinterpret_cast<void*>(addr), &value, sizeof(value));
    return true;
}

bool SafeWriteF32(uintptr_t addr, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return SafeWriteU32(addr, bits);
}

bool SafeWriteU8(uintptr_t addr, uint8_t value) {
    if (!WritableRange(addr, sizeof(value))) return false;
    std::memcpy(reinterpret_cast<void*>(addr), &value, sizeof(value));
    return true;
}

void SnapshotCameraLockOn(uint64_t cam, CameraLockOnSnapshot& snap) {
    snap.valid = false;
    if (!cam || !WritableRange(cam + 0xB0, 0x880)) return;
    std::memcpy(snap.lockHandles, reinterpret_cast<const void*>(cam + 0xB0), sizeof(snap.lockHandles));
    std::memcpy(&snap.camMode, reinterpret_cast<const void*>(cam + 0x37C), sizeof(snap.camMode));
    std::memcpy(snap.camVecs, reinterpret_cast<const void*>(cam + 0x400), sizeof(snap.camVecs));
    std::memcpy(snap.camTimers, reinterpret_cast<const void*>(cam + 0x568), sizeof(snap.camTimers));
    std::memcpy(&snap.camFlag820, reinterpret_cast<const void*>(cam + 0x820), sizeof(snap.camFlag820));
    std::memcpy(&snap.camVal928, reinterpret_cast<const void*>(cam + 0x928), sizeof(snap.camVal928));
    snap.valid = true;
}

void RestoreCameraLockOn(uint64_t cam, const CameraLockOnSnapshot& snap) {
    if (!cam || !snap.valid || !WritableRange(cam + 0xB0, 0x880)) return;
    std::memcpy(reinterpret_cast<void*>(cam + 0xB0), snap.lockHandles, sizeof(snap.lockHandles));
    std::memcpy(reinterpret_cast<void*>(cam + 0x37C), &snap.camMode, sizeof(snap.camMode));
    std::memcpy(reinterpret_cast<void*>(cam + 0x400), snap.camVecs, sizeof(snap.camVecs));
    std::memcpy(reinterpret_cast<void*>(cam + 0x568), snap.camTimers, sizeof(snap.camTimers));
    std::memcpy(reinterpret_cast<void*>(cam + 0x820), &snap.camFlag820, sizeof(snap.camFlag820));
    std::memcpy(reinterpret_cast<void*>(cam + 0x928), &snap.camVal928, sizeof(snap.camVal928));
}

int FindSlotByImpl(uint64_t impl) {
    if (!impl) return -1;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        if (g_slots[i].impl.load(std::memory_order_relaxed) == impl) return static_cast<int>(i);
    }
    return -1;
}

int FindSlotByInputTable(uint64_t table) {
    if (!table) return -1;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        const uint64_t impl = g_slots[i].impl.load(std::memory_order_relaxed);
        if (impl && table == impl + 0x10C8) return static_cast<int>(i);
    }
    return -1;
}

void ResetRemoteSlot(size_t idx) {
    auto& s = g_slots[idx];
    s.entity.store(0, std::memory_order_release);
    s.wrapper.store(0, std::memory_order_release);
    s.impl.store(0, std::memory_order_release);
    s.spawnedForP1.store(0, std::memory_order_release);
    s.peerAutoArmAt.store(0, std::memory_order_release);
    s.spawnAttempted.store(false, std::memory_order_release);
    s.bootDone.store(false, std::memory_order_release);
    s.overrideOn.store(false, std::memory_order_release);
    s.overrideAtCall.store(0, std::memory_order_release);
    s.needInitialSnap.store(true, std::memory_order_release);
    s.weaponSyncPending.store(true, std::memory_order_release);
    s.remoteAuthHp.store(4000, std::memory_order_relaxed);
    s.remoteAuthMaxHp.store(4000, std::memory_order_relaxed);
    s.remoteDowned.store(false, std::memory_order_relaxed);
    s.appliedDownedHidden = false;
    s.spawnedBaseChar = 0;
    s.spawnedCharId = 0;
    s.appliedCharId = 0xFFFFFFFFu;
    s.spawnedCostumeId = 0;
    s.appliedCostumeId = 0xFFu;
    s.appliedPmCostumeSeq = 0;
    s.spawnedWeaponSkinMask = 0;
    s.outfitChangeSinceMs = 0;
    s.respawnAfterCall = 0;
    s.clothRefreshCountdown = 0;
    s.charStreamTargetBase = 0xFFFFFFFFu;
    s.charStreamStartCall = 0;
    s.charStreamPendingSpawn = false;
    s.charStreamToasted = false;
    s.streamingCostumeId = 0xFFu;
    s.streamingCharId = 0xFFFFFFFFu;
    s.streamStartedAtCall = 0;
    s.streamReadyAtCall = 0;
    s.lastRemoteWkmPage = 0xFFu;
    s.lastRemoteWkmSlot = 0xFFFFFFFFu;
    s.lastRemoteWeaponId = 0u;
    s.lastConsumedInputSeq = 0;
    s.lastPacketSeq = 0;
    s.lastPacketRxUs = 0;
    s.lastRemoteVel[0] = s.lastRemoteVel[1] = s.lastRemoteVel[2] = 0.0f;
    s.prevP2PosY = 0.0f;
    s.prevP2PosUs = 0;
    s.fallDesyncSinceMs = 0;
    s.lastFallRecoverMs = 0;
    s.lastHardSnapMs = 0;
    s.lastHardSnapDist = 0.0f;
    s.wallStuckSinceMs = 0;
    s.wallStuckRefDist = 0.0f;
    AcquireSRWLockExclusive(&g_inputLock);
    s.activeDriveInput.valid = false;
    ReleaseSRWLockExclusive(&g_inputLock);
}

uint64_t ResolveWeaponKeybindManager(void* playerImpl) {
    if (!playerImpl || !g_moduleBase) return 0;
    auto getCtx = reinterpret_cast<ContextFn>(g_moduleBase + kRvaGetContextFromImpl);
    void* ctx = getCtx(playerImpl);
    if (!ctx) return 0;
    uint64_t arrBegin = 0, arrEnd = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(ctx) + 0x10, arrBegin) ||
        !SafeRead(reinterpret_cast<uintptr_t>(ctx) + 0x18, arrEnd) || arrEnd <= arrBegin) {
        return 0;
    }
    uint32_t idx = 0;
    if (!SafeRead(g_moduleBase + kRvaWeaponKeybindIdx, idx)) return 0;
    const uint64_t count = (arrEnd - arrBegin) / 8ull;
    if (idx >= count) return 0;
    uint64_t wkm = 0;
    if (!SafeRead(arrBegin + static_cast<uint64_t>(idx) * 8ull, wkm) || !wkm) return 0;
    if (!ReadableRange(wkm + 0x218, 8)) return 0;
    return wkm;
}

void SyncAtomicsFromConfig(const UnifiedConfig& cfg) {
    g_isolateMode.store(cfg.p2_isolate_mode, std::memory_order_release);
    g_driveMode.store(cfg.drive_mode, std::memory_order_release);
    g_blockP2Hud.store(cfg.block_p2_hud, std::memory_order_release);
    g_blockP2Camera.store(cfg.block_p2_camera, std::memory_order_release);
    g_blockP2LockOnUi.store(cfg.block_p2_lockon_ui, std::memory_order_release);
    g_enableUiMenuLock.store(cfg.enable_ui_menu_lock, std::memory_order_release);
    g_enableSaveGuard.store(cfg.enable_save_guard, std::memory_order_release);
    g_autoWorldGate.store(cfg.auto_world_gate, std::memory_order_release);
    g_forceP2Char.store(cfg.force_p2_character, std::memory_order_release);
    g_forceP2Costume.store(cfg.force_p2_costume, std::memory_order_release);
    g_mirrorTest.store(cfg.mirror_test, std::memory_order_release);
    g_autoSpawn.store(cfg.auto_spawn_p2, std::memory_order_release);
    g_autoSpawnOnPeer.store(cfg.auto_spawn_on_peer, std::memory_order_release);
    g_mirrorDelay.store(cfg.mirror_delay_frames, std::memory_order_release);
    g_mirrorOffsetX.store(cfg.mirror_offset_x, std::memory_order_release);
    g_driftSnapDist.store(cfg.drift_snap_distance, std::memory_order_release);
    g_enableEnemyHooks.store(cfg.enable_enemy_hooks, std::memory_order_release);
    g_enemyRadarHud.store(cfg.enemy_radar_hud, std::memory_order_release);
    g_enemySyncMode.store(cfg.enemy_sync_mode, std::memory_order_release);
}

bool FindMainTextSection() {
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return false;
    g_moduleBase = reinterpret_cast<uintptr_t>(exe);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g_moduleBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sec[i].Name, ".text", 5) == 0) {
            g_textPtr = reinterpret_cast<uint8_t*>(g_moduleBase + sec[i].VirtualAddress);
            g_textSize = sec[i].Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

void PutAbsJump(uint8_t* at, uint64_t dest) {
    at[0] = 0xFF; at[1] = 0x25;
    at[2] = at[3] = at[4] = at[5] = 0;
    std::memcpy(at + 6, &dest, sizeof(dest));
}

bool InstallHook(HookState& hook, uint64_t target, void* detour, size_t steal,
                 const char* name, uint32_t expectedRva, void** trampOut) {
    if (hook.installed || !target || !detour || steal < 14 || steal > kMaxStolen) return false;
    uint8_t orig[kMaxStolen]{};
    if (!ReadableRange(static_cast<uintptr_t>(target), steal)) return false;
    std::memcpy(orig, reinterpret_cast<const void*>(target), steal);
    if (orig[0] == 0xE9 || (orig[0] == 0xFF && orig[1] == 0x25)) {
        LogError(std::string("p2.hook.refused_existing_jmp name=") + name);
        return false;
    }
    uint8_t* tramp = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 256, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;
    std::memcpy(tramp, orig, steal);
    PutAbsJump(tramp + steal, target + steal);
    FlushInstructionCache(GetCurrentProcess(), tramp, steal + 14);

    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(target), steal, PAGE_EXECUTE_READWRITE, &oldProt)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    if (trampOut) *trampOut = tramp;
    std::memcpy(hook.original, orig, steal);
    PutAbsJump(reinterpret_cast<uint8_t*>(target), reinterpret_cast<uint64_t>(detour));
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(target), steal);
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(target), steal, oldProt, &ignored);

    hook.target = reinterpret_cast<uint8_t*>(target);
    hook.trampoline = tramp;
    hook.stolen = steal;
    hook.installed = true;
    char buf[192]{};
    const uint64_t actualRva = target >= g_moduleBase ? (target - g_moduleBase) : 0;
    std::snprintf(buf, sizeof(buf),
                  "p2.hook.ok name=%s actual_rva=0x%llx expected_rva=0x%x steal=%zu",
                  name, static_cast<unsigned long long>(actualRva), expectedRva, steal);
    LogInfo(buf);
    return true;
}

void RestoreHook(HookState& hook, const char* name) {
    if (!hook.installed || !hook.target) return;
    DWORD oldProt = 0;
    if (VirtualProtect(hook.target, hook.stolen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::memcpy(hook.target, hook.original, hook.stolen);
        FlushInstructionCache(GetCurrentProcess(), hook.target, hook.stolen);
        DWORD ignored = 0;
        VirtualProtect(hook.target, hook.stolen, oldProt, &ignored);
        hook.installed = false;
        LogInfo(std::string("p2.hook.restored name=") + name);
    }
}

uint64_t ResolveTransformState(uint64_t entity, uint64_t& auxOut) {
    auxOut = 0;
    uint64_t aux = 0, holder = 0, state = 0;
    if (!SafeRead(entity + 0x750, aux) || !aux) return 0;
    if (!SafeRead(aux + 0x118, holder) || !holder) return 0;
    if (!SafeRead(holder + 0x28, state) || !state) return 0;
    if (!ReadableRange(state + 0x80, 0x20)) return 0;
    auxOut = aux;
    return state;
}

bool ReadEntityTransform(uint64_t entity, float pos[4], float rot[4]) {
    uint64_t aux = 0;
    const uint64_t state = ResolveTransformState(entity, aux);
    if (!state) return false;
    return SafeRead(state + 0x80, *reinterpret_cast<float(*)[4]>(pos)) &&
           SafeRead(state + 0x90, *reinterpret_cast<float(*)[4]>(rot));
}

bool WriteEntityTransform(uint64_t entity, const float pos[4], const float rot[4]) {
    if (!g_setPosFn || !g_setRotFn) return false;
    uint64_t aux = 0;
    if (!ResolveTransformState(entity, aux) || !aux) return false;
    reinterpret_cast<SetVecFn>(g_setPosFn)(reinterpret_cast<uint8_t*>(aux) + 0x110, pos);
    reinterpret_cast<SetVecFn>(g_setRotFn)(reinterpret_cast<uint8_t*>(aux) + 0x110, rot);
    return true;
}

uint64_t TryResolveEntityReadOnly(uint64_t store, uint32_t token) {
    if (!store || !token) return 0;
    uint64_t begin = 0, end = 0;
    if (!SafeRead(store + 0x10, begin) || !SafeRead(store + 0x18, end) || end <= begin) return 0;
    const uint64_t bytes = end - begin;
    if ((bytes % 24) != 0) return 0;
    const uint64_t count = bytes / 24;
    if (count > 0x1000000) return 0;
    const uint32_t index = token & 0xFFFFFFu;
    const uint8_t generation = static_cast<uint8_t>(token >> 24);
    if (static_cast<uint64_t>(index) >= count) return 0;
    const uint64_t slot = begin + static_cast<uint64_t>(index) * 24;
    uint8_t active = 0;
    uint16_t slotGen = 0;
    uint64_t entity = 0;
    if (!SafeRead(slot + 0x12, active) || !SafeRead(slot + 0x10, slotGen)) return 0;
    if (!active || (slotGen & 0xFF) != generation) return 0;
    if (!SafeRead(slot, entity)) return 0;
    return entity;
}

uint64_t ResolveCurrentPlayerEntity(void* pm, uint32_t& tokenOut) {
    tokenOut = 0;
    uint64_t store = 0;
    if (!pm) return 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2238, store) || !store) return 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2240, tokenOut) || !tokenOut) return 0;
    return TryResolveEntityReadOnly(store, tokenOut);
}

void BootstrapRemoteSlot(size_t idx, uint64_t p1Impl, uint64_t remoteImpl, uint64_t callNo) {
    auto& slot = g_slots[idx];
    if (!p1Impl || !remoteImpl || slot.bootDone.exchange(true, std::memory_order_acq_rel)) return;
    int32_t hp1 = 0, mx1 = 0;
    if (SafeRead(p1Impl + 0x3C8, hp1) && SafeRead(p1Impl + 0x3CC, mx1) && mx1 > 0) {
        SafeWriteU32(remoteImpl + 0x3C8, static_cast<uint32_t>(hp1));
        SafeWriteU32(remoteImpl + 0x3CC, static_cast<uint32_t>(mx1));
    }
    uint64_t wfield = 0;
    if (SafeRead(remoteImpl + 0xB10, wfield) && wfield) {
        const uint64_t eid = reinterpret_cast<EidFn>(g_moduleBase + kRvaEidFromWrapper)(
            reinterpret_cast<void*>(wfield));
        if (eid && ReadableRange(eid, 0x10)) {
            reinterpret_cast<BinderFn>(g_moduleBase + kRvaInputBinder)(
                reinterpret_cast<void*>(remoteImpl + 0xBD0), reinterpret_cast<void*>(eid));
            LogInfo("p2.binder.ok slot=" + std::to_string(idx) +
                    " call=" + std::to_string(callNo) +
                    " hp=" + std::to_string(hp1) + "/" + std::to_string(mx1));
        }
    }
    slot.overrideAtCall.store(callNo + 90, std::memory_order_release);
}

uint8_t ReadPmWeaponSkinMask(void* pm) {
    if (!pm) return 0u;
    uint8_t mask = 0u;
    static constexpr uint32_t kSkinSlots[6] = {0u, 1u, 2u, 3u, 4u, 5u};
    for (int i = 0; i < 6; ++i) {
        uint8_t v = 0u;
        if (SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x589u + kSkinSlots[i], v) && v != 0u) {
            mask |= static_cast<uint8_t>(1u << i);
        }
    }
    return mask;
}

uint32_t SanitizeCharacterForEnv(uint32_t charId, bool* fellBack = nullptr) {
    std::lock_guard<std::mutex> lock(g_modEnvMu);
    return g_modEnv.SanitizeCharacterId(charId, fellBack);
}

uint32_t BaseCharOf(uint32_t charId) {
    return (charId == 1u) ? 1u : 0u; // 1 = Player_Ryu, 0 = NewPlayer (Yakumo / Ayane / Seori)
}

// Verified real-in-RAM check from 0x1BD4A36 (SetOnLoadedCallback 0x1BD4A00):
// ResourceNode* at slot[0] has non-zero payload pointer at +0x120 once async streaming completes.
bool IsSlotLoadedInMemory(const uint64_t resSlot[2]) {
    if (!resSlot || resSlot[0] == 0) return false;
    uint64_t loadedDataPtr = 0;
    return SafeRead(static_cast<uintptr_t>(resSlot[0]) + 0x120u, loadedDataPtr) && loadedDataPtr != 0;
}

// Release all custom ResourceSlot refcounts safely on the game's main thread
// (prevents exit black-screen hang waiting on leaked ResourceNode refcounts!).
void ReleaseAllCustomResourceSlots(const char* reason) {
    if (!g_moduleBase) return;
    auto releaseRes = reinterpret_cast<ResSlotVoidFn>(g_moduleBase + kRvaResSlotRelease);
    int released = 0;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        auto& s = g_slots[i];
        auto releaseOne = [&](uint64_t slot[2]) {
            if (slot[0] != 0) {
                releaseRes(slot);
                slot[0] = 0;
                slot[1] = 0;
                ++released;
            }
        };
        releaseOne(s.customCharRes);
        releaseOne(s.customCharFaceRes);
        releaseOne(s.customBodyRes);
        releaseOne(s.customFacialRes);
        s.charStreamLoadedBase = 0xFFFFFFFFu;
        s.charStreamTargetBase = 0xFFFFFFFFu;
        s.charStreamPendingSpawn = false;
        s.streamingCharId = 0xFFFFFFFFu;
        s.streamingCostumeId = 0xFFu;
        s.streamReadyAtCall = 0;
    }
    if (released > 0) {
        LogInfo(std::string("p2.res.released count=") + std::to_string(released) +
                " reason=" + (reason ? reason : "unknown"));
    }
}

bool StartSlotResourceLoad(void* pm, const char* name, uint64_t dstSlot[2]) {
    if (!pm || !name || !dstSlot || !g_moduleBase || !g_tmplFn) return false;
    auto resByName = reinterpret_cast<ResourceByNameFn>(g_moduleBase + kRvaResourceByName);
    auto assignRes = reinterpret_cast<ResSlotAssignFn>(g_moduleBase + kRvaResSlotAssign);
    auto reqLoad = reinterpret_cast<ResSlotVoidFn>(g_moduleBase + kRvaResSlotRequestLoad);
    auto releaseRes = reinterpret_cast<ResSlotVoidFn>(g_moduleBase + kRvaResSlotRelease);
    auto releaseTmp = reinterpret_cast<ResSlotVoidFn>(g_moduleBase + kRvaTempHandleRelease);

    uint64_t tmp[2]{0, 0};
    resByName(reinterpret_cast<uint8_t*>(pm) + 0x68, tmp, name);
    void* guid = tmp[0] ? reinterpret_cast<TemplateFn>(g_tmplFn)(tmp) : nullptr;
    bool ok = false;
    if (guid) {
        if (dstSlot[0] != 0) {
            releaseRes(dstSlot);
            dstSlot[0] = 0;
            dstSlot[1] = 0;
        }
        if (assignRes(dstSlot, guid, 0u) && dstSlot[0] != 0) {
            reqLoad(dstSlot);
            ok = true;
        }
    }
    if (tmp[0] != 0) releaseTmp(tmp);
    return ok;
}

void ResolveDesiredRemoteAppearance(size_t idx, uint32_t localChar, uint8_t localCostume,
                                    uint8_t localWeaponSkins, uint32_t& outChar,
                                    uint8_t& outCostume, uint8_t& outWeaponSkins,
                                    bool* outVanillaFallback = nullptr) {
    auto& slot = g_slots[idx];
    outChar = localChar;
    outCostume = localCostume;
    outWeaponSkins = localWeaponSkins;
    {
        std::lock_guard<std::mutex> lock(g_stateMu);
        PlayerOutfitPayload unpacked{};
        if (slot.hasRemoteState &&
            UnpackPlayerOutfit(slot.remoteState.protoFlags, slot.remoteState.reserved, unpacked)) {
            outChar = unpacked.characterId;
            outCostume = unpacked.costumeId;
            if (unpacked.hasWeaponSkins) outWeaponSkins = unpacked.weaponSkinMask;
        }
    }
    // Never let solo-test force_p2_* INI values override real Steam P2P friends!
    if (!g_inRealP2P.load(std::memory_order_relaxed)) {
        const int forceChar = g_forceP2Char.load(std::memory_order_relaxed);
        const int forceCostume = g_forceP2Costume.load(std::memory_order_relaxed);
        if (forceChar >= 0) outChar = static_cast<uint32_t>(forceChar);
        if (forceCostume >= 0) outCostume = static_cast<uint8_t>(forceCostume);
    }
    outChar = SanitizeCharacterForEnv(outChar, outVanillaFallback);
}

void SpawnRemoteClone(size_t idx, void* pm, uint64_t p1Entity, uint64_t p1Impl, uint64_t callNo,
                      const float* explicitPos = nullptr, const float* explicitRot = nullptr,
                      bool isLiveOutfitSwap = false,
                      const PlayerOutfitPayload* explicitOutfit = nullptr,
                      void* customTmplSlot = nullptr, void* customFaceSlot = nullptr,
                      uint32_t customBaseChar = 0xFFFFFFFFu) {
    auto& slot = g_slots[idx];
    if (slot.spawnAttempted.exchange(true, std::memory_order_acq_rel)) return;
    if (!g_ctxFn || !g_tmplFn || !g_builderFn) return;
    void* ctx = reinterpret_cast<ContextFn>(g_ctxFn)(pm);
    void* tmpl = nullptr;

    uint32_t localChar = 0;
    uint8_t localCostume = 0;
    SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2264, localChar);
    SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x380, localCostume);
    const uint8_t localWeaponSkins = ReadPmWeaponSkinMask(pm);

    uint32_t targetChar = localChar;
    uint8_t targetCostume = localCostume;
    uint8_t targetWeaponSkins = localWeaponSkins;
    bool vanillaFallback = false;
    if (explicitOutfit) {
        targetChar = explicitOutfit->characterId;
        targetCostume = explicitOutfit->costumeId;
        if (explicitOutfit->hasWeaponSkins) targetWeaponSkins = explicitOutfit->weaponSkinMask;
        if (!g_inRealP2P.load(std::memory_order_relaxed)) {
            const int forceChar = g_forceP2Char.load(std::memory_order_relaxed);
            const int forceCostume = g_forceP2Costume.load(std::memory_order_relaxed);
            if (forceChar >= 0) targetChar = static_cast<uint32_t>(forceChar);
            if (forceCostume >= 0) targetCostume = static_cast<uint8_t>(forceCostume);
        }
        targetChar = SanitizeCharacterForEnv(targetChar, &vanillaFallback);
    } else {
        ResolveDesiredRemoteAppearance(idx, localChar, localCostume, localWeaponSkins,
                                       targetChar, targetCostume, targetWeaponSkins, &vanillaFallback);
    }
    if (vanillaFallback) {
        LogInfo("p2.spawn.vanilla_fallback slot=" + std::to_string(idx) +
                " safe_char=" + std::to_string(targetChar));
    }

    const uint32_t localBase = BaseCharOf(localChar);
    const bool useCustomTmpl = (customTmplSlot != nullptr) &&
                               IsSlotLoadedInMemory(reinterpret_cast<const uint64_t*>(customTmplSlot));
    const uint32_t actualBaseChar = useCustomTmpl
        ? ((customBaseChar <= 1u) ? customBaseChar : localBase)
        : localBase;
    const bool useCustomFace = useCustomTmpl && (customFaceSlot != nullptr) &&
                               IsSlotLoadedInMemory(reinterpret_cast<const uint64_t*>(customFaceSlot));

    tmpl = reinterpret_cast<TemplateFn>(g_tmplFn)(
        useCustomTmpl ? customTmplSlot : reinterpret_cast<uint8_t*>(pm) + 0x38);
    if (!ctx || !tmpl || !ReadableRange(reinterpret_cast<uintptr_t>(ctx), 1) ||
        !ReadableRange(reinterpret_cast<uintptr_t>(tmpl), 1)) {
        slot.spawnAttempted.store(false, std::memory_order_release);
        LogError("p2.spawn.abort slot=" + std::to_string(idx) + " reason=invalid_ctx_or_template");
        if (idx == 0 && !isLiveOutfitSwap) PostToast(L"NG4 Co-op · P2 生成失败（请在关卡内操作状态下按 F8）");
        return;
    }

    LogInfo("p2.spawn.char_model slot=" + std::to_string(idx) +
            " base_char=" + std::to_string(localChar) +
            " spawned_base=" + std::to_string(actualBaseChar) +
            " target_char=" + std::to_string(targetChar) +
            " target_costume=" + std::to_string(targetCostume) +
            " skins=0x" + std::to_string(targetWeaponSkins) +
            " real_cross_char=" + (useCustomTmpl ? "1" : "0"));

    // Temporarily swap pm+0x2264 and pm+0x48 (16-byte face ResourceSlot) around g_builderFn
    // when instantiating a real cross-character entity (e.g. Player_Ryu in Yakumo's chapter).
    uint32_t savedPmChar = localChar;
    bool swappedPmChar = false;
    uint64_t savedPmFace[2]{0, 0};
    bool swappedPmFace = false;
    const uintptr_t pmAddr = reinterpret_cast<uintptr_t>(pm);
    if (useCustomTmpl && actualBaseChar != localChar) {
        if (SafeWriteU32(pmAddr + 0x2264u, actualBaseChar)) {
            swappedPmChar = true;
        }
    }
    if (useCustomFace && WritableRange(pmAddr + 0x48u, 16u)) {
        std::memcpy(savedPmFace, reinterpret_cast<const void*>(pmAddr + 0x48u), 16u);
        std::memcpy(reinterpret_cast<void*>(pmAddr + 0x48u), customFaceSlot, 16u);
        swappedPmFace = true;
    }

    void* newEnt = reinterpret_cast<BuilderFn>(g_builderFn)(ctx, tmpl);

    // Unconditionally restore pm+0x48 and pm+0x2264 right after g_builderFn returns!
    if (swappedPmFace) {
        std::memcpy(reinterpret_cast<void*>(pmAddr + 0x48u), savedPmFace, 16u);
    }
    if (swappedPmChar) {
        SafeWriteU32(pmAddr + 0x2264u, savedPmChar);
    }

    const uint64_t newAddr = reinterpret_cast<uint64_t>(newEnt);
    if (!newEnt) {
        slot.spawnAttempted.store(false, std::memory_order_release);
        LogError("p2.spawn.abort slot=" + std::to_string(idx) + " reason=builder_returned_null");
        return;
    }
    uint64_t vt = 0;
    SafeRead(newAddr, vt);
    const bool entOk = (vt == g_moduleBase + kRvaEntityVtable);
    uint64_t rWrapper = 0, rImpl = 0;
    if (entOk) {
        void* beh = reinterpret_cast<GetBehaviorFn>(g_moduleBase + kRvaGetBehavior)(
            reinterpret_cast<uint8_t*>(newEnt) + 0xC0, 0);
        if (beh) {
            void* pl = reinterpret_cast<CastPlFn>(g_moduleBase + kRvaCastPl0000)(beh);
            rWrapper = reinterpret_cast<uint64_t>(pl);
            uint64_t wvt = 0;
            if (rWrapper && SafeRead(rWrapper, wvt) && wvt == g_moduleBase + kRvaPl0000WrapperVtable) {
                SafeRead(rWrapper + 0x28, rImpl);
            }
        }
    }
    float pos[4]{}, rot[4]{};
    if (explicitPos && explicitRot) {
        std::memcpy(pos, explicitPos, sizeof(pos));
        std::memcpy(rot, explicitRot, sizeof(rot));
        WriteEntityTransform(newAddr, pos, rot);
    } else if (ReadEntityTransform(p1Entity, pos, rot)) {
        static constexpr float kSlotOffsets[kMaxRemoteSlots] = {2.0f, -2.0f, 4.0f};
        pos[0] += (idx == 0) ? g_mirrorOffsetX.load(std::memory_order_relaxed) : kSlotOffsets[idx];
        WriteEntityTransform(newAddr, pos, rot);
    }
    slot.entity.store(newAddr, std::memory_order_release);
    slot.wrapper.store(rWrapper, std::memory_order_release);
    slot.impl.store(rImpl, std::memory_order_release);
    slot.spawnedForP1.store(p1Entity, std::memory_order_release);
    slot.peerAutoArmAt.store(0, std::memory_order_release);
    slot.spawnedBaseChar = actualBaseChar;
    if (useCustomTmpl) {
        slot.spawnedCharId = targetChar;
        slot.appliedCharId = targetChar;
        slot.spawnedCostumeId = 0;
        slot.appliedCostumeId = (targetCostume == 0u) ? 0u : 0xFFu;
        if (targetCostume == 0u) {
            // Ensure default real Player_Ryu / NewPlayer initializes DynaJoint cloth physics!
            slot.clothRefreshCountdown = 26;
        }
    } else {
        slot.spawnedCharId = localChar;
        slot.appliedCharId = localChar;
        slot.spawnedCostumeId = localCostume;
        slot.appliedCostumeId = (BaseCharOf(targetChar) == actualBaseChar && targetCostume == localCostume)
            ? localCostume : 0xFFu;
    }
    slot.appliedPmCostumeSeq = 0;
    slot.spawnedWeaponSkinMask = targetWeaponSkins;
    slot.outfitChangeSinceMs = 0;
    slot.needInitialSnap.store(true, std::memory_order_release);

    char buf[224]{};
    std::snprintf(buf, sizeof(buf),
                  "p2.spawn.done slot=%zu call=%llu ent=0x%llx impl=0x%llx ok=%d swap=%d real_cross=%d base=%u",
                  idx, static_cast<unsigned long long>(callNo),
                  static_cast<unsigned long long>(newAddr),
                  static_cast<unsigned long long>(rImpl),
                  entOk ? 1 : 0, isLiveOutfitSwap ? 1 : 0,
                  useCustomTmpl ? 1 : 0, actualBaseChar);
    LogInfo(buf);
    if (isLiveOutfitSwap) {
        ++g_liveOutfitSwaps;
        wchar_t tbuf[128]{};
        std::swprintf(tbuf, 128, L"NG4 Co-op · 队友 P%zu 已实时同步新服装/配装外观！", idx + 2);
        PostToast(tbuf);
    } else if (useCustomTmpl) {
        wchar_t tbuf[160]{};
        const wchar_t* chLabel = (actualBaseChar == 1u) ? L"隼龙" : L"八云";
        std::swprintf(tbuf, 160, L"NG4 Co-op · 队友 P%zu (%ls 完整骨架/招式) 已生成！约 1.5 秒后同步动作",
                      idx + 2, chLabel);
        PostToast(tbuf);
    } else {
        wchar_t tbuf[128]{};
        std::swprintf(tbuf, 128, L"NG4 Co-op · 队友 P%zu 已生成！约 1.5 秒后同步动作", idx + 2);
        PostToast(tbuf);
    }
    if (rImpl && p1Impl) {
        BootstrapRemoteSlot(idx, p1Impl, rImpl, callNo);
        if (isLiveOutfitSwap) {
            // Faster re-engage (~0.35s) during live mid-game costume swap.
            slot.overrideAtCall.store(callNo + 22, std::memory_order_release);
        }
    }
}

void RequestOrTickCrossCharSpawn(size_t idx, void* pm, uint64_t p1Entity, uint64_t p1Impl, uint64_t callNo) {
    auto& slot = g_slots[idx];
    if (slot.spawnAttempted.load(std::memory_order_relaxed)) return;
    uint32_t localChar = 0;
    uint8_t localCostume = 0;
    SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2264, localChar);
    SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x380, localCostume);
    const uint8_t localWeaponSkins = ReadPmWeaponSkinMask(pm);

    uint32_t targetChar = localChar;
    uint8_t targetCostume = localCostume;
    uint8_t targetWeaponSkins = localWeaponSkins;
    ResolveDesiredRemoteAppearance(idx, localChar, localCostume, localWeaponSkins,
                                   targetChar, targetCostume, targetWeaponSkins);
    const uint32_t localBase = BaseCharOf(localChar);
    const uint32_t targetBase = BaseCharOf(targetChar);

    if (targetBase == localBase) {
        slot.charStreamPendingSpawn = false;
        SpawnRemoteClone(idx, pm, p1Entity, p1Impl, callNo);
        return;
    }
    // Already streamed and verified loaded in RAM!
    if (slot.charStreamLoadedBase == targetBase && IsSlotLoadedInMemory(slot.customCharRes)) {
        slot.charStreamPendingSpawn = false;
        void* facePtr = IsSlotLoadedInMemory(slot.customCharFaceRes) ? slot.customCharFaceRes : nullptr;
        SpawnRemoteClone(idx, pm, p1Entity, p1Impl, callNo,
                         nullptr, nullptr, false, nullptr,
                         slot.customCharRes, facePtr, targetBase);
        return;
    }
    if (!slot.charStreamPendingSpawn || slot.charStreamTargetBase != targetBase) {
        const char* bodyTpl = (targetBase == 1u) ? "Player_Ryu" : "NewPlayer";
        const char* faceTpl = (targetBase == 1u) ? "Pl0500_NormalFace" : "NormalFace";
        const bool bodyReqOk = StartSlotResourceLoad(pm, bodyTpl, slot.customCharRes);
        StartSlotResourceLoad(pm, faceTpl, slot.customCharFaceRes);
        if (!bodyReqOk) {
            LogWarn("p2.char_stream.req_failed slot=" + std::to_string(idx) +
                    " target_base=" + std::to_string(targetBase) + " fallback=local_base");
            SpawnRemoteClone(idx, pm, p1Entity, p1Impl, callNo);
            return;
        }
        slot.charStreamPendingSpawn = true;
        slot.charStreamTargetBase = targetBase;
        slot.charStreamStartCall = callNo;
        slot.charStreamToasted = true;
        LogInfo("p2.char_stream.started slot=" + std::to_string(idx) +
                " target_base=" + std::to_string(targetBase) +
                " tpl=" + std::string(bodyTpl));
        const wchar_t* chLabel = (targetBase == 1u) ? L"隼龙" : L"八云";
        wchar_t tbuf[160]{};
        std::swprintf(tbuf, 160, L"NG4 Co-op · 正在异步加载 %ls 完整骨架与招式资源...", chLabel);
        PostToast(tbuf);
        return;
    }
    // Poll real in-RAM loaded pointer *(node + 0x120) != 0!
    const bool bodyReady = IsSlotLoadedInMemory(slot.customCharRes);
    const bool faceReady = IsSlotLoadedInMemory(slot.customCharFaceRes);
    if (bodyReady && (faceReady || callNo >= slot.charStreamStartCall + 45ull)) {
        slot.charStreamLoadedBase = targetBase;
        slot.charStreamPendingSpawn = false;
        LogInfo("p2.char_stream.ready slot=" + std::to_string(idx) +
                " target_base=" + std::to_string(targetBase) +
                " frames=" + std::to_string(callNo - slot.charStreamStartCall) +
                " face_ready=" + (faceReady ? "1" : "0"));
        SpawnRemoteClone(idx, pm, p1Entity, p1Impl, callNo,
                         nullptr, nullptr, false, nullptr,
                         slot.customCharRes, faceReady ? slot.customCharFaceRes : nullptr, targetBase);
    } else if (callNo >= slot.charStreamStartCall + 360ull) {
        slot.charStreamPendingSpawn = false;
        LogWarn("p2.char_stream.timeout slot=" + std::to_string(idx) +
                " target_base=" + std::to_string(targetBase) + " fallback=local_base");
        SpawnRemoteClone(idx, pm, p1Entity, p1Impl, callNo);
    }
}

bool CaptureInputTable(uint64_t table, InputFrame& out) {
    uint64_t begin = 0, end = 0;
    if (!SafeRead(table + 0x48, begin) || !SafeRead(table + 0x50, end)) return false;
    if (!begin || end < begin) return false;
    if (end - begin > 63ull * 24ull) end = begin + 63ull * 24ull;
    const uint64_t cnt = (end - begin) / 24ull;
    if (!cnt || !ReadableRange(begin, static_cast<size_t>(end - begin))) return false;

    uint64_t m[4]{0, 0, 0, 0};
    for (uint64_t i = 0; i < cnt && i < 63; ++i) {
        const auto* e = reinterpret_cast<const uint8_t*>(begin + i * 24ull);
        const uint64_t bit = 1ull << i;
        if (e[0x14]) m[0] |= bit;
        if (e[0x15]) m[1] |= bit;
        if (e[0x16]) m[2] |= bit;
        if (e[0x17]) m[3] |= bit;
    }
    float stick[3]{0.0f, 0.0f, 0.0f};
    SafeRead(table + 0x78, stick[0]);
    SafeRead(table + 0x80, stick[1]);
    SafeRead(table + 0x84, stick[2]);

    for (int k = 0; k < 4; ++k) out.actionMasks[k] = m[k];
    for (int k = 0; k < 3; ++k) out.moveStick[k] = stick[k];
    out.valid = true;
    return true;
}

bool InjectInputTable(uint64_t table, const InputFrame& in) {
    uint64_t begin = 0, end = 0;
    if (!SafeRead(table + 0x48, begin) || !SafeRead(table + 0x50, end)) return false;
    if (!begin || end < begin) return false;
    if (end - begin > 63ull * 24ull) end = begin + 63ull * 24ull;
    const uint64_t cnt = (end - begin) / 24ull;
    if (!cnt || !ReadableRange(begin, static_cast<size_t>(end - begin))) return false;

    uint64_t safeMasks[4]{
        in.actionMasks[0] & kBlockedP2ActionMask,
        in.actionMasks[1] & kBlockedP2ActionMask,
        in.actionMasks[2] & kBlockedP2ActionMask,
        in.actionMasks[3] & kBlockedP2ActionMask,
    };
    for (uint64_t i = 0; i < cnt && i < 63; ++i) {
        auto* e = reinterpret_cast<uint8_t*>(begin + i * 24ull);
        const uint64_t bit = 1ull << i;
        e[0x14] = (safeMasks[0] & bit) ? 1u : 0u;
        e[0x15] = (safeMasks[1] & bit) ? 1u : 0u;
        e[0x16] = (safeMasks[2] & bit) ? 1u : 0u;
        e[0x17] = (safeMasks[3] & bit) ? 1u : 0u;
    }
    SafeWriteF32(table + 0x78, in.moveStick[0]);
    SafeWriteF32(table + 0x80, in.moveStick[1]);
    SafeWriteF32(table + 0x84, in.moveStick[2]);
    return true;
}

int ZeroFlagVector(uint64_t table, uint64_t off) {
    uint64_t begin = 0, end = 0;
    if (!SafeRead(table + off, begin) || !SafeRead(table + off + 8, end)) return -1;
    if (!begin || end < begin) return -1;
    if (end - begin > 63ull * 24ull) end = begin + 63ull * 24ull;
    const uint64_t cnt = (end - begin) / 24ull;
    if (!cnt || !ReadableRange(begin, static_cast<size_t>(end - begin))) return -1;
    int nz = 0;
    for (uint64_t i = 0; i < cnt; ++i) {
        auto* e = reinterpret_cast<uint8_t*>(begin + i * 24ull);
        for (int k = 0; k < 4; ++k) {
            if (e[0x14 + k]) ++nz;
            e[0x14 + k] = 0;
        }
    }
    return nz;
}

// Pure read-only pointer chain from EmBaseImpl* -> Entity* (proven from 0xA1BA0).
uint64_t ResolveEntityFromEmImpl(uint64_t emImpl, bool& destroyedOut) {
    destroyedOut = false;
    if (!emImpl) return 0;
    uint64_t holder = 0, p1 = 0, p2 = 0, entity = 0, aux = 0;
    if (!SafeRead(emImpl + 0x40, holder) || !holder) return 0;
    if (!SafeRead(holder + 0x10, p1) || !p1) return 0;
    if (!SafeRead(p1, p2) || !p2) return 0;
    if (!SafeRead(p2 + 0x18, entity) || !entity) return 0;
    if (!SafeRead(entity + 0x750, aux) || !aux) return 0;
    uint8_t destroyed = 0;
    if (SafeRead(aux + 0x40, destroyed) && destroyed != 0) {
        destroyedOut = true;
    }
    return entity;
}

uint32_t ReadEnemyTypeId(uint64_t emImpl) {
    uint64_t cfgPtr = 0;
    uint32_t typeId = 0;
    if (SafeRead(emImpl + 0x8A8, cfgPtr) && cfgPtr) {
        SafeRead(cfgPtr + 0x370, typeId);
    }
    return typeId;
}

// Verified EmBaseImpl limb-cut flags (from 0x10D220..0x10D432 & 0xE5E50):
// 0=head/torso(+0x7314), 1=armA(+0x7311), 2=armB(+0x7310), 3=legA(+0x7317), 4=legB(+0x7316).
constexpr uint32_t kEmDelimbOffsets[5] = {0x7314u, 0x7311u, 0x7310u, 0x7317u, 0x7316u};

uint8_t ReadEnemyDelimbMask(uint64_t emImpl) {
    uint8_t bytes[8]{};
    if (!emImpl || !SafeRead(emImpl + 0x7310u, bytes)) return 0u;
    uint8_t mask = 0u;
    for (int b = 0; b < 5; ++b) {
        if (bytes[kEmDelimbOffsets[b] - 0x7310u] != 0u) {
            mask |= static_cast<uint8_t>(1u << b);
        }
    }
    return mask;
}

uint8_t ApplyEnemyDelimbMask(uint64_t emImpl, uint8_t targetMask, uint8_t& appliedMask) {
    if (!emImpl) return 0u;
    const uint8_t todo = static_cast<uint8_t>(targetMask & ~appliedMask & 0x1Fu);
    if (todo == 0u) return 0u;
    uint8_t newlyApplied = 0u;
    for (uint32_t b = 0; b < 5u; ++b) {
        const uint8_t bit = static_cast<uint8_t>(1u << b);
        if ((todo & bit) == 0u) continue;
        const uint64_t addr = emImpl + kEmDelimbOffsets[b];
        if (!WritableRange(addr, 1)) continue;
        uint8_t cur = 0u;
        if (SafeRead(addr, cur) && cur == 0u) {
            SafeWriteU8(addr, 1u);
            if (g_emDelimbVisualFn) {
                g_emDelimbVisualFn(reinterpret_cast<void*>(emImpl), b);
            }
            newlyApplied |= bit;
        }
        appliedMask |= bit;
    }
    return newlyApplied;
}

void TriggerNativeEnemyDeath(void* emImpl, uint64_t impl, uint32_t curActionState) {
    if (!emImpl || !impl) return;
    // Clear NG4's 1-HP survival clamp timer so ApplyHpDamage(999999, 0, 0) actually kills!
    SafeWriteF32(impl + 0x9AF0u, 0.0f);
    SafeWriteU32(impl + 0x3D0u, 0u);
    SafeWriteU32(impl + 0x5EE0u, 0u);
    if (g_emDamageTramp) {
        g_applyingRemoteDamage.store(true, std::memory_order_release);
        g_emDamageTramp(emImpl, 999999, 0, 0);
        g_applyingRemoteDamage.store(false, std::memory_order_release);
    }
    if (curActionState != 0x86u) {
        uint32_t flagsBe0 = 0u;
        if (SafeRead(impl + 0xBE0u, flagsBe0)) {
            SafeWriteU32(impl + 0xBE0u, flagsBe0 | 0x20000u);
        }
        uint64_t vt = 0, setStateAddr = 0;
        if (SafeRead(impl, vt) && vt && ReadableRange(vt + 0x98u, sizeof(uint64_t)) &&
            SafeRead(vt + 0x98u, setStateAddr) && setStateAddr) {
            reinterpret_cast<EmSetActionStateFn>(setStateAddr)(emImpl, 0x86u, 0u, 0u, 0u);
        }
    }
}

void ClearTrackedEnemies() {
    AcquireSRWLockExclusive(&g_enemyLock);
    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) g_enemies[i] = TrackedEnemy{};
    g_outboundEnemyDamages.clear();
    g_inboundEnemyDamages.clear();
    ReleaseSRWLockExclusive(&g_enemyLock);
}

TrackedEnemy* FindOrAllocEnemyLocked(uint64_t impl, uint64_t nowMs) {
    TrackedEnemy* emptySlot = nullptr;
    TrackedEnemy* oldestSlot = nullptr;
    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
        if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == impl) {
            return &g_enemies[i];
        }
        const uint64_t expireMs = g_enemies[i].destroyed ? 1800ull : 2500ull;
        const uint64_t refMs = g_enemies[i].destroyed && g_enemies[i].deadSinceMs
            ? g_enemies[i].deadSinceMs : g_enemies[i].lastSeenMs;
        if (!g_enemies[i].used && !emptySlot) {
            emptySlot = &g_enemies[i];
        } else if (g_enemies[i].used && (nowMs - refMs) > expireMs) {
            g_enemies[i] = TrackedEnemy{};
            if (!emptySlot) emptySlot = &g_enemies[i];
        } else if (g_enemies[i].used) {
            if (!oldestSlot || g_enemies[i].lastSeenMs < oldestSlot->lastSeenMs) {
                oldestSlot = &g_enemies[i];
            }
        }
    }
    TrackedEnemy* slot = emptySlot ? emptySlot : oldestSlot;
    if (!slot) return nullptr;
    *slot = TrackedEnemy{};
    slot->used = true;
    slot->impl = impl;
    slot->enemyKey = g_nextEnemyKey++;
    slot->firstSeenMs = nowMs;
    return slot;
}

float MinDistToRemoteSlots(const float pos[3]) {
    float best = 1e9f;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        const uint64_t rEnt = g_slots[i].entity.load(std::memory_order_relaxed);
        if (!rEnt) continue;
        float rPos[4]{}, rRot[4]{};
        if (ReadEntityTransform(rEnt, rPos, rRot)) {
            const float dx = rPos[0] - pos[0];
            const float dy = rPos[1] - pos[1];
            const float dz = rPos[2] - pos[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < best) best = d;
        }
    }
    return best;
}

// Host applies Guest's EnemyDamagePackets on the game thread with exact enemyKey
// matching, anti-double-damage dedupe, HUD bar sync, and delimb propagation.
void ApplyInboundGuestDamages() {
    if (!g_isNetHost.load(std::memory_order_relaxed)) return;
    if (EffectiveEnemySyncMode() < 1 || !g_emDamageTramp) return;

    for (int iter = 0; iter < 16; ++iter) {
        EnemyDamagePacket dmg{};
        uint64_t targetImpl = 0;
        uint8_t appliedDelimb = 0;
        bool skipDamage = false;
        const uint64_t nowMs = GetTickCount64();

        AcquireSRWLockExclusive(&g_enemyLock);
        if (g_inboundEnemyDamages.empty()) {
            ReleaseSRWLockExclusive(&g_enemyLock);
            return;
        }
        dmg = g_inboundEnemyDamages.front();
        g_inboundEnemyDamages.pop_front();

        TrackedEnemy* matched = nullptr;
        // Priority 1: exact persistent Host enemyKey match.
        if ((dmg.flags & kEnemyDmgFlagHasHostKey) != 0u && dmg.enemyKey != 0u) {
            for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                auto& e = g_enemies[i];
                if (!e.used || e.destroyed || !e.impl) continue;
                if (e.enemyKey == dmg.enemyKey) {
                    matched = &e;
                    break;
                }
            }
        }
        // Priority 2: closest live matching typeId within 12m (unbound fallback).
        if (!matched && dmg.actualLost > 0) {
            float bestDistSq = 12.0f * 12.0f;
            for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                auto& e = g_enemies[i];
                if (!e.used || e.destroyed || !e.alive || !e.impl || (nowMs - e.lastSeenMs) > 2000) continue;
                if (dmg.typeId != 0 && e.typeId != 0 && e.typeId != dmg.typeId) continue;
                float dsq = 0.0f;
                if ((dmg.flags & kEnemyDmgFlagHasPos) && e.hasPos) {
                    const float dx = e.pos[0] - dmg.pos[0];
                    const float dy = e.pos[1] - dmg.pos[1];
                    const float dz = e.pos[2] - dmg.pos[2];
                    dsq = dx * dx + dy * dy + dz * dz;
                }
                if (dsq < bestDistSq) {
                    bestDistSq = dsq;
                    matched = &e;
                }
            }
        }
        if (matched) {
            targetImpl = matched->impl;
            appliedDelimb = matched->appliedDelimbMask;
            // Anti-double-damage dedupe if Host's local P2 clone just landed a similar hit.
            if (matched->lastP2CloseHitMs != 0 && (nowMs - matched->lastP2CloseHitMs) <= 160ull) {
                const int32_t tol = (matched->lastP2CloseHitDmg / 3) > 40 ? (matched->lastP2CloseHitDmg / 3) : 40;
                const int32_t diff = dmg.actualLost > matched->lastP2CloseHitDmg
                    ? (dmg.actualLost - matched->lastP2CloseHitDmg)
                    : (matched->lastP2CloseHitDmg - dmg.actualLost);
                if (diff <= tol) {
                    skipDamage = true;
                    matched->lastP2CloseHitMs = 0;
                }
            }
        }
        ReleaseSRWLockExclusive(&g_enemyLock);

        if (targetImpl && ReadableRange(targetImpl + 0x3C8, 12)) {
            int32_t lost = 0;
            if (!skipDamage && dmg.actualLost > 0) {
                g_applyingRemoteDamage.store(true, std::memory_order_release);
                lost = g_emDamageTramp(
                    reinterpret_cast<void*>(targetImpl), dmg.actualLost, 0, 0);
                g_applyingRemoteDamage.store(false, std::memory_order_release);
                int32_t hpAfterTmp = 0;
                if (SafeRead(targetImpl + 0x3C8u, hpAfterTmp)) {
                    SafeWriteU32(targetImpl + 0x5EE0u, static_cast<uint32_t>(hpAfterTmp > 0 ? hpAfterTmp : 0));
                }
                if (lost > 0) {
                    const uint64_t cnt = ++g_remoteDamageApplied;
                    if (cnt <= 5 || (cnt % 15) == 0) {
                        char buf[192]{};
                        std::snprintf(buf, sizeof(buf),
                                      "enemy.remote_dmg_applied #%llu key=%u type=0x%x dmg=%d lost=%d",
                                      static_cast<unsigned long long>(cnt), dmg.enemyKey,
                                      dmg.typeId, dmg.actualLost, lost);
                        LogInfo(buf);
                    }
                }
            }
            // Authoritative Host kill on lethal Guest blow (even if hit dedupe skipped raw damage!).
            int32_t hpAfter = 0, extraBars = 0;
            uint32_t actionState = 0;
            SafeRead(targetImpl + 0x3C8u, hpAfter);
            SafeRead(targetImpl + 0x3D0u, extraBars);
            SafeRead(targetImpl + 0x140u, actionState);
            const bool guestLethal = (dmg.flags & kEnemyDmgFlagLethal) != 0u;
            const bool shouldKill = (hpAfter <= 0 && extraBars <= 0) ||
                                    (guestLethal && hpAfter <= 1 && extraBars <= 0);
            if (shouldKill) {
                TriggerNativeEnemyDeath(reinterpret_cast<void*>(targetImpl), targetImpl, actionState);
                AcquireSRWLockExclusive(&g_enemyLock);
                for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                    auto& e = g_enemies[i];
                    if (e.used && !e.destroyed && e.impl == targetImpl) {
                        e.alive = false;
                        e.hp = 0;
                        e.extraBars = 0;
                        e.forcedDeathTriggered = true;
                        if (e.deadSinceMs == 0) e.deadSinceMs = nowMs;
                        e.lastSeenMs = nowMs;
                        break;
                    }
                }
                ReleaseSRWLockExclusive(&g_enemyLock);
                g_enemyBatchUrgent.store(true, std::memory_order_release);
                char kbuf[192]{};
                std::snprintf(kbuf, sizeof(kbuf),
                              "enemy.remote_kill_applied key=%u type=0x%x hp_after=%d guest_lethal=%d",
                              dmg.enemyKey, dmg.typeId, hpAfter, guestLethal ? 1 : 0);
                LogInfo(kbuf);
            } else if (lost > 0) {
                g_enemyBatchUrgent.store(true, std::memory_order_release);
            }
            const uint8_t guestDelimb = static_cast<uint8_t>((dmg.flags >> kEnemyDmgDelimbShift) & 0x1Fu);
            if ((guestDelimb & ~appliedDelimb) != 0u) {
                uint8_t updatedApplied = appliedDelimb;
                if (ApplyEnemyDelimbMask(targetImpl, guestDelimb, updatedApplied) != 0u) {
                    AcquireSRWLockExclusive(&g_enemyLock);
                    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                        if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == targetImpl) {
                            g_enemies[i].appliedDelimbMask |= updatedApplied;
                            g_enemies[i].delimbMask |= updatedApplied;
                            break;
                        }
                    }
                    ReleaseSRWLockExclusive(&g_enemyLock);
                }
            }
        }
    }
}

// Hook 4: 0x144790 — EmBaseImpl::update.
extern "C" __attribute__((noinline)) void HookEmBaseUpdate(void* emImpl) {
    if (g_emUpdateTramp) g_emUpdateTramp(emImpl);
    if (!emImpl) return;
    // Solo fast-path: skip enemy entity/transform tracking & locking completely
    // when neither Steam P2P, Local UDP, nor F4 Enemy Radar is active.
    if (!g_inRealP2P.load(std::memory_order_relaxed) &&
        !g_localUdpActive.load(std::memory_order_relaxed) &&
        !g_enemyRadarHud.load(std::memory_order_relaxed)) {
        return;
    }
    const uint64_t impl = reinterpret_cast<uint64_t>(emImpl);
    const uint64_t nowMs = GetTickCount64();
    const uint64_t nowUs = NowMicros();
    ++g_enemyUpdates;

    struct EmHpBlock { int32_t hp; int32_t maxHp; int32_t extraBars; };
    EmHpBlock hpBlk{};
    uint32_t actionState = 0;
    SafeRead(impl + 0x3C8, hpBlk);
    const int32_t hp = hpBlk.hp;
    const int32_t maxHp = hpBlk.maxHp;
    const int32_t extraBars = hpBlk.extraBars;
    SafeRead(impl + 0x140, actionState);
    const uint32_t typeId = ReadEnemyTypeId(impl);
    const uint8_t localDelimb = ReadEnemyDelimbMask(impl);

    bool destroyed = false;
    const uint64_t entity = ResolveEntityFromEmImpl(impl, destroyed);
    float pos[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float rot[4]{0.0f, 0.0f, 0.0f, 1.0f};
    const bool hasPos = entity && !destroyed && ReadEntityTransform(entity, pos, rot);
    const bool alive = !destroyed && (hp > 0 || extraBars > 0);

    bool applyRemoteHp = false;
    bool triggerNativeDeath = false;
    int32_t remoteHp = hp;
    uint8_t remoteBars = static_cast<uint8_t>(extraBars > 0 ? (extraBars < 255 ? extraBars : 255) : 0);
    uint8_t targetDelimbMask = 0u;
    uint8_t prevAppliedDelimb = 0u;
    bool applyRemotePos = false;
    float targetPos[4]{pos[0], pos[1], pos[2], pos[3]};
    float targetRot[4]{rot[0], rot[1], rot[2], rot[3]};

    AcquireSRWLockExclusive(&g_enemyLock);
    TrackedEnemy* e = FindOrAllocEnemyLocked(impl, nowMs);
    if (e) {
        if (hasPos && e->hasPrevPos && nowUs > e->prevPosUs) {
            const float dtSec = static_cast<float>(nowUs - e->prevPosUs) * 1e-6f;
            if (dtSec > 0.001f && dtSec < 0.25f) {
                const float dx = pos[0] - e->pos[0];
                const float dy = pos[1] - e->pos[1];
                const float dz = pos[2] - e->pos[2];
                const float dLen = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dLen > 8.0f) {
                    e->vel[0] = e->vel[1] = e->vel[2] = 0.0f;
                } else {
                    auto clampV = [](float v) { return v > 25.0f ? 25.0f : (v < -25.0f ? -25.0f : v); };
                    e->vel[0] = clampV(e->vel[0] * 0.40f + (dx / dtSec) * 0.60f);
                    e->vel[1] = clampV(e->vel[1] * 0.40f + (dy / dtSec) * 0.60f);
                    e->vel[2] = clampV(e->vel[2] * 0.40f + (dz / dtSec) * 0.60f);
                }
            } else {
                e->vel[0] = e->vel[1] = e->vel[2] = 0.0f;
            }
        }
        e->entity = entity;
        e->typeId = typeId;
        e->hp = hp;
        e->maxHp = maxHp;
        e->actionState = actionState;
        e->extraBars = static_cast<uint8_t>(extraBars > 0 ? (extraBars < 255 ? extraBars : 255) : 0);
        e->delimbMask = localDelimb;
        e->appliedDelimbMask |= localDelimb;
        e->hasPos = hasPos;
        e->alive = alive;
        e->destroyed = destroyed;
        if (!alive) {
            if (e->deadSinceMs == 0) e->deadSinceMs = nowMs;
        } else {
            e->deadSinceMs = 0;
            e->forcedDeathTriggered = false;
        }
        if (hasPos) {
            std::memcpy(e->pos, pos, sizeof(pos));
            std::memcpy(e->rot, rot, sizeof(rot));
            e->prevPosUs = nowUs;
            e->hasPrevPos = true;
        }
        e->lastSeenMs = nowMs;
        prevAppliedDelimb = e->appliedDelimbMask;
    }

    // Guest persistent 1-to-1 binding to Host's authoritative enemyNetId:
    const int syncMode = EffectiveEnemySyncMode();
    if (e && !g_isNetHost.load(std::memory_order_relaxed) && syncMode > 0 && hasPos && !destroyed &&
        g_hasRemoteEnemyBatch && (nowMs - g_remoteEnemyBatchTickMs) <= 1500ull) {
        int bestIdx = -1;
        // 1) Try existing persistent boundHostKey first.
        if (e->boundHostKey != 0u) {
            for (uint16_t i = 0; i < g_remoteEnemyBatch.count && i < kMaxSyncedEnemies; ++i) {
                if (g_remoteEnemyBatch.entries[i].enemyKey == e->boundHostKey) {
                    bestIdx = static_cast<int>(i);
                    break;
                }
            }
            if (bestIdx < 0 && e->lastHostSeenMs != 0 && (nowMs - e->lastHostSeenMs) > 900ull) {
                e->boundHostKey = 0u;
            }
        }
        // 2) If unbound, bind to nearest unclaimed matching typeId (widened radii for arena sync).
        if (bestIdx < 0 && e->boundHostKey == 0u) {
            float bestDistSq = 65.0f * 65.0f;
            int unboundMatchCount = 0;
            int onlyUnboundIdx = -1;
            float onlyUnboundDistSq = 90.0f * 90.0f;
            for (uint16_t i = 0; i < g_remoteEnemyBatch.count && i < kMaxSyncedEnemies; ++i) {
                const auto& re = g_remoteEnemyBatch.entries[i];
                if ((re.flags & kEnemyFlagHasPos) == 0u) continue;
                if (typeId != 0 && re.typeId != 0 && re.typeId != typeId) continue;
                bool taken = false;
                for (size_t j = 0; j < kMaxTrackedEnemies; ++j) {
                    if (&g_enemies[j] == e) continue;
                    if (g_enemies[j].used && !g_enemies[j].destroyed &&
                        g_enemies[j].boundHostKey == re.enemyKey) {
                        taken = true;
                        break;
                    }
                }
                if (taken) continue;
                const float dx = re.pos[0] - pos[0];
                const float dy = re.pos[1] - pos[1];
                const float dz = re.pos[2] - pos[2];
                const float dsq = dx * dx + dy * dy + dz * dz;
                if (typeId != 0 && re.typeId == typeId && dsq < 90.0f * 90.0f) {
                    ++unboundMatchCount;
                    onlyUnboundIdx = static_cast<int>(i);
                    onlyUnboundDistSq = dsq;
                }
                if (dsq < bestDistSq) {
                    bestDistSq = dsq;
                    bestIdx = static_cast<int>(i);
                }
            }
            if (bestIdx < 0 && unboundMatchCount == 1 && onlyUnboundDistSq < 90.0f * 90.0f) {
                bestIdx = onlyUnboundIdx;
            }
            if (bestIdx >= 0) {
                e->boundHostKey = g_remoteEnemyBatch.entries[bestIdx].enemyKey;
            }
        }
        if (bestIdx >= 0) {
            e->lastHostSeenMs = nowMs;
            const auto& best = g_remoteEnemyBatch.entries[bestIdx];
            const bool hostDead = (best.hp <= 0 && best.extraBars == 0 && (best.flags & kEnemyFlagAlive) == 0u);
            if (hostDead) {
                if (alive || !e->forcedDeathTriggered) {
                    triggerNativeDeath = true;
                    e->forcedDeathTriggered = true;
                }
            } else {
                const bool recentLocalHit = (e->lastLocalHitMs != 0 && (nowMs - e->lastLocalHitMs) < 280ull);
                const bool hostLowerOrEqual = (best.hp <= hp && best.extraBars <= remoteBars) ||
                                              (best.extraBars < remoteBars);
                if (!recentLocalHit || hostLowerOrEqual) {
                    if (best.hp != hp || best.extraBars != remoteBars) {
                        applyRemoteHp = true;
                        remoteHp = best.hp;
                        remoteBars = best.extraBars;
                    }
                }
            }
            const uint8_t hostDelimb = static_cast<uint8_t>((best.flags >> kEnemyDelimbShift) & 0x1Fu);
            if ((hostDelimb & ~e->appliedDelimbMask) != 0u) {
                targetDelimbMask = hostDelimb;
            }
            if (syncMode >= 2 && !hostDead && best.hp > 0) {
                float ageSec = 0.0f;
                if (g_remoteEnemyBatchRxUs != 0 && nowUs > g_remoteEnemyBatchRxUs) {
                    ageSec = static_cast<float>(nowUs - g_remoteEnemyBatchRxUs) * 1e-6f;
                    if (ageSec > 0.050f) ageSec = 0.050f;
                }
                const float ex = best.pos[0] + ((best.flags & kEnemyFlagHasVel) ? best.vel[0] * ageSec : 0.0f);
                const float ey = best.pos[1] + ((best.flags & kEnemyFlagHasVel) ? best.vel[1] * ageSec : 0.0f);
                const float ez = best.pos[2] + ((best.flags & kEnemyFlagHasVel) ? best.vel[2] * ageSec : 0.0f);
                const float dx = ex - pos[0];
                const float dy = ey - pos[1];
                const float dz = ez - pos[2];
                const float absDy = std::fabs(dy);
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist > 2.8f || absDy > 1.8f) {
                    targetPos[0] = ex;
                    targetPos[1] = ey;
                    targetPos[2] = ez;
                    applyRemotePos = true;
                } else if (dist > 0.06f || absDy > 0.06f) {
                    const float alpha = dist > 0.8f ? 0.65f : 0.45f;
                    targetPos[0] = pos[0] + dx * alpha;
                    targetPos[1] = pos[1] + dy * alpha;
                    targetPos[2] = pos[2] + dz * alpha;
                    applyRemotePos = true;
                }
                float hostRot[4]{};
                YawToQuat(best.yaw, hostRot);
                const float rotDot = std::fabs(rot[0] * hostRot[0] + rot[1] * hostRot[1] +
                                               rot[2] * hostRot[2] + rot[3] * hostRot[3]);
                if (rotDot < 0.996f) {
                    NlerpQuat(rot, hostRot, 0.55f, targetRot);
                    applyRemotePos = true;
                }
            }
        }
    }
    // Guest Arena-Gate Straggler Cleanup: ONLY clean up enemies that existed BEFORE
    // Host cleared the wave and were bound or damaged (never wipe newly spawned waves!).
    if (e && !g_isNetHost.load(std::memory_order_relaxed) && syncMode > 0 &&
        alive && !destroyed && !triggerNativeDeath &&
        g_remoteBattleCleared.load(std::memory_order_relaxed) &&
        g_remoteHostAliveEnemies.load(std::memory_order_relaxed) == 0u) {
        const uint64_t clrAt = g_remoteBattleClearedAtMs.load(std::memory_order_relaxed);
        if (clrAt != 0 && nowMs >= clrAt + 800ull && nowMs <= clrAt + 2200ull &&
            e->firstSeenMs != 0 && e->firstSeenMs < clrAt &&
            (e->boundHostKey != 0u || (e->maxHp > 0 && e->hp < e->maxHp))) {
            bool inArenaRange = true;
            if (hasPos && g_remoteHasHostPos.load(std::memory_order_relaxed)) {
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                {
                    std::lock_guard<std::mutex> lock(g_remoteHostPosMu);
                    hx = g_remoteHostPos[0]; hy = g_remoteHostPos[1]; hz = g_remoteHostPos[2];
                }
                const float dx = pos[0] - hx, dy = pos[1] - hy, dz = pos[2] - hz;
                inArenaRange = (dx * dx + dy * dy + dz * dz) <= (45.0f * 45.0f);
            }
            if (inArenaRange && !e->forcedDeathTriggered) {
                triggerNativeDeath = true;
                e->forcedDeathTriggered = true;
                g_arenaStragglerCleanups.fetch_add(1u, std::memory_order_relaxed);
                char sbuf[160]{};
                std::snprintf(sbuf, sizeof(sbuf),
                              "encounter.guest_straggler_cleared type=0x%x seq=%u",
                              typeId,
                              static_cast<unsigned>(g_remoteBattleClearSeq.load(std::memory_order_relaxed)));
                LogInfo(sbuf);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_enemyLock);

    if (triggerNativeDeath && !destroyed) {
        TriggerNativeEnemyDeath(emImpl, impl, actionState);
        ++g_enemySyncApplied;
    } else if (applyRemoteHp && !destroyed) {
        SafeWriteU32(impl + 0x3C8u, static_cast<uint32_t>(remoteHp));
        SafeWriteU32(impl + 0x5EE0u, static_cast<uint32_t>(remoteHp > 0 ? remoteHp : 0));
        SafeWriteU32(impl + 0x3D0u, static_cast<uint32_t>(remoteBars));
        ++g_enemySyncApplied;
    }
    if (targetDelimbMask != 0u && !destroyed) {
        uint8_t updatedApplied = prevAppliedDelimb;
        if (ApplyEnemyDelimbMask(impl, targetDelimbMask, updatedApplied) != 0u) {
            AcquireSRWLockExclusive(&g_enemyLock);
            for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == impl) {
                    g_enemies[i].appliedDelimbMask |= updatedApplied;
                    g_enemies[i].delimbMask |= updatedApplied;
                    break;
                }
            }
            ReleaseSRWLockExclusive(&g_enemyLock);
            ++g_enemySyncApplied;
        }
    }
    if (applyRemotePos && entity && !destroyed) {
        WriteEntityTransform(entity, targetPos, targetRot);
        ++g_enemySyncApplied;
    }
}

// Hook 5: 0x144500 — EmBaseImpl::ApplyHpDamage.
extern "C" __attribute__((noinline)) int32_t HookEmApplyDamage(
    void* emImpl, int32_t rawDmg, int32_t atkPow, uint8_t keepAtLeast1Hp) {
    const uint64_t impl = reinterpret_cast<uint64_t>(emImpl);
    int32_t hpBefore = 0;
    if (impl) SafeRead(impl + 0x3C8, hpBefore);

    const bool isHostPre = g_isNetHost.load(std::memory_order_relaxed);
    const bool applyingRemotePre = g_applyingRemoteDamage.load(std::memory_order_relaxed);
    const int syncModePre = EffectiveEnemySyncMode();
    const uint64_t preNowMs = GetTickCount64();

    // Guest Host-Authoritative Kill Gate + Unbound-Wave Progression Lock:
    // - Bound enemies: hold at 1 HP until Host confirms death (~1 RTT), 700ms failsafe.
    // - Unbound enemies while Host has 0 active enemies (Guest ran ahead!): lock at 1 HP
    //   with NO bypass so Guest can NEVER solo-clear a future wave / airship ahead of Host!
    uint8_t effectiveKeep1 = keepAtLeast1Hp;
    bool gatedAt1Hp = false;
    bool blockedAheadOfHost = false;
    if (impl && !isHostPre && !applyingRemotePre && syncModePre >= 1) {
        uint32_t boundKeyPre = 0;
        uint64_t heldSincePre = 0;
        uint16_t hostTotalActivePre = 0;
        bool freshBatchPre = false;
        AcquireSRWLockShared(&g_enemyLock);
        freshBatchPre = g_hasRemoteEnemyBatch && (preNowMs - g_remoteEnemyBatchTickMs) <= 1500ull;
        hostTotalActivePre = g_remoteEnemyBatch.totalActive;
        for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
            if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == impl) {
                boundKeyPre = g_enemies[i].boundHostKey;
                heldSincePre = g_enemies[i].heldAt1HpSinceMs;
                break;
            }
        }
        ReleaseSRWLockShared(&g_enemyLock);
        if (freshBatchPre) {
            if (boundKeyPre != 0u) {
                if (hpBefore > 1 || (heldSincePre != 0 && (preNowMs - heldSincePre) < 700ull)) {
                    effectiveKeep1 = 1u;
                    gatedAt1Hp = true;
                }
            } else if (hostTotalActivePre == 0u) {
                effectiveKeep1 = 1u;
                blockedAheadOfHost = true;
                const uint64_t prevToast = g_lastAheadLockToastMs.load(std::memory_order_relaxed);
                if (preNowMs - prevToast >= 5000ull &&
                    g_lastAheadLockToastMs.exchange(preNowMs) == prevToast) {
                    PostToast(L"NG4 Co-op · 房主尚未进入此战区，请等待房主到达后同步开战！");
                }
            }
        }
    }

    const int32_t actualLost = g_emDamageTramp
        ? g_emDamageTramp(emImpl, rawDmg, atkPow, effectiveKeep1)
        : 0;

    if (!impl) return actualLost;
    int32_t hpAfter = 0, maxHp = 0, extraBars = 0;
    SafeRead(impl + 0x3C8, hpAfter);
    SafeRead(impl + 0x3CC, maxHp);
    SafeRead(impl + 0x3D0, extraBars);
    const uint32_t typeId = ReadEnemyTypeId(impl);
    const uint8_t localDelimb = ReadEnemyDelimbMask(impl);

    if (actualLost > 0 || rawDmg > 0) {
        const uint64_t hits = ++g_enemyHitEvents;
        if (actualLost > 0) {
            g_enemyTotalDamage.fetch_add(static_cast<uint64_t>(actualLost), std::memory_order_relaxed);
        }
        g_lastHitTypeId.store(typeId, std::memory_order_relaxed);
        g_lastHitActualDmg.store(actualLost > 0 ? actualLost : rawDmg, std::memory_order_relaxed);
        g_lastHitHpAfter.store(hpAfter, std::memory_order_relaxed);

        float enemyPosSnap[3]{0.0f, 0.0f, 0.0f};
        bool haveEnemyPosSnap = false;
        uint32_t boundHostKeySnap = 0;
        {
            AcquireSRWLockShared(&g_enemyLock);
            for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
                if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == impl) {
                    if (g_enemies[i].hasPos) {
                        enemyPosSnap[0] = g_enemies[i].pos[0];
                        enemyPosSnap[1] = g_enemies[i].pos[1];
                        enemyPosSnap[2] = g_enemies[i].pos[2];
                        haveEnemyPosSnap = true;
                    }
                    boundHostKeySnap = g_enemies[i].boundHostKey;
                    break;
                }
            }
            ReleaseSRWLockShared(&g_enemyLock);
        }
        const float minRemoteDist = haveEnemyPosSnap ? MinDistToRemoteSlots(enemyPosSnap) : 1e9f;

        const bool isLethalHit = (hpAfter <= 0) ||
                                 (gatedAt1Hp && hpAfter <= 1 && extraBars <= 0 &&
                                  (hpBefore - rawDmg <= 0 || hpBefore <= 1));

        EnemyDamagePacket pkt{};
        pkt.typeId = typeId;
        pkt.rawDamage = rawDmg;
        pkt.attackPower = atkPow;
        pkt.actualLost = actualLost;
        pkt.hpAfter = hpAfter;
        pkt.maxHp = maxHp;
        if (isLethalHit) pkt.flags |= kEnemyDmgFlagLethal;
        pkt.flags |= (static_cast<uint32_t>(localDelimb & 0x1Fu) << kEnemyDmgDelimbShift);

        const bool isHostNow = g_isNetHost.load(std::memory_order_relaxed);
        const bool applyingRemoteNow = g_applyingRemoteDamage.load(std::memory_order_relaxed);

        if (isHostNow && hpAfter <= 0) {
            g_enemyBatchUrgent.store(true, std::memory_order_release);
        }

        AcquireSRWLockExclusive(&g_enemyLock);
        const uint64_t nowMs = GetTickCount64();
        float p1Dist = 1e9f;
        if (haveEnemyPosSnap && g_hasP1Pos) {
            const float dx = enemyPosSnap[0] - g_lastP1Pos[0];
            const float dy = enemyPosSnap[1] - g_lastP1Pos[1];
            const float dz = enemyPosSnap[2] - g_lastP1Pos[2];
            p1Dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        bool sendHeld1HpLethal = false;
        TrackedEnemy* e = FindOrAllocEnemyLocked(impl, nowMs);
        if (e) {
            e->hp = hpAfter;
            e->maxHp = maxHp;
            e->typeId = typeId;
            e->delimbMask |= localDelimb;
            ++e->hitsTaken;
            e->lastSeenMs = nowMs;
            if (!isHostNow) {
                e->lastLocalHitMs = nowMs;
                e->localHitExpectedHp = hpAfter;
                if (gatedAt1Hp && hpAfter <= 1 && extraBars <= 0) {
                    if (e->heldAt1HpSinceMs == 0) e->heldAt1HpSinceMs = nowMs;
                    if (actualLost == 0 && rawDmg > 0 && (nowMs - e->last1HpLethalTxMs) >= 120ull) {
                        e->last1HpLethalTxMs = nowMs;
                        sendHeld1HpLethal = true;
                        pkt.actualLost = rawDmg > 0 ? rawDmg : 1;
                    }
                } else if (hpAfter > 1) {
                    e->heldAt1HpSinceMs = 0;
                }
            }
            if (isHostNow && actualLost > 0 && !applyingRemoteNow &&
                p1Dist > 5.5f && minRemoteDist < 4.5f && p1Dist > minRemoteDist + 2.0f) {
                e->lastP2CloseHitMs = nowMs;
                e->lastP2CloseHitDmg = actualLost;
            }
            if (!isHostNow && boundHostKeySnap != 0u) {
                pkt.enemyKey = boundHostKeySnap;
                pkt.flags |= kEnemyDmgFlagHasHostKey;
            } else if (!isHostNow && e->boundHostKey != 0u) {
                pkt.enemyKey = e->boundHostKey;
                pkt.flags |= kEnemyDmgFlagHasHostKey;
            } else {
                pkt.enemyKey = e->enemyKey;
            }
            if (e->hasPos) {
                pkt.pos[0] = e->pos[0];
                pkt.pos[1] = e->pos[1];
                pkt.pos[2] = e->pos[2];
                pkt.flags |= kEnemyDmgFlagHasPos;
            }
        }
        // Only forward genuine local hits (suppress remote-damage echo, Guest phantom P2 hits,
        // and unbound hits when Guest ran ahead into a zone Host hasn't spawned yet):
        const bool isGuestPhantomEcho = (!isHostNow && haveEnemyPosSnap &&
                                         p1Dist > 6.5f && minRemoteDist < 4.5f &&
                                         p1Dist > minRemoteDist + 2.5f);
        if ((actualLost > 0 || sendHeld1HpLethal) && !applyingRemoteNow &&
            !isGuestPhantomEcho && !blockedAheadOfHost) {
            if (g_outboundEnemyDamages.size() >= 32) g_outboundEnemyDamages.pop_front();
            g_outboundEnemyDamages.push_back(pkt);
        }
        ReleaseSRWLockExclusive(&g_enemyLock);

        if (hits <= 5 || (hits % 10) == 0 || hpAfter <= 0) {
            char buf[224]{};
            std::snprintf(buf, sizeof(buf),
                          "enemy.hit #%llu key=%u type=0x%x raw=%d actual=%d hp=%d->%d/%d delimb=0x%x%s",
                          static_cast<unsigned long long>(hits), pkt.enemyKey, typeId,
                          rawDmg, actualLost, hpBefore, hpAfter, maxHp,
                          static_cast<unsigned>(localDelimb),
                          isGuestPhantomEcho ? " [filtered_phantom]" : "");
            LogInfo(buf);
        }
    }
    return actualLost;
}

// Hook 6: 0x13E3F0 — EmBaseImpl::~EmBaseImpl.
extern "C" __attribute__((noinline)) void HookEmBaseDtor(void* emImpl) {
    if (emImpl) {
        const uint64_t impl = reinterpret_cast<uint64_t>(emImpl);
        const bool isHostNow = g_isNetHost.load(std::memory_order_relaxed);
        const uint64_t nowMs = GetTickCount64();
        AcquireSRWLockExclusive(&g_enemyLock);
        for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
            if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].impl == impl) {
                if (isHostNow) {
                    // Keep a death tombstone for ~1.5s so Guests reliably receive the kill!
                    g_enemies[i].alive = false;
                    g_enemies[i].hp = 0;
                    g_enemies[i].extraBars = 0;
                    g_enemies[i].destroyed = true;
                    g_enemies[i].impl = 0;
                    if (g_enemies[i].deadSinceMs == 0) g_enemies[i].deadSinceMs = nowMs;
                    g_enemies[i].lastSeenMs = nowMs;
                    g_enemyBatchUrgent.store(true, std::memory_order_release);
                } else {
                    g_enemies[i] = TrackedEnemy{};
                }
                break;
            }
        }
        ReleaseSRWLockExclusive(&g_enemyLock);
    }
    if (g_emDtorTramp) g_emDtorTramp(emImpl);
}

// Hook 0: 0x571E50 — Pl0000Impl::update (NOT hooked by Playable Ayane!).
// 1. Virtualizes shared WeaponKeybindManager (+0x218 page, +0x21C slot) per player.
// 2. Guards P1's shared global CameraController (0x6284F0) lock-on/camera fields so
//    P2..P4 can NEVER clobber P1's lock-on target or cause lock-on twitching!
extern "C" __attribute__((noinline)) void HookPl0000Update(void* playerImpl) {
    const uint64_t self = reinterpret_cast<uint64_t>(playerImpl);
    const uint64_t p1 = g_p1Impl.load(std::memory_order_relaxed);
    const bool isP1 = p1 && self == p1;
    const int slotIdx = isP1 ? -1 : FindSlotByImpl(self);

    if (!isP1 && slotIdx < 0) {
        if (g_plUpdateTramp) g_plUpdateTramp(playerImpl);
        return;
    }

    AcquireSRWLockExclusive(&g_wkmLock);
    const uint64_t wkm = ResolveWeaponKeybindManager(playerImpl);
    if (isP1) {
        if (g_plUpdateTramp) g_plUpdateTramp(playerImpl);
        if (wkm) {
            SafeRead(wkm + 0x218, g_p1WeaponPage);
            SafeRead(wkm + 0x21C, g_p1WeaponSlot);
        }
        ReleaseSRWLockExclusive(&g_wkmLock);
        return;
    }

    auto& slot = g_slots[slotIdx];
    const bool rmtDowned = slot.remoteDowned.load(std::memory_order_relaxed);
    auto enforceRemoteHp = [&]() {
        if (!slot.overrideOn.load(std::memory_order_acquire) || rmtDowned) return;
        const int32_t rawAuth = slot.remoteAuthHp.load(std::memory_order_relaxed);
        const int32_t authHp = rawAuth > 0 ? rawAuth : 1;
        const int32_t rawMax = slot.remoteAuthMaxHp.load(std::memory_order_relaxed);
        const int32_t authMax = rawMax > authHp ? rawMax : authHp;
        SafeWriteU32(self + 0x3C8u, static_cast<uint32_t>(authHp));
        SafeWriteU32(self + 0x3CCu, static_cast<uint32_t>(authMax));
        SafeWriteU32(self + 0x6C60u, static_cast<uint32_t>(authHp));
        SafeWriteU32(self + 0x6C64u, static_cast<uint32_t>(authHp));
        uint32_t flagsB98 = 0;
        if (SafeRead(self + 0xB98u, flagsB98) && (flagsB98 & 0x10000u) != 0) {
            SafeWriteU32(self + 0xB98u, flagsB98 & ~0x10000u);
        }
    };
    enforceRemoteHp();
    uint8_t savedPage = 0;
    uint32_t savedSlot = 0xDu;
    bool swapped = false;
    if (wkm && slot.overrideOn.load(std::memory_order_acquire)) {
        if (SafeRead(wkm + 0x218, savedPage) && SafeRead(wkm + 0x21C, savedSlot)) {
            if (slot.weaponSyncPending.exchange(false, std::memory_order_acq_rel)) {
                slot.weaponPage = savedPage;
                slot.weaponSlot = savedSlot;
            }
            SafeWriteU8(wkm + 0x218, slot.weaponPage);
            SafeWriteU32(wkm + 0x21C, slot.weaponSlot);
            swapped = true;
            ++g_wkmSwaps;
        }
    }

    // Lock-On Camera Guard: snapshot P1's global CameraController before remote tick!
    const uint64_t cam = g_blockP2Camera.load(std::memory_order_relaxed)
        ? g_cameraCtrl.load(std::memory_order_relaxed) : 0;
    CameraLockOnSnapshot camSnap{};
    if (cam) SnapshotCameraLockOn(cam, camSnap);

    // Virtualize pm+0x2264 so real cross-char Player_Ryu / NewPlayer ticks see their own base char ID!
    const uintptr_t pmAddr = g_lastPlayerManager.load(std::memory_order_relaxed);
    uint32_t savedPmChar = 0;
    bool swappedPmChar = false;
    if (pmAddr && SafeRead(pmAddr + 0x2264u, savedPmChar) && savedPmChar != slot.spawnedBaseChar) {
        if (SafeWriteU32(pmAddr + 0x2264u, slot.spawnedBaseChar)) {
            swappedPmChar = true;
        }
    }

    g_inRemotePlUpdate = true;
    if (g_plUpdateTramp) g_plUpdateTramp(playerImpl);
    g_inRemotePlUpdate = false;

    if (swappedPmChar) {
        SafeWriteU32(pmAddr + 0x2264u, savedPmChar);
    }

    enforceRemoteHp();

    if (camSnap.valid) {
        RestoreCameraLockOn(cam, camSnap);
        ++g_camGuardedP2;
    }
    if (swapped) {
        SafeRead(wkm + 0x218, slot.weaponPage);
        SafeRead(wkm + 0x21C, slot.weaponSlot);
        SafeWriteU8(wkm + 0x218, savedPage);
        SafeWriteU32(wkm + 0x21C, savedSlot);
    }
    ReleaseSRWLockExclusive(&g_wkmLock);
}

// Hook 8: 0x60C650 — Pl0000Impl Lock-On sub-update (skip for P2..P4!).
extern "C" __attribute__((noinline)) void HookPlLockOn60C650(void* playerImpl) {
    if (FindSlotByImpl(reinterpret_cast<uint64_t>(playerImpl)) >= 0 &&
        g_blockP2LockOnUi.load(std::memory_order_relaxed)) {
        ++g_lockOnUiSkippedP2;
        return;
    }
    if (g_plLockOnTramp) g_plLockOnTramp(playerImpl);
}

// Hook 8b: 0x576C10 — Pl0000Impl Lock-On Reticle & SFX driver (ONLY caller of
// LockOnManager 0xB75F40/0xB75F80/0xB75FA0 in the entire game! Skip for P2..P4
// so remote players never flicker P1's lock-on reticle or trigger lock-on SFX!).
extern "C" __attribute__((noinline)) void HookPlLockOnCursor576C10(void* playerImpl) {
    if (FindSlotByImpl(reinterpret_cast<uint64_t>(playerImpl)) >= 0 &&
        g_blockP2LockOnUi.load(std::memory_order_relaxed)) {
        ++g_lockOnUiSkippedP2;
        return;
    }
    if (g_plLockOnCursorTramp) g_plLockOnCursorTramp(playerImpl);
}

// Hook 9: 0xE32C70 — HudManager::TriggerHudEvent (skip UI/SFX alerts triggered by P2..P4!).
extern "C" __attribute__((noinline)) void HookHudEventE32C70(void* hudMgr, int32_t eventId, int32_t arg) {
    if (g_inRemotePlUpdate && g_blockP2LockOnUi.load(std::memory_order_relaxed)) {
        ++g_lockOnUiSkippedP2;
        return;
    }
    if (g_hudEventTramp) g_hudEventTramp(hudMgr, eventId, arg);
}

// Hook 10: 0xEBB830 — TitleMenuItem::GetAction (physical native menu gate, zero DINPUT8 conflict!).
// 0xEB8EE0 tail-jumps into 0xEBB830 when TitleScene dispatches a confirmed button.
// When locked (Guest in room, or Host before all members Ready), blocks Story /
// Continue / Challenge / Training launch while keeping Options & Exit functional,
// and cleanly bounces TitleMenu back to interactive state 2 so the cursor never freezes!
extern "C" __attribute__((noinline)) int32_t HookTitleMenuAction(void* titleMenuItem) {
    const int32_t act = g_titleActionTramp ? g_titleActionTramp(titleMenuItem) : 0;
    if (act <= 0) return act;
    if (!g_enableUiMenuLock.load(std::memory_order_relaxed) ||
        !g_uiMenuLocked.load(std::memory_order_acquire)) {
        return act;
    }
    // Ignore hover/tooltip internal calls from 0xEBA000..0xEBB800; only gate Confirm dispatch!
    const uintptr_t retAddr = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (g_moduleBase &&
        retAddr >= g_moduleBase + 0xEBA000u &&
        retAddr < g_moduleBase + 0xEBB800u) {
        return act;
    }
    // Always allow Options / System / Credits / Legal / Quit (actions 12, 13, 14, 15, 16, 18)
    // so the player is never trapped.
    if (act == 12 || act == 13 || act == 14 || act == 15 || act == 16 || act == 18) return act;
    // In Guest Auto-Entry Test Mode, allow Chapter Challenge (action 5) so Guest
    // can load their own save & open the native Sortie/Loadout UI!
    if (act == 5 && g_guestAutoEntryActive.load(std::memory_order_acquire)) {
        return act;
    }
    // Block ALL gameplay / campaign / challenge / Purgatory(8) / Abyss(9) / Training(10) / Rouge launch actions!
    if ((act >= 2 && act <= 6) || act == 8 || act == 9 || act == 10 || act == 17 || (act >= 20 && act <= 23)) {
        // Cleanly bounce parent TitleMenu (and item) from Confirmed state 4 back to Active state 2.
        const uintptr_t itemAddr = reinterpret_cast<uintptr_t>(titleMenuItem);
        if (itemAddr && g_moduleBase) {
            uint32_t itemState = 0;
            if (SafeRead(itemAddr + 0x200, itemState) && itemState == 4u) {
                SafeWriteU32(itemAddr + 0x200, 2u);
                SafeWriteU32(itemAddr + 0x208, 0xFFFFFFFFu);
                SafeWriteU32(itemAddr + 0x20C, 0u);
            }
            const uint64_t expectedVt = g_moduleBase + kRvaTitleMenuVtable;
            for (uintptr_t idx = 0; idx < 9; ++idx) {
                const uintptr_t delta = 0x2C0u + idx * 0xDB8u;
                if (itemAddr <= delta) break;
                const uintptr_t candTm = itemAddr - delta;
                uint64_t vt = 0;
                if (SafeRead(candTm, vt) && vt == expectedVt) {
                    uint32_t tmState = 0;
                    if (SafeRead(candTm + 0x200, tmState) && tmState == 4u) {
                        SafeWriteU32(candTm + 0x200, 2u);
                        SafeWriteU32(candTm + 0x208, 0xFFFFFFFFu);
                        SafeWriteU32(candTm + 0x20C, 0u);
                    }
                    break;
                }
            }
        }
        const uint64_t cnt = ++g_uiMenuBlocks;
        const uint64_t now = GetTickCount64();
        const uint64_t prev = g_lastUiLockToastMs.load(std::memory_order_relaxed);
        if (now - prev >= 1200 && g_lastUiLockToastMs.exchange(now) == prev) {
            std::wstring reason;
            {
                std::lock_guard<std::mutex> lock(g_uiLockReasonMu);
                reason = g_uiLockReason;
            }
            if (reason.empty()) reason = L"请按 Insert 打开大厅完成全员准备后解锁";
            PostToast(L"🔒 联机门禁已拦截：" + reason);
            LogInfo("ui_gate.blocked count=" + std::to_string(cnt) +
                    " action=" + std::to_string(act));
        }
        return 0;
    }
    return act;
}

void BeginLocalDownedState(const char* sourceTag, uint16_t flags) {
    const uint64_t p1Entity = g_p1Entity.load(std::memory_order_relaxed);
    const uint64_t p1Impl = g_p1Impl.load(std::memory_order_relaxed);
    if (!g_playerDowned.exchange(true, std::memory_order_acq_rel)) {
        g_downedStartMs.store(GetTickCount64(), std::memory_order_release);
        g_downedLastSecToasted.store(-1, std::memory_order_relaxed);
        if (p1Entity) {
            float pos[4]{0.0f, 0.0f, 0.0f, 1.0f};
            float rot[4]{0.0f, 0.0f, 0.0f, 1.0f};
            if (ReadEntityTransform(p1Entity, pos, rot)) {
                std::lock_guard<std::mutex> lock(g_revivePosMu);
                std::memcpy(g_deathPos, pos, sizeof(pos));
                std::memcpy(g_deathRot, rot, sizeof(rot));
            }
            if (g_moduleBase) {
                reinterpret_cast<EntitySetVisibleFn>(g_moduleBase + kRvaEntitySetVisible)(
                    reinterpret_cast<void*>(p1Entity), 0u);
            }
        }
        if (p1Impl) {
            SafeWriteU32(p1Impl + 0x3C8u, 1u);
            SafeWriteU32(p1Impl + 0x6C60u, 1u);
        }
        char buf[128]{};
        std::snprintf(buf, sizeof(buf), "coop_death.intercepted src=%s flags=0x%x", sourceTag, flags);
        LogInfo(buf);
    }
}

// Hook 16: 0xAD3DD0 — GameOverManager::TriggerGameOver (DINPUT8 refs = 0).
// Rebirth Incense (回生香) executes natively in 0x5BD28F -> 0x56BAF0 BEFORE 0xAD3DD0.
// When no Rebirth Incense remains in co-op (or test mode), suppresses the Game Over menu,
// switches local camera to follow an alive teammate, and auto-revives after 5 seconds!
extern "C" __attribute__((noinline)) void HookGameOverTrigger(void* mgr, uint16_t flags) {
    const bool soloTest = g_soloDeathReviveTest.load(std::memory_order_relaxed);
    const bool coopDeathActive = g_inRealP2P.load(std::memory_order_relaxed) ||
                                 g_localUdpActive.load(std::memory_order_relaxed) ||
                                 g_guestAutoEntryActive.load(std::memory_order_relaxed) ||
                                 soloTest;
    if (coopDeathActive && g_inPlayableLevel.load(std::memory_order_relaxed)) {
        const uint64_t p1Impl = g_p1Impl.load(std::memory_order_relaxed);
        int32_t p1Hp = 0;
        const bool p1ActuallyDead = soloTest || (p1Impl && SafeRead(p1Impl + 0x3C8u, p1Hp) && p1Hp <= 0);
        if (!p1ActuallyDead) {
            return;
        }
        BeginLocalDownedState("gameover_hook", flags);
        return;
    }
    if (g_gameOverTramp) g_gameOverTramp(mgr, flags);
}

// Hook 18: 0x571D30 — Pl0000Impl::ApplyHpDamage (DINPUT8 refs = 0).
// Remote clones ignore local enemy damage; each player is authoritative for their own HP & death!
extern "C" __attribute__((noinline)) void HookPlApplyHpDamage(void* plImpl, int32_t dmg, uint8_t keepAtLeast1) {
    if (plImpl && FindSlotByImpl(reinterpret_cast<uint64_t>(plImpl)) >= 0) {
        return;
    }
    if (g_plApplyHpDamageTramp) g_plApplyHpDamageTramp(plImpl, dmg, keepAtLeast1);
}

// Hook 17: 0xE72790 — EventSkipGuide::Update (DINPUT8 refs = 0).
// Host-only cutscene skip authority: Guests cannot skip cutscenes locally; when the Host
// skips (state -> 4), StageSyncPacket propagates cutsceneSkipSeq so Guests skip in unison!
extern "C" __attribute__((noinline)) uint8_t HookEventSkipUpdate(void* esg) {
    const uint64_t nowMs = GetTickCount64();
    g_lastCutsceneTickMs.store(nowMs, std::memory_order_relaxed);
    const bool isNetGuest = g_inRealP2P.load(std::memory_order_relaxed) &&
                            !g_isNetHost.load(std::memory_order_relaxed);
    const uintptr_t e = reinterpret_cast<uintptr_t>(esg);

    if (esg && isNetGuest) {
        const uint32_t remoteSeq = g_remoteCutsceneSkipSeq.load(std::memory_order_acquire);
        const uint32_t appliedSeq = g_guestAppliedCutsceneSkipSeq.load(std::memory_order_relaxed);
        if (remoteSeq != 0 && remoteSeq != appliedSeq) {
            g_guestAppliedCutsceneSkipSeq.store(remoteSeq, std::memory_order_release);
            SafeWriteU8(e + 0x2D1u, 1u);
            uint32_t curSt = 0;
            if (SafeRead(e + 0x200u, curSt) && curSt < 4u) {
                uint64_t vt = 0, setStateAddr = 0;
                if (SafeRead(e, vt) && vt && ReadableRange(vt + 0xA8u, sizeof(uint64_t)) &&
                    SafeRead(vt + 0xA8u, setStateAddr) && setStateAddr) {
                    reinterpret_cast<ChapterSetStateFn>(setStateAddr)(esg, 4u);
                }
            }
            LogInfo("cutscene_sync.guest_auto_skipped seq=" + std::to_string(remoteSeq));
            PostToast(L"NG4 Co-op · 房主已跳过过场，全员同步跳过！");
        } else {
            uint32_t st = 0;
            if (SafeRead(e + 0x200u, st) && st >= 2u && st <= 4u) {
                SafeWriteU32(e + 0x200u, 0u);
                SafeWriteU32(e + 0x208u, 0xFFFFFFFFu);
                SafeWriteU8(e + 0x2D1u, 0u);
                ++g_cutsceneSkipsBlocked;
                const uint64_t prev = g_lastCutsceneBlockToastMs.load(std::memory_order_relaxed);
                if (nowMs - prev >= 1500 && g_lastCutsceneBlockToastMs.exchange(nowMs) == prev) {
                    PostToast(L"NG4 Co-op · 播片同步中 · 仅房主可跳过过场动画");
                }
            }
        }
    }

    const uint8_t ret = g_eventSkipTramp ? g_eventSkipTramp(esg) : 0;

    if (esg && g_inRealP2P.load(std::memory_order_relaxed)) {
        uint32_t st = 0;
        if (g_isNetHost.load(std::memory_order_relaxed)) {
            uint8_t skipFlag = 0;
            SafeRead(e + 0x2D1u, skipFlag);
            const uint8_t prevSkipFlag = g_prevHostEsgSkipFlag.exchange(skipFlag, std::memory_order_relaxed);
            if (SafeRead(e + 0x200u, st)) {
                const uint32_t prev = g_prevHostEsgState.exchange(st, std::memory_order_relaxed);
                if ((st == 4u && prev != 4u) || (skipFlag != 0u && prevSkipFlag == 0u)) {
                    const uint32_t seq = ++g_hostCutsceneSkipSeq;
                    LogInfo("cutscene_sync.host_skipped seq=" + std::to_string(seq) +
                            " st=" + std::to_string(st) + " flag=" + std::to_string(skipFlag));
                }
            }
        } else {
            const uint32_t remoteSeq = g_remoteCutsceneSkipSeq.load(std::memory_order_acquire);
            const uint32_t appliedSeq = g_guestAppliedCutsceneSkipSeq.load(std::memory_order_relaxed);
            if (remoteSeq == appliedSeq) {
                uint32_t nextSt = 0xFFFFFFFFu;
                if (SafeRead(e + 0x208u, nextSt) && nextSt >= 2u && nextSt <= 5u) {
                    SafeWriteU32(e + 0x208u, 0xFFFFFFFFu);
                    SafeWriteU8(e + 0x2D1u, 0u);
                }
            }
        }
    }
    return ret;
}

// Hook 11: 0x102E040 — SaveDataManager::ExecuteWriteJob (DINPUT8 refs = 0).
// Cleanly blocks Guest gameplay save writes (opcode 7 = GameData.dat, opcode 8 = SlotData_*.dat)
// while allowing SystemData.vdf (opcode 6 = audio/graphics options), returning SaveResult::Success(0)
// so the game UI never hangs or pops up an error dialog.
// Also snapshots checkpoint respawn coordinates whenever a save checkpoint triggers in-level!
extern "C" __attribute__((noinline)) void HookSaveDataWrite(void* saveMgr) {
    if (saveMgr) {
        const uintptr_t mgr = reinterpret_cast<uintptr_t>(saveMgr);
        uint32_t opcode = 0;
        const bool readOk = SafeRead(mgr + 0x55Cu, opcode);
        // Update checkpoint respawn point even for Guests whose save writes are blocked.
        if (readOk && (opcode == 7u || opcode == 8u) && g_inPlayableLevel.load(std::memory_order_relaxed)) {
            const uint64_t p1Entity = g_p1Entity.load(std::memory_order_relaxed);
            if (p1Entity) {
                float pos[4]{}, rot[4]{};
                if (ReadEntityTransform(p1Entity, pos, rot)) {
                    std::lock_guard<std::mutex> lock(g_revivePosMu);
                    std::memcpy(g_checkpointPos, pos, sizeof(pos));
                    std::memcpy(g_checkpointRot, rot, sizeof(rot));
                    g_hasCheckpointPos.store(true, std::memory_order_release);
                }
            }
        }
        const bool guardOn = g_enableSaveGuard.load(std::memory_order_relaxed) &&
                             (g_saveGuardCoopGuest.load(std::memory_order_acquire) ||
                              g_saveGuardSoloTest.load(std::memory_order_acquire));
        if (readOk && guardOn && (opcode == 7u || opcode == 8u)) {
            SafeWriteU32(mgr + 0x554u, 0u); // SaveResult::Success
            SafeWriteU32(mgr + 0x55Cu, 0u); // PendingOp = None
            SafeWriteU8(mgr + 0x55Au, 0u);  // IsBusy = false
            const uint64_t cnt = ++g_saveWritesBlocked;
            LogInfo("save_guard.blocked count=" + std::to_string(cnt) +
                    " opcode=" + std::to_string(opcode));
            const uint64_t now = GetTickCount64();
            const uint64_t prev = g_lastSaveGuardToastMs.load(std::memory_order_relaxed);
            if (now - prev >= 1500 && g_lastSaveGuardToastMs.exchange(now) == prev) {
                wchar_t tbuf[128]{};
                std::swprintf(tbuf, 128,
                              L"NG4 Co-op · 存档保护已拦截写入（累计 %llu 次，个人存档安全）",
                              static_cast<unsigned long long>(cnt));
                PostToast(tbuf);
            }
            return;
        }
        if (readOk) {
            LogInfo("save_guard.pass opcode=" + std::to_string(opcode) +
                    " guard_on=" + (guardOn ? "1" : "0"));
        }
    }
    if (g_saveWriteTramp) g_saveWriteTramp(saveMgr);
}

// Hook 13: 0xED2950 — TitleSceneBehavior::UpdateChapterChallenge (DINPUT8 refs = 0).
// In Guest Auto-Entry Test Mode, auto-skips the suspend-resume prompt (phase 0x28 -> 1)
// so phase 1 loads the Save-Slot Menu [rbx+0x10380] via 0xDC4E10, phase 2 opens Image 1,
// and phase 3 cleanly hides TitleMenu!
extern "C" __attribute__((noinline)) void HookTitleChapterChallenge(void* titleScene) {
    if (titleScene && g_guestAutoEntryActive.load(std::memory_order_acquire)) {
        const uintptr_t ts = reinterpret_cast<uintptr_t>(titleScene);
        SafeWriteU32(ts + 0x116A4u, 5u); // Ensure launch action = Chapter Challenge (0x899D07)
        uint32_t phase = 0;
        if (SafeRead(ts + 0x20Cu, phase)) {
            if (phase == 0x28u) {
                SafeWriteU32(ts + 0x20Cu, 1u);
                LogInfo("guest_auto_entry.skip_resume_prompt phase=40->1");
            } else if (phase >= 1u && phase <= 4u) {
                if (g_guestAutoEntryStage.load(std::memory_order_relaxed) < 2) {
                    g_guestAutoEntryStage.store(2, std::memory_order_release);
                }
                if (!g_guestSaveUiToasted.exchange(true, std::memory_order_acq_rel)) {
                    PostToast(L"客机测试 1/3：请在游戏原生存档界面选择你的存档（存档隔离已开启）");
                    LogInfo("guest_auto_entry.save_ui_entered");
                }
            }
        }
    }
    if (g_chapterChallengeTramp) g_chapterChallengeTramp(titleScene);
}

// Hook 15: 0x896C10 — TitleSceneOwner::Update (DINPUT8 refs = 0).
// Tracks live TitleScene state and pushes Guest directly from TitleMenu (state 2)
// into ChapterChallenge Save-Slot Load UI (state 3, 0xED2950) with ZERO manual clicking!
// Note: 0xED2950 phase 3 hides TitleMenu itself cleanly once Image 1 is visible.
extern "C" __attribute__((noinline)) void HookTitleSceneOwnerUpdate(void* owner) {
    if (g_titleSceneOwnerTramp) g_titleSceneOwnerTramp(owner);
    if (!owner || !g_moduleBase) return;
    const uint64_t nowMs = GetTickCount64();
    g_guestInTitleSceneMs.store(nowMs, std::memory_order_relaxed);
    g_lastTitleProbeMs.store(nowMs, std::memory_order_relaxed);

    if (!g_guestAutoEntryActive.load(std::memory_order_acquire)) return;

    const uintptr_t ts = reinterpret_cast<uintptr_t>(owner) + 0x488u;
    const uintptr_t tm = ts + 0x290u;
    uint64_t tmVt = 0;
    uint32_t tsState = 0;
    uint32_t tmState = 0;
    if (!SafeRead(tm, tmVt) || tmVt != g_moduleBase + kRvaTitleMenuVtable) return;
    if (!SafeRead(ts + 0x200u, tsState) || !SafeRead(tm + 0x200u, tmState)) return;

    // Chapter-end reset: returning from a playable level back to Title Menu pops INS open for Guest.
    if (tsState == 2u && g_wasEverInLevel.exchange(false, std::memory_order_acq_rel)) {
        g_hostLaunchBroadcast.store(false, std::memory_order_release);
        g_remoteHostLaunching.store(false, std::memory_order_release);
        g_guestLoadoutDone.store(false, std::memory_order_release);
        g_guestSelectedChapter.store(-1, std::memory_order_release);
        g_guestSelectedDifficulty.store(-1, std::memory_order_release);
        g_guestModLaunchCommitted.store(false, std::memory_order_release);
        g_guestCharAppliedLogged.store(false, std::memory_order_release);
        g_playerDowned.store(false, std::memory_order_release);
        g_hasCheckpointPos.store(false, std::memory_order_release);
        g_guestAutoEntryStage.store(1, std::memory_order_release);
        g_guestSaveUiToasted.store(false, std::memory_order_relaxed);
        g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
        g_guestLaunchToasted.store(false, std::memory_order_relaxed);
        g_guestRequestShowOverlay.store(true, std::memory_order_release);
        LogInfo("guest_auto_entry.returned_to_title_after_chapter");
        return;
    }

    // Detect if Guest backed out of Image 1 (Save-Slot Load UI) to the Title Menu.
    if (tsState == 2u &&
        !g_guestPushToSaveUi.load(std::memory_order_relaxed) &&
        g_guestAutoEntryStage.load(std::memory_order_relaxed) == 2) {
        g_guestAutoEntryStage.store(1, std::memory_order_release);
        g_guestSaveUiToasted.store(false, std::memory_order_relaxed);
        g_guestRequestShowOverlay.store(true, std::memory_order_release);
        LogInfo("guest_auto_entry.save_ui_canceled_to_title");
        return;
    }

    // Direct push: set action ID = 5 (Chapter Challenge) and next state = 3 (0xED2950).
    if (g_guestPushToSaveUi.load(std::memory_order_acquire) && tsState == 2u) {
        SafeWriteU32(ts + 0x116A4u, 5u);
        SafeWriteU32(ts + 0x208u, 3u);
        g_guestPushToSaveUi.store(false, std::memory_order_release);
        LogInfo("guest_auto_entry.pushed_title_to_save_ui");
        PostToast(L"客机流程 1/2：正在自动打开原生存档加载界面...");
    }
}

void SyncSortieMenuCharacter(uintptr_t sortieMenu) {
    const int prefChar = g_preferredLobbyChar.load(std::memory_order_relaxed);
    if (prefChar < 0 || !sortieMenu) return;
    // Vanilla SortieMenu selector supports 0 (Yakumo; hosts Ayane/Seori via DINPUT8) and 1 (Ryu).
    const uint32_t nativeChar = (prefChar == 1) ? 1u : 0u;
    uint64_t vecBegin = 0;
    uint64_t vecEnd = 0;
    if (!SafeRead(sortieMenu + 0x2C8u, vecBegin) || !SafeRead(sortieMenu + 0x2D0u, vecEnd)) return;
    if (!vecBegin || vecEnd <= vecBegin) return;
    const size_t count = static_cast<size_t>((vecEnd - vecBegin) / 8u);
    const size_t limit = count < 16u ? count : 16u;
    for (size_t i = 0; i < limit; ++i) {
        uint64_t entry = 0;
        if (!SafeRead(vecBegin + i * 8u, entry) || !entry) continue;
        uint32_t kind = 0xFFFFFFFFu;
        if (!SafeRead(entry + 0x238u, kind) || kind != 0u) continue;
        uint64_t sub = 0;
        if (SafeRead(entry + 0x218u, sub) && sub != 0) {
            SafeWriteU32(sub + 0x204u, nativeChar);
        }
        break;
    }
}

// Hook 19: 0xEC0450 — SortieMenu::Update (DINPUT8 refs = 0).
// Physically blocks Guest from manually confirming Sortie (+0x2EC) before Host launches,
// and keeps the selected character synced inside the Sortie UI.
extern "C" __attribute__((noinline)) uint8_t HookSortieMenuUpdate(void* sortieMenu) {
    const uint8_t ret = g_sortieMenuTramp ? g_sortieMenuTramp(sortieMenu) : 0;
    if (sortieMenu && g_guestAutoEntryActive.load(std::memory_order_acquire)) {
        const uintptr_t sm = reinterpret_cast<uintptr_t>(sortieMenu);
        SyncSortieMenuCharacter(sm);
        if (!g_guestModLaunchCommitted.load(std::memory_order_acquire)) {
            uint8_t conf = 0;
            if (SafeRead(sm + 0x2ECu, conf) && conf != 0u) {
                SafeWriteU8(sm + 0x2ECu, 0u);
                uint64_t vt = 0, setStateAddr = 0;
                if (SafeRead(sm, vt) && vt && ReadableRange(vt + 0xA8u, sizeof(uint64_t)) &&
                    SafeRead(vt + 0xA8u, setStateAddr) && setStateAddr) {
                    reinterpret_cast<ChapterSetStateFn>(setStateAddr)(sortieMenu, 2u);
                }
                LogInfo("guest_auto_entry.manual_sortie_blocked");
                const uint64_t nowMs = GetTickCount64();
                const uint64_t prev = g_lastManualSortieBlockToastMs.load(std::memory_order_relaxed);
                if (nowMs - prev >= 1500ull && g_lastManualSortieBlockToastMs.exchange(nowMs) == prev) {
                    PostToast(L"NG4 Co-op · 客机已锁定出击按钮！请在 Insert 大厅点「我准备好了」等待房主开局");
                }
            }
        }
    }
    return ret;
}

// Helper to apply Guest's selected character directly into PlayerManager (verbatim 0x62D100).
void ApplyGuestCharacterToPlayerManager() {
    const int prefChar = g_preferredLobbyChar.load(std::memory_order_relaxed);
    const uintptr_t pm = g_lastPlayerManager.load(std::memory_order_relaxed);
    if (prefChar < 0 || !pm) return;
    const uint32_t nativeChar = (prefChar == 1) ? 1u : 0u;
    SafeWriteU32(pm + 0x2268u, nativeChar);
    SafeWriteU8(pm + 0x2270u, 1u);
    if (!g_guestCharAppliedLogged.exchange(true, std::memory_order_acq_rel)) {
        LogInfo("guest_auto_entry.char_applied pref=" + std::to_string(prefChar) +
                " native=" + std::to_string(nativeChar));
    }
}

// Hook 14: 0xEB0150 — ChapterSelectMenu::Update (DINPUT8 refs = 0).
// Direct Native-UI Guest Rail:
//   - State 2 (ChapterList): immediately locks default Chapter 01 (血海东京摩天楼) -> State 3.
//   - State 3 (SortieMenu): syncs selected character, auto-opens Image 2 (≡ 更改装备 ≡,
//     sortieMenu+0x2ED=1). When Guest exits Image 2 (State 4 -> 3), marks loadout done,
//     pops INS back open, and unlocks「我准备好了」. Once Host authorizes, writes
//     sortieMenu+0x2EC=1 to auto-launch Chapter 01!
extern "C" __attribute__((noinline)) uint8_t HookChapterSelectUpdate(void* chapterMenu) {
    const uint8_t ret = g_chapterSelectTramp ? g_chapterSelectTramp(chapterMenu) : 0;
    if (!chapterMenu) {
        g_chapterState2Frames.store(0, std::memory_order_relaxed);
        g_state3Phase3Frames.store(0, std::memory_order_relaxed);
        return ret;
    }
    const uintptr_t cm = reinterpret_cast<uintptr_t>(chapterMenu);
    uint32_t state = 0;
    uint32_t phase = 0;
    if (!SafeRead(cm + 0x200u, state) || !SafeRead(cm + 0x20Cu, phase)) return ret;

    // Host telemetry capture: mirror selected chapter, difficulty & launch trigger to Guests.
    if (!g_guestAutoEntryActive.load(std::memory_order_acquire)) {
        g_chapterState2Frames.store(0, std::memory_order_relaxed);
        g_state3Phase3Frames.store(0, std::memory_order_relaxed);
        auto captureHostDiff = [&]() {
            uint8_t diff = 1;
            if (SafeRead(cm + 0x278u, diff)) {
                g_hostSelectedDifficulty.store(static_cast<uint32_t>(diff), std::memory_order_relaxed);
            } else {
                uint64_t chapterList = 0;
                if (SafeRead(cm + 0x248u, chapterList) && chapterList &&
                    SafeRead(chapterList + 0x230u, diff)) {
                    g_hostSelectedDifficulty.store(static_cast<uint32_t>(diff), std::memory_order_relaxed);
                }
            }
        };
        if (state == 2u) {
            uint64_t chapterList = 0;
            uint64_t listInner = 0;
            int32_t curIdx = 0;
            if (SafeRead(cm + 0x248u, chapterList) && chapterList &&
                SafeRead(chapterList + 0x220u, listInner) && listInner &&
                SafeRead(listInner + 0x258u, curIdx) && curIdx >= 0) {
                g_hostSelectedChapter.store(curIdx, std::memory_order_relaxed);
            }
            captureHostDiff();
        } else if (state == 3u && phase == 3u) {
            captureHostDiff();
            uint64_t sortieMenu = 0;
            uint8_t confirmed = 0;
            if (SafeRead(cm + 0x250u, sortieMenu) && sortieMenu &&
                SafeRead(sortieMenu + 0x2ECu, confirmed) && confirmed != 0) {
                if (!g_hostLaunchBroadcast.exchange(true, std::memory_order_acq_rel)) {
                    LogInfo("host_sync.launch_broadcast chapter=" +
                            std::to_string(g_hostSelectedChapter.load(std::memory_order_relaxed)) +
                            " diff=" +
                            std::to_string(g_hostSelectedDifficulty.load(std::memory_order_relaxed)));
                }
            }
        }
        return ret;
    }

    if (state == 7u) {
        ApplyGuestCharacterToPlayerManager();
        return ret;
    }

    if (state != 3u || phase != 3u) {
        g_state3Phase3Frames.store(0, std::memory_order_relaxed);
    }

    if (state == 2u) {
        uint64_t chapterList = 0;
        if (SafeRead(cm + 0x248u, chapterList) && chapterList != 0) {
            const int frames = g_chapterState2Frames.fetch_add(1, std::memory_order_relaxed) + 1;
            if (phase >= 1u || frames >= 10) {
                int desiredChapter = g_guestTargetChapter.load(std::memory_order_relaxed);
                int desiredDiff = -1;
                if (g_inRealP2P.load(std::memory_order_relaxed) && !g_isNetHost.load(std::memory_order_relaxed)) {
                    desiredChapter = g_remoteHostChapter.load(std::memory_order_relaxed);
                    desiredDiff = g_remoteHostDifficulty.load(std::memory_order_relaxed);
                }
                uint64_t listInner = 0;
                int32_t total = 0;
                if (SafeRead(chapterList + 0x220u, listInner) && listInner &&
                    SafeRead(listInner + 0x234u, total) && total > 0 &&
                    desiredChapter >= 0 && desiredChapter < total) {
                    SafeWriteU32(listInner + 0x258u, static_cast<uint32_t>(desiredChapter));
                }
                if (desiredDiff >= 0 && desiredDiff <= 4) {
                    // Safe direct difficulty writes only (calling 0xEA7580 crashed Guest on 0.9.3).
                    SafeWriteU8(chapterList + 0x230u, static_cast<uint8_t>(desiredDiff));
                    SafeWriteU8(cm + 0x278u, static_cast<uint8_t>(desiredDiff));
                    g_guestSelectedDifficulty.store(desiredDiff, std::memory_order_release);
                }
                uint64_t vtable = 0;
                uint64_t setStateAddr = 0;
                if (SafeRead(cm, vtable) && vtable &&
                    ReadableRange(vtable + 0xA8u, sizeof(uint64_t)) &&
                    SafeRead(vtable + 0xA8u, setStateAddr) && setStateAddr) {
                    auto setState = reinterpret_cast<ChapterSetStateFn>(setStateAddr);
                    setState(chapterMenu, 3u);
                    g_guestSelectedChapter.store(desiredChapter, std::memory_order_release);
                    if (g_guestAutoEntryStage.load(std::memory_order_relaxed) < 3) {
                        g_guestAutoEntryStage.store(3, std::memory_order_release);
                    }
                    g_chapterState2Frames.store(0, std::memory_order_relaxed);
                    LogInfo("guest_auto_entry.chapter_auto_selected chapter=" +
                            std::to_string(desiredChapter) + " diff=" + std::to_string(desiredDiff) +
                            " state=2->3");
                }
            }
        }
        return ret;
    }
    g_chapterState2Frames.store(0, std::memory_order_relaxed);

    if (state == 4u) {
        g_guestEquipOpenDispatched.store(false, std::memory_order_release);
        g_guestWasInEquipMenu.store(true, std::memory_order_release);
        g_guestAutoEntryStage.store(4, std::memory_order_release);
        if (!g_guestEquipUiToasted.exchange(true, std::memory_order_acq_rel)) {
            LogInfo("guest_auto_entry.equip_ui_entered");
            PostToast(L"客机流程 2/2：请自由调整武器/饰品/体术/外观，改完按 B(关闭) 返回准备");
        }
        return ret;
    }

    if (state == 3u && phase == 3u) {
        const int s3f = g_state3Phase3Frames.fetch_add(1, std::memory_order_relaxed) + 1;
        uint64_t sortieMenu = 0;
        if (SafeRead(cm + 0x250u, sortieMenu) && sortieMenu != 0) {
            SyncSortieMenuCharacter(sortieMenu);

            // Case A: Guest actively closed Image 2 (state 4 -> 3)!
            if (g_guestWasInEquipMenu.exchange(false, std::memory_order_acq_rel)) {
                SafeWriteU8(sortieMenu + 0x2EDu, 0u);
                g_guestEquipOpenDispatched.store(false, std::memory_order_release);
                g_guestLoadoutDone.store(true, std::memory_order_release);
                g_guestAutoEntryStage.store(5, std::memory_order_release);
                g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
                if (!g_guestAutoLaunchNow.load(std::memory_order_acquire)) {
                    g_guestRequestShowOverlay.store(true, std::memory_order_release);
                }
                LogInfo("guest_auto_entry.equip_ui_closed_ready_unlocked");
                PostToast(L"配装已完成！请在大厅点「我准备好了」等待房主开局");
                return ret;
            }

            // Case B: Auto-open Image 2 (wait 12 frames for SortieMenu open animation to settle,
            // stop once cm+0x208 == 4 so we never leave a stale 1 in +0x2ED, retry every 8 frames).
            if (!g_guestLoadoutDone.load(std::memory_order_acquire) ||
                g_guestReopenEquipReq.load(std::memory_order_acquire)) {
                uint32_t nextState = 0xFFFFFFFFu;
                SafeRead(cm + 0x208u, nextState);
                if (nextState != 4u && (s3f == 12 || (s3f > 12 && (s3f % 8) == 0))) {
                    g_guestReopenEquipReq.store(false, std::memory_order_release);
                    SafeWriteU8(sortieMenu + 0x2EDu, 1u);
                    LogInfo("guest_auto_entry.equip_ui_auto_opened frame=" + std::to_string(s3f));
                }
                return ret;
            }

            // Case C: Guest Ready + Host Launch Authorized (test mode OR real Host StageSync)!
            const bool launchGo = g_guestAutoLaunchNow.load(std::memory_order_acquire) ||
                                  (g_inRealP2P.load(std::memory_order_relaxed) &&
                                   !g_isNetHost.load(std::memory_order_relaxed) &&
                                   g_remoteHostLaunching.load(std::memory_order_acquire));
            if (g_guestLoadoutDone.load(std::memory_order_acquire) && launchGo) {
                int desiredChapter = g_guestTargetChapter.load(std::memory_order_relaxed);
                int desiredDiff = -1;
                if (g_inRealP2P.load(std::memory_order_relaxed) && !g_isNetHost.load(std::memory_order_relaxed)) {
                    desiredChapter = g_remoteHostChapter.load(std::memory_order_relaxed);
                    desiredDiff = g_remoteHostDifficulty.load(std::memory_order_relaxed);
                }
                const int curChapter = g_guestSelectedChapter.load(std::memory_order_acquire);
                const int curDiff = g_guestSelectedDifficulty.load(std::memory_order_acquire);
                const bool diffMismatch = (desiredDiff >= 0 && desiredDiff <= 4 && curDiff != desiredDiff);
                if (curChapter != desiredChapter || diffMismatch) {
                    uint64_t vtable = 0;
                    uint64_t setStateAddr = 0;
                    if (SafeRead(cm, vtable) && vtable &&
                        ReadableRange(vtable + 0xA8u, sizeof(uint64_t)) &&
                        SafeRead(vtable + 0xA8u, setStateAddr) && setStateAddr) {
                        auto setState = reinterpret_cast<ChapterSetStateFn>(setStateAddr);
                        setState(chapterMenu, 2u);
                        g_chapterState2Frames.store(0, std::memory_order_relaxed);
                        g_state3Phase3Frames.store(0, std::memory_order_relaxed);
                        LogInfo("guest_auto_entry.chapter_resync from=" + std::to_string(curChapter) +
                                " to=" + std::to_string(desiredChapter) +
                                " diff=" + std::to_string(curDiff) + "->" + std::to_string(desiredDiff));
                        return ret;
                    }
                }
                uint8_t confirmed = 0;
                if (SafeRead(sortieMenu + 0x2ECu, confirmed) && confirmed == 0) {
                    if (desiredDiff >= 0 && desiredDiff <= 4) {
                        SafeWriteU8(cm + 0x278u, static_cast<uint8_t>(desiredDiff));
                        SafeWriteU8(sortieMenu + 0x2F4u, static_cast<uint8_t>(desiredDiff));
                    }
                    SyncSortieMenuCharacter(sortieMenu);
                    g_guestModLaunchCommitted.store(true, std::memory_order_release);
                    SafeWriteU8(sortieMenu + 0x2ECu, 1u);
                    ApplyGuestCharacterToPlayerManager();
                    g_guestAutoEntryStage.store(6, std::memory_order_release);
                    if (!g_guestLaunchToasted.exchange(true, std::memory_order_acq_rel)) {
                        LogInfo("guest_auto_entry.sortie_confirmed diff=" + std::to_string(desiredDiff));
                        PostToast(L"房主已放行！正在自动进入关卡...");
                    }
                }
            }
        }
    }
    return ret;
}

// Hook 12: 0x62AB90 — PlayerManager::OnCostumeModelLoaded (DINPUT8 refs = 0).
// Fires the exact frame P1's body costume finishes streaming into pm+0x388,
// signaling remote slots wearing the same costume to swap in-place immediately!
extern "C" __attribute__((noinline)) void HookOnCostumeLoaded(void* pm) {
    if (g_costumeLoadedTramp) g_costumeLoadedTramp(pm);
    const uint64_t seq = ++g_pmCostumeReadySeq;
    uint32_t activeCostume = 0;
    if (pm) SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2378u, activeCostume);
    LogInfo("outfit.pm_loaded seq=" + std::to_string(seq) +
            " costume=" + std::to_string(g_localCostumeId.load(std::memory_order_relaxed)) +
            " active_costume=" + std::to_string(activeCostume));
}

void GetCostumeModelNames(uint32_t charId, uint8_t costumeId, const char*& bodyOut, const char*& facialOut) {
    if (charId == 1u) {
        switch (costumeId) {
        case 1: bodyOut = "Player_Ryu_DDX1_Model"; facialOut = "Player_Ryu_DDX1_Model_Facial"; return;
        case 2: bodyOut = "Player_Ryu_DDX2_Model"; facialOut = "Player_Ryu_DDX2_Model_Facial"; return;
        default: bodyOut = "Player_Ryu_Normal_Model"; facialOut = "Player_Ryu_Normal_Model_Facial"; return;
        }
    }
    // Yakumo (0) — Ayane(2)/Seori(3) use DINPUT8 resource hooks on NewPlayer_Normal/DDX* as well.
    switch (costumeId) {
    case 1: bodyOut = "NewPlayer_DDX1_Model"; facialOut = "NewPlayer_DDX1_Model_Facial"; return;
    case 2: bodyOut = "NewPlayer_DDX2_Model"; facialOut = "NewPlayer_DDX2_Model_Facial"; return;
    case 3: bodyOut = "NewPlayer_DDX3_Model"; facialOut = "NewPlayer_DDX3_Model_Facial"; return;
    default: bodyOut = "NewPlayer_Normal_Model"; facialOut = "NewPlayer_Normal_Model_Facial"; return;
    }
}

bool ApplySingleModelComp(uint64_t entityAddr, void* resSlot) {
    if (!entityAddr || !resSlot || !g_moduleBase || !g_tmplFn) return false;
    uint64_t slotPtr = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(resSlot), slotPtr) || slotPtr == 0) return false;

    auto getComp = reinterpret_cast<GetComponentFn>(g_moduleBase + kRvaGetComponent);
    void* mc = getComp(reinterpret_cast<void*>(entityAddr),
                       reinterpret_cast<const void*>(g_moduleBase + kRvaModelCompType), 0u);
    if (!mc || !ReadableRange(reinterpret_cast<uintptr_t>(mc) + 0x110u, 0x40u)) return false;

    void* resGuid = reinterpret_cast<TemplateFn>(g_tmplFn)(resSlot);
    if (!resGuid || !ReadableRange(reinterpret_cast<uintptr_t>(resGuid), 16u)) return false;

    uint8_t guidCopy[16]{};
    std::memcpy(guidCopy, resGuid, 16u);

    auto clearMesh = reinterpret_cast<ModelSubVoidFn>(g_moduleBase + kRvaModelSubClear);
    auto setGuid = reinterpret_cast<ModelSubSetGuidFn>(g_moduleBase + kRvaModelSubSetGuid);
    auto rebuildMesh = reinterpret_cast<ModelSubVoidFn>(g_moduleBase + kRvaModelSubRebuild);
    auto applyGuid = reinterpret_cast<ModelSubSetGuidFn>(g_moduleBase + kRvaModelCompApplyGuid);

    uint8_t* sub = reinterpret_cast<uint8_t*>(mc) + 0x120u;
    clearMesh(sub);
    setGuid(sub, resGuid);
    rebuildMesh(sub);
    applyGuid(mc, guidCopy);
    return true;
}

void ForceRebindRemoteDynaJoint(size_t idx, void* pm, uint8_t targetCostume, bool logRebind = false) {
    auto& slot = g_slots[idx];
    const uint64_t ent = slot.entity.load(std::memory_order_relaxed);
    const uint64_t wrap = slot.wrapper.load(std::memory_order_relaxed);
    if (!ent || !wrap || !g_moduleBase) return;

    auto getComp = reinterpret_cast<GetComponentFn>(g_moduleBase + kRvaGetComponent);
    void* djComp = getComp(reinterpret_cast<void*>(ent),
                           reinterpret_cast<const void*>(g_moduleBase + kRvaDynaJointCompType), 0u);
    if (djComp && WritableRange(reinterpret_cast<uintptr_t>(djComp) + 0x160u, 16u)) {
        // Zero cached DynaJoint GUID so 0x12AA730 ALWAYS executes 0x12AA050(djComp, 1)
        // (destroy stale bindings -> fetch rebuilt skeleton -> rebind cloth chains!).
        std::memset(reinterpret_cast<uint8_t*>(djComp) + 0x160u, 0, 16u);
    }

    // Map per-character costume index to NG4's global pm+0x2378 enum (proven at 0x56C4CA..0x56C4DF):
    // For Ryu (base=1): 0 -> 0 (Normal), 1 -> 4 (DDX1), 2 -> 5 (DDX2).
    uint32_t pmActiveCostume = targetCostume;
    if (slot.spawnedBaseChar == 1u) {
        if (targetCostume == 1u) pmActiveCostume = 4u;
        else if (targetCostume == 2u) pmActiveCostume = 5u;
        else pmActiveCostume = 0u;
    }

    uint32_t savedCostume = 0;
    bool swappedPmCostume = false;
    uint32_t savedPmChar = 0;
    bool swappedPmChar = false;
    if (pm && SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2378u, savedCostume) &&
        savedCostume != pmActiveCostume) {
        SafeWriteU32(reinterpret_cast<uintptr_t>(pm) + 0x2378u, pmActiveCostume);
        swappedPmCostume = true;
    }
    if (pm && SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2264u, savedPmChar) &&
        savedPmChar != slot.spawnedBaseChar) {
        SafeWriteU32(reinterpret_cast<uintptr_t>(pm) + 0x2264u, slot.spawnedBaseChar);
        swappedPmChar = true;
    }

    auto refreshVis = reinterpret_cast<PlRefreshVisualsFn>(g_moduleBase + kRvaPlRefreshVisuals);
    refreshVis(reinterpret_cast<void*>(wrap), 0u);

    if (swappedPmChar) {
        SafeWriteU32(reinterpret_cast<uintptr_t>(pm) + 0x2264u, savedPmChar);
    }
    if (swappedPmCostume) {
        SafeWriteU32(reinterpret_cast<uintptr_t>(pm) + 0x2378u, savedCostume);
    }
    if (logRebind) {
        LogInfo("outfit.dynajoint_rebind slot=" + std::to_string(idx) +
                " base=" + std::to_string(slot.spawnedBaseChar) +
                " costume=" + std::to_string(targetCostume) +
                " global_enum=" + std::to_string(pmActiveCostume));
    }
}

bool ApplyCostumeSlotsToRemote(size_t idx, void* bodySlot, void* facialSlot,
                               uint32_t targetChar, uint8_t targetCostume) {
    auto& slot = g_slots[idx];
    const uint64_t ent = slot.entity.load(std::memory_order_relaxed);
    const uint64_t wrap = slot.wrapper.load(std::memory_order_relaxed);
    if (!ent || !bodySlot) return false;

    if (!ApplySingleModelComp(ent, bodySlot)) return false;

    // Also swap Facial sub-entity model if present (exact mirror of 0x62AE80!).
    if (wrap && facialSlot && g_moduleBase) {
        uint64_t fHandle[2]{0, 0};
        auto getFacial = reinterpret_cast<PlGetFacialHandleFn>(g_moduleBase + kRvaPlGetFacialHandle);
        void* fh = getFacial(reinterpret_cast<void*>(wrap), fHandle);
        if (fh) {
            auto resolveEnt = reinterpret_cast<ResolveEntityHandleFn>(g_moduleBase + kRvaResolveEntityHandle);
            void* facialEnt = resolveEnt(fh, 1u);
            if (facialEnt) {
                ApplySingleModelComp(reinterpret_cast<uint64_t>(facialEnt), facialSlot);
            }
        }
    }

    // Tear down stale old-skeleton DynaJoint simulation immediately so tassels do NOT
    // stretch during the async ModelComp skeleton rebuild (~10 frames).
    if (g_moduleBase) {
        auto getComp = reinterpret_cast<GetComponentFn>(g_moduleBase + kRvaGetComponent);
        void* djComp = getComp(reinterpret_cast<void*>(ent),
                               reinterpret_cast<const void*>(g_moduleBase + kRvaDynaJointCompType), 0u);
        if (djComp && ReadableRange(reinterpret_cast<uintptr_t>(djComp) + 0x110u, 0x60u)) {
            auto destroySim = reinterpret_cast<ModelSubVoidFn>(g_moduleBase + kRvaDynaJointDestroySim);
            destroySim(reinterpret_cast<uint8_t*>(djComp) + 0x110u);
            if (WritableRange(reinterpret_cast<uintptr_t>(djComp) + 0x160u, 16u)) {
                std::memset(reinterpret_cast<uint8_t*>(djComp) + 0x160u, 0, 16u);
            }
        }
    }

    // Run delayed PlRefreshVisuals DynaJoint rebind whenever the costume shares this clone's own skeleton
    // (including real Player_Ryu wearing Ryu DDX1/DDX2!).
    slot.clothRefreshCountdown = (BaseCharOf(targetChar) == slot.spawnedBaseChar) ? 48 : 0;
    slot.appliedCharId = targetChar;
    slot.appliedCostumeId = targetCostume;
    slot.spawnedCostumeId = targetCostume;
    slot.appliedPmCostumeSeq = g_pmCostumeReadySeq.load(std::memory_order_relaxed);
    ++g_liveOutfitSwaps;
    LogInfo("outfit.inplace_applied slot=" + std::to_string(idx) +
            " char=" + std::to_string(targetChar) +
            " costume=" + std::to_string(targetCostume) +
            " swaps=" + std::to_string(g_liveOutfitSwaps.load(std::memory_order_relaxed)));
    wchar_t tbuf[128]{};
    const wchar_t* chLabel = (targetChar == 1u) ? L"隼龙" :
                             (targetChar == 2u) ? L"绫音" :
                             (targetChar == 3u) ? L"濑织" : L"八云";
    std::swprintf(tbuf, 128, L"NG4 Co-op · 队友 P%zu 已同步外观：%ls 服装 #%u", idx + 2, chLabel, targetCostume);
    PostToast(tbuf);
    return true;
}

bool StartCustomCostumeStream(size_t idx, void* pm, uint32_t charId, uint8_t costumeId, uint64_t callNo) {
    if (!pm || !g_moduleBase || !g_tmplFn) return false;
    auto& slot = g_slots[idx];
    const char* bodyName = nullptr;
    const char* facialName = nullptr;
    GetCostumeModelNames(charId, costumeId, bodyName, facialName);

    const bool bodyOk = StartSlotResourceLoad(pm, bodyName, slot.customBodyRes);
    StartSlotResourceLoad(pm, facialName, slot.customFacialRes);
    if (bodyOk) {
        slot.streamingCharId = charId;
        slot.streamingCostumeId = costumeId;
        slot.streamStartedAtCall = callNo;
        slot.streamReadyAtCall = 0;
        LogInfo("outfit.stream_started slot=" + std::to_string(idx) +
                " char=" + std::to_string(charId) +
                " costume=" + std::to_string(costumeId) +
                " name=" + std::string(bodyName));
    }
    return bodyOk;
}

// Hook 1: 0x60B6C0 — per-player quick-item HUD update.
extern "C" __attribute__((noinline)) void HookPlayerItemHudUpdate(void* playerImpl) {
    if (FindSlotByImpl(reinterpret_cast<uint64_t>(playerImpl)) >= 0 &&
        g_blockP2Hud.load(std::memory_order_acquire)) {
        const uint64_t s = ++g_hudSkippedP2;
        if (s == 1 || (s % 600) == 0) {
            LogInfo("hud_guard.p2_skipped count=" + std::to_string(s));
        }
        return;
    }
    if (g_hudTramp) g_hudTramp(playerImpl);
}

// Hook 7: 0x613950 — Pl0000Input::update (runs AFTER 0x6AFD70, 0x6AFCE0 & 0x613B80!).
// Captures P1's true camera-independent world-space movement block [inputComp+0x00..0x34]
// and injects remote peer's world-space movement block + stick into P2..P4 AFTER
// local stick & camera math finishes — eliminating wrong-direction running animations!
extern "C" __attribute__((noinline)) void HookPlInputUpdate(void* inputComp, float dt) {
    if (g_plInputTramp) g_plInputTramp(inputComp, dt);
    const uint64_t ic = reinterpret_cast<uint64_t>(inputComp);
    if (!ic) return;
    const uint64_t table = ic + 0x4F8;

    const uint64_t p1 = g_p1Impl.load(std::memory_order_relaxed);
    if (p1 && ic == p1 + 0xBD0) {
        if (g_playerDowned.load(std::memory_order_relaxed)) {
            if (WritableRange(ic, 0x30)) std::memset(reinterpret_cast<void*>(ic), 0, 0x30);
            ZeroFlagVector(table, 0x48);
            return;
        }
        InputFrame cap{};
        if (CaptureInputTable(table, cap)) {
            if (ReadableRange(ic, 52)) {
                std::memcpy(cap.moveBlock, reinterpret_cast<const void*>(ic), 52);
                cap.hasMoveBlock = true;
            }
            AcquireSRWLockExclusive(&g_inputLock);
            cap.seq = ++g_p1InputSeq;
            g_latestP1Input = cap;
            for (int k = 0; k < 4; ++k) g_pendingNetActionMasks[k] |= cap.actionMasks[k];
            ReleaseSRWLockExclusive(&g_inputLock);
        }
        return;
    }

    int slotIdx = -1;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        const uint64_t impl = g_slots[i].impl.load(std::memory_order_relaxed);
        if (impl && ic == impl + 0xBD0) { slotIdx = static_cast<int>(i); break; }
    }
    if (slotIdx < 0 || !g_slots[slotIdx].overrideOn.load(std::memory_order_acquire)) return;

    if (g_driveMode.load(std::memory_order_relaxed) == 1) {
        InputFrame drive{};
        AcquireSRWLockShared(&g_inputLock);
        drive = g_slots[slotIdx].activeDriveInput;
        ReleaseSRWLockShared(&g_inputLock);
        if (drive.valid) {
            InjectInputTable(table, drive);
            if (drive.hasMoveBlock && WritableRange(ic, 52)) {
                std::memcpy(reinterpret_cast<void*>(ic), drive.moveBlock, 52);
            }
            return;
        }
    }

    // Standby isolation: clear computed world-space move block [0x00..0x2F] (keep cameraYaw at +0x30)
    // and clear raw stick written by 0x6AFCE0 so P1's controller never leaks into idle P2..P4!
    const int mode = g_isolateMode.load(std::memory_order_relaxed);
    if (mode > 0) {
        if (WritableRange(ic, 0x30)) {
            std::memset(reinterpret_cast<void*>(ic), 0, 0x30);
        }
        ZeroFlagVector(table, 0x48);
        if (mode >= 2 && WritableRange(table + 0x78, 24)) {
            for (int i = 0; i < 6; ++i) {
                if (mode == 2 && (i == 1 || i == 4 || i == 5)) continue;
                SafeWriteU32(table + 0x78 + i * 4, 0u);
            }
        }
    }
}

// Hook 2: 0x6AFD70 — per-player input flags & analog vector update.
extern "C" __attribute__((noinline)) void HookInputFlags(void* table, float dt) {
    const uint64_t t = reinterpret_cast<uint64_t>(table);
    const int preSlotIdx = FindSlotByInputTable(t);
    if (preSlotIdx >= 0 && g_slots[preSlotIdx].overrideOn.load(std::memory_order_acquire)) {
        // Disable local hardware gamepad/keyboard polling on remote clones BEFORE native update
        // so P2..P4 can never consume or conflict with P1's buffered inputs!
        SafeWriteU8(t + 0x90u, 0u);
    }
    if (g_inputTramp) g_inputTramp(table, dt);

    const uint64_t p1 = g_p1Impl.load(std::memory_order_relaxed);
    if (p1 && t == p1 + 0x10C8) {
        if (g_playerDowned.load(std::memory_order_relaxed)) {
            ZeroFlagVector(t, 0x48);
            return;
        }
        InputFrame cap{};
        if (CaptureInputTable(t, cap)) {
            AcquireSRWLockExclusive(&g_inputLock);
            cap.seq = ++g_p1InputSeq;
            g_latestP1Input = cap;
            for (int k = 0; k < 4; ++k) g_pendingNetActionMasks[k] |= cap.actionMasks[k];
            ReleaseSRWLockExclusive(&g_inputLock);
        }
        return;
    }

    const int slotIdx = FindSlotByInputTable(t);
    if (slotIdx < 0) return;
    if (!g_slots[slotIdx].overrideOn.load(std::memory_order_acquire)) return;

    ++g_inputHitsP2;
    if (g_driveMode.load(std::memory_order_relaxed) == 1) {
        InputFrame drive{};
        AcquireSRWLockShared(&g_inputLock);
        drive = g_slots[slotIdx].activeDriveInput;
        ReleaseSRWLockShared(&g_inputLock);
        if (drive.valid) {
            if (InjectInputTable(t, drive)) {
                ++g_inputInjectedP2;
            }
            return;
        }
    }

    const int mode = g_isolateMode.load(std::memory_order_relaxed);
    if (mode <= 0) return;
    ZeroFlagVector(t, 0x48);
    if (mode >= 2) {
        const uint64_t abase = t + 0x78;
        if (ReadableRange(abase, 24)) {
            for (int i = 0; i < 6; ++i) {
                if (mode == 2 && (i == 1 || i == 4 || i == 5)) continue;
                SafeWriteU32(abase + i * 4, 0u);
            }
        }
    }
}

void DriveRemoteSlot(size_t idx, bool haveTarget, bool fromMirror, const PlayerStatePacket& target) {
    auto& slot = g_slots[idx];
    const uint64_t rEntity = slot.entity.load(std::memory_order_relaxed);
    if (!rEntity || !slot.overrideOn.load(std::memory_order_relaxed) || !haveTarget) {
        AcquireSRWLockExclusive(&g_inputLock);
        slot.activeDriveInput.valid = false;
        ReleaseSRWLockExclusive(&g_inputLock);
        slot.needInitialSnap.store(true, std::memory_order_relaxed);
        return;
    }

    InputFrame drive{};
    for (int k = 0; k < 4; ++k) drive.actionMasks[k] = target.actionMasks[k];
    for (int k = 0; k < 3; ++k) drive.moveStick[k] = target.moveStick[k];
    if ((target.flags & kPlayerFlagHasMoveBlock) != 0) {
        std::memcpy(drive.moveBlock, target.moveBlock, 52);
        drive.hasMoveBlock = true;
    }
    drive.seq = target.inputSeq;
    // Redundant input replay + no double-edge replay on duplicate frames:
    if (slot.lastConsumedInputSeq == 0u && target.inputSeq != 0u) {
        slot.lastConsumedInputSeq = target.inputSeq;
    } else if (target.inputSeq != slot.lastConsumedInputSeq) {
        for (int h = 0; h < 3; ++h) {
            const auto& hist = target.inputHistory[h];
            if (hist.inputSeq != 0u &&
                static_cast<int32_t>(hist.inputSeq - slot.lastConsumedInputSeq) > 0) {
                drive.actionMasks[1] |= hist.pressedMask;
            }
        }
        slot.lastConsumedInputSeq = target.inputSeq;
    } else {
        // Same inputSeq as last frame: keep held buttons, clear edge triggers.
        drive.actionMasks[1] = 0ull;
        drive.actionMasks[2] = 0ull;
    }
    drive.valid = true;
    AcquireSRWLockExclusive(&g_inputLock);
    slot.activeDriveInput = drive;
    ReleaseSRWLockExclusive(&g_inputLock);

    const uint64_t nowUs = NowMicros();
    const uint64_t nowMs = GetTickCount64();
    if (target.seq != slot.lastPacketSeq || slot.lastPacketRxUs == 0) {
        slot.lastPacketSeq = target.seq;
        slot.lastPacketRxUs = nowUs;
        if ((target.flags & kPlayerFlagHasVelocity) != 0u) {
            slot.lastRemoteVel[0] = target.vel[0];
            slot.lastRemoteVel[1] = target.vel[1];
            slot.lastRemoteVel[2] = target.vel[2];
        } else {
            slot.lastRemoteVel[0] = slot.lastRemoteVel[1] = slot.lastRemoteVel[2] = 0.0f;
        }
    }
    const float remoteSpeedXZ = std::sqrt(slot.lastRemoteVel[0] * slot.lastRemoteVel[0] +
                                          slot.lastRemoteVel[2] * slot.lastRemoteVel[2]);
    const float remoteSpeedY = std::fabs(slot.lastRemoteVel[1]);
    float ageSec = 0.0f;
    if (!fromMirror && (remoteSpeedXZ > 1.5f || remoteSpeedY > 1.5f) && nowUs > slot.lastPacketRxUs) {
        ageSec = static_cast<float>(nowUs - slot.lastPacketRxUs) * 1e-6f;
        if (ageSec > 0.045f) ageSec = 0.045f;
    }
    float extrapPos[4]{
        target.pos[0] + slot.lastRemoteVel[0] * ageSec,
        target.pos[1] + slot.lastRemoteVel[1] * ageSec,
        target.pos[2] + slot.lastRemoteVel[2] * ageSec,
        target.pos[3]
    };

    // Sync remote player's authoritative HP & downed/revive state!
    const bool peerDowned = (target.flags & kPlayerFlagDowned) != 0u;
    slot.remoteAuthHp.store(peerDowned ? 0 : target.hp, std::memory_order_relaxed);
    if (target.maxHp > 0) slot.remoteAuthMaxHp.store(target.maxHp, std::memory_order_relaxed);
    const bool wasDowned = slot.remoteDowned.exchange(peerDowned, std::memory_order_relaxed);
    if (peerDowned != slot.appliedDownedHidden && g_moduleBase) {
        slot.appliedDownedHidden = peerDowned;
        reinterpret_cast<EntitySetVisibleFn>(g_moduleBase + kRvaEntitySetVisible)(
            reinterpret_cast<void*>(rEntity), peerDowned ? 0u : 1u);
        if (!peerDowned) {
            slot.needInitialSnap.store(true, std::memory_order_relaxed);
        }
    }
    if (peerDowned != wasDowned && !fromMirror) {
        wchar_t tbuf[128]{};
        std::swprintf(tbuf, 128, peerDowned
            ? L"NG4 Co-op · 队友 P%zu 已阵亡，正在等待自动复活..."
            : L"NG4 Co-op · 队友 P%zu 已复活！", idx + 2);
        PostToast(tbuf);
    }

    const int dm = g_driveMode.load(std::memory_order_relaxed);
    // Live weapon loadout sync: update remote slot's WeaponKeybindManager page/slot
    // whenever the remote peer switches equipped weapon OR changes loadout mid-game!
    if ((target.flags & kPlayerFlagHasWkm) != 0) {
        const uint8_t targetPage = static_cast<uint8_t>(target.flags & 1u);
        const uint32_t targetSlot = (target.flags >> 8) & 0xFFu;
        const bool snapNow = slot.needInitialSnap.load(std::memory_order_relaxed);
        if (snapNow || targetPage != slot.lastRemoteWkmPage ||
            targetSlot != slot.lastRemoteWkmSlot ||
            (target.weaponId != 0 && target.weaponId != slot.lastRemoteWeaponId)) {
            AcquireSRWLockExclusive(&g_wkmLock);
            slot.weaponPage = targetPage;
            slot.weaponSlot = targetSlot;
            slot.weaponSyncPending.store(false, std::memory_order_release);
            ReleaseSRWLockExclusive(&g_wkmLock);
            slot.lastRemoteWkmPage = targetPage;
            slot.lastRemoteWkmSlot = targetSlot;
            slot.lastRemoteWeaponId = target.weaponId;
        }
    }
    auto allowSnapToRemote = [&](const float remotePos[4]) -> bool {
        const uint64_t p1Ent = g_p1Entity.load(std::memory_order_relaxed);
        float p1Pos[4]{}, p1Rot[4]{};
        if (p1Ent && ReadEntityTransform(p1Ent, p1Pos, p1Rot)) {
            const float dx = remotePos[0] - p1Pos[0];
            const float dy = remotePos[1] - p1Pos[1];
            const float dz = remotePos[2] - p1Pos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 250.0f) {
                const uint64_t nowMs = GetTickCount64();
                const uint64_t prev = g_lastFarSnapLogMs.load(std::memory_order_relaxed);
                if (nowMs - prev >= 5000ull && g_lastFarSnapLogMs.exchange(nowMs) == prev) {
                    LogWarn("p2.snap.skipped_far slot=" + std::to_string(idx) +
                            " dist=" + std::to_string(static_cast<int>(dist)));
                }
                return false;
            }
        }
        return true;
    };
    if (dm == 0) {
        if (allowSnapToRemote(extrapPos)) {
            WriteEntityTransform(rEntity, extrapPos, target.rot);
        }
    } else {
        bool snap = slot.needInitialSnap.exchange(false, std::memory_order_acq_rel);
        if (snap) {
            if (allowSnapToRemote(extrapPos)) {
                if (WriteEntityTransform(rEntity, extrapPos, target.rot)) ++g_driftSnaps;
            } else {
                slot.needInitialSnap.store(true, std::memory_order_relaxed);
            }
        } else {
            float curPos[4]{}, curRot[4]{};
            if (ReadEntityTransform(rEntity, curPos, curRot)) {
                float p2VelY = 0.0f;
                if (slot.prevP2PosUs != 0 && nowUs > slot.prevP2PosUs) {
                    const float dtP2 = static_cast<float>(nowUs - slot.prevP2PosUs) * 1e-6f;
                    if (dtP2 > 0.001f && dtP2 < 0.25f) {
                        p2VelY = (curPos[1] - slot.prevP2PosY) / dtP2;
                    }
                }
                slot.prevP2PosY = curPos[1];
                slot.prevP2PosUs = nowUs;

                const float dx = extrapPos[0] - curPos[0];
                const float dy = extrapPos[1] - curPos[1];
                const float dz = extrapPos[2] - curPos[2];
                const float absDy = std::fabs(dy);
                const float distXZ = std::sqrt(dx * dx + dz * dz);
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float rawHardSnap = g_driftSnapDist.load(std::memory_order_relaxed) * 3.0f;
                const float hardSnap = rawHardSnap > 4.5f ? rawHardSnap : 4.5f;
                const uint64_t csMs = g_lastCutsceneTickMs.load(std::memory_order_relaxed);
                const bool inCutsceneNow = (csMs != 0 && (nowMs - csMs) <= 1200ull);
                // Snap on large 3D drift OR severe vertical desync (>4.0m Y), suppressed during
                // cutscenes and throttled behind closed barriers to stop 60Hz snap thrashing!
                if (dist > hardSnap || absDy > 4.0f) {
                    if (!inCutsceneNow) {
                        const uint64_t minGap = (dist >= 15.0f && std::fabs(dist - slot.lastHardSnapDist) < 1.0f)
                            ? 500ull : 180ull;
                        if (slot.lastHardSnapMs == 0 || (nowMs - slot.lastHardSnapMs) >= minGap) {
                            if (allowSnapToRemote(extrapPos)) {
                                if (WriteEntityTransform(rEntity, extrapPos, target.rot)) {
                                    ++g_driftSnaps;
                                    slot.lastHardSnapMs = nowMs;
                                    slot.lastHardSnapDist = dist;
                                }
                            }
                        }
                    }
                    slot.fallDesyncSinceMs = 0;
                    slot.wallStuckSinceMs = 0;
                } else {
                    const float stickMag = target.moveStick[0];
                    const bool remoteIdle = (stickMag < 0.08f && remoteSpeedXZ < 0.45f && remoteSpeedY < 0.45f);
                    const bool remoteSlow = (!remoteIdle && remoteSpeedXZ < 3.5f && remoteSpeedY < 2.0f);
                    float deadXZ = 0.22f, deadY = 0.20f;
                    float alphaXZ = dist > 1.8f ? 0.34f : 0.22f;
                    float alphaY = absDy > 1.2f ? 0.45f : 0.25f;
                    if (remoteIdle) {
                        deadXZ = 0.45f; deadY = 0.30f;
                        alphaXZ = 0.08f; alphaY = 0.14f;
                    } else if (remoteSlow) {
                        deadXZ = 0.32f; deadY = 0.25f;
                        alphaXZ = 0.14f; alphaY = 0.20f;
                    }
                    float blendedPos[4]{curPos[0], curPos[1], curPos[2], curPos[3]};
                    float blendedRot[4]{curRot[0], curRot[1], curRot[2], curRot[3]};
                    bool writeTf = false;
                    if (distXZ > deadXZ || absDy > deadY) {
                        blendedPos[0] = curPos[0] + dx * alphaXZ;
                        blendedPos[1] = curPos[1] + dy * alphaY;
                        blendedPos[2] = curPos[2] + dz * alphaXZ;
                        writeTf = true;
                    }
                    // Smoothly NLERP quaternion rotation toward remote peer facing!
                    const float rotDot = std::fabs(curRot[0] * target.rot[0] + curRot[1] * target.rot[1] +
                                                   curRot[2] * target.rot[2] + curRot[3] * target.rot[3]);
                    if (rotDot < 0.996f) {
                        NlerpQuat(curRot, target.rot, 0.25f, blendedRot);
                        writeTf = true;
                    }
                    if (writeTf) {
                        WriteEntityTransform(rEntity, blendedPos, blendedRot);
                    }

                    // M1: P2 wall / closed-door penetration guard — if remote player stays
                    // >2.5m away for >=400ms without shrinking distance by 0.5m, snap past obstacle.
                    if (!inCutsceneNow && dist > 2.5f) {
                        if (slot.wallStuckSinceMs == 0 || dist < slot.wallStuckRefDist - 0.5f) {
                            slot.wallStuckSinceMs = nowMs;
                            slot.wallStuckRefDist = dist;
                        } else if (nowMs - slot.wallStuckSinceMs >= 400ull) {
                            if (allowSnapToRemote(extrapPos) &&
                                WriteEntityTransform(rEntity, extrapPos, target.rot)) {
                                ++g_driftSnaps;
                                slot.lastHardSnapMs = nowMs;
                                slot.lastHardSnapDist = dist;
                                LogInfo("p2.wall_guard_snap slot=" + std::to_string(idx) +
                                        " dist=" + std::to_string(static_cast<int>(dist * 10.0f)) + "dm");
                            }
                            slot.wallStuckSinceMs = 0;
                        }
                    } else {
                        slot.wallStuckSinceMs = 0;
                    }

                    // Anti-infinite-fall recovery for high drops / vertical wall-run shafts:
                    const uint64_t rImpl = slot.impl.load(std::memory_order_relaxed);
                    if (!fromMirror && rImpl != 0) {
                        const bool remoteGrounded = (target.flags & kPlayerFlagGrounded) != 0u;
                        const bool remoteUpOrGround = remoteGrounded || (slot.lastRemoteVel[1] > 1.2f);
                        uint32_t p2ActionState = 0;
                        SafeRead(rImpl + 0x140u, p2ActionState);
                        const bool fallingDesync = remoteUpOrGround &&
                                                   (p2ActionState != target.actionState) &&
                                                   (p2VelY < -2.5f || curPos[1] < extrapPos[1] - 1.2f);
                        if (fallingDesync) {
                            if (slot.fallDesyncSinceMs == 0) {
                                slot.fallDesyncSinceMs = nowMs;
                            } else if (nowMs - slot.fallDesyncSinceMs >= 220ull &&
                                       nowMs - slot.lastFallRecoverMs >= 600ull) {
                                if (allowSnapToRemote(extrapPos)) {
                                    WriteEntityTransform(rEntity, extrapPos, target.rot);
                                    if (remoteGrounded && g_moduleBase) {
                                        reinterpret_cast<PlReturnIdleFn>(g_moduleBase + kRvaPlReturnIdle)(
                                            reinterpret_cast<void*>(rImpl), 0u);
                                    }
                                    ++g_driftSnaps;
                                    slot.lastFallRecoverMs = nowMs;
                                    slot.fallDesyncSinceMs = 0;
                                    LogInfo("p2.fall_recover slot=" + std::to_string(idx) +
                                            " dy=" + std::to_string(static_cast<int>(absDy * 10.0f)) + "dm" +
                                            " grounded=" + (remoteGrounded ? "1" : "0"));
                                }
                            }
                        } else {
                            slot.fallDesyncSinceMs = 0;
                        }
                    } else {
                        slot.fallDesyncSinceMs = 0;
                    }
                }
            }
        }
    }
    if (fromMirror) ++g_mirrorApplied;
    else ++g_remoteApplied;
}

uint64_t HashSignalName(const char* s) {
    uint64_t h = 14695981039346656037ull;
    if (!s) return h;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
        h ^= static_cast<uint64_t>(*p);
        h *= 1099511628211ull;
    }
    return h;
}

bool ReadMsvcStdString(const void* strPtr, char* outBuf, size_t outCap) {
    if (!strPtr || !outBuf || outCap < 2) return false;
    outBuf[0] = '\0';
    const uintptr_t addr = reinterpret_cast<uintptr_t>(strPtr);
    if (!ReadableRange(addr, 32)) return false;
    uint64_t size = 0;
    uint64_t cap = 0;
    if (!SafeRead(addr + 16u, size) || !SafeRead(addr + 24u, cap)) return false;
    if (size == 0 || size > 512) return false;
    uintptr_t dataAddr = addr;
    if (cap >= 16u) {
        uint64_t heapPtr = 0;
        if (!SafeRead(addr, heapPtr) || !heapPtr) return false;
        dataAddr = static_cast<uintptr_t>(heapPtr);
    }
    const size_t n = size < (outCap - 1) ? static_cast<size_t>(size) : (outCap - 1);
    if (!ReadableRange(dataAddr, n)) return false;
    std::memcpy(outBuf, reinterpret_cast<const void*>(dataAddr), n);
    outBuf[n] = '\0';
    return outBuf[0] != '\0';
}

bool ShouldFilterWorldSignal(const char* name) {
    if (!name || name[0] == '\0') return true;
    if (std::strncmp(name, "AttackSignal_", 13) == 0) return true;
    if (std::strncmp(name, "HitSignal_", 10) == 0) return true;
    return false;
}

void ClearWorldSignals() {
    AcquireSRWLockExclusive(&g_worldSigLock);
    g_outboundWorldSignals.clear();
    g_inboundWorldSignals.clear();
    std::memset(g_worldSigDedupe, 0, sizeof(g_worldSigDedupe));
    g_worldSigDedupeWrite = 0;
    ReleaseSRWLockExclusive(&g_worldSigLock);
    g_remoteHasProgress.store(false, std::memory_order_release);
    g_localHasProgress.store(false, std::memory_order_release);
    g_localProgressMissionId.store(0, std::memory_order_relaxed);
    g_localProgressStepIdx.store(-1, std::memory_order_relaxed);
    g_localProgressCounterId.store(-1, std::memory_order_relaxed);
}

void* ResolveSceneRoot(uint64_t p1Impl) {
    if (!p1Impl || !g_moduleBase) return nullptr;
    auto getCtx = reinterpret_cast<ContextFn>(g_moduleBase + kRvaGetContextFromImpl);
    auto getRoot = reinterpret_cast<SceneRootFn>(g_moduleBase + kRvaGetSceneRootFromCtx);
    void* implCtx = getCtx(reinterpret_cast<void*>(p1Impl));
    if (!implCtx) return nullptr;
    void* rootSlot[2]{nullptr, nullptr};
    void** rootPtr = getRoot(rootSlot, implCtx);
    return (rootPtr && *rootPtr) ? *rootPtr : nullptr;
}

// Hook 24: 0xA1D960 — BlackboardManager::SendSignal (244 callers: doors, switches,
// AccessComponent, battle gates, gimmicks, elevators, stage triggers).
extern "C" __attribute__((noinline)) void HookBbSendSignalA1D960(
    void* bb, const void* signalName, const void* arg3, uint64_t arg4,
    const void* arg5, const void* arg6, int32_t value, int32_t ttlFrames) {
    if (!g_replayingWorldSignal && bb && signalName &&
        g_inPlayableLevel.load(std::memory_order_relaxed)) {
        char nameBuf[kMaxWorldSignalNameLen]{};
        if (ReadMsvcStdString(signalName, nameBuf, sizeof(nameBuf)) &&
            !ShouldFilterWorldSignal(nameBuf)) {
            const uint64_t h = HashSignalName(nameBuf);
            const uint64_t nowMs = GetTickCount64();
            bool dup = false;
            const bool netActive = g_inRealP2P.load(std::memory_order_relaxed) ||
                                   g_localUdpActive.load(std::memory_order_relaxed);
            if (netActive) {
                AcquireSRWLockExclusive(&g_worldSigLock);
                for (size_t i = 0; i < kWorldSigDedupeSize; ++i) {
                    const auto& d = g_worldSigDedupe[i];
                    if (d.hash == h && d.value == value && d.tickMs != 0 &&
                        (nowMs - d.tickMs) <= 80ull) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    g_worldSigDedupe[g_worldSigDedupeWrite] = WorldSigDedupeEntry{h, value, nowMs};
                    g_worldSigDedupeWrite = (g_worldSigDedupeWrite + 1) % kWorldSigDedupeSize;
                    WorldSignalPacket pkt{};
                    pkt.seq = ++g_worldSigSeq;
                    pkt.flags = g_isNetHost.load(std::memory_order_relaxed)
                        ? kWorldSigFlagFromHost : kWorldSigFlagFromGuest;
                    pkt.value = value;
                    pkt.ttlFrames = (ttlFrames > 0) ? (ttlFrames < 60 ? ttlFrames : 60) : 12;
                    std::strncpy(pkt.signalName, nameBuf, kMaxWorldSignalNameLen - 1);
                    pkt.signalName[kMaxWorldSignalNameLen - 1] = '\0';
                    if (g_outboundWorldSignals.size() >= 64) g_outboundWorldSignals.pop_front();
                    g_outboundWorldSignals.push_back(pkt);
                    g_worldSignalsSent.fetch_add(1u, std::memory_order_relaxed);
                }
                ReleaseSRWLockExclusive(&g_worldSigLock);
            }
            if (!dup) {
                const uint64_t logged = g_worldSignalsLogged.fetch_add(1u, std::memory_order_relaxed) + 1u;
                if (logged <= 50) {
                    char lbuf[192]{};
                    std::snprintf(lbuf, sizeof(lbuf),
                                  "world_sig.local #%llu name=%s val=%d ttl=%d role=%s net=%d",
                                  static_cast<unsigned long long>(logged), nameBuf, value, ttlFrames,
                                  g_isNetHost.load(std::memory_order_relaxed) ? "host" : "guest",
                                  netActive ? 1 : 0);
                    LogInfo(lbuf);
                }
            }
        }
    }
    if (g_bbSendSignalTramp) {
        g_bbSendSignalTramp(bb, signalName, arg3, arg4, arg5, arg6, value, ttlFrames);
    }
}

void ApplyInboundWorldSignals(uint64_t p1Impl) {
    if (!p1Impl || !g_bbTryGetFn || !g_bbSendSignalTramp) return;
    bool hasAny = false;
    AcquireSRWLockShared(&g_worldSigLock);
    hasAny = !g_inboundWorldSignals.empty();
    ReleaseSRWLockShared(&g_worldSigLock);
    if (!hasAny) return;

    void* sceneRoot = ResolveSceneRoot(p1Impl);
    void* bb = sceneRoot ? g_bbTryGetFn(sceneRoot) : nullptr;
    if (!bb) return;

    StackMsvcString empty("");
    for (int iter = 0; iter < 16; ++iter) {
        WorldSignalPacket sig{};
        AcquireSRWLockExclusive(&g_worldSigLock);
        if (g_inboundWorldSignals.empty()) {
            ReleaseSRWLockExclusive(&g_worldSigLock);
            return;
        }
        sig = g_inboundWorldSignals.front();
        g_inboundWorldSignals.pop_front();
        ReleaseSRWLockExclusive(&g_worldSigLock);

        sig.signalName[kMaxWorldSignalNameLen - 1] = '\0';
        if (sig.signalName[0] == '\0') continue;

        StackMsvcString nameView(sig.signalName);
        int32_t ttl = sig.ttlFrames > 0 ? sig.ttlFrames : 12;
        if (ttl < 6) ttl = 6;
        if (ttl > 60) ttl = 60;

        g_replayingWorldSignal = true;
        g_bbSendSignalTramp(bb, &nameView.str, &empty.str, 0u, &empty.str, &empty.str, sig.value, ttl);
        g_replayingWorldSignal = false;

        const uint64_t applied = g_worldSignalsApplied.fetch_add(1u, std::memory_order_relaxed) + 1u;
        if (applied <= 60 || (applied % 20) == 0) {
            char lbuf[192]{};
            std::snprintf(lbuf, sizeof(lbuf),
                          "world_sig.applied #%llu name=%s val=%d ttl=%d from_host=%d",
                          static_cast<unsigned long long>(applied), sig.signalName, sig.value, ttl,
                          (sig.flags & kWorldSigFlagFromHost) ? 1 : 0);
            LogInfo(lbuf);
        }
    }
}

void PollAndSyncProgressCounter(uint64_t p1Impl) {
    if (!p1Impl || !g_pcmGetFn || !g_moduleBase) return;
    void* sceneRoot = ResolveSceneRoot(p1Impl);
    if (!sceneRoot) return;
    void* pcm = g_pcmGetFn(sceneRoot);
    if (!pcm) return;
    const uintptr_t pcmAddr = reinterpret_cast<uintptr_t>(pcm);
    uint8_t ready = 0;
    if (!SafeRead(pcmAddr + 0x1C8u, ready) || ready == 0) return;

    uint32_t missionId = 0;
    SafeRead(pcmAddr + 0x1E8u, missionId);
    auto getActive = reinterpret_cast<PcGetActiveFn>(g_moduleBase + kRvaPcGetActive);
    void* activePc = getActive(pcm);
    if (!activePc) return;

    const uintptr_t pcAddr = reinterpret_cast<uintptr_t>(activePc);
    int32_t stepIdx = -1;
    uint64_t begin = 0, end = 0;
    if (!SafeRead(pcAddr + 0xF0u, stepIdx) ||
        !SafeRead(pcAddr + 0x90u, begin) ||
        !SafeRead(pcAddr + 0x98u, end) ||
        end < begin) {
        return;
    }
    const int32_t entryCount = static_cast<int32_t>((end - begin) / 0xA0ull);
    auto getCurId = reinterpret_cast<PcGetCurrentIdFn>(g_moduleBase + kRvaPcGetCurrentId);
    const int32_t counterId = getCurId(activePc);

    const uint32_t prevMission = g_localProgressMissionId.exchange(missionId, std::memory_order_relaxed);
    const int32_t prevStep = g_localProgressStepIdx.exchange(stepIdx, std::memory_order_relaxed);
    const int32_t prevId = g_localProgressCounterId.exchange(counterId, std::memory_order_relaxed);
    g_localHasProgress.store(true, std::memory_order_release);

    if (missionId != prevMission || stepIdx != prevStep || counterId != prevId) {
        if (g_isNetHost.load(std::memory_order_relaxed)) {
            g_stageSyncUrgent.store(true, std::memory_order_release);
        }
        char pbuf[192]{};
        std::snprintf(pbuf, sizeof(pbuf),
                      "world_progress.changed mission=%u step=%d/%d id=%d role=%s",
                      missionId, stepIdx, entryCount, counterId,
                      g_isNetHost.load(std::memory_order_relaxed) ? "host" : "guest");
        LogInfo(pbuf);
    }

    const bool isGuest = !g_isNetHost.load(std::memory_order_relaxed) &&
                         (g_inRealP2P.load(std::memory_order_relaxed) ||
                          g_localUdpActive.load(std::memory_order_relaxed));
    if (isGuest && g_remoteHasProgress.load(std::memory_order_acquire)) {
        const uint32_t rMission = g_remoteProgressMissionId.load(std::memory_order_relaxed);
        const int32_t rStep = g_remoteProgressStepIdx.load(std::memory_order_relaxed);
        const int32_t rId = g_remoteProgressCounterId.load(std::memory_order_relaxed);
        if (missionId != 0 && rMission == missionId && rStep > stepIdx && rStep < entryCount) {
            if (SafeWriteU32(pcAddr + 0xF0u, static_cast<uint32_t>(rStep))) {
                g_localProgressStepIdx.store(rStep, std::memory_order_relaxed);
                g_progressSyncApplied.fetch_add(1u, std::memory_order_relaxed);
                char sbuf[192]{};
                std::snprintf(sbuf, sizeof(sbuf),
                              "world_progress.guest_synced mission=%u from=%d to=%d host_id=%d",
                              missionId, stepIdx, rStep, rId);
                LogInfo(sbuf);
                const uint64_t nowMs = GetTickCount64();
                const uint64_t prevToast = g_lastProgressToastMs.load(std::memory_order_relaxed);
                if (nowMs - prevToast >= 2000ull &&
                    g_lastProgressToastMs.exchange(nowMs) == prevToast) {
                    PostToast(L"NG4 Co-op · 已同步房主关卡进度节点");
                }
            }
        }
    }
}

// Hook 22: 0x62BD20 — PlayerManager::OnFinalize (releases custom ResourceSlot refcounts safely).
extern "C" __attribute__((noinline)) void HookPmFinalize62BD20(void* pm) {
    ReleaseAllCustomResourceSlots("pm_finalize");
    if (g_pmFinalizeTramp) g_pmFinalizeTramp(pm);
}

// Hook 23: 0x62D130 — PlayerManager::OnSceneUnload (releases custom ResourceSlot refcounts safely).
extern "C" __attribute__((noinline)) void HookPmSceneUnload62D130(void* pm) {
    ReleaseAllCustomResourceSlots("pm_scene_unload");
    if (g_pmSceneUnloadTramp) g_pmSceneUnloadTramp(pm);
}

// Hook 3: 0x62D460 — PlayerManager::update.
extern "C" __attribute__((noinline)) void HookPlayerManagerUpdate(void* pm) {
    if (g_pmTramp) g_pmTramp(pm);
    const uint64_t n = ++g_pmCalls;

    // Cache global CameraController pointer (0x6284F0) + live character, costume & weapon skins.
    if (pm && g_moduleBase) {
        g_lastPlayerManager.store(reinterpret_cast<uintptr_t>(pm), std::memory_order_relaxed);
        void* cam = reinterpret_cast<GetCameraFn>(g_moduleBase + kRvaGetCameraFromPm)(pm);
        g_cameraCtrl.store(reinterpret_cast<uint64_t>(cam), std::memory_order_relaxed);
        uint32_t curChar = 0;
        uint8_t curCostume = 0;
        const uint8_t curSkins = ReadPmWeaponSkinMask(pm);
        const uint32_t prevChar = g_localCharId.load(std::memory_order_relaxed);
        const uint32_t prevCostume = g_localCostumeId.load(std::memory_order_relaxed);
        const uint8_t prevSkins = g_localWeaponSkinMask.load(std::memory_order_relaxed);
        if (SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x2264, curChar)) {
            g_localCharId.store(curChar, std::memory_order_relaxed);
        }
        if (SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x380, curCostume)) {
            g_localCostumeId.store(curCostume, std::memory_order_relaxed);
        }
        g_localWeaponSkinMask.store(curSkins, std::memory_order_relaxed);
        if (curChar != prevChar || curCostume != prevCostume || curSkins != prevSkins) {
            g_localOutfitRev.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    uint32_t token = 0;
    const uint64_t p1Entity = ResolveCurrentPlayerEntity(pm, token);
    if (!p1Entity) return;
    uint64_t p1Impl = 0;
    {
        void* beh = reinterpret_cast<GetBehaviorFn>(g_moduleBase + kRvaGetBehavior)(
            reinterpret_cast<uint8_t*>(pm) + 0x2238, 0);
        if (beh) {
            void* pl = reinterpret_cast<CastPlFn>(g_moduleBase + kRvaCastPl0000)(beh);
            if (pl) SafeRead(reinterpret_cast<uint64_t>(pl) + 0x28, p1Impl);
        }
    }
    g_p1Entity.store(p1Entity, std::memory_order_relaxed);
    g_p1Impl.store(p1Impl, std::memory_order_relaxed);
    if (n == 1) LogInfo("p2.pm.first_call entity_ok=1");

    // Title-Screen vs Playable-Level detector (prevents spawning clone Yakumo on Main Menu!):
    const uint64_t nowMs = GetTickCount64();
    const uint64_t ctxNow = g_ctxFn ? reinterpret_cast<uint64_t>(reinterpret_cast<ContextFn>(g_ctxFn)(pm)) : 0;
    const uint64_t lastTitleMs = g_lastTitleProbeMs.load(std::memory_order_relaxed);
    const bool recentTitleProbe = lastTitleMs != 0 && (nowMs - lastTitleMs) <= 3500;

    if (g_baselineToken.load(std::memory_order_relaxed) == 0 && token != 0) {
        g_baselineToken.store(token, std::memory_order_relaxed);
        g_baselineCtx.store(ctxNow, std::memory_order_relaxed);
    } else if (recentTitleProbe && token != 0) {
        // Refresh title-screen baseline whenever we return to the Title Menu.
        g_baselineToken.store(token, std::memory_order_relaxed);
        if (ctxNow) g_baselineCtx.store(ctxNow, std::memory_order_relaxed);
    }

    float p1PosCheck[4]{}, p1RotCheck[4]{};
    const bool haveP1TfNow = ReadEntityTransform(p1Entity, p1PosCheck, p1RotCheck);
    if (haveP1TfNow && !g_haveBootPos.exchange(true, std::memory_order_acq_rel)) {
        g_bootPos[0] = p1PosCheck[0];
        g_bootPos[1] = p1PosCheck[1];
        g_bootPos[2] = p1PosCheck[2];
    }
    bool movedFromBoot = false;
    if (haveP1TfNow && g_haveBootPos.load(std::memory_order_relaxed)) {
        const float bdx = p1PosCheck[0] - g_bootPos[0];
        const float bdz = p1PosCheck[2] - g_bootPos[2];
        movedFromBoot = (bdx * bdx + bdz * bdz) > (1.5f * 1.5f);
    }
    const uint32_t baseTok = g_baselineToken.load(std::memory_order_relaxed);
    const uint64_t baseCtx = g_baselineCtx.load(std::memory_order_relaxed);
    const bool leftTitleScene = (baseTok != 0 && token != baseTok) ||
                                (baseCtx != 0 && ctxNow != 0 && ctxNow != baseCtx) ||
                                movedFromBoot;
    const bool inPlayableLevel = !recentTitleProbe && p1Impl != 0 && leftTitleScene;
    const bool prevInLevel = g_inPlayableLevel.exchange(inPlayableLevel, std::memory_order_acq_rel);
    if (inPlayableLevel != prevInLevel) {
        LogInfo(std::string("p2.level_state in_playable_level=") + (inPlayableLevel ? "1" : "0") +
                " call=" + std::to_string(n));
        if (inPlayableLevel) {
            g_wasEverInLevel.store(true, std::memory_order_release);
            g_levelEntryCaptureFrames.store(60, std::memory_order_relaxed);
            g_currentStageToken.store(token, std::memory_order_relaxed);
            g_guestPauseManualOverride.store(false, std::memory_order_relaxed);
            if (g_guestAutoEntryActive.load(std::memory_order_relaxed) &&
                g_guestAutoLaunchNow.exchange(false, std::memory_order_acq_rel)) {
                g_guestAutoEntryStage.store(6, std::memory_order_release);
                g_guestModLaunchCommitted.store(false, std::memory_order_release);
                g_guestPushToSaveUi.store(false, std::memory_order_release);
                g_guestReopenEquipReq.store(false, std::memory_order_release);
                g_guestEquipOpenDispatched.store(false, std::memory_order_release);
                LogInfo("guest_auto_entry.entered_level");
                PostToast(L"客机测试成功：已自动进入关卡！存档隔离保护生效中");
            }
            // Track Host chapter entry / exit for Phase D chapter-end coordination.
            if (g_isNetHost.load(std::memory_order_relaxed)) {
                g_hostWasInLevel.store(true, std::memory_order_release);
                g_hostChapterEnded.store(false, std::memory_order_release);
            }
            // Host Stage Entry -> Auto-Pause WorldGate until connected teammates also enter!
            const int peers = g_connectedPeerCount.load(std::memory_order_relaxed);
            if (g_inRealP2P.load(std::memory_order_relaxed) &&
                g_isNetHost.load(std::memory_order_relaxed) &&
                peers > 0 && g_autoWorldGate.load(std::memory_order_relaxed)) {
                g_worldGatePauseDesired.store(true, std::memory_order_release);
                g_autoWorldGateWaiting.store(true, std::memory_order_release);
                LogInfo("world_gate.auto_engage host_entered_level peers=" + std::to_string(peers));
                PostToast(L"NG4 Co-op · 房主已进关，世界自动暂停等待队友同步（F2可手动解除）");
            }
        } else {
            if (g_isNetHost.load(std::memory_order_relaxed) &&
                g_inRealP2P.load(std::memory_order_relaxed) &&
                g_hostWasInLevel.load(std::memory_order_relaxed)) {
                g_hostChapterEnded.store(true, std::memory_order_release);
                LogInfo("stage_sync.host_chapter_ended");
            }
            g_hostInBattle.store(false, std::memory_order_release);
            g_hostZeroEnemiesSinceMs.store(0, std::memory_order_relaxed);
            g_hostAliveEnemiesCount.store(0, std::memory_order_relaxed);
            g_hostLaunchBroadcast.store(false, std::memory_order_release);
            g_autoWorldGateWaiting.store(false, std::memory_order_release);
            g_worldGatePauseDesired.store(false, std::memory_order_release);
            ClearWorldSignals();
            ReleaseAllCustomResourceSlots("level_exit");
        }
    }

    // Host Auto-WorldGate release check: unpause together once all connected peers report InLevel!
    if (inPlayableLevel && g_autoWorldGateWaiting.load(std::memory_order_relaxed)) {
        const int expectedPeers = g_connectedPeerCount.load(std::memory_order_relaxed);
        int inLevelPeers = 0;
        {
            std::lock_guard<std::mutex> lock(g_stateMu);
            for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
                if (g_slots[i].hasRemoteState && (g_slots[i].remoteState.flags & kPlayerFlagInLevel)) {
                    ++inLevelPeers;
                }
            }
        }
        if (expectedPeers <= 0 || inLevelPeers >= expectedPeers) {
            g_autoWorldGateWaiting.store(false, std::memory_order_release);
            g_worldGatePauseDesired.store(false, std::memory_order_release);
            LogInfo("world_gate.auto_release in_level_peers=" + std::to_string(inLevelPeers));
            PostToast(L"NG4 Co-op · 全员已进入关卡，同步解除世界暂停！");
        }
    }

    // Level-change / checkpoint-reload safety guard across all 3 remote slots.
    bool anyReset = false;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        const uint64_t existing = g_slots[i].entity.load(std::memory_order_relaxed);
        if (!existing) continue;
        const uint64_t spawnedFor = g_slots[i].spawnedForP1.load(std::memory_order_relaxed);
        uint64_t vt = 0;
        const bool alive = SafeRead(existing, vt) && vt == g_moduleBase + kRvaEntityVtable;
        if ((spawnedFor && spawnedFor != p1Entity) || !alive) {
            ResetRemoteSlot(i);
            anyReset = true;
        }
    }
    if (anyReset) {
        ClearWorldSignals();
        ReleaseAllCustomResourceSlots("level_reset");
        ClearTrackedEnemies();
        LogInfo("p2.level_reset call=" + std::to_string(n));
        PostToast(L"NG4 Co-op · 检测到切关/重载，已自动重置队友与敌人状态");
    }

    // Enable input isolation per slot ~1.5s after spawn.
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        const uint64_t sw = g_slots[i].overrideAtCall.load(std::memory_order_relaxed);
        if (sw && n >= sw && !g_slots[i].overrideOn.exchange(true, std::memory_order_acq_rel)) {
            LogInfo("p2.override.enabled slot=" + std::to_string(i) +
                    " call=" + std::to_string(n) +
                    " cam_guard=" + (g_blockP2Camera.load() ? "1" : "0") +
                    " hud_guard=" + (g_blockP2Hud.load() ? "1" : "0"));
            if (i == 0) PostToast(L"NG4 Co-op · 队友隔离与锁定保护已生效");
        }
    }

    // Spawn logic per remote slot (manual F8 -> slot 0; auto-spawn ONLY inside playable level!).
    if (g_spawnRequested.exchange(false, std::memory_order_acq_rel)) {
        if (!g_slots[0].spawnAttempted.load(std::memory_order_relaxed)) {
            RequestOrTickCrossCharSpawn(0, pm, p1Entity, p1Impl, n);
        }
    }
    if (p1Impl != 0 && inPlayableLevel) {
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
            if (g_slots[i].spawnAttempted.load(std::memory_order_relaxed)) continue;
            if (g_slots[i].charStreamPendingSpawn) {
                RequestOrTickCrossCharSpawn(i, pm, p1Entity, p1Impl, n);
                continue;
            }
            bool peerReadyInLevel = false;
            {
                std::lock_guard<std::mutex> lock(g_stateMu);
                if (g_slots[i].hasRemoteState) {
                    const uint32_t rf = g_slots[i].remoteState.flags;
                    // Allow LocalPeerSim/Mirror (which echoes our own kPlayerFlagInLevel) AND real peers in-level.
                    peerReadyInLevel = (rf & kPlayerFlagInLevel) != 0;
                }
            }
            if (peerReadyInLevel && g_autoSpawnOnPeer.load(std::memory_order_relaxed)) {
                if (n < g_slots[i].respawnAfterCall) continue;
                uint64_t armed = g_slots[i].peerAutoArmAt.load(std::memory_order_relaxed);
                if (armed == 0) {
                    g_slots[i].peerAutoArmAt.store(n, std::memory_order_relaxed);
                } else if (n >= armed + 60) {
                    LogInfo("p2.auto_spawn.peer_connected slot=" + std::to_string(i) +
                            " call=" + std::to_string(n));
                    RequestOrTickCrossCharSpawn(i, pm, p1Entity, p1Impl, n);
                }
            } else if (i == 0 && g_autoSpawn.load(std::memory_order_relaxed)) {
                uint64_t armed = g_autoArmAt.load(std::memory_order_relaxed);
                if (armed == 0) g_autoArmAt.store(n, std::memory_order_relaxed);
                else if (n >= armed + 120) RequestOrTickCrossCharSpawn(0, pm, p1Entity, p1Impl, n);
            }
        }
    }

    // Capture initial stage spawn transform as fallback checkpoint respawn point.
    if (inPlayableLevel && p1Entity) {
        const int capRem = g_levelEntryCaptureFrames.load(std::memory_order_relaxed);
        if (capRem > 0 && g_levelEntryCaptureFrames.fetch_sub(1, std::memory_order_relaxed) == 1) {
            float pos[4]{}, rot[4]{};
            if (ReadEntityTransform(p1Entity, pos, rot)) {
                std::lock_guard<std::mutex> lock(g_revivePosMu);
                if (!g_hasCheckpointPos.load(std::memory_order_relaxed)) {
                    std::memcpy(g_checkpointPos, pos, sizeof(pos));
                    std::memcpy(g_checkpointRot, rot, sizeof(rot));
                    g_hasCheckpointPos.store(true, std::memory_order_release);
                    LogInfo("coop_death.initial_checkpoint_captured");
                }
            }
        }
    }

    // Co-op Death Protection: Spectate alive teammate + 5-second auto-revive!
    if (g_playerDowned.load(std::memory_order_acquire) && inPlayableLevel && p1Entity && p1Impl) {
        SafeWriteU32(p1Impl + 0x3C8u, 1u);
        SafeWriteU32(p1Impl + 0x6C60u, 1u);

        // Spectate first alive remote teammate by smoothly moving hidden P1 anchor to teammate.
        int spectateSlot = -1;
        float tmPos[4]{}, tmRot[4]{};
        for (size_t k = 0; k < kMaxRemoteSlots; ++k) {
            const uint64_t rEnt = g_slots[k].entity.load(std::memory_order_relaxed);
            if (!rEnt) continue;
            bool alive = false;
            {
                std::lock_guard<std::mutex> lock(g_stateMu);
                alive = (g_mirrorTest.load(std::memory_order_relaxed) && k == 0) ||
                        (g_slots[k].hasRemoteState && g_slots[k].remoteState.hp > 0);
            }
            if (alive && ReadEntityTransform(rEnt, tmPos, tmRot)) {
                spectateSlot = static_cast<int>(k);
                break;
            }
        }
        if (spectateSlot >= 0) {
            float curPos[4]{}, curRot[4]{};
            if (ReadEntityTransform(p1Entity, curPos, curRot)) {
                float blend[4]{
                    curPos[0] + (tmPos[0] - curPos[0]) * 0.25f,
                    curPos[1] + (tmPos[1] - curPos[1]) * 0.25f,
                    curPos[2] + (tmPos[2] - curPos[2]) * 0.25f,
                    1.0f
                };
                WriteEntityTransform(p1Entity, blend, tmRot);
            }
        }

        const uint64_t elapsedMs = nowMs - g_downedStartMs.load(std::memory_order_relaxed);
        const int secLeft = static_cast<int>((5000ull > elapsedMs) ? ((5000ull - elapsedMs + 999ull) / 1000ull) : 0ull);
        if (secLeft > 0 && g_downedLastSecToasted.exchange(secLeft, std::memory_order_relaxed) != secLeft) {
            wchar_t tbuf[160]{};
            if (spectateSlot >= 0) {
                std::swprintf(tbuf, 160, L"你已阵亡 · 正在观战队友 P%d · %d 秒后自动复活", spectateSlot + 2, secLeft);
            } else {
                std::swprintf(tbuf, 160, L"你已阵亡 · %d 秒后自动复活", secLeft);
            }
            PostToast(tbuf);
        }
        if (elapsedMs >= 5000ull) {
            g_playerDowned.store(false, std::memory_order_release);
            if (g_moduleBase) {
                reinterpret_cast<EntitySetVisibleFn>(g_moduleBase + kRvaEntitySetVisible)(
                    reinterpret_cast<void*>(p1Entity), 1u);
            }
            int32_t maxHp = 4000;
            if (!SafeRead(p1Impl + 0x3CCu, maxHp) || maxHp <= 0) maxHp = 4000;
            SafeWriteU32(p1Impl + 0x3C8u, static_cast<uint32_t>(maxHp));
            SafeWriteU32(p1Impl + 0x6C60u, static_cast<uint32_t>(maxHp));
            uint64_t vt = 0, setHpFn = 0;
            if (SafeRead(p1Impl, vt) && vt && ReadableRange(vt + 0x178u, sizeof(uint64_t)) &&
                SafeRead(vt + 0x178u, setHpFn) && setHpFn) {
                reinterpret_cast<PlSetHpFn>(setHpFn)(reinterpret_cast<void*>(p1Impl), maxHp);
            }
            uint32_t flagsB98 = 0;
            if (SafeRead(p1Impl + 0xB98u, flagsB98)) {
                SafeWriteU32(p1Impl + 0xB98u, flagsB98 & ~0x10000u);
            }
            if (g_moduleBase) {
                reinterpret_cast<PlReturnIdleFn>(g_moduleBase + kRvaPlReturnIdle)(
                    reinterpret_cast<void*>(p1Impl), 0u);
            }
            const bool useCp = g_hasCheckpointPos.load(std::memory_order_relaxed);
            float rPos[4]{}, rRot[4]{};
            {
                std::lock_guard<std::mutex> lock(g_revivePosMu);
                std::memcpy(rPos, useCp ? g_checkpointPos : g_deathPos, sizeof(rPos));
                std::memcpy(rRot, useCp ? g_checkpointRot : g_deathRot, sizeof(rRot));
            }
            WriteEntityTransform(p1Entity, rPos, rRot);
            const uint64_t revCnt = ++g_deathRevivesCount;
            LogInfo("coop_death.auto_revived count=" + std::to_string(revCnt) +
                    " at_checkpoint=" + (useCp ? "1" : "0"));
            PostToast(useCp ? L"已自动复活！（已返回检查点刷新点）" : L"已自动复活！（已在阵亡位置复活）");
        }
    }

    // Apply PauseManager WorldGate pause/unpause on game thread when toggled (F2).
    const bool wantPause = g_worldGatePauseDesired.load(std::memory_order_relaxed);
    if (wantPause != g_worldGatePauseApplied.load(std::memory_order_relaxed) &&
        p1Impl && g_pauseGetFn && g_pauseSetFn && g_moduleBase) {
        auto getCtx = reinterpret_cast<ContextFn>(g_moduleBase + kRvaGetContextFromImpl);
        auto getRoot = reinterpret_cast<SceneRootFn>(g_moduleBase + kRvaGetSceneRootFromCtx);
        void* implCtx = getCtx(reinterpret_cast<void*>(p1Impl));
        if (implCtx) {
            void* rootSlot[2]{nullptr, nullptr};
            void** rootPtr = getRoot(rootSlot, implCtx);
            if (rootPtr && *rootPtr) {
                void* pauseMgr = g_pauseGetFn(*rootPtr);
                if (pauseMgr) {
                    g_pauseSetFn(pauseMgr, 0u, wantPause ? 1u : 0u);
                    g_worldGatePauseApplied.store(wantPause, std::memory_order_release);
                    LogInfo(std::string("world_gate.pause applied=") + (wantPause ? "1" : "0"));
                }
            }
        }
    }

    // Apply any inbound Guest -> Host enemy damage events on Host's game thread.
    ApplyInboundGuestDamages();

    // M1 (0.9.9): Replay remote Blackboard world signals & sync ProgressCounter inside playable level.
    if (inPlayableLevel && p1Impl) {
        ApplyInboundWorldSignals(p1Impl);
        PollAndSyncProgressCounter(p1Impl);
    }

    // Phase D: Encounter wave / arena gate / cutscene entry regroup / pending Guest rally.
    if (inPlayableLevel) {
        uint32_t aliveCnt = 0;
        AcquireSRWLockShared(&g_enemyLock);
        for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
            if (g_enemies[i].used && !g_enemies[i].destroyed && g_enemies[i].alive &&
                (nowMs - g_enemies[i].lastSeenMs) <= 1500ull) {
                ++aliveCnt;
            }
        }
        ReleaseSRWLockShared(&g_enemyLock);
        const uint32_t clampedAlive = aliveCnt > 255u ? 255u : aliveCnt;
        g_hostAliveEnemiesCount.store(clampedAlive, std::memory_order_relaxed);

        const bool inBattle = g_hostInBattle.load(std::memory_order_relaxed);
        const bool trackHostWave = g_isNetHost.load(std::memory_order_relaxed) ||
                                   !g_inRealP2P.load(std::memory_order_relaxed);
        if (trackHostWave) {
            if (clampedAlive > 0u) {
                g_hostZeroEnemiesSinceMs.store(0, std::memory_order_relaxed);
                if (!inBattle) {
                    g_hostInBattle.store(true, std::memory_order_release);
                    g_hostBattleClearUntilMs.store(0, std::memory_order_release);
                    const uint32_t seq = g_hostEncounterSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
                    LogInfo("encounter.wave_started seq=" + std::to_string(seq) +
                            " alive=" + std::to_string(clampedAlive));
                }
                if (g_isNetHost.load(std::memory_order_relaxed) &&
                    g_inRealP2P.load(std::memory_order_relaxed) &&
                    nowMs - g_lastAutoRallyMs.load(std::memory_order_relaxed) >= 15000ull) {
                    float hPos[4]{}, hRot[4]{};
                    if (ReadEntityTransform(p1Entity, hPos, hRot)) {
                        bool farPeer = false;
                        {
                            std::lock_guard<std::mutex> lock(g_stateMu);
                            for (size_t si = 0; si < kMaxRemoteSlots; ++si) {
                                if (!g_slots[si].hasRemoteState) continue;
                                if ((g_slots[si].remoteState.flags & kPlayerFlagInLevel) == 0u) continue;
                                const float dx = g_slots[si].remoteState.pos[0] - hPos[0];
                                const float dy = g_slots[si].remoteState.pos[1] - hPos[1];
                                const float dz = g_slots[si].remoteState.pos[2] - hPos[2];
                                if ((dx * dx + dy * dy + dz * dz) > (65.0f * 65.0f)) {
                                    farPeer = true;
                                    break;
                                }
                            }
                        }
                        if (farPeer) {
                            g_lastAutoRallyMs.store(nowMs, std::memory_order_relaxed);
                            const uint32_t rseq = g_hostRallySeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
                            LogInfo("rally.auto_arena_regroup seq=" + std::to_string(rseq));
                        }
                    }
                }
            } else if (inBattle) {
                const uint64_t zeroStart = g_hostZeroEnemiesSinceMs.load(std::memory_order_relaxed);
                if (zeroStart == 0) {
                    g_hostZeroEnemiesSinceMs.store(nowMs, std::memory_order_relaxed);
                } else if (nowMs - zeroStart >= 1200ull) {
                    g_hostInBattle.store(false, std::memory_order_release);
                    g_hostBattleClearUntilMs.store(nowMs + 3500ull, std::memory_order_release);
                    const uint32_t seq = g_hostEncounterSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
                    LogInfo("encounter.wave_cleared seq=" + std::to_string(seq));
                    if (g_enemyRadarHud.load(std::memory_order_relaxed) ||
                        g_inRealP2P.load(std::memory_order_relaxed)) {
                        PostToast(L"NG4 Co-op · 当前遭遇战已清场，同步解锁区域门禁！");
                    }
                }
            }

            // Cutscene entry soft-rally when Host enters a cutscene:
            const uint64_t csMs = g_lastCutsceneTickMs.load(std::memory_order_relaxed);
            const bool inCsNow = (csMs != 0 && (nowMs - csMs) <= 1000ull);
            const bool prevCs = g_prevHostInCutscene.exchange(inCsNow, std::memory_order_relaxed);
            if (inCsNow && !prevCs &&
                g_isNetHost.load(std::memory_order_relaxed) &&
                g_inRealP2P.load(std::memory_order_relaxed) &&
                nowMs - g_lastAutoRallyMs.load(std::memory_order_relaxed) >= 10000ull) {
                g_lastAutoRallyMs.store(nowMs, std::memory_order_relaxed);
                const uint32_t rseq = g_hostRallySeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
                LogInfo("cutscene_sync.host_entered_rally seq=" + std::to_string(rseq));
            }
        }

        // Guest executes pending rally teleport on game thread (manual = instant; auto = farther + 3s soft countdown):
        if (!g_isNetHost.load(std::memory_order_relaxed) &&
            !g_playerDowned.load(std::memory_order_relaxed) &&
            g_guestHasPendingRally.load(std::memory_order_acquire)) {
            float rPos[3]{};
            bool forceRally = false;
            {
                std::lock_guard<std::mutex> lock(g_rallyMu);
                rPos[0] = g_guestPendingRallyPos[0];
                rPos[1] = g_guestPendingRallyPos[1];
                rPos[2] = g_guestPendingRallyPos[2];
                forceRally = g_guestPendingRallyForce;
            }
            float p1Pos[4]{}, p1Rot[4]{};
            if (ReadEntityTransform(p1Entity, p1Pos, p1Rot)) {
                const float dx = p1Pos[0] - rPos[0];
                const float dy = p1Pos[1] - rPos[1];
                const float dz = p1Pos[2] - rPos[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                bool executeNow = false;
                float landOffset = 2.5f;
                if (forceRally) {
                    executeNow = true;
                    landOffset = 2.5f;
                } else {
                    const uint64_t armedMs = g_guestAutoRallyArmedMs.load(std::memory_order_relaxed);
                    if (dist <= 40.0f) {
                        g_guestHasPendingRally.store(false, std::memory_order_release);
                        g_guestAutoRallyArmedMs.store(0, std::memory_order_relaxed);
                        g_guestAutoRallyLastSec.store(-1, std::memory_order_relaxed);
                    } else if (dist <= 45.0f && armedMs == 0) {
                        g_guestHasPendingRally.store(false, std::memory_order_release);
                    } else {
                        const uint64_t startMs = (armedMs == 0) ? nowMs : armedMs;
                        if (armedMs == 0) {
                            g_guestAutoRallyArmedMs.store(nowMs, std::memory_order_relaxed);
                            g_guestAutoRallyLastSec.store(-1, std::memory_order_relaxed);
                        }
                        const uint64_t elapsed = nowMs - startMs;
                        if (elapsed < 3000ull) {
                            const int secLeft = static_cast<int>((3000ull - elapsed + 999ull) / 1000ull);
                            if (g_guestAutoRallyLastSec.exchange(secLeft, std::memory_order_relaxed) != secLeft) {
                                wchar_t tbuf[160]{};
                                std::swprintf(tbuf, 160,
                                              L"NG4 Co-op · 距离房主过远(%dm)，%d 秒后柔和集合至房主附近（靠近可取消）",
                                              static_cast<int>(dist), secLeft);
                                PostToast(tbuf);
                            }
                        } else {
                            executeNow = true;
                            landOffset = 3.5f;
                        }
                    }
                }
                if (executeNow) {
                    g_guestHasPendingRally.store(false, std::memory_order_release);
                    g_guestAutoRallyArmedMs.store(0, std::memory_order_relaxed);
                    g_guestAutoRallyLastSec.store(-1, std::memory_order_relaxed);
                    float dirX = dx, dirZ = dz;
                    const float xzLen = std::sqrt(dirX * dirX + dirZ * dirZ);
                    if (xzLen > 0.1f) {
                        dirX /= xzLen;
                        dirZ /= xzLen;
                    } else {
                        dirX = 1.0f;
                        dirZ = 0.0f;
                    }
                    float dstPos[4]{rPos[0] + dirX * landOffset, rPos[1] + 0.25f, rPos[2] + dirZ * landOffset, 1.0f};
                    WriteEntityTransform(p1Entity, dstPos, p1Rot);
                    if (p1Impl && g_moduleBase) {
                        reinterpret_cast<PlReturnIdleFn>(g_moduleBase + kRvaPlReturnIdle)(
                            reinterpret_cast<void*>(p1Impl), 0u);
                    }
                    {
                        std::lock_guard<std::mutex> lock(g_revivePosMu);
                        std::memcpy(g_checkpointPos, dstPos, sizeof(dstPos));
                        std::memcpy(g_checkpointRot, p1Rot, sizeof(p1Rot));
                        g_hasCheckpointPos.store(true, std::memory_order_release);
                    }
                    g_rallyCount.fetch_add(1u, std::memory_order_relaxed);
                    LogInfo("rally.guest_teleported force=" + std::string(forceRally ? "1" : "0") +
                            " dist=" + std::to_string(static_cast<int>(dist)));
                    PostToast(forceRally
                        ? L"NG4 Co-op · 房主发起全员集合，已传送至房主身旁！"
                        : L"NG4 Co-op · 已柔和集合至房主附近！");
                }
            }
        }
    }

    // Sample P1 PlayerStatePacket.
    PlayerStatePacket localPkt{};
    const bool haveP1Tf = ReadEntityTransform(p1Entity, localPkt.pos, localPkt.rot);
    if (haveP1Tf) {
        {
            AcquireSRWLockExclusive(&g_enemyLock);
            g_lastP1Pos[0] = localPkt.pos[0];
            g_lastP1Pos[1] = localPkt.pos[1];
            g_lastP1Pos[2] = localPkt.pos[2];
            g_hasP1Pos = true;
            ReleaseSRWLockExclusive(&g_enemyLock);
        }
        if (p1Impl) {
            SafeRead(p1Impl + 0x3C8, localPkt.hp);
            SafeRead(p1Impl + 0x3CC, localPkt.maxHp);
            SafeRead(p1Impl + 0x8054, localPkt.weaponId);
            SafeRead(p1Impl + 0x140, localPkt.actionState);
            SafeRead(p1Impl + 0x144, localPkt.actionSubState);
        }
        // Compute clamped 3D velocity using QPC dt for velocity-extrapolated interpolation:
        const uint64_t sampleUs = NowMicros();
        if (g_p1HavePrevPos && sampleUs > g_p1PrevPosUs) {
            const float dtSec = static_cast<float>(sampleUs - g_p1PrevPosUs) * 1e-6f;
            if (dtSec > 0.001f && dtSec < 0.25f) {
                const float dx = localPkt.pos[0] - g_p1PrevPos[0];
                const float dy = localPkt.pos[1] - g_p1PrevPos[1];
                const float dz = localPkt.pos[2] - g_p1PrevPos[2];
                const float dLen = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dLen > 10.0f) {
                    g_p1Velocity[0] = g_p1Velocity[1] = g_p1Velocity[2] = 0.0f;
                } else {
                    const float vx = dx / dtSec;
                    const float vy = dy / dtSec;
                    const float vz = dz / dtSec;
                    g_p1Velocity[0] = g_p1Velocity[0] * 0.35f + vx * 0.65f;
                    g_p1Velocity[1] = g_p1Velocity[1] * 0.35f + vy * 0.65f;
                    g_p1Velocity[2] = g_p1Velocity[2] * 0.35f + vz * 0.65f;
                    auto clampV = [](float v) { return v > 40.0f ? 40.0f : (v < -40.0f ? -40.0f : v); };
                    g_p1Velocity[0] = clampV(g_p1Velocity[0]);
                    g_p1Velocity[1] = clampV(g_p1Velocity[1]);
                    g_p1Velocity[2] = clampV(g_p1Velocity[2]);
                }
            } else {
                g_p1Velocity[0] = g_p1Velocity[1] = g_p1Velocity[2] = 0.0f;
            }
        }
        g_p1PrevPos[0] = localPkt.pos[0];
        g_p1PrevPos[1] = localPkt.pos[1];
        g_p1PrevPos[2] = localPkt.pos[2];
        g_p1PrevPosUs = sampleUs;
        g_p1HavePrevPos = true;
        localPkt.vel[0] = g_p1Velocity[0];
        localPkt.vel[1] = g_p1Velocity[1];
        localPkt.vel[2] = g_p1Velocity[2];
        localPkt.flags |= kPlayerFlagHasVelocity;
        if (std::fabs(g_p1Velocity[1]) < 0.8f) {
            localPkt.flags |= kPlayerFlagGrounded;
        }
        if (g_playerDowned.load(std::memory_order_relaxed)) {
            localPkt.flags |= kPlayerFlagDowned;
            localPkt.hp = 0;
        }
        {
            AcquireSRWLockShared(&g_inputLock);
            for (int k = 0; k < 4; ++k) localPkt.actionMasks[k] = g_latestP1Input.actionMasks[k];
            for (int k = 0; k < 3; ++k) localPkt.moveStick[k] = g_latestP1Input.moveStick[k];
            if (g_latestP1Input.hasMoveBlock) {
                std::memcpy(localPkt.moveBlock, g_latestP1Input.moveBlock, 52);
                localPkt.flags |= kPlayerFlagHasMoveBlock;
            }
            localPkt.inputSeq = g_latestP1Input.seq;
            ReleaseSRWLockShared(&g_inputLock);
        }
        {
            AcquireSRWLockShared(&g_wkmLock);
            localPkt.flags |= (static_cast<uint32_t>(g_p1WeaponPage & 1u)) |
                              ((g_p1WeaponSlot & 0xFFu) << 8) | kPlayerFlagHasWkm;
            ReleaseSRWLockShared(&g_wkmLock);
        }
        if (inPlayableLevel) {
            localPkt.flags |= kPlayerFlagInLevel;
        }
        // Pack live characterId, costumeId, weapon skins, Seori state & active loadout into protoFlags+reserved.
        PlayerOutfitPayload outfit{};
        outfit.characterId = g_localCharId.load(std::memory_order_relaxed);
        const int lobbyChar = g_preferredLobbyChar.load(std::memory_order_relaxed);
        if (!inPlayableLevel && lobbyChar >= 0 && !g_isNetHost.load(std::memory_order_relaxed)) {
            outfit.characterId = static_cast<uint32_t>(lobbyChar);
        }
        outfit.costumeId = static_cast<uint8_t>(g_localCostumeId.load(std::memory_order_relaxed) & 0xFFu);
        outfit.weaponSkinMask = g_localWeaponSkinMask.load(std::memory_order_relaxed);
        outfit.hasWeaponSkins = true;
        outfit.isSeori = g_localSeoriActive.load(std::memory_order_relaxed);
        outfit.worldGatePaused = g_worldGatePauseApplied.load(std::memory_order_relaxed);
        {
            AcquireSRWLockShared(&g_wkmLock);
            outfit.weaponPage = static_cast<uint8_t>(g_p1WeaponPage & 1u);
            outfit.weaponSlot = static_cast<uint8_t>(g_p1WeaponSlot & 0xFFu);
            ReleaseSRWLockShared(&g_wkmLock);
        }
        outfit.outfitRevision = g_localOutfitRev.load(std::memory_order_relaxed);
        outfit.equippedWeaponId = localPkt.weaponId;
        PackPlayerOutfit(outfit, localPkt.protoFlags, localPkt.reserved);
        std::lock_guard<std::mutex> lock(g_stateMu);
        g_localState = localPkt;
        g_hasLocalState = true;
        g_mirrorBuf.Push(localPkt);
    }

    // Drive all 3 remote slots + Live Mid-Game Costume / Weapon-Skin / Character Sync!
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        // Delayed forced DynaJoint cloth/tassel rebind after ModelComp mesh swap / spawn.
        if (g_slots[i].clothRefreshCountdown > 0) {
            const int c = --g_slots[i].clothRefreshCountdown;
            if (c == 38 || c == 24 || c == 2) {
                ForceRebindRemoteDynaJoint(i, pm, g_slots[i].appliedCostumeId, c == 2);
            }
        }
        bool haveTarget = false;
        bool fromMirror = false;
        PlayerStatePacket target{};
        if (i == 0 && g_mirrorTest.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> lock(g_stateMu);
            haveTarget = g_mirrorBuf.SampleDelayed(
                static_cast<size_t>(g_mirrorDelay.load(std::memory_order_relaxed)),
                g_mirrorOffsetX.load(std::memory_order_relaxed), target);
            fromMirror = haveTarget;
        } else {
            std::lock_guard<std::mutex> lock(g_stateMu);
            if (g_slots[i].hasRemoteState) {
                target = g_slots[i].remoteState;
                haveTarget = true;
            }
        }

        // Check for live mid-game Costume swap (STRICT same-skeleton ModelComp swap only!).
        if (haveTarget && inPlayableLevel && g_slots[i].entity.load(std::memory_order_relaxed) != 0 &&
            g_slots[i].overrideOn.load(std::memory_order_relaxed)) {
            PlayerOutfitPayload desired{};
            if (UnpackPlayerOutfit(target.protoFlags, target.reserved, desired)) {
                // Never let solo-test force_p2_* INI values override real Steam P2P friends!
                if (!g_inRealP2P.load(std::memory_order_relaxed)) {
                    const int forceChar = g_forceP2Char.load(std::memory_order_relaxed);
                    const int forceCostume = g_forceP2Costume.load(std::memory_order_relaxed);
                    if (forceChar >= 0) desired.characterId = static_cast<uint32_t>(forceChar);
                    if (forceCostume >= 0) desired.costumeId = static_cast<uint8_t>(forceCostume);
                }
                desired.characterId = SanitizeCharacterForEnv(desired.characterId);

                // Strict same-skeleton guard: NEVER put a Ryu mesh onto a Yakumo skeleton or
                // vice versa (eliminates 100% of physics stretching even on stream timeout fallback!).
                if (BaseCharOf(desired.characterId) == g_slots[i].spawnedBaseChar &&
                    (!fromMirror || desired.costumeId != g_slots[i].appliedCostumeId)) {
                    const uint32_t localCharNow = g_localCharId.load(std::memory_order_relaxed);
                    const uint8_t localCostumeNow = static_cast<uint8_t>(g_localCostumeId.load(std::memory_order_relaxed));
                    const bool sameAsP1 = (desired.characterId == localCharNow &&
                                           desired.costumeId == localCostumeNow);
                    const uint64_t pmSeq = g_pmCostumeReadySeq.load(std::memory_order_relaxed);
                    const bool needModelSwap = (desired.characterId != g_slots[i].appliedCharId) ||
                                               (desired.costumeId != g_slots[i].appliedCostumeId) ||
                                               (sameAsP1 && g_slots[i].appliedPmCostumeSeq != pmSeq &&
                                                desired.costumeId != 0u);
                    if (needModelSwap && pm) {
                        uint64_t pmBodyPtr = 0;
                        uint8_t pmReady = 1;
                        SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x388u, pmBodyPtr);
                        SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x237Du, pmReady);

                        if (sameAsP1 && pmBodyPtr != 0 && pmReady != 0) {
                            // Fast path: P1's pm+0x388 (body) & pm+0x488 (facial) are ALREADY loaded!
                            ApplyCostumeSlotsToRemote(i,
                                reinterpret_cast<uint8_t*>(pm) + 0x388u,
                                reinterpret_cast<uint8_t*>(pm) + 0x488u,
                                desired.characterId, desired.costumeId);
                        } else if (!sameAsP1 || pmBodyPtr == 0) {
                            // Stream requested costume in this slot's own ResourceSlot and verify RAM load!
                            if (g_slots[i].streamingCharId != desired.characterId ||
                                g_slots[i].streamingCostumeId != desired.costumeId ||
                                g_slots[i].customBodyRes[0] == 0) {
                                StartCustomCostumeStream(i, pm, desired.characterId, desired.costumeId, n);
                            } else if (IsSlotLoadedInMemory(g_slots[i].customBodyRes)) {
                                if (g_slots[i].streamReadyAtCall == 0) {
                                    g_slots[i].streamReadyAtCall = n;
                                } else if (n >= g_slots[i].streamReadyAtCall + 6ull) {
                                    ApplyCostumeSlotsToRemote(i,
                                        g_slots[i].customBodyRes,
                                        g_slots[i].customFacialRes,
                                        desired.characterId, desired.costumeId);
                                }
                            } else if (n >= g_slots[i].streamStartedAtCall + 240ull) {
                                LogWarn("outfit.stream_timeout slot=" + std::to_string(i) +
                                        " char=" + std::to_string(desired.characterId) +
                                        " costume=" + std::to_string(desired.costumeId));
                                g_slots[i].streamingCharId = 0xFFFFFFFFu;
                                g_slots[i].streamingCostumeId = 0xFFu;
                                g_slots[i].streamReadyAtCall = 0;
                                g_slots[i].appliedCharId = desired.characterId;
                                g_slots[i].appliedCostumeId = desired.costumeId;
                            }
                        }
                    }
                }
            }
        }
        DriveRemoteSlot(i, haveTarget, fromMirror, target);
    }
}

DWORD WINAPI InitThreadProc(LPVOID) {
    Sleep(2500);
    if (g_stop.load()) return 0;
    if (!FindMainTextSection()) {
        LogError("p2.init.failed reason=no_text_section");
        return 0;
    }
    const uint64_t textBaseAddr = reinterpret_cast<uint64_t>(g_textPtr);
    const uint8_t* found[kRuleCount]{};
    auto isCoreRule = [](size_t idx) {
        return idx <= 8 || idx == 12;
    };
    for (size_t i = 0; i < kRuleCount; ++i) {
        const auto res = ScanAobPattern(g_textPtr, g_textSize, textBaseAddr, kVerifiedAobRules[i].pattern);
        if (!res.pattern_valid || res.hit_count != 1) {
            if (isCoreRule(i)) {
                LogError(std::string("p2.aob.failed id=") + kVerifiedAobRules[i].id +
                         " count=" + std::to_string(res.hit_count));
                return 0;
            }
            LogWarn(std::string("p2.aob.optional_miss id=") + kVerifiedAobRules[i].id +
                    " count=" + std::to_string(res.hit_count));
            continue;
        }
        const uint64_t actualRva = res.first_address - g_moduleBase;
        if (actualRva != kVerifiedAobRules[i].expectedRva) {
            char buf[192]{};
            std::snprintf(buf, sizeof(buf),
                          "p2.aob.rva_mismatch id=%s actual_rva=0x%llx expected_rva=0x%x",
                          kVerifiedAobRules[i].id, static_cast<unsigned long long>(actualRva),
                          kVerifiedAobRules[i].expectedRva);
            if (isCoreRule(i)) {
                LogError(buf);
                return 0;
            }
            LogWarn(buf);
            continue;
        }
        found[i] = reinterpret_cast<const uint8_t*>(res.first_address);
        if (g_stop.load()) return 0;
    }
    g_builderFn = const_cast<uint8_t*>(found[1]);
    g_ctxFn = const_cast<uint8_t*>(found[2]);
    g_tmplFn = const_cast<uint8_t*>(found[3]);
    g_setPosFn = const_cast<uint8_t*>(found[4]);
    g_setRotFn = const_cast<uint8_t*>(found[5]);

    const bool ok1 = InstallHook(g_pmHook, reinterpret_cast<uint64_t>(found[0]),
                                 reinterpret_cast<void*>(&HookPlayerManagerUpdate), kStealPm,
                                 "player_manager_update", kVerifiedAobRules[0].expectedRva,
                                 reinterpret_cast<void**>(&g_pmTramp));
    const bool ok2 = InstallHook(g_inputHook, reinterpret_cast<uint64_t>(found[6]),
                                 reinterpret_cast<void*>(&HookInputFlags), kStealInputFlags,
                                 "input_flags_update", kVerifiedAobRules[6].expectedRva,
                                 reinterpret_cast<void**>(&g_inputTramp));
    const bool ok3 = InstallHook(g_hudHook, reinterpret_cast<uint64_t>(found[7]),
                                 reinterpret_cast<void*>(&HookPlayerItemHudUpdate), kStealItemHud,
                                 "player_item_hud_update", kVerifiedAobRules[7].expectedRva,
                                 reinterpret_cast<void**>(&g_hudTramp));
    const bool ok4 = InstallHook(g_plUpdateHook, reinterpret_cast<uint64_t>(found[8]),
                                 reinterpret_cast<void*>(&HookPl0000Update), kStealPlUpdate,
                                 "pl0000_impl_update", kVerifiedAobRules[8].expectedRva,
                                 reinterpret_cast<void**>(&g_plUpdateTramp));
    const bool ok8 = InstallHook(g_plInputHook, reinterpret_cast<uint64_t>(found[12]),
                                 reinterpret_cast<void*>(&HookPlInputUpdate), kStealPlInput,
                                 "pl_input_update_613950", kVerifiedAobRules[12].expectedRva,
                                 reinterpret_cast<void**>(&g_plInputTramp));
    const bool ok9 = found[13] && InstallHook(g_plLockOnHook, reinterpret_cast<uint64_t>(found[13]),
                                              reinterpret_cast<void*>(&HookPlLockOn60C650), kStealPlLockOn,
                                              "pl_lockon_60c650", kVerifiedAobRules[13].expectedRva,
                                              reinterpret_cast<void**>(&g_plLockOnTramp));
    const bool ok10 = found[14] && InstallHook(g_hudEventHook, reinterpret_cast<uint64_t>(found[14]),
                                               reinterpret_cast<void*>(&HookHudEventE32C70), kStealHudEvent,
                                               "hud_event_e32c70", kVerifiedAobRules[14].expectedRva,
                                               reinterpret_cast<void**>(&g_hudEventTramp));
    const bool ok11 = found[15] && InstallHook(g_titleActionHook, reinterpret_cast<uint64_t>(found[15]),
                                               reinterpret_cast<void*>(&HookTitleMenuAction), kStealTitleAction,
                                               "title_menu_item_action_ebb830", kVerifiedAobRules[15].expectedRva,
                                               reinterpret_cast<void**>(&g_titleActionTramp));
    const bool ok12 = found[18] && InstallHook(g_plLockOnCursorHook, reinterpret_cast<uint64_t>(found[18]),
                                               reinterpret_cast<void*>(&HookPlLockOnCursor576C10), kStealPlLockOnCursor,
                                               "pl_lockon_cursor_576c10", kVerifiedAobRules[18].expectedRva,
                                               reinterpret_cast<void**>(&g_plLockOnCursorTramp));
    const bool ok13 = found[19] && InstallHook(g_saveWriteHook, reinterpret_cast<uint64_t>(found[19]),
                                               reinterpret_cast<void*>(&HookSaveDataWrite), kStealSaveWrite,
                                               "save_data_write_102e040", kVerifiedAobRules[19].expectedRva,
                                               reinterpret_cast<void**>(&g_saveWriteTramp));
    const bool ok14 = found[20] && InstallHook(g_costumeLoadedHook, reinterpret_cast<uint64_t>(found[20]),
                                               reinterpret_cast<void*>(&HookOnCostumeLoaded), kStealCostumeLoaded,
                                               "on_costume_loaded_62ab90", kVerifiedAobRules[20].expectedRva,
                                               reinterpret_cast<void**>(&g_costumeLoadedTramp));
    const bool ok15 = found[21] && InstallHook(g_chapterChallengeHook, reinterpret_cast<uint64_t>(found[21]),
                                               reinterpret_cast<void*>(&HookTitleChapterChallenge), kStealChapterChallenge,
                                               "title_chapter_challenge_ed2950", kVerifiedAobRules[21].expectedRva,
                                               reinterpret_cast<void**>(&g_chapterChallengeTramp));
    const bool ok16 = found[22] && InstallHook(g_chapterSelectHook, reinterpret_cast<uint64_t>(found[22]),
                                               reinterpret_cast<void*>(&HookChapterSelectUpdate), kStealChapterSelect,
                                               "chapter_select_update_eb0150", kVerifiedAobRules[22].expectedRva,
                                               reinterpret_cast<void**>(&g_chapterSelectTramp));
    const bool ok17 = found[23] && InstallHook(g_titleSceneOwnerHook, reinterpret_cast<uint64_t>(found[23]),
                                               reinterpret_cast<void*>(&HookTitleSceneOwnerUpdate), kStealTitleSceneOwner,
                                               "title_scene_owner_update_896c10", kVerifiedAobRules[23].expectedRva,
                                               reinterpret_cast<void**>(&g_titleSceneOwnerTramp));
    const bool ok18 = found[24] && InstallHook(g_gameOverHook, reinterpret_cast<uint64_t>(found[24]),
                                               reinterpret_cast<void*>(&HookGameOverTrigger), kStealGameOver,
                                               "gameover_trigger_ad3dd0", kVerifiedAobRules[24].expectedRva,
                                               reinterpret_cast<void**>(&g_gameOverTramp));
    const bool ok19 = found[25] && InstallHook(g_eventSkipHook, reinterpret_cast<uint64_t>(found[25]),
                                               reinterpret_cast<void*>(&HookEventSkipUpdate), kStealEventSkip,
                                               "event_skip_update_e72790", kVerifiedAobRules[25].expectedRva,
                                               reinterpret_cast<void**>(&g_eventSkipTramp));
    const bool ok20 = found[26] && InstallHook(g_sortieMenuHook, reinterpret_cast<uint64_t>(found[26]),
                                               reinterpret_cast<void*>(&HookSortieMenuUpdate), kStealSortieMenu,
                                               "sortie_menu_update_ec0450", kVerifiedAobRules[26].expectedRva,
                                               reinterpret_cast<void**>(&g_sortieMenuTramp));
    const bool ok21 = found[27] && InstallHook(g_plApplyHpDamageHook, reinterpret_cast<uint64_t>(found[27]),
                                               reinterpret_cast<void*>(&HookPlApplyHpDamage), kStealPlApplyHpDamage,
                                               "pl_apply_hp_damage_571d30", kVerifiedAobRules[27].expectedRva,
                                               reinterpret_cast<void**>(&g_plApplyHpDamageTramp));
    const bool ok22 = (kRuleCount > 29 && found[29]) &&
                      InstallHook(g_pmFinalizeHook, reinterpret_cast<uint64_t>(found[29]),
                                  reinterpret_cast<void*>(&HookPmFinalize62BD20), kStealPmFinalize,
                                  "pm_finalize_62bd20", kVerifiedAobRules[29].expectedRva,
                                  reinterpret_cast<void**>(&g_pmFinalizeTramp));
    const bool ok23 = (kRuleCount > 30 && found[30]) &&
                      InstallHook(g_pmSceneUnloadHook, reinterpret_cast<uint64_t>(found[30]),
                                  reinterpret_cast<void*>(&HookPmSceneUnload62D130), kStealPmSceneUnload,
                                  "pm_scene_unload_62d130", kVerifiedAobRules[30].expectedRva,
                                  reinterpret_cast<void**>(&g_pmSceneUnloadTramp));
    const bool ok24 = (kRuleCount > 31 && found[31]) &&
                      InstallHook(g_bbSendSignalHook, reinterpret_cast<uint64_t>(found[31]),
                                  reinterpret_cast<void*>(&HookBbSendSignalA1D960), kStealBbSendSignal,
                                  "bb_send_signal_a1d960", kVerifiedAobRules[31].expectedRva,
                                  reinterpret_cast<void**>(&g_bbSendSignalTramp));
    g_saveGuardInstalled.store(ok13, std::memory_order_release);
    // Call-only helpers: fall back to verified RVA if another mod hooked entry.
    if (found[16]) g_pauseSetFn = reinterpret_cast<PauseSetFn>(const_cast<uint8_t*>(found[16]));
    else if (ReadableRange(g_moduleBase + kVerifiedAobRules[16].expectedRva, 8))
        g_pauseSetFn = reinterpret_cast<PauseSetFn>(g_moduleBase + kVerifiedAobRules[16].expectedRva);
    if (found[17]) g_pauseGetFn = reinterpret_cast<PauseGetFn>(const_cast<uint8_t*>(found[17]));
    else if (ReadableRange(g_moduleBase + kVerifiedAobRules[17].expectedRva, 8))
        g_pauseGetFn = reinterpret_cast<PauseGetFn>(g_moduleBase + kVerifiedAobRules[17].expectedRva);
    if (kRuleCount > 28 && found[28])
        g_emDelimbVisualFn = reinterpret_cast<EmDelimbVisualFn>(const_cast<uint8_t*>(found[28]));
    else if (kRuleCount > 28 && ReadableRange(g_moduleBase + kVerifiedAobRules[28].expectedRva, 8))
        g_emDelimbVisualFn = reinterpret_cast<EmDelimbVisualFn>(g_moduleBase + kVerifiedAobRules[28].expectedRva);
    if (kRuleCount > 32 && found[32])
        g_bbTryGetFn = reinterpret_cast<BbTryGetFn>(const_cast<uint8_t*>(found[32]));
    else if (kRuleCount > 32 && ReadableRange(g_moduleBase + kVerifiedAobRules[32].expectedRva, 8))
        g_bbTryGetFn = reinterpret_cast<BbTryGetFn>(g_moduleBase + kVerifiedAobRules[32].expectedRva);
    if (kRuleCount > 33 && found[33])
        g_pcmGetFn = reinterpret_cast<PcmGetFn>(const_cast<uint8_t*>(found[33]));
    else if (kRuleCount > 33 && ReadableRange(g_moduleBase + kVerifiedAobRules[33].expectedRva, 8))
        g_pcmGetFn = reinterpret_cast<PcmGetFn>(g_moduleBase + kVerifiedAobRules[33].expectedRva);
    bool emOk = false;
    if (g_enableEnemyHooks.load(std::memory_order_relaxed) && found[9] && found[10] && found[11]) {
        const bool ok5 = InstallHook(g_emUpdateHook, reinterpret_cast<uint64_t>(found[9]),
                                     reinterpret_cast<void*>(&HookEmBaseUpdate), kStealEmUpdate,
                                     "embase_update", kVerifiedAobRules[9].expectedRva,
                                     reinterpret_cast<void**>(&g_emUpdateTramp));
        const bool ok6 = InstallHook(g_emDamageHook, reinterpret_cast<uint64_t>(found[10]),
                                     reinterpret_cast<void*>(&HookEmApplyDamage), kStealEmDamage,
                                     "embase_apply_damage", kVerifiedAobRules[10].expectedRva,
                                     reinterpret_cast<void**>(&g_emDamageTramp));
        const bool ok7 = InstallHook(g_emDtorHook, reinterpret_cast<uint64_t>(found[11]),
                                     reinterpret_cast<void*>(&HookEmBaseDtor), kStealEmDtor,
                                     "embase_dtor", kVerifiedAobRules[11].expectedRva,
                                     reinterpret_cast<void**>(&g_emDtorTramp));
        emOk = ok5 && ok6 && ok7;
    }
    g_enemyHooksInstalled.store(emOk, std::memory_order_release);
    g_hooksInstalled.store(ok1 && ok2 && ok3 && ok4 && ok8, std::memory_order_release);
    LogInfo(std::string("p2.ready hooks_ok=") + (g_hooksInstalled.load() ? "1" : "0") +
            " pm=" + (ok1 ? "1" : "0") + " input=" + (ok2 ? "1" : "0") +
            " world_move=" + (ok8 ? "1" : "0") +
            " hud_guard=" + (ok3 ? "1" : "0") + " wkm_cam_guard=" + (ok4 ? "1" : "0") +
            " lockui=" + (ok9 && ok10 && ok12 ? "1" : "0") + " lockcursor=" + (ok12 ? "1" : "0") +
            " ui_gate=" + (ok11 ? "1" : "0") + " save_guard=" + (ok13 ? "1" : "0") +
            " outfit_hook=" + (ok14 ? "1" : "0") +
            " guest_auto=" + (ok15 && ok16 && ok17 ? "1" : "0") +
            " death_revive=" + (ok18 ? "1" : "0") +
            " cutscene_sync=" + (ok19 ? "1" : "0") +
            " sortie_lock=" + (ok20 ? "1" : "0") +
            " hp_auth=" + (ok21 ? "1" : "0") +
            " pm_cleanup=" + (ok22 && ok23 ? "1" : "0") +
            " world_m1=" + (ok24 && g_bbTryGetFn && g_pcmGetFn ? "1" : "0") +
            " em_delimb=" + (g_emDelimbVisualFn ? "1" : "0") +
            " enemy_hooks=" + (emOk ? "1" : "0") +
            " slots=" + std::to_string(kMaxRemoteSlots));
    if (g_hooksInstalled.load()) {
        PostToast(L"NG4 Co-op 0.9.9 (M1) · 机关门禁黑板信号 + 关卡进度同步 + 防穿门卡墙保护");
    }
    return 0;
}

} // namespace

void Start(const UnifiedConfig& initialConfig, const std::wstring& configPath) {
    if (g_started.exchange(true, std::memory_order_acq_rel)) return;
    {
        std::lock_guard<std::mutex> lock(g_cfgMu);
        g_cfg = initialConfig;
        g_cfgPath = configPath;
    }
    SyncAtomicsFromConfig(initialConfig);
    if (!initialConfig.enable_p2_hooks) {
        LogInfo("p2.disabled_by_config");
        return;
    }
    g_stop.store(false);
    g_initThread = CreateThread(nullptr, 0, &InitThreadProc, nullptr, 0, nullptr);
}

void Stop() {
    g_stop.store(true);
    if (g_initThread) {
        WaitForSingleObject(g_initThread, 3000);
        CloseHandle(g_initThread);
        g_initThread = nullptr;
    }
    RestoreHook(g_bbSendSignalHook, "bb_send_signal_a1d960");
    RestoreHook(g_pmSceneUnloadHook, "pm_scene_unload_62d130");
    RestoreHook(g_pmFinalizeHook, "pm_finalize_62bd20");
    RestoreHook(g_plApplyHpDamageHook, "pl_apply_hp_damage_571d30");
    RestoreHook(g_sortieMenuHook, "sortie_menu_update_ec0450");
    RestoreHook(g_eventSkipHook, "event_skip_update_e72790");
    RestoreHook(g_gameOverHook, "gameover_trigger_ad3dd0");
    RestoreHook(g_titleSceneOwnerHook, "title_scene_owner_update_896c10");
    RestoreHook(g_chapterSelectHook, "chapter_select_update_eb0150");
    RestoreHook(g_chapterChallengeHook, "title_chapter_challenge_ed2950");
    RestoreHook(g_costumeLoadedHook, "on_costume_loaded_62ab90");
    RestoreHook(g_saveWriteHook, "save_data_write_102e040");
    RestoreHook(g_plLockOnCursorHook, "pl_lockon_cursor_576c10");
    RestoreHook(g_titleActionHook, "title_menu_item_action_ebb830");
    RestoreHook(g_hudEventHook, "hud_event_e32c70");
    RestoreHook(g_plLockOnHook, "pl_lockon_60c650");
    RestoreHook(g_plInputHook, "pl_input_update_613950");
    RestoreHook(g_emDtorHook, "embase_dtor");
    RestoreHook(g_emDamageHook, "embase_apply_damage");
    RestoreHook(g_emUpdateHook, "embase_update");
    RestoreHook(g_plUpdateHook, "pl0000_impl_update");
    RestoreHook(g_hudHook, "player_item_hud_update");
    RestoreHook(g_inputHook, "input_flags_update");
    RestoreHook(g_pmHook, "player_manager_update");
    ClearTrackedEnemies();
    ClearWorldSignals();
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) ResetRemoteSlot(i);
    g_enemyHooksInstalled.store(false, std::memory_order_release);
    g_hooksInstalled.store(false, std::memory_order_release);
}

void ApplyConfig(const UnifiedConfig& cfg) {
    std::lock_guard<std::mutex> lock(g_cfgMu);
    g_cfg = cfg;
    SyncAtomicsFromConfig(cfg);
}

UnifiedConfig GetConfig() {
    std::lock_guard<std::mutex> lock(g_cfgMu);
    return g_cfg;
}

void RequestSpawnP2() {
    g_spawnRequested.store(true, std::memory_order_release);
    LogInfo("p2.spawn.requested");
}

void SetNetworkRole(bool inRealP2P, bool isHost, int connectedPeers) {
    g_inRealP2P.store(inRealP2P, std::memory_order_release);
    g_isNetHost.store(isHost, std::memory_order_release);
    g_connectedPeerCount.store(connectedPeers, std::memory_order_release);
}

void SetLocalUdpActive(bool active) {
    g_localUdpActive.store(active, std::memory_order_release);
}

void SetGuestAutoEntryMode(bool active, bool launchAuthorized, int targetChapterIndex) {
    const bool prevActive = g_guestAutoEntryActive.exchange(active, std::memory_order_acq_rel);
    g_guestTargetChapter.store(targetChapterIndex, std::memory_order_relaxed);
    if (!active) {
        g_guestAutoLaunchNow.store(false, std::memory_order_release);
        g_guestAutoEntryStage.store(0, std::memory_order_release);
        g_guestSelectedChapter.store(-1, std::memory_order_release);
        g_guestSelectedDifficulty.store(-1, std::memory_order_release);
        g_guestModLaunchCommitted.store(false, std::memory_order_release);
        g_guestCharAppliedLogged.store(false, std::memory_order_release);
        g_chapterState2Frames.store(0, std::memory_order_relaxed);
        g_guestSaveUiToasted.store(false, std::memory_order_relaxed);
        g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
        g_guestLaunchToasted.store(false, std::memory_order_relaxed);
        g_guestPushToSaveUi.store(false, std::memory_order_release);
        g_guestReopenEquipReq.store(false, std::memory_order_release);
        g_guestEquipOpenDispatched.store(false, std::memory_order_release);
        g_guestWasInEquipMenu.store(false, std::memory_order_release);
        g_guestLoadoutDone.store(false, std::memory_order_release);
        g_guestRequestShowOverlay.store(false, std::memory_order_release);
        return;
    }
    if (!prevActive) {
        g_guestAutoEntryStage.store(1, std::memory_order_release);
        g_guestSelectedChapter.store(-1, std::memory_order_release);
        g_guestSelectedDifficulty.store(-1, std::memory_order_release);
        g_guestModLaunchCommitted.store(false, std::memory_order_release);
        g_guestCharAppliedLogged.store(false, std::memory_order_release);
        g_chapterState2Frames.store(0, std::memory_order_relaxed);
        g_guestSaveUiToasted.store(false, std::memory_order_relaxed);
        g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
        g_guestLaunchToasted.store(false, std::memory_order_relaxed);
        g_guestPushToSaveUi.store(false, std::memory_order_release);
        g_guestReopenEquipReq.store(false, std::memory_order_release);
        g_guestEquipOpenDispatched.store(false, std::memory_order_release);
        g_guestWasInEquipMenu.store(false, std::memory_order_release);
        g_guestLoadoutDone.store(false, std::memory_order_release);
        g_guestRequestShowOverlay.store(false, std::memory_order_release);
        LogInfo("guest_auto_entry.enabled chapter=" + std::to_string(targetChapterIndex));
    }
    g_guestAutoLaunchNow.store(launchAuthorized, std::memory_order_release);
}

void RequestGuestStartNativeFlow() {
    if (!g_guestAutoEntryActive.load(std::memory_order_acquire)) return;
    g_guestLoadoutDone.store(false, std::memory_order_release);
    g_guestWasInEquipMenu.store(false, std::memory_order_release);
    g_guestEquipOpenDispatched.store(false, std::memory_order_release);
    g_guestSaveUiToasted.store(false, std::memory_order_relaxed);
    g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
    g_guestPushToSaveUi.store(true, std::memory_order_release);
    LogInfo("guest_auto_entry.start_native_flow_requested");
}

void RequestGuestReopenEquipMenu() {
    if (!g_guestAutoEntryActive.load(std::memory_order_acquire)) return;
    g_guestEquipUiToasted.store(false, std::memory_order_relaxed);
    g_guestEquipOpenDispatched.store(false, std::memory_order_release);
    g_guestReopenEquipReq.store(true, std::memory_order_release);
    LogInfo("guest_auto_entry.reopen_equip_requested");
}

bool ConsumeGuestShowOverlayRequest() {
    return g_guestRequestShowOverlay.exchange(false, std::memory_order_acq_rel);
}

void SetModEnvironment(const ModEnvironment& env) {
    std::lock_guard<std::mutex> lock(g_modEnvMu);
    g_modEnv = env;
}

void SetSaveGuardState(bool activeForCoopGuest, bool soloTestOverride) {
    g_saveGuardCoopGuest.store(activeForCoopGuest, std::memory_order_release);
    g_saveGuardSoloTest.store(soloTestOverride, std::memory_order_release);
}

void SetDeathReviveTestMode(bool enabled) {
    g_soloDeathReviveTest.store(enabled, std::memory_order_release);
}

void SetLocalSeoriActive(bool isSeori) {
    const bool prev = g_localSeoriActive.exchange(isSeori, std::memory_order_relaxed);
    if (prev != isSeori) g_localOutfitRev.fetch_add(1u, std::memory_order_relaxed);
}

bool BuildLocalStageSync(StageSyncPacket& out) {
    out = StageSyncPacket{};
    const uint64_t nowMs = GetTickCount64();
    const bool inLevel = g_inPlayableLevel.load(std::memory_order_relaxed);
    const bool paused = g_worldGatePauseDesired.load(std::memory_order_relaxed) ||
                        g_worldGatePauseApplied.load(std::memory_order_relaxed);
    const bool launching = g_hostLaunchBroadcast.load(std::memory_order_relaxed) || inLevel;
    const uint64_t csMs = g_lastCutsceneTickMs.load(std::memory_order_relaxed);
    const bool inCutscene = (csMs != 0 && (nowMs - csMs) <= 1000ull);
    const bool inBattle = inLevel && g_hostInBattle.load(std::memory_order_relaxed);
    const bool battleCleared = inLevel && (nowMs < g_hostBattleClearUntilMs.load(std::memory_order_relaxed));
    const bool forceRally = inLevel && (nowMs < g_hostForceRallyUntilMs.load(std::memory_order_relaxed));
    const bool chapterEnded = !inLevel && g_hostChapterEnded.load(std::memory_order_relaxed);
    if (inLevel) out.flags |= kStageFlagHostInLevel;
    if (paused) out.flags |= kStageFlagWorldGatePaused;
    if (launching) out.flags |= kStageFlagHostLaunching;
    if (inCutscene) out.flags |= kStageFlagHostInCutscene;
    if (inCutscene && inLevel) out.flags |= kStageFlagCutsceneHold;
    if (inBattle) out.flags |= kStageFlagHostInBattle;
    if (battleCleared) out.flags |= kStageFlagBattleCleared;
    if (forceRally) out.flags |= kStageFlagForceRally;
    if (chapterEnded) out.flags |= kStageFlagHostChapterEnded;
    out.stageToken = g_currentStageToken.load(std::memory_order_relaxed);
    out.hostChapterIndex = static_cast<uint8_t>(g_hostSelectedChapter.load(std::memory_order_relaxed) & 0xFF);
    out.cutsceneSkipSeq = g_hostCutsceneSkipSeq.load(std::memory_order_relaxed);
    out.hostDifficulty = g_hostSelectedDifficulty.load(std::memory_order_relaxed);
    out.rallySeq = static_cast<uint16_t>(g_hostRallySeq.load(std::memory_order_relaxed) & 0xFFFFu);
    out.encounterSeq = static_cast<uint8_t>(g_hostEncounterSeq.load(std::memory_order_relaxed) & 0xFFu);
    out.hostAliveEnemies = static_cast<uint8_t>(g_hostAliveEnemiesCount.load(std::memory_order_relaxed) & 0xFFu);
    if (inLevel && g_localHasProgress.load(std::memory_order_acquire)) {
        out.flags |= kStageFlagHasProgress;
        out.progressMissionId = g_localProgressMissionId.load(std::memory_order_relaxed);
        out.progressStepIdx = g_localProgressStepIdx.load(std::memory_order_relaxed);
        out.progressCounterId = g_localProgressCounterId.load(std::memory_order_relaxed);
    }
    out.worldSigSeq = g_worldSigSeq.load(std::memory_order_relaxed);
    if (inLevel) {
        AcquireSRWLockShared(&g_enemyLock);
        if (g_hasP1Pos) {
            out.hostPos[0] = g_lastP1Pos[0];
            out.hostPos[1] = g_lastP1Pos[1];
            out.hostPos[2] = g_lastP1Pos[2];
            out.flags |= kStageFlagHostHasPos;
        }
        ReleaseSRWLockShared(&g_enemyLock);
    }
    int inLevelPeers = 0;
    {
        std::lock_guard<std::mutex> lock(g_stateMu);
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
            if (g_slots[i].hasRemoteState && (g_slots[i].remoteState.flags & kPlayerFlagInLevel)) {
                ++inLevelPeers;
            }
        }
    }
    out.inLevelCount = static_cast<uint8_t>(inLevelPeers + (inLevel ? 1 : 0));
    out.totalPeers = static_cast<uint8_t>(g_connectedPeerCount.load(std::memory_order_relaxed));
    return true;
}

bool ConsumeUrgentStageSyncFlag() {
    return g_stageSyncUrgent.exchange(false, std::memory_order_acq_rel);
}

bool TryPopLocalWorldSignal(WorldSignalPacket& out) {
    AcquireSRWLockExclusive(&g_worldSigLock);
    if (g_outboundWorldSignals.empty()) {
        ReleaseSRWLockExclusive(&g_worldSigLock);
        return false;
    }
    out = g_outboundWorldSignals.front();
    g_outboundWorldSignals.pop_front();
    ReleaseSRWLockExclusive(&g_worldSigLock);
    return true;
}

void PushRemoteWorldSignal(const WorldSignalPacket& sig) {
    if (sig.signalName[0] == '\0') return;
    AcquireSRWLockExclusive(&g_worldSigLock);
    if (g_inboundWorldSignals.size() >= 64) g_inboundWorldSignals.pop_front();
    g_inboundWorldSignals.push_back(sig);
    ReleaseSRWLockExclusive(&g_worldSigLock);
}

void RequestHostRallyPeers() {
    if (!g_inPlayableLevel.load(std::memory_order_relaxed)) {
        PostToast(L"NG4 Co-op · Home 全员集合仅在关卡内可用");
        return;
    }
    if (g_inRealP2P.load(std::memory_order_relaxed) && !g_isNetHost.load(std::memory_order_relaxed)) {
        PostToast(L"NG4 Co-op · 仅房主可发起全员集合传送");
        return;
    }
    const uint32_t seq = g_hostRallySeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
    g_hostForceRallyUntilMs.store(GetTickCount64() + 2500ull, std::memory_order_release);
    g_rallyCount.fetch_add(1u, std::memory_order_relaxed);
    LogInfo("rally.host_manual_triggered seq=" + std::to_string(seq));
    PostToast(L"NG4 Co-op · 已发送全员集合指令，正在将队友拉到你身边！");
}

void ApplyRemoteStageSync(const StageSyncPacket& sync) {
    if (g_isNetHost.load(std::memory_order_relaxed)) return;
    const uint64_t nowMs = GetTickCount64();
    g_remoteHostChapter.store(static_cast<int>(sync.hostChapterIndex), std::memory_order_relaxed);
    g_remoteHostDifficulty.store(static_cast<int>(sync.hostDifficulty), std::memory_order_relaxed);
    g_remoteHostLaunching.store((sync.flags & kStageFlagHostLaunching) != 0, std::memory_order_release);
    g_remoteCutsceneSkipSeq.store(sync.cutsceneSkipSeq, std::memory_order_release);
    g_remoteEncounterSeq.store(sync.encounterSeq, std::memory_order_relaxed);
    g_remoteHostAliveEnemies.store(sync.hostAliveEnemies, std::memory_order_relaxed);
    if ((sync.flags & kStageFlagHasProgress) != 0u) {
        g_remoteProgressMissionId.store(sync.progressMissionId, std::memory_order_relaxed);
        g_remoteProgressStepIdx.store(sync.progressStepIdx, std::memory_order_relaxed);
        g_remoteProgressCounterId.store(sync.progressCounterId, std::memory_order_relaxed);
        g_remoteHasProgress.store(true, std::memory_order_release);
    }

    // Host position & checkpoint sync:
    if ((sync.flags & kStageFlagHostHasPos) != 0u) {
        {
            std::lock_guard<std::mutex> lock(g_remoteHostPosMu);
            g_remoteHostPos[0] = sync.hostPos[0];
            g_remoteHostPos[1] = sync.hostPos[1];
            g_remoteHostPos[2] = sync.hostPos[2];
        }
        g_remoteHasHostPos.store(true, std::memory_order_release);
        // Keep Guest's 5s auto-revive checkpoint aligned when Host advances >25m.
        bool updateCp = false;
        {
            std::lock_guard<std::mutex> lock(g_revivePosMu);
            if (!g_hasCheckpointPos.load(std::memory_order_relaxed)) {
                updateCp = true;
            } else {
                const float dx = sync.hostPos[0] - g_checkpointPos[0];
                const float dy = sync.hostPos[1] - g_checkpointPos[1];
                const float dz = sync.hostPos[2] - g_checkpointPos[2];
                updateCp = (dx * dx + dy * dy + dz * dz) > (25.0f * 25.0f);
            }
            if (updateCp) {
                g_checkpointPos[0] = sync.hostPos[0];
                g_checkpointPos[1] = sync.hostPos[1];
                g_checkpointPos[2] = sync.hostPos[2];
                g_checkpointPos[3] = 1.0f;
                g_hasCheckpointPos.store(true, std::memory_order_release);
            }
        }
    }

    // Encounter wave clear / arena barrier state:
    if ((sync.flags & kStageFlagHostInBattle) != 0u || sync.hostAliveEnemies > 0u) {
        g_remoteBattleCleared.store(false, std::memory_order_release);
    } else if ((sync.flags & kStageFlagBattleCleared) != 0u) {
        const uint8_t prevSeq = g_remoteBattleClearSeq.exchange(sync.encounterSeq, std::memory_order_relaxed);
        if (prevSeq != sync.encounterSeq || !g_remoteBattleCleared.load(std::memory_order_relaxed)) {
            g_remoteBattleClearedAtMs.store(nowMs, std::memory_order_release);
            g_remoteBattleCleared.store(true, std::memory_order_release);
            LogInfo("encounter.guest_wave_cleared_rx seq=" + std::to_string(sync.encounterSeq));
        }
    }

    if (!g_inPlayableLevel.load(std::memory_order_relaxed)) {
        g_guestAppliedChapterEnd.store(false, std::memory_order_relaxed);
        return;
    }

    // Rally teleport trigger:
    if (sync.rallySeq != 0u && sync.rallySeq != g_guestAppliedRallySeq.load(std::memory_order_relaxed) &&
        (sync.flags & kStageFlagHostHasPos) != 0u) {
        g_guestAppliedRallySeq.store(sync.rallySeq, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(g_rallyMu);
            g_guestPendingRallyPos[0] = sync.hostPos[0];
            g_guestPendingRallyPos[1] = sync.hostPos[1];
            g_guestPendingRallyPos[2] = sync.hostPos[2];
            g_guestPendingRallyForce = (sync.flags & kStageFlagForceRally) != 0u;
        }
        g_guestHasPendingRally.store(true, std::memory_order_release);
    }

    // Chapter-end coordination:
    const bool hostInLevel = (sync.flags & kStageFlagHostInLevel) != 0u;
    const bool hostChapterEnded = (sync.flags & kStageFlagHostChapterEnded) != 0u;
    if (hostInLevel || (sync.flags & kStageFlagHostLaunching) != 0u) {
        g_guestAppliedChapterEnd.store(false, std::memory_order_release);
    }
    if (hostChapterEnded && !hostInLevel) {
        if (!g_guestAppliedChapterEnd.exchange(true, std::memory_order_acq_rel)) {
            g_worldGatePauseDesired.store(true, std::memory_order_release);
            LogInfo("stage_sync.guest_chapter_end_paused");
            PostToast(L"NG4 Co-op · 房主已结束本章节，等待房主选择存档或下一关（F2可解除暂停）");
        }
        return;
    }

    const bool hostPaused = (sync.flags & kStageFlagWorldGatePaused) != 0;
    if (!hostPaused) {
        g_guestPauseManualOverride.store(false, std::memory_order_release);
        if (g_worldGatePauseDesired.exchange(false, std::memory_order_acq_rel)) {
            LogInfo("world_gate.guest_sync_release");
            PostToast(L"NG4 Co-op · 房主已解除世界暂停，全员同步开战！");
        }
    } else if (!g_guestPauseManualOverride.load(std::memory_order_relaxed)) {
        if (!g_worldGatePauseDesired.exchange(true, std::memory_order_acq_rel)) {
            LogInfo("world_gate.guest_sync_pause");
            PostToast(L"NG4 Co-op · 同步房主世界暂停，等待全员到位（F2可本地解除）");
        }
    }
}

void SetNativeMenuLock(bool locked, const std::wstring& reason) {
    g_uiMenuLocked.store(locked, std::memory_order_release);
    std::lock_guard<std::mutex> lock(g_uiLockReasonMu);
    g_uiLockReason = reason;
}

void SetPreferredLobbyCharacter(int charId) {
    g_preferredLobbyChar.store(charId, std::memory_order_relaxed);
}

void NotifyTitleScreenObserved() {
    g_lastTitleProbeMs.store(GetTickCount64(), std::memory_order_relaxed);
}

void PollHotkeys(void* gameHwnd) {
    if (!g_hooksInstalled.load(std::memory_order_acquire)) return;
    const HWND fg = GetForegroundWindow();
    if (!fg) return;
    if (gameHwnd && fg != reinterpret_cast<HWND>(gameHwnd)) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid != GetCurrentProcessId()) return;
    }
    auto edge = [](int vk, bool& prev) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool pressed = down && !prev;
        prev = down;
        return pressed;
    };
    if (edge(VK_F2, g_prevF2)) {
        const bool next = !g_worldGatePauseDesired.load();
        g_autoWorldGateWaiting.store(false, std::memory_order_release);
        if (!g_isNetHost.load(std::memory_order_relaxed)) {
            g_guestPauseManualOverride.store(!next, std::memory_order_release);
        }
        g_worldGatePauseDesired.store(next, std::memory_order_release);
        LogInfo(std::string("hotkey.F2 world_gate_pause=") + (next ? "1" : "0"));
        PostToast(next
            ? L"NG4 Co-op · F2 世界同步暂停门 -> 已请求冻结（再按 F2 解除）"
            : L"NG4 Co-op · F2 世界同步暂停门 -> 解除冻结");
    }
    if (edge(VK_F3, g_prevF3)) {
        const int cur = EffectiveEnemySyncMode();
        const int next = (cur + 1) % 3;
        g_enemySyncMode.store(next, std::memory_order_release);
        g_enemySyncUserOverride.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.enemy_sync_mode = next;
        }
        LogInfo(std::string("hotkey.F3 enemy_sync_mode=") + std::to_string(next) + " (" + EnemySyncModeName(next) + ")");
        static const wchar_t* kSyncLabels[3] = {
            L"NG4 Co-op · F3 敌人同步 -> 0 (纯观察/广播模式)",
            L"NG4 Co-op · F3 敌人同步 -> 1 (血量与击杀双向同步 · 推荐)",
            L"NG4 Co-op · F3 敌人同步 -> 2 (血量 + 位置平滑同步)",
        };
        PostToast(kSyncLabels[next]);
    }
    if (edge(VK_F4, g_prevF4)) {
        const bool next = !g_enemyRadarHud.load();
        g_enemyRadarHud.store(next, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.enemy_radar_hud = next;
        }
        LogInfo(std::string("hotkey.F4 enemy_radar_hud=") + (next ? "1" : "0"));
        PostToast(next ? FormatEnemyRadarLine() : L"NG4 Co-op · F4 敌情雷达 -> 关闭");
    }
    if (edge(VK_F5, g_prevF5)) {
        bool next = false;
        int bPort = 42425, pPort = 42426;
        std::string pHost = "127.0.0.1";
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.enable_local_udp = !g_cfg.enable_local_udp;
            next = g_cfg.enable_local_udp;
            bPort = g_cfg.local_bind_port;
            pPort = g_cfg.local_peer_port;
            pHost = g_cfg.local_peer_host;
        }
        LogInfo(std::string("hotkey.F5 enable_local_udp=") + (next ? "1" : "0") +
                " bind=" + std::to_string(bPort) + " peer=" + pHost + ":" + std::to_string(pPort));
        wchar_t tbuf[192]{};
        if (next) {
            std::swprintf(tbuf, 192, L"NG4 Co-op · F5 本地UDP回环 -> 开启 (%d <-> %hs:%d)",
                          bPort, pHost.c_str(), pPort);
            PostToast(tbuf);
        } else {
            PostToast(L"NG4 Co-op · F5 本地UDP回环 -> 关闭");
        }
    }
    if (edge(VK_F6, g_prevF6)) {
        const int next = g_driveMode.load() == 1 ? 0 : 1;
        g_driveMode.store(next, std::memory_order_release);
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) g_slots[i].needInitialSnap.store(true, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.drive_mode = next;
        }
        LogInfo(std::string("hotkey.F6 drive_mode=") + std::to_string(next) + " (" + DriveModeName(next) + ")");
        PostToast(next == 1
            ? L"NG4 Co-op · F6 驱动模式 -> 输入注入+纠偏（带动作/攻击动画）"
            : L"NG4 Co-op · F6 驱动模式 -> 纯坐标平移（对比模式）");
    }
    if (edge(VK_F7, g_prevF7)) {
        const int next = (g_isolateMode.load() + 1) % 4;
        g_isolateMode.store(next, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.p2_isolate_mode = next;
        }
        LogInfo(std::string("hotkey.F7 isolate_mode=") + std::to_string(next) + " (" + IsolateModeName(next) + ")");
        static const wchar_t* kLabels[4] = {
            L"NG4 Co-op · F7 待机隔离 -> 0 (关闭)",
            L"NG4 Co-op · F7 待机隔离 -> 1 (仅清动作flags)",
            L"NG4 Co-op · F7 待机隔离 -> 2 (flags + 移动摇杆vec1)",
            L"NG4 Co-op · F7 待机隔离 -> 3 (全清 flags+vec1+vec2)",
        };
        PostToast(kLabels[next]);
    }
    if (edge(VK_F8, g_prevF8)) {
        if (g_slots[0].entity.load(std::memory_order_relaxed) != 0) {
            PostToast(L"NG4 Co-op · F8 P2 已经在场（按 F9 开关镜像测试）");
        } else {
            RequestSpawnP2();
            PostToast(L"NG4 Co-op · F8 正在生成 P2...");
        }
    }
    if (edge(VK_F9, g_prevF9)) {
        const bool next = !g_mirrorTest.load();
        g_mirrorTest.store(next, std::memory_order_release);
        g_slots[0].needInitialSnap.store(true, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.mirror_test = next;
        }
        LogInfo(std::string("hotkey.F9 mirror_test=") + (next ? "1" : "0"));
        PostToast(next
            ? L"NG4 Co-op · F9 单机镜像测试 -> 开启"
            : L"NG4 Co-op · F9 单机镜像测试 -> 关闭");
    }
    if (edge(VK_F10, g_prevF10)) {
        const bool next = !g_blockP2Hud.load();
        g_blockP2Hud.store(next, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            g_cfg.block_p2_hud = next;
        }
        LogInfo(std::string("hotkey.F10 block_p2_hud=") + (next ? "1" : "0"));
        PostToast(next
            ? L"NG4 Co-op · F10 HUD保护 -> 开启（吃药菜单正常）"
            : L"NG4 Co-op · F10 HUD保护 -> 关闭（对照模式）");
    }
    if (edge(VK_F11, g_prevF11)) {
        UnifiedConfig reloaded = GetConfig();
        std::wstring path;
        {
            std::lock_guard<std::mutex> lock(g_cfgMu);
            path = g_cfgPath;
        }
        if (!path.empty() && LoadOrCreateUnifiedConfig(path, reloaded)) {
            g_enemySyncUserOverride.store(false, std::memory_order_release);
            ApplyConfig(reloaded);
            LogInfo("hotkey.F11 config_reloaded");
            PostToast(L"NG4 Co-op · F11 已热重载 ng4coop-unified.ini 配置");
        }
    }
    if (edge(VK_F12, g_prevF12)) {
        if (g_inPlayableLevel.load(std::memory_order_relaxed)) {
            LogInfo("hotkey.F12 simulate_death_revive");
            BeginLocalDownedState("hotkey_F12", 0x100u);
        } else {
            PostToast(L"NG4 Co-op · F12 死亡观战/5秒复活测试仅在关卡内可用");
        }
    }
    if (edge(VK_HOME, g_prevHome)) {
        RequestHostRallyPeers();
    }
}

bool TryTakeLocalPlayerState(PlayerStatePacket& out) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    if (!g_hasLocalState) return false;
    out = g_localState;
    g_hasLocalState = false;
    AcquireSRWLockExclusive(&g_inputLock);
    for (int k = 0; k < 4; ++k) {
        out.actionMasks[k] |= g_pendingNetActionMasks[k];
        g_pendingNetActionMasks[k] = 0;
    }
    if (out.inputSeq != 0u && g_p1InputHistory[0].inputSeq != out.inputSeq) {
        g_p1InputHistory[2] = g_p1InputHistory[1];
        g_p1InputHistory[1] = g_p1InputHistory[0];
        g_p1InputHistory[0].inputSeq = out.inputSeq;
        g_p1InputHistory[0].pad = 0;
        g_p1InputHistory[0].pressedMask = out.actionMasks[1];
    }
    for (int h = 0; h < 3; ++h) {
        out.inputHistory[h] = g_p1InputHistory[h];
    }
    ReleaseSRWLockExclusive(&g_inputLock);
    return true;
}

void SetRemotePlayerStates(const std::vector<PlayerStatePacket>& states) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    bool assigned[kMaxRemoteSlots]{false, false, false};

    // Pass 1: match already-bound peerIds to their existing slot.
    for (const auto& pkt : states) {
        if (!pkt.senderSteamId) continue;
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
            if (!assigned[i] && g_slots[i].peerId.load(std::memory_order_relaxed) == pkt.senderSteamId) {
                g_slots[i].remoteState = pkt;
                g_slots[i].hasRemoteState = true;
                assigned[i] = true;
                break;
            }
        }
    }
    // Pass 2: assign any new peer to the first free slot.
    for (const auto& pkt : states) {
        bool already = false;
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
            if (assigned[i] && g_slots[i].peerId.load(std::memory_order_relaxed) == pkt.senderSteamId) {
                already = true;
                break;
            }
        }
        if (already) continue;
        for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
            if (!assigned[i]) {
                g_slots[i].peerId.store(pkt.senderSteamId, std::memory_order_relaxed);
                g_slots[i].remoteState = pkt;
                g_slots[i].hasRemoteState = true;
                assigned[i] = true;
                break;
            }
        }
    }
    // Clear any slot with no active peer packet.
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        if (!assigned[i]) g_slots[i].hasRemoteState = false;
    }
}

void PushRemotePlayerState(const PlayerStatePacket& state) {
    std::lock_guard<std::mutex> lock(g_stateMu);
    g_slots[0].peerId.store(state.senderSteamId, std::memory_order_relaxed);
    g_slots[0].remoteState = state;
    g_slots[0].hasRemoteState = true;
    for (size_t i = 1; i < kMaxRemoteSlots; ++i) g_slots[i].hasRemoteState = false;
}

void ClearRemotePlayerState() {
    std::lock_guard<std::mutex> lock(g_stateMu);
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) g_slots[i].hasRemoteState = false;
}

bool BuildLocalEnemyBatch(EnemyBatchPacket& out) {
    out = EnemyBatchPacket{};
    const uint64_t nowMs = GetTickCount64();

    struct Candidate {
        TrackedEnemy e;
        float distSq;
    };
    std::vector<Candidate> aliveList;
    std::vector<Candidate> deadList;
    aliveList.reserve(kMaxTrackedEnemies);
    deadList.reserve(8);

    AcquireSRWLockShared(&g_enemyLock);
    const float px = g_lastP1Pos[0];
    const float py = g_lastP1Pos[1];
    const float pz = g_lastP1Pos[2];
    const bool haveP1 = g_hasP1Pos;
    uint16_t totalActive = 0;
    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
        const auto& e = g_enemies[i];
        if (!e.used) continue;
        const bool isFreshTombstone = (!e.alive && e.deadSinceMs != 0 && (nowMs - e.deadSinceMs) <= 1500ull);
        if (!isFreshTombstone && (nowMs - e.lastSeenMs) > 2000ull) continue;
        if (e.alive) ++totalActive;
        float dsq = 1e9f;
        if (haveP1 && e.hasPos) {
            const float dx = e.pos[0] - px;
            const float dy = e.pos[1] - py;
            const float dz = e.pos[2] - pz;
            dsq = dx * dx + dy * dy + dz * dz;
        }
        if (e.alive) aliveList.push_back(Candidate{e, dsq});
        else if (isFreshTombstone) deadList.push_back(Candidate{e, dsq});
    }
    ReleaseSRWLockShared(&g_enemyLock);

    if (aliveList.empty() && deadList.empty()) {
        if (g_isNetHost.load(std::memory_order_relaxed) &&
            g_inPlayableLevel.load(std::memory_order_relaxed)) {
            const uint64_t prevEmpty = g_lastEmptyBatchMs.load(std::memory_order_relaxed);
            if (nowMs - prevEmpty >= 200ull && g_lastEmptyBatchMs.exchange(nowMs) == prevEmpty) {
                out.count = 0;
                out.totalActive = 0;
                return true;
            }
        }
        return false;
    }
    std::sort(aliveList.begin(), aliveList.end(), [](const Candidate& a, const Candidate& b) {
        return a.distSq < b.distSq;
    });
    std::sort(deadList.begin(), deadList.end(), [](const Candidate& a, const Candidate& b) {
        return a.e.deadSinceMs > b.e.deadSinceMs;
    });

    // Reserve up to 4 slots for fresh death tombstones so kills are never dropped!
    const size_t maxDead = deadList.size() < 4 ? deadList.size() : 4;
    const size_t maxAlive = aliveList.size() < (kMaxSyncedEnemies - maxDead)
        ? aliveList.size() : (kMaxSyncedEnemies - maxDead);

    out.totalActive = totalActive;
    uint16_t outIdx = 0;
    auto packEntry = [&](const TrackedEnemy& src) {
        auto& dst = out.entries[outIdx++];
        dst.enemyKey = src.enemyKey;
        dst.typeId = src.typeId;
        dst.pos[0] = src.pos[0];
        dst.pos[1] = src.pos[1];
        dst.pos[2] = src.pos[2];
        dst.vel[0] = src.alive ? src.vel[0] : 0.0f;
        dst.vel[1] = src.alive ? src.vel[1] : 0.0f;
        dst.vel[2] = src.alive ? src.vel[2] : 0.0f;
        dst.yaw = QuatToYaw(src.rot);
        dst.hp = src.alive ? src.hp : 0;
        dst.maxHp = src.maxHp;
        dst.actionState = static_cast<uint16_t>(src.actionState & 0xFFFFu);
        dst.extraBars = src.alive ? src.extraBars : 0u;
        uint8_t fl = (src.hasPos ? kEnemyFlagHasPos : 0u) |
                     (src.alive ? (kEnemyFlagAlive | kEnemyFlagHasVel) : 0u);
        fl |= static_cast<uint8_t>((src.delimbMask & 0x1Fu) << kEnemyDelimbShift);
        dst.flags = fl;
    };
    for (size_t i = 0; i < maxAlive && outIdx < kMaxSyncedEnemies; ++i) packEntry(aliveList[i].e);
    for (size_t i = 0; i < maxDead && outIdx < kMaxSyncedEnemies; ++i) packEntry(deadList[i].e);
    out.count = outIdx;
    return outIdx > 0;
}

bool ConsumeUrgentEnemyBatchFlag() {
    return g_enemyBatchUrgent.exchange(false, std::memory_order_acq_rel);
}

bool TryPopLocalEnemyDamage(EnemyDamagePacket& out) {
    AcquireSRWLockExclusive(&g_enemyLock);
    if (g_outboundEnemyDamages.empty()) {
        ReleaseSRWLockExclusive(&g_enemyLock);
        return false;
    }
    out = g_outboundEnemyDamages.front();
    g_outboundEnemyDamages.pop_front();
    ReleaseSRWLockExclusive(&g_enemyLock);
    return true;
}

void PushRemoteEnemyBatch(const EnemyBatchPacket& batch) {
    AcquireSRWLockExclusive(&g_enemyLock);
    g_remoteEnemyBatch = batch;
    g_hasRemoteEnemyBatch = true;
    g_remoteEnemyBatchTickMs = GetTickCount64();
    g_remoteEnemyBatchRxUs = NowMicros();
    ReleaseSRWLockExclusive(&g_enemyLock);
}

void ClearRemoteEnemyBatch() {
    AcquireSRWLockExclusive(&g_enemyLock);
    g_hasRemoteEnemyBatch = false;
    ReleaseSRWLockExclusive(&g_enemyLock);
}

void PushRemoteEnemyDamage(const EnemyDamagePacket& dmg) {
    AcquireSRWLockExclusive(&g_enemyLock);
    if (g_inboundEnemyDamages.size() >= 64) g_inboundEnemyDamages.pop_front();
    g_inboundEnemyDamages.push_back(dmg);
    ReleaseSRWLockExclusive(&g_enemyLock);
}

std::wstring FormatEnemyRadarLine() {
    const uint64_t nowMs = GetTickCount64();
    uint32_t aliveCnt = 0;
    uint32_t activeCnt = 0;
    uint32_t boundCnt = 0;
    bool hasNearest = false;
    TrackedEnemy nearest{};
    float bestDistSq = 1e18f;

    AcquireSRWLockShared(&g_enemyLock);
    const float px = g_lastP1Pos[0];
    const float py = g_lastP1Pos[1];
    const float pz = g_lastP1Pos[2];
    const bool haveP1 = g_hasP1Pos;
    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
        const auto& e = g_enemies[i];
        if (!e.used || e.destroyed || (nowMs - e.lastSeenMs) > 2000) continue;
        ++activeCnt;
        if (e.alive) ++aliveCnt;
        if (e.boundHostKey != 0u) ++boundCnt;
        float dsq = 1e12f;
        if (haveP1 && e.hasPos) {
            const float dx = e.pos[0] - px;
            const float dy = e.pos[1] - py;
            const float dz = e.pos[2] - pz;
            dsq = dx * dx + dy * dy + dz * dz;
        }
        if (e.alive && (!hasNearest || dsq < bestDistSq)) {
            hasNearest = true;
            bestDistSq = dsq;
            nearest = e;
        }
    }
    ReleaseSRWLockShared(&g_enemyLock);

    const uint64_t hits = g_enemyHitEvents.load(std::memory_order_relaxed);
    const int32_t lastDmg = g_lastHitActualDmg.load(std::memory_order_relaxed);
    const int syncMode = EffectiveEnemySyncMode();
    const bool isHostNow = g_isNetHost.load(std::memory_order_relaxed);
    const bool inBattleNow = g_hostInBattle.load(std::memory_order_relaxed);
    const uint32_t encSeqNow = g_hostEncounterSeq.load(std::memory_order_relaxed);
    wchar_t buf[320]{};
    if (hasNearest) {
        const float dist = bestDistSq < 1e11f ? std::sqrt(bestDistSq) : -1.0f;
        const float speed = std::sqrt(nearest.vel[0] * nearest.vel[0] +
                                      nearest.vel[1] * nearest.vel[1] +
                                      nearest.vel[2] * nearest.vel[2]);
        int delimbCnt = 0;
        for (int b = 0; b < 5; ++b) {
            if (nearest.delimbMask & (1u << b)) ++delimbCnt;
        }
        if (isHostNow) {
            std::swprintf(buf, 320,
                          L"F4 波次#%u(%ls) | 活:%u/%u | #0x%X HP:%d/%d 速:%.1f 断肢:%d(0x%X) | %.1fm 命中:%llu(-%d)",
                          encSeqNow, inBattleNow ? L"战" : L"清", aliveCnt, activeCnt, nearest.typeId, nearest.hp, nearest.maxHp,
                          speed, delimbCnt, static_cast<unsigned>(nearest.delimbMask),
                          dist >= 0.0f ? dist : 0.0f, static_cast<unsigned long long>(hits), lastDmg);
        } else {
            std::swprintf(buf, 320,
                          L"F4 波次#%u(%ls) 绑:%u | 活:%u/%u | #0x%X HP:%d/%d 速:%.1f 断肢:%d | %.1fm (-%d)",
                          static_cast<unsigned>(g_remoteEncounterSeq.load(std::memory_order_relaxed)),
                          g_remoteBattleCleared.load(std::memory_order_relaxed) ? L"清" : L"战",
                          boundCnt, aliveCnt, activeCnt, nearest.typeId, nearest.hp, nearest.maxHp,
                          speed, delimbCnt, dist >= 0.0f ? dist : 0.0f, lastDmg);
        }
    } else {
        std::swprintf(buf, 320,
                      L"F4 敌情(v6同步:%d 波次#%u:%ls) | 活怪:0(追踪:%u 绑:%u) | 命中:%llu(-%d)",
                      syncMode, encSeqNow, inBattleNow ? L"战" : L"清", activeCnt, boundCnt,
                      static_cast<unsigned long long>(hits), lastDmg);
    }
    return buf;
}

bool TakeToastMessage(std::wstring& out) {
    std::lock_guard<std::mutex> lock(g_toastMu);
    if (g_toasts.empty()) return false;
    out = std::move(g_toasts.front());
    g_toasts.pop_front();
    return true;
}

P2RuntimeStatus GetStatus() {
    P2RuntimeStatus s{};
    s.hooksInstalled = g_hooksInstalled.load(std::memory_order_relaxed);
    s.enemyHooksInstalled = g_enemyHooksInstalled.load(std::memory_order_relaxed);
    s.inPlayableLevel = g_inPlayableLevel.load(std::memory_order_relaxed);
    int spawned = 0;
    for (size_t i = 0; i < kMaxRemoteSlots; ++i) {
        if (g_slots[i].entity.load(std::memory_order_relaxed) != 0) ++spawned;
    }
    s.remoteSpawnedCount = spawned;
    s.p2Spawned = spawned > 0;
    s.overrideActive = g_slots[0].overrideOn.load(std::memory_order_relaxed);
    s.mirrorTestOn = g_mirrorTest.load(std::memory_order_relaxed);
    s.blockP2Hud = g_blockP2Hud.load(std::memory_order_relaxed);
    s.blockP2Camera = g_blockP2Camera.load(std::memory_order_relaxed);
    s.blockP2LockOnUi = g_blockP2LockOnUi.load(std::memory_order_relaxed);
    s.uiMenuLocked = g_uiMenuLocked.load(std::memory_order_relaxed);
    s.worldGatePaused = g_worldGatePauseApplied.load(std::memory_order_relaxed);
    s.saveGuardInstalled = g_saveGuardInstalled.load(std::memory_order_relaxed);
    s.saveGuardActive = g_enableSaveGuard.load(std::memory_order_relaxed) &&
                        (g_saveGuardCoopGuest.load(std::memory_order_relaxed) ||
                         g_saveGuardSoloTest.load(std::memory_order_relaxed));
    s.enemyRadarOn = g_enemyRadarHud.load(std::memory_order_relaxed);
    s.guestAutoEntryStage = g_guestAutoEntryStage.load(std::memory_order_relaxed);
    s.guestLoadoutDone = g_guestLoadoutDone.load(std::memory_order_relaxed);
    const uint64_t nowMs = GetTickCount64();
    const uint64_t titleMs = g_guestInTitleSceneMs.load(std::memory_order_relaxed);
    const uint64_t titleProbeMs = g_lastTitleProbeMs.load(std::memory_order_relaxed);
    s.onTitleScreen = (titleMs != 0 && (nowMs - titleMs) <= 2000) ||
                      (titleProbeMs != 0 && (nowMs - titleProbeMs) <= 3500);
    s.playerDowned = g_playerDowned.load(std::memory_order_relaxed);
    if (s.playerDowned) {
        const uint64_t el = nowMs - g_downedStartMs.load(std::memory_order_relaxed);
        s.reviveCountdownSec = static_cast<int>((5000ull > el) ? ((5000ull - el + 999ull) / 1000ull) : 0ull);
    }
    const uint64_t csMs = g_lastCutsceneTickMs.load(std::memory_order_relaxed);
    s.inCutscene = (csMs != 0 && (nowMs - csMs) <= 1000ull);
    s.soloDeathReviveTest = g_soloDeathReviveTest.load(std::memory_order_relaxed);
    s.deathRevivesCount = g_deathRevivesCount.load(std::memory_order_relaxed);
    s.cutsceneSkipsBlocked = g_cutsceneSkipsBlocked.load(std::memory_order_relaxed);
    s.isolateMode = g_isolateMode.load(std::memory_order_relaxed);
    s.driveMode = g_driveMode.load(std::memory_order_relaxed);
    s.enemySyncMode = EffectiveEnemySyncMode();
    s.localCharacterId = g_localCharId.load(std::memory_order_relaxed);
    s.localCostumeId = g_localCostumeId.load(std::memory_order_relaxed);
    s.localWeaponSkinMask = g_localWeaponSkinMask.load(std::memory_order_relaxed);
    s.pmCalls = g_pmCalls.load(std::memory_order_relaxed);
    s.hudSkippedP2 = g_hudSkippedP2.load(std::memory_order_relaxed);
    s.camGuardedP2 = g_camGuardedP2.load(std::memory_order_relaxed);
    s.lockOnUiSkippedP2 = g_lockOnUiSkippedP2.load(std::memory_order_relaxed);
    s.uiMenuBlocks = g_uiMenuBlocks.load(std::memory_order_relaxed);
    s.saveWritesBlocked = g_saveWritesBlocked.load(std::memory_order_relaxed);
    s.liveOutfitSwaps = g_liveOutfitSwaps.load(std::memory_order_relaxed);
    s.inputHitsP2 = g_inputHitsP2.load(std::memory_order_relaxed);
    s.inputInjectedP2 = g_inputInjectedP2.load(std::memory_order_relaxed);
    s.driftSnaps = g_driftSnaps.load(std::memory_order_relaxed);
    s.wkmSwaps = g_wkmSwaps.load(std::memory_order_relaxed);
    s.mirrorApplied = g_mirrorApplied.load(std::memory_order_relaxed);
    s.remoteApplied = g_remoteApplied.load(std::memory_order_relaxed);
    s.p1Impl = g_p1Impl.load(std::memory_order_relaxed);
    s.p2Impl = g_slots[0].impl.load(std::memory_order_relaxed);
    s.enemyUpdates = g_enemyUpdates.load(std::memory_order_relaxed);
    s.enemyHitEvents = g_enemyHitEvents.load(std::memory_order_relaxed);
    s.enemyTotalDamage = g_enemyTotalDamage.load(std::memory_order_relaxed);
    s.enemySyncApplied = g_enemySyncApplied.load(std::memory_order_relaxed);
    s.remoteDamageApplied = g_remoteDamageApplied.load(std::memory_order_relaxed);
    s.lastHitTypeId = g_lastHitTypeId.load(std::memory_order_relaxed);
    s.lastHitActualDmg = g_lastHitActualDmg.load(std::memory_order_relaxed);
    s.lastHitHpAfter = g_lastHitHpAfter.load(std::memory_order_relaxed);
    s.hostInBattle = g_hostInBattle.load(std::memory_order_relaxed);
    s.encounterSeq = g_hostEncounterSeq.load(std::memory_order_relaxed);
    s.rallyCount = g_rallyCount.load(std::memory_order_relaxed);
    s.arenaCleanups = g_arenaStragglerCleanups.load(std::memory_order_relaxed);
    s.worldSignalsSent = g_worldSignalsSent.load(std::memory_order_relaxed);
    s.worldSignalsApplied = g_worldSignalsApplied.load(std::memory_order_relaxed);
    s.progressMissionId = g_localProgressMissionId.load(std::memory_order_relaxed);
    s.progressStepIdx = g_localProgressStepIdx.load(std::memory_order_relaxed);
    s.progressCounterId = g_localProgressCounterId.load(std::memory_order_relaxed);
    s.progressSyncApplied = g_progressSyncApplied.load(std::memory_order_relaxed);

    AcquireSRWLockShared(&g_enemyLock);
    for (size_t i = 0; i < kMaxTrackedEnemies; ++i) {
        if (g_enemies[i].used && (nowMs - g_enemies[i].lastSeenMs) <= 2000) {
            ++s.activeEnemies;
            if (g_enemies[i].alive) ++s.aliveEnemies;
        }
    }
    ReleaseSRWLockShared(&g_enemyLock);
    return s;
}

} // namespace p2_runtime
} // namespace ng4coop