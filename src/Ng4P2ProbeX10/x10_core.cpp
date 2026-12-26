#include "x10_core.hpp"

#include "aob_scan.hpp"
#include "ng4coop/log.hpp"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ng4diag {
namespace {

struct DiagAobRule {
    const char* id;
    const char* name;
    uint32_t expected_rva;
    const char* pattern;
};

#include "aob_table.inc"

constexpr size_t kMaxStolen = 32;
constexpr DWORD kAobScanTimeoutMs = 25000;
constexpr uint64_t kPmDetailEvery = 120;
constexpr uint64_t kEntityDetailEvery = 256;
constexpr uint64_t kEntityFirstFull = 64;
constexpr uint64_t kFactoryDetailEvery = 64;
constexpr uint64_t kAllocFirstFull = 32;
constexpr uint64_t kAllocDetailEvery = 64;
constexpr size_t kMaxEntityCallers = 48;
constexpr size_t kMaxFactoryCallers = 16;
constexpr size_t kMaxAllocCallers = 16;
constexpr uint64_t kB1SpawnDelayCalls = 120;

// Static RVAs from NG4-白金引擎第二角色-静态逆向-v1.md (build 22187166).
constexpr uint32_t kRvaPmUpdate = 0x62D460;
constexpr uint32_t kRvaEntityRegister = 0x1B54BF0;
constexpr uint32_t kRvaPl0000Factory = 0x6151B0;
constexpr uint32_t kRvaPl0000WrapperVtable = 0x216E688;
constexpr uint32_t kRvaEntityAllocator = 0x12DA350;
constexpr uint32_t kRvaEntityVtable = 0x22E1E40;
constexpr uint32_t kRvaB1Builder = 0x12DA2B0;
constexpr uint32_t kRvaB1Context = 0xF17EA0;
constexpr uint32_t kRvaB1Template = 0x12BF3C0;
constexpr uint32_t kRvaB3SetPosition = 0x1273990;
constexpr uint32_t kRvaB3SetRotation = 0x1273930;
constexpr uint32_t kRvaB3TransformState = 0x1272A10;
constexpr uint32_t kRvaN1GetNpcManager = 0x5231A0;
constexpr uint32_t kRvaN1ResolveEntity = 0x1272880;
constexpr uint32_t kRvaN1GetSpawnerComponent = 0x1282840;
constexpr uint32_t kRvaN1SpawnerGate = 0x506380;
constexpr uint32_t kRvaN1SpawnerProcess = 0x507780;
constexpr uint32_t kRvaN1SpawnerSetCharset = 0x507760;
constexpr uint32_t kRvaN1NpcSpawnerType = 0x214E5B0;
constexpr uint32_t kRvaN1CtxFromComponent = 0x1283270;

// ---- X1 additions ----
constexpr uint32_t kRvaX1InputIndex = 0x2925410;    // static dword 0x02586FF8
constexpr uint32_t kRvaX1WeaponIndex = 0x29286C0;   // static dword 0x000D7010
constexpr uint32_t kRvaX1ResolveHandle = 0x1271390;
constexpr uint32_t kRvaPl0000ImplVtable = 0x2156D80;
constexpr uint32_t kRvaX1GetContext = 0xA15A0;       // thunk: rcx=[rcx+0x40]; jmp 0x1288A30

// Exact instruction boundaries in the original prologues.  The stolen bytes
// contain no RIP-relative instruction, so they can be copied to a trampoline.
constexpr size_t kStealPm = 18;       // through 0x62D46D: mov [rsp+0x78],rbx
constexpr size_t kStealEntity = 16;   // through 0x1B54BFC: sub rsp,0x50
constexpr size_t kStealFactory = 15;  // three movs; resume at push rdi (0x6151BF)
constexpr size_t kStealAlloc = 16;    // three movs + push rdi; resume at 0x12DA360

enum Stage : LONG {
    kStageStart = 0,
    kStageScan = 1,
    kStageInstall = 2,
    kStagePmEnter = 10,
    kStagePmOriginal = 11,
    kStagePmAfterOriginal = 12,
    kStageEntityEnter = 20,
    kStageEntityOriginal = 21,
    kStageEntityAfterOriginal = 22,
    kStageFactoryEnter = 30,
    kStageFactoryOriginal = 31,
    kStageFactoryAfterOriginal = 32,
    kStageAllocEnter = 50,
    kStageAllocOriginal = 51,
    kStageAllocAfterOriginal = 52,
    kStageSpawnContext = 60,
    kStageSpawnTemplate = 61,
    kStageSpawnCall = 62,
    kStageSpawnReturn = 63,
    kStageSpawnTransformRead = 64,
    kStageSpawnTransformWrite = 65,
    kStageRunning = 40,
};

// Exact route patterns from aob_static_route_candidates.json.  These are only
// used to verify that the B1 target functions are the intended build bytes
// before any call is attempted.
static const DiagAobRule kSpawnRules[] = {
    {"spawn_builder_12da2b0", "B1 generic Entity builder wrapper (2 args)", 0x12DA2B0u,
     "4C 8B DC 48 83 EC 68 48 8B 05 02 2C 3E 01 48 33"},
    {"spawn_context_f17ea0", "B1 context resolver from PlayerManager", 0xF17EA0u,
     "48 83 EC 28 E8 E7 94 35 00 48 85 C0 75 05 48 83"},
    {"spawn_template_12bf3c0", "B1 template accessor PM+0x38 -> +0x90", 0x12BF3C0u,
     "48 8B 01 48 85 C0 74 07 48 05 90 00 00 00 C3 E9"},
    {"spawn_transform_position", "B3 setter: transform+0x110 pos -> state+0x80", 0x1273990u,
     "40 53 48 83 EC 20 48 8B DA E8 72 F0"},
    {"spawn_transform_rotation", "B3 setter: transform+0x110 rot -> state+0x90", 0x1273930u,
     "40 53 48 83 EC 20 48 8B DA E8 D2 F0"},
};
static constexpr size_t kSpawnRuleCount = sizeof(kSpawnRules) / sizeof(kSpawnRules[0]);

struct HookState {
    uint8_t* target = nullptr;
    uint8_t* trampoline = nullptr;
    uint8_t original[kMaxStolen]{};
    size_t stolen = 0;
    bool installed = false;
};

struct CallerStat {
    uint64_t rva = 0;
    uint64_t count = 0;
    uint64_t last_entity = 0;
    uint32_t last_token = 0;
    uint8_t last_ok = 0;
};

struct ScanEval {
    bool ok = false;
    uint64_t hit_count = 0;
    uint64_t first_address = 0;
};

struct AllocRecord {
    uint64_t seq = 0;
    uint64_t entity = 0;
    uint64_t rcx = 0;
    uint64_t rdx = 0;
    uint64_t r8 = 0;
    uint64_t r9 = 0;
    uint64_t vtable = 0;
    uint32_t caller_rva = 0;
    uint32_t tid = 0;
    uint32_t vtable_ok = 0;
    uint32_t reserved = 0;
};

constexpr size_t kAllocRingSize = 65536;
AllocRecord* g_alloc_ring = nullptr;

HMODULE g_self_module = nullptr;
uintptr_t g_module_base = 0;
size_t g_module_size = 0;
uint8_t* g_text_ptr = nullptr;
size_t g_text_size = 0;
uint32_t g_text_rva = 0;

void* g_get_behavior_addr = nullptr;
void* g_cast_pl0000_addr = nullptr;
void* g_b1_builder_addr = nullptr;
void* g_b1_context_addr = nullptr;
void* g_b1_template_addr = nullptr;
void* g_b3_set_position_addr = nullptr;
void* g_b3_set_rotation_addr = nullptr;

void (*g_pm_trampoline)(void*) = nullptr;
bool (*g_entity_trampoline)(void*, void*, void*, void*) = nullptr;
void* (*g_factory_trampoline)(void*, void*) = nullptr;
void* (*g_alloc_trampoline)(void*, void*, void*, void*) = nullptr;

HookState g_pm_hook;
HookState g_entity_hook;
HookState g_factory_hook;
HookState g_alloc_hook;

std::atomic<bool> g_observe_disabled{false};
std::atomic<LONG> g_last_stage{static_cast<LONG>(kStageStart)};
std::atomic<uint64_t> g_pm_calls{0};
std::atomic<uint64_t> g_pm_logged{0};
std::atomic<uint64_t> g_entity_calls{0};
std::atomic<uint64_t> g_entity_logged{0};
std::atomic<uint64_t> g_factory_calls{0};
std::atomic<uint64_t> g_factory_logged{0};
std::atomic<uint64_t> g_alloc_calls{0};
std::atomic<uint64_t> g_alloc_logged{0};
std::atomic<uint64_t> g_b1_arm_at{0};
std::atomic<bool> g_b1_attempted{false};
std::atomic<uint32_t> g_b2_baseline_token{0};
std::atomic<uint64_t> g_b2_baseline_ctx{0};
std::atomic<bool> g_b2_manual{false};
std::atomic<bool> g_x1_p2_attempted{false};
std::atomic<uint64_t> g_x1_probe_calls{0};
std::atomic<uint64_t> g_x1_p2_wrapper{0};
std::atomic<uint64_t> g_x1_p2_impl{0};

std::atomic<uint64_t> g_last_pm_store{0};
std::atomic<uint32_t> g_last_pm_token{0};
std::atomic<uint64_t> g_last_pm_entity{0};
std::atomic<uint64_t> g_last_pm_behavior{0};
std::atomic<uint64_t> g_last_pm_pl0000{0};
std::atomic<uint64_t> g_last_pm_vtable{0};
std::atomic<uint64_t> g_last_pm_vtable_rva{0};
std::atomic<uint64_t> g_last_pm_vtable_ok{0};
std::atomic<uint64_t> g_last_pm_mode{0};
std::atomic<uint64_t> g_last_pm_active{0};

SRWLOCK g_entity_stats_lock = SRWLOCK_INIT;
CallerStat g_entity_callers[kMaxEntityCallers];
size_t g_entity_caller_count = 0;
uint64_t g_entity_caller_overflow = 0;
std::atomic<uint64_t> g_last_entity_ptr{0};
std::atomic<uint64_t> g_last_entity_slot{0};
std::atomic<uint32_t> g_last_entity_token{0};
std::atomic<uint32_t> g_last_entity_ok{0};

SRWLOCK g_factory_stats_lock = SRWLOCK_INIT;
uint64_t g_factory_callers[kMaxFactoryCallers]{};
uint64_t g_factory_caller_counts[kMaxFactoryCallers]{};
size_t g_factory_caller_count = 0;
uint64_t g_factory_caller_overflow = 0;
std::atomic<uint64_t> g_last_factory_pl0000{0};
std::atomic<uint64_t> g_last_factory_holder{0};
std::atomic<uint64_t> g_last_factory_out{0};
std::atomic<uint64_t> g_last_factory_ret{0};
std::atomic<uint64_t> g_last_factory_vtable_ok{0};
std::atomic<uint64_t> g_last_alloc_entity{0};
std::atomic<uint64_t> g_last_alloc_vtable{0};
std::atomic<uint64_t> g_last_alloc_vtable_ok{0};

SRWLOCK g_alloc_stats_lock = SRWLOCK_INIT;
uint64_t g_alloc_callers[kMaxAllocCallers]{};
uint64_t g_alloc_caller_counts[kMaxAllocCallers]{};
size_t g_alloc_caller_count = 0;
uint64_t g_alloc_caller_overflow = 0;

LPTOP_LEVEL_EXCEPTION_FILTER g_prev_unhandled = nullptr;
uint64_t g_last_summary_calls = 0;

void Infof(const char* fmt, ...) {
    char buf[3072];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';
    ng4coop::LogInfo(buf);
}

void Warnf(const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';
    ng4coop::LogError(buf);
}

void SetStage(LONG value) {
    g_last_stage.store(value, std::memory_order_relaxed);
}

const char* StageName(LONG value) {
    switch (value) {
        case kStageStart: return "start";
        case kStageScan: return "aob_scan";
        case kStageInstall: return "hook_install";
        case kStagePmEnter: return "pm.enter";
        case kStagePmOriginal: return "pm.original_call";
        case kStagePmAfterOriginal: return "pm.after_original";
        case kStageEntityEnter: return "entity.enter";
        case kStageEntityOriginal: return "entity.original_call";
        case kStageEntityAfterOriginal: return "entity.after_original";
        case kStageFactoryEnter: return "factory.enter";
        case kStageFactoryOriginal: return "factory.original_call";
        case kStageFactoryAfterOriginal: return "factory.after_original";
        case kStageAllocEnter: return "alloc.enter";
        case kStageAllocOriginal: return "alloc.original_call";
        case kStageAllocAfterOriginal: return "alloc.after_original";
        case kStageSpawnContext: return "spawn.context";
        case kStageSpawnTemplate: return "spawn.template";
        case kStageSpawnCall: return "spawn.builder_call";
        case kStageSpawnReturn: return "spawn.builder_return";
        case kStageRunning: return "running";
        default: return "unknown";
    }
}

bool ReadableRange(uintptr_t address, size_t length) {
    if (address < 0x10000 || length == 0 || length > 0x10000000) return false;
    const uintptr_t end = address + length;
    if (end < address) return false;
    uintptr_t cursor = address;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return false;
        const DWORD protection = mbi.Protect & 0xff;
        // PAGE_EXECUTE alone is not readable; every other non-guard page mode
        // used by this diagnostic is.
        if (protection != PAGE_READONLY && protection != PAGE_READWRITE &&
            protection != PAGE_WRITECOPY && protection != PAGE_EXECUTE_READ &&
            protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const uintptr_t region_start = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t region_end = region_start + mbi.RegionSize;
        if (region_end <= cursor) return false;
        cursor = region_end < end ? region_end : end;
    }
    return true;
}

template <class T>
bool SafeRead(uintptr_t address, T& value) {
    if (!ReadableRange(address, sizeof(T))) return false;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return true;
}

template <class T>
bool SafeReadPtr(const void* address, T& value) {
    return SafeRead(reinterpret_cast<uintptr_t>(address), value);
}

uint64_t ToRva(uint64_t address) {
    if (address >= g_module_base && address < g_module_base + g_module_size) {
        return address - g_module_base;
    }
    return 0xFFFFFFFFFFFFFFFFull;
}

uint64_t ToRvaPtr(const void* pointer) {
    return ToRva(reinterpret_cast<uint64_t>(pointer));
}

int CaptureBacktraceRvas(uint64_t* out, int capacity) {
    if (!out || capacity <= 0) return 0;
    void* frames[48]{};
    const int want = capacity < 48 ? capacity : 48;
    const USHORT got = CaptureStackBackTrace(1, static_cast<ULONG>(want), frames, nullptr);
    for (USHORT i = 0; i < got; ++i) {
        out[i] = ToRva(reinterpret_cast<uint64_t>(frames[i]));
    }
    return got;
}

void FormatBacktrace(const uint64_t* rvas, int count, char* out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    size_t used = 0;
    for (int i = 0; i < count; ++i) {
        const int written = std::snprintf(out + used, out_size - used, "%s0x%llx", i ? ">" : "",
                                          static_cast<unsigned long long>(rvas[i]));
        if (written <= 0 || static_cast<size_t>(written) >= out_size - used) {
            out[out_size - 1] = '\0';
            break;
        }
        used += static_cast<size_t>(written);
    }
}

// Pure read-only reproduction of 0x1272880 -> 0x1B54F50 for diagnostics.
// It never writes the store, slot, or entity.
uint64_t TryResolveEntity(uint64_t store, uint32_t token) {
    if (!store || !token) return 0;
    uint64_t begin = 0;
    uint64_t end = 0;
    if (!SafeRead(store + 0x10, begin) || !SafeRead(store + 0x18, end)) return 0;
    if (end <= begin) return 0;
    const uint64_t bytes = end - begin;
    if ((bytes % 24) != 0) return 0;
    const uint64_t count = bytes / 24;
    if (count > 0x1000000) return 0;
    const uint32_t index = token & 0xFFFFFFu;
    const uint8_t generation = static_cast<uint8_t>(token >> 24);
    if (static_cast<uint64_t>(index) >= count) return 0;
    const uint64_t slot = begin + static_cast<uint64_t>(index) * 24;
    uint8_t active = 0;
    uint16_t slot_generation = 0;
    uint64_t entity = 0;
    if (!SafeRead(slot + 0x12, active) || !SafeRead(slot + 0x10, slot_generation)) return 0;
    if (!active || (slot_generation & 0xff) != generation) return 0;
    if (!SafeRead(slot, entity)) return 0;
    return entity;
}

using B1ContextFn = void* (*)(void*);
using B1TemplateFn = void* (*)(void*);
using B1BuilderFn = void* (*)(void*, void*);

uint64_t B3TransformStateFromBehavior(void* behavior) {
    if (!behavior) return 0;
    uint64_t holder = 0;
    uint64_t state = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(behavior) + 0x118, holder) || !holder) return 0;
    if (!SafeRead(holder + 0x28, state) || !state) return 0;
    if (!ReadableRange(state + 0x80, 0x20)) return 0;
    return state;
}

void B3LogTransformWords(const char* tag, uint64_t call_no, const char* who, uint64_t state) {
    uint32_t pos[4]{};
    uint32_t rot[4]{};
    if (state) {
        SafeRead(state + 0x80, pos);
        SafeRead(state + 0x90, rot);
    }
    Infof("spawn.transform.%s call=%llu who=%s state=0x%llx "
          "pos_bits=%08x,%08x,%08x,%08x rot_bits=%08x,%08x,%08x,%08x",
          tag, static_cast<unsigned long long>(call_no), who,
          static_cast<unsigned long long>(state), pos[0], pos[1], pos[2], pos[3],
          rot[0], rot[1], rot[2], rot[3]);
}

// B2's in-level Entity was valid but vanished.  Its builder defaults do not get
// the PlayerManager follow-up placement that the original player gets.  Copy
// the current player's position and rotation through the engine's own setters.
uint64_t B5AuxFromEntity(uint64_t entity) {
    uint64_t aux = 0;
    if (entity) SafeRead(entity + 0x750, aux);
    return aux;
}

bool B3CopyCurrentPlayerTransform(uint64_t current_entity, uint64_t new_entity, uint64_t call_no) {
    if (!current_entity || !new_entity || !g_b3_set_position_addr || !g_b3_set_rotation_addr) {
        Warnf("spawn.transform.abort call=%llu reason=target_missing",
              static_cast<unsigned long long>(call_no));
        return false;
    }
    using SetVecFn = void (*)(void*, const void*);
    SetStage(kStageSpawnTransformRead);
    // 0x1284070 is: rcx=Entity+0x10; return [rcx+0x740] == [Entity+0x750].
    // This is the object 0x62b9f0 immediately uses for
    // 0x1273990(aux+0x110, PM+0x14f0) after its original 0x12da2b0 call.
    const uint64_t current_aux = B5AuxFromEntity(current_entity);
    const uint64_t new_aux = B5AuxFromEntity(new_entity);
    uint64_t src_state = B3TransformStateFromBehavior(reinterpret_cast<void*>(current_aux));
    uint64_t dst_state = B3TransformStateFromBehavior(reinterpret_cast<void*>(new_aux));
    Infof("spawn.transform.read call=%llu current_aux=0x%llx new_aux=0x%llx "
          "src_state=0x%llx dst_state=0x%llx src_ok=%d dst_ok=%d",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(current_aux),
          static_cast<unsigned long long>(new_aux),
          static_cast<unsigned long long>(src_state), static_cast<unsigned long long>(dst_state),
          src_state ? 1 : 0, dst_state ? 1 : 0);
    if (!src_state || !dst_state) {
        Warnf("spawn.transform.abort call=%llu reason=state_null", static_cast<unsigned long long>(call_no));
        return false;
    }
    B3LogTransformWords("before", call_no, "current", src_state);
    B3LogTransformWords("before", call_no, "new", dst_state);
    SetStage(kStageSpawnTransformWrite);
    auto set_position = reinterpret_cast<SetVecFn>(g_b3_set_position_addr);
    auto set_rotation = reinterpret_cast<SetVecFn>(g_b3_set_rotation_addr);
    set_position(reinterpret_cast<uint8_t*>(new_aux) + 0x110,
                 reinterpret_cast<void*>(src_state + 0x80));
    set_rotation(reinterpret_cast<uint8_t*>(new_aux) + 0x110,
                 reinterpret_cast<void*>(src_state + 0x90));
    B3LogTransformWords("after", call_no, "new", dst_state);
    Infof("spawn.transform.done call=%llu copied_position=1 copied_rotation=1",
          static_cast<unsigned long long>(call_no));
    return true;
}

// B1's sole mutating action: call the game's own general Entity builder once,
// using the same context/template expressions as 0x62b9f0.  The result is not
// installed into PM+0x2238 and we do not modify any game field directly.
struct N1EntityId {
    uint64_t qword;
    uint32_t token;
    uint32_t pad;
};

static uint64_t g_n1_component = 0;
static uint64_t g_n1_watch_next = 0;
static unsigned g_n1_watch_count = 0;
static uint64_t g_n1_current_entity = 0;
static uint64_t g_n1_spawner_entity = 0;
static bool g_n1_probe_done = false;

// N1d: when state+0x10 first becomes non-zero, resolve the new Entity and
// inspect its aux Transform.  If both its Transform state and the current
// player's exist, copy the player's position/rotation to the NPC with the
// same 0x1273990/0x1273930 setters that B5 used for the cloned player.
void N1ProbeSpawned(uint64_t n, uint64_t idq, uint32_t token) {
    if (g_n1_probe_done) return;
    g_n1_probe_done = true;
    N1EntityId eid{};
    eid.qword = idq;
    eid.token = token;
    using N1ResolveFn = void* (*)(N1EntityId*, int);
    auto resolve = reinterpret_cast<N1ResolveFn>(g_module_base + kRvaN1ResolveEntity);
    void* ent = resolve(&eid, 1);
    const uint64_t ent_u = reinterpret_cast<uint64_t>(ent);
    uint64_t vtable = 0;
    if (ent) SafeRead(ent_u, vtable);
    Infof("n1.spawned call=%llu idq=0x%llx token=0x%08x entity=0x%llx vtable_rva=0x%llx",
          static_cast<unsigned long long>(n), static_cast<unsigned long long>(idq), token,
          static_cast<unsigned long long>(ent_u),
          static_cast<unsigned long long>(vtable ? ToRva(vtable) : 0xFFFFFFFFFFFFFFFFull));
    if (!ent) return;

    const uint64_t aux = B5AuxFromEntity(ent_u);
    const uint64_t dst_state = B3TransformStateFromBehavior(reinterpret_cast<void*>(aux));
    const uint64_t player_aux = B5AuxFromEntity(g_n1_current_entity);
    const uint64_t player_state = B3TransformStateFromBehavior(reinterpret_cast<void*>(player_aux));
    const uint64_t spawner_aux = B5AuxFromEntity(g_n1_spawner_entity);
    const uint64_t spawner_state = B3TransformStateFromBehavior(reinterpret_cast<void*>(spawner_aux));
    Infof("n1.spawned.transform call=%llu aux=0x%llx dst_state=0x%llx dst_ok=%d "
          "player_aux=0x%llx player_state=0x%llx player_ok=%d "
          "spawner_aux=0x%llx spawner_state=0x%llx spawner_ok=%d",
          static_cast<unsigned long long>(n), static_cast<unsigned long long>(aux),
          static_cast<unsigned long long>(dst_state), dst_state ? 1 : 0,
          static_cast<unsigned long long>(player_aux), static_cast<unsigned long long>(player_state),
          player_state ? 1 : 0, static_cast<unsigned long long>(spawner_aux),
          static_cast<unsigned long long>(spawner_state), spawner_state ? 1 : 0);
    if (dst_state) B3LogTransformWords("n1.npc.before", n, "npc", dst_state);
    if (player_state) B3LogTransformWords("n1.npc.before", n, "player", player_state);
    if (spawner_state) B3LogTransformWords("n1.npc.before", n, "spawner", spawner_state);

    if (!dst_state || !player_state || !aux || !g_b3_set_position_addr || !g_b3_set_rotation_addr) {
        Warnf("n1.position.abort call=%llu reason=missing_state dst_ok=%d player_ok=%d aux_ok=%d",
              static_cast<unsigned long long>(n), dst_state ? 1 : 0, player_state ? 1 : 0,
              aux ? 1 : 0);
        return;
    }
    using SetVecFn = void (*)(void*, const void*);
    SetStage(kStageSpawnTransformWrite);
    auto set_position = reinterpret_cast<SetVecFn>(g_b3_set_position_addr);
    auto set_rotation = reinterpret_cast<SetVecFn>(g_b3_set_rotation_addr);
    set_position(reinterpret_cast<uint8_t*>(aux) + 0x110,
                 reinterpret_cast<void*>(player_state + 0x80));
    set_rotation(reinterpret_cast<uint8_t*>(aux) + 0x110,
                 reinterpret_cast<void*>(player_state + 0x90));
    if (dst_state) B3LogTransformWords("n1.npc.after", n, "npc", dst_state);
    Infof("n1.position.copied call=%llu source=player src_state=0x%llx dst_state=0x%llx",
          static_cast<unsigned long long>(n), static_cast<unsigned long long>(player_state),
          static_cast<unsigned long long>(dst_state));
}

void N1Watch(uint64_t n) {
    if (!g_n1_component || g_n1_watch_count >= 12) return;
    if (n < g_n1_watch_next) return;
    const uint64_t comp = g_n1_component;
    const uint64_t state = comp + 0x110;
    uint32_t state68 = 0, state30 = 0, state18 = 0;
    uint64_t state10 = 0;
    uint8_t pending = 0, b301 = 0, b302 = 0;
    SafeRead(state + 0x68, state68);
    SafeRead(state + 0x30, state30);
    SafeRead(state + 0x10, state10);
    SafeRead(state + 0x18, state18);
    SafeRead(state + 0x34, pending);
    SafeRead(comp + 0x301, b301);
    SafeRead(comp + 0x302, b302);
    Infof("n1.watch call=%llu state68=%u csid=%d state10=0x%llx token=0x%08x pending=%u "
          "b301=%u b302=%u",
          static_cast<unsigned long long>(n), state68, static_cast<int>(state30),
          static_cast<unsigned long long>(state10), state18,
          static_cast<unsigned>(pending), static_cast<unsigned>(b301), static_cast<unsigned>(b302));
    ++g_n1_watch_count;
    g_n1_watch_next = n + 120;
    if (state10 != 0 && !g_n1_probe_done) N1ProbeSpawned(n, state10, state18);
}

// N1: use the native NpcManager -> NpcSpawnerComponent path.
// No player-template builder call, no PM field is modified.
void X1ProbePlayer(const char* tag, void* pm, uint64_t wrapper, uint64_t entity, uint64_t call_no);
void RunP2TemplateClone(void* self, uint64_t current_entity, uint64_t current_pl0000, uint64_t call_no);
void X6AfterClone(void* self, uint64_t current_entity, uint64_t current_pl0000, uint64_t call_no);
extern std::atomic<bool> g_x10_override_on;
extern std::atomic<uint64_t> g_x10_switch_at;

void RunN1Attempt(void* self, uint64_t current_entity, uint64_t current_pl0000, uint64_t call_no) {
    if (g_b1_attempted.exchange(true, std::memory_order_acq_rel)) return;
    SetStage(kStageSpawnContext);
    Infof("n1.begin call=%llu pm=0x%llx current_entity=0x%llx current_pl0000=0x%llx",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)),
          static_cast<unsigned long long>(current_entity),
          static_cast<unsigned long long>(current_pl0000));
    X1ProbePlayer("p1", self, current_pl0000, current_entity, call_no);
    RunP2TemplateClone(self, current_entity, current_pl0000, call_no);
    X6AfterClone(self, current_entity, current_pl0000, call_no);
    uint64_t ctx_entity_field = 0;
    SafeRead(current_entity + 0xb0, ctx_entity_field);
    void* behavior = nullptr;
    void* ctx_behavior = nullptr;
    if (g_get_behavior_addr) {
        using GetBehaviorFn = void* (*)(void*, int);
        behavior = reinterpret_cast<GetBehaviorFn>(g_get_behavior_addr)(
            reinterpret_cast<uint8_t*>(current_entity) + 0xc0, 0);
        if (behavior) {
            using N1CtxFromComponentFn = void* (*)(void*);
            ctx_behavior = reinterpret_cast<N1CtxFromComponentFn>(
                g_module_base + kRvaN1CtxFromComponent)(behavior);
        }
    }
    void* ctx = ctx_behavior ? ctx_behavior : reinterpret_cast<void*>(ctx_entity_field);
    const bool ctx_ok = ctx && ReadableRange(reinterpret_cast<uintptr_t>(ctx), 1);
    const bool ctx_match = ctx_behavior && reinterpret_cast<uint64_t>(ctx_behavior) == ctx_entity_field;
    Infof("n1.context call=%llu behavior=0x%llx ctx_behavior=0x%llx ctx_entity_b0=0x%llx "
          "match=%d ctx_use=0x%llx ctx_ok=%d",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(behavior)),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ctx_behavior)),
          static_cast<unsigned long long>(ctx_entity_field), ctx_match ? 1 : 0,
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ctx)), ctx_ok ? 1 : 0);
    if (!ctx_ok) {
        Warnf("n1.abort reason=context_invalid");
        return;
    }

    using N1GetMgrFn = void* (*)(void*);
    auto get_mgr = reinterpret_cast<N1GetMgrFn>(g_module_base + kRvaN1GetNpcManager);
    void* mgr = get_mgr(ctx);
    const uint64_t mgr_u = reinterpret_cast<uint64_t>(mgr);
    const bool mgr_ok = mgr && ReadableRange(mgr_u + 0xca0, 0x20);
    Infof("n1.manager call=%llu ctx=0x%llx manager=0x%llx readable=%d",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ctx)),
          static_cast<unsigned long long>(mgr_u), mgr_ok ? 1 : 0);
    if (!mgr_ok) {
        Warnf("n1.abort reason=npc_manager_null_or_unreadable");
        return;
    }

    uint64_t begin = 0, end = 0, cap = 0;
    SafeRead(mgr_u + 0xca0, begin);
    SafeRead(mgr_u + 0xca8, end);
    SafeRead(mgr_u + 0xcb0, cap);
    const uint64_t vec_bytes = end >= begin ? end - begin : 0;
    const bool vec_ok = begin && end && end >= begin && (vec_bytes % 16) == 0 &&
                        vec_bytes <= 4096ull * 16ull && ReadableRange(begin, static_cast<size_t>(vec_bytes));
    const size_t count = vec_ok ? static_cast<size_t>(vec_bytes / 16) : 0;
    Infof("n1.list call=%llu begin=0x%llx end=0x%llx cap=0x%llx bytes=0x%llx count=%zu vec_ok=%d",
          static_cast<unsigned long long>(call_no), static_cast<unsigned long long>(begin),
          static_cast<unsigned long long>(end), static_cast<unsigned long long>(cap),
          static_cast<unsigned long long>(vec_bytes), count, vec_ok ? 1 : 0);
    if (!vec_ok) {
        Warnf("n1.abort reason=manager_vector_invalid");
        return;
    }

    using N1ResolveFn = void* (*)(N1EntityId*, int);
    using N1GetCompFn = void* (*)(N1EntityId*, void*, int);
    using N1GateFn = bool (*)(void*);
    using N1ProcFn = void (*)(void*);
    auto resolve = reinterpret_cast<N1ResolveFn>(g_module_base + kRvaN1ResolveEntity);
    auto get_comp = reinterpret_cast<N1GetCompFn>(g_module_base + kRvaN1GetSpawnerComponent);
    auto gate_fn = reinterpret_cast<N1GateFn>(g_module_base + kRvaN1SpawnerGate);
    auto proc_fn = reinterpret_cast<N1ProcFn>(g_module_base + kRvaN1SpawnerProcess);
    auto setcs_fn = reinterpret_cast<N1ProcFn>(g_module_base + kRvaN1SpawnerSetCharset);
    const uint64_t type_record = g_module_base + kRvaN1NpcSpawnerType;

    const size_t max_scan = count < 64 ? count : 64;
    uint64_t chosen = 0;
    uint64_t chosen_entity = 0;
    size_t chosen_idx = 0;
    size_t gate_true = 0;
    for (size_t idx = 0; idx < max_scan; ++idx) {
        N1EntityId id{};
        if (!SafeRead(begin + idx * 16, id)) {
            Warnf("n1.id.readfail idx=%zu", idx);
            continue;
        }
        Infof("n1.id idx=%zu qword=0x%llx token=0x%08x", idx,
              static_cast<unsigned long long>(id.qword), id.token);
        if (!id.qword || !id.token) {
            Infof("n1.id.invalid idx=%zu", idx);
            continue;
        }
        void* ent = resolve(&id, 1);
        if (!ent) {
            Infof("n1.resolve.null idx=%zu", idx);
            continue;
        }
        void* comp = get_comp(&id, reinterpret_cast<void*>(type_record), 0);
        if (!comp) {
            Infof("n1.comp.null idx=%zu entity=0x%llx", idx,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ent)));
            continue;
        }
        const uint64_t comp_u = reinterpret_cast<uint64_t>(comp);
        uint8_t b300 = 0, b301 = 0, b302 = 0, pending = 0;
        uint32_t csid = 0, csid2 = 0, st68 = 0, st30 = 0, st18 = 0;
        uint64_t st10 = 0;
        SafeRead(comp_u + 0x300, b300);
        SafeRead(comp_u + 0x301, b301);
        SafeRead(comp_u + 0x302, b302);
        SafeRead(comp_u + 0x2b0, csid);
        SafeRead(comp_u + 0x2b4, csid2);
        SafeRead(comp_u + 0x110 + 0x68, st68);
        SafeRead(comp_u + 0x110 + 0x30, st30);
        SafeRead(comp_u + 0x110 + 0x10, st10);
        SafeRead(comp_u + 0x110 + 0x18, st18);
        SafeRead(comp_u + 0x110 + 0x34, pending);
        const bool gate = gate_fn(comp);
        if (gate) ++gate_true;
        Infof("n1.candidate idx=%zu entity=0x%llx comp=0x%llx b300=%u b301=%u b302=%u "
              "charset=0x%x charset2=0x%x state68=%u state_csid=0x%x pending=%u gate=%d "
              "state_id=0x%llx state_idtoken=0x%08x",
              idx, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ent)),
              static_cast<unsigned long long>(comp_u),
              static_cast<unsigned>(b300), static_cast<unsigned>(b301), static_cast<unsigned>(b302),
              csid, csid2, st68, st30, static_cast<unsigned>(pending), gate ? 1 : 0,
              static_cast<unsigned long long>(st10), st18);
        if (!chosen && gate) {
            chosen = comp_u;
            chosen_entity = reinterpret_cast<uint64_t>(ent);
            chosen_idx = idx;
        }
    }

    if (!chosen) {
        Infof("n1.none call=%llu scanned=%zu gate_true=%zu reason=no_gate_true",
              static_cast<unsigned long long>(call_no), max_scan, gate_true);
        return;
    }

    g_n1_component = chosen;
    g_n1_current_entity = current_entity;
    g_n1_spawner_entity = chosen_entity;
    Infof("n1.chosen call=%llu idx=%zu comp=0x%llx calling=0x507780_then_0x507760",
          static_cast<unsigned long long>(call_no), chosen_idx,
          static_cast<unsigned long long>(chosen));
    SetStage(kStageSpawnCall);
    proc_fn(reinterpret_cast<void*>(chosen));
    setcs_fn(reinterpret_cast<void*>(chosen));
    SetStage(kStageSpawnReturn);

    const uint64_t state = chosen + 0x110;
    uint32_t state68 = 0, state30 = 0, state18 = 0;
    uint64_t state10 = 0;
    uint8_t pending = 0;
    SafeRead(state + 0x68, state68);
    SafeRead(state + 0x30, state30);
    SafeRead(state + 0x10, state10);
    SafeRead(state + 0x18, state18);
    SafeRead(state + 0x34, pending);
    Infof("n1.triggered call=%llu idx=%zu state68=%u csid=%d state10=0x%llx token=0x%08x pending=%u",
          static_cast<unsigned long long>(call_no), chosen_idx, state68, static_cast<int>(state30),
          static_cast<unsigned long long>(state10), state18, static_cast<unsigned>(pending));
    g_n1_watch_next = call_no + 30;
    g_n1_watch_count = 0;
    Infof("n1.done call=%llu scanned=%zu gate_true=%zu chosen_idx=%zu", 
          static_cast<unsigned long long>(call_no), max_scan, gate_true, chosen_idx);
}


// ============================ X1 memory probe ============================
// Read-only snapshot of the remaining static blockers:
//  - Pl0000Impl (wrapper+0x28) HP 0x3C8 / maxHP 0x3CC
//  - input subobject impl+0xBD0: EntityId dword pair, 3 action-flag arrays,
//    handle qword at input+0x4F8, token at input+0x500
//  - call the handle resolver 0x1271390(input+0x4F8) and read the returned
//    container's [0x10] / [0x18] / index count
//  - read the .data index dwords at 0x2925410 and 0x29286C0
//  - read PM+0xC8 to settle the earlier PM+0xC8 hypothesis on live memory.
void X1ProbePlayer(const char* tag, void* pm, uint64_t wrapper, uint64_t entity, uint64_t call_no) {
    const uint64_t probe_no = ++g_x1_probe_calls;
    Infof("x1.probe.head probe=%llu tag=%s call=%llu pm=0x%llx wrapper=0x%llx entity=0x%llx",
          static_cast<unsigned long long>(probe_no), tag,
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pm)),
          static_cast<unsigned long long>(wrapper),
          static_cast<unsigned long long>(entity));
    if (!wrapper) {
        Warnf("x1.probe.skip tag=%s reason=wrapper_null", tag);
        return;
    }
    uint64_t wvt = 0;
    const bool wvt_ok = SafeRead(wrapper, wvt);
    uint64_t impl = 0;
    const bool impl_read = SafeRead(wrapper + 0x28, impl);
    uint64_t ivt = 0;
    const bool ivt_read = impl && SafeRead(impl, ivt);
    const bool impl_ok = ivt_read && ivt == g_module_base + kRvaPl0000ImplVtable;
    int32_t hp = 0, maxhp = 0;
    if (impl) {
        SafeRead(impl + 0x3c8, hp);
        SafeRead(impl + 0x3cc, maxhp);
    }
    Infof("x1.probe.player tag=%s wrapper=0x%llx wvt_read=%d wvt_rva=0x%llx "
          "impl=0x%llx impl_read=%d impl_vt_rva=0x%llx impl_ok=%d hp=%d maxhp=%d",
          tag, static_cast<unsigned long long>(wrapper), wvt_ok ? 1 : 0,
          static_cast<unsigned long long>(wvt_ok && wvt ? ToRva(wvt) : 0xFFFFFFFFFFFFFFFFull),
          static_cast<unsigned long long>(impl), impl_read ? 1 : 0,
          static_cast<unsigned long long>(ivt_read ? ToRva(ivt) : 0xFFFFFFFFFFFFFFFFull),
          impl_ok ? 1 : 0, hp, maxhp);
    if (pm) {
        uint64_t pm_c8 = 0;
        SafeRead(reinterpret_cast<uintptr_t>(pm) + 0xc8, pm_c8);
        uint32_t p0 = 0;
        SafeRead(reinterpret_cast<uintptr_t>(pm) + 0x14f0, p0);
        Infof("x1.probe.pm tag=%s pm=0x%llx pm_c8=0x%llx pm_pos0_bits=0x%08x",
              tag, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pm)),
              static_cast<unsigned long long>(pm_c8), p0);
    }
    if (!impl) {
        Warnf("x1.probe.skip tag=%s reason=impl_null", tag);
        return;
    }
    const uint64_t input = impl + 0xbd0;
    uint64_t owner_id = 0;
    uint32_t owner_token = 0;
    SafeRead(input + 0x4e8, owner_id);
    SafeRead(input + 0x4f0, owner_token);
    uint64_t handle_ptr = 0;
    uint32_t handle_token = 0;
    SafeRead(input + 0x4f8, handle_ptr);
    SafeRead(input + 0x500, handle_token);
    uint32_t idx = 0, widx = 0;
    SafeRead(g_module_base + kRvaX1InputIndex, idx);
    SafeRead(g_module_base + kRvaX1WeaponIndex, widx);
    Infof("x1.probe.input tag=%s input=0x%llx owner_id=0x%llx owner_token=0x%08x "
          "handle_ptr=0x%llx handle_token=0x%08x idx_2925410=0x%08x idx_29286c0=0x%08x",
          tag, static_cast<unsigned long long>(input),
          static_cast<unsigned long long>(owner_id), owner_token,
          static_cast<unsigned long long>(handle_ptr), handle_token, idx, widx);
    static const unsigned kActions[] = {13u, 14u, 15u, 16u};
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned a = kActions[i];
        uint8_t f3dc = 0, f41b = 0, f45a = 0;
        SafeRead(input + 0x3dc + a, f3dc);
        SafeRead(input + 0x41b + a, f41b);
        SafeRead(input + 0x45a + a, f45a);
        Infof("x1.probe.flag tag=%s action=%u f3dc=%u f41b=%u f45a=%u", tag, a,
              static_cast<unsigned>(f3dc), static_cast<unsigned>(f41b),
              static_cast<unsigned>(f45a));
    }
    if (handle_ptr && ReadableRange(handle_ptr, 0x20)) {
        using X1ResolveFn = void* (*)(void*);
        auto resolve = reinterpret_cast<X1ResolveFn>(g_module_base + kRvaX1ResolveHandle);
        void* result = resolve(reinterpret_cast<void*>(input + 0x4f8));
        const uint64_t ru = reinterpret_cast<uint64_t>(result);
        if (ru) {
            uint64_t begin = 0, end = 0;
            const bool b_ok = SafeRead(ru + 0x10, begin);
            const bool e_ok = SafeRead(ru + 0x18, end);
            uint64_t count = 0;
            if (b_ok && e_ok && end >= begin) count = (end - begin) / 8;
            const bool fits = count > 0 && static_cast<uint64_t>(idx) < count;
            Infof("x1.probe.container tag=%s result=0x%llx begin=0x%llx end=0x%llx count=%llu "
                  "index=0x%08x fits=%d", tag, static_cast<unsigned long long>(ru),
                  static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end),
                  static_cast<unsigned long long>(count), idx, fits ? 1 : 0);
            for (uint64_t i = 0; i < 4 && i < count; ++i) {
                uint64_t q = 0;
                if (SafeRead(begin + i * 8, q)) {
                    Infof("x1.probe.container.slice tag=%s i=%llu q=0x%llx", tag,
                          static_cast<unsigned long long>(i), static_cast<unsigned long long>(q));
                }
            }
            if (fits) {
                using X1QueryFn = void* (*)(void*, uint32_t);
                auto query = reinterpret_cast<X1QueryFn>(g_module_base + 0x12739f0);
                void* q = query(reinterpret_cast<void*>(input + 0x4f8), idx);
                Infof("x1.probe.query tag=%s result=0x%llx", tag,
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(q)));
            } else {
                Infof("x1.probe.query tag=%s skipped=1 reason=index_out_of_range", tag);
            }
        } else {
            Infof("x1.probe.container tag=%s result=0 reason=resolver_returned_null", tag);
        }
    } else {
        Infof("x1.probe.container.skip tag=%s reason=handle_null_or_unreadable handle=0x%llx", tag,
              static_cast<unsigned long long>(handle_ptr));
    }
}

// ============================ X1 P2 template clone ============================
// Same builder call as the original player's 0x62B9F0 path (0x12DA2B0(ctx,
// 0x12BF3C0(PM+0x38))), but deliberately *not* writing PM+0x2238/2240.  This
// is B5's successfully displayed clone; here it runs in the same package right
// after the memory probe and before the N1d NPC attempt.
void RunP2TemplateClone(void* self, uint64_t current_entity, uint64_t current_pl0000, uint64_t call_no) {
    if (g_x1_p2_attempted.exchange(true, std::memory_order_acq_rel)) return;
    Infof("x1.p2clone.begin call=%llu pm=0x%llx current_entity=0x%llx current_pl0000=0x%llx",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)),
          static_cast<unsigned long long>(current_entity),
          static_cast<unsigned long long>(current_pl0000));
    if (!g_b1_context_addr || !g_b1_template_addr || !g_b1_builder_addr) {
        Warnf("x1.p2clone.abort reason=target_missing");
        return;
    }
    auto get_context = reinterpret_cast<B1ContextFn>(g_b1_context_addr);
    void* ctx = get_context(self);
    auto get_template = reinterpret_cast<B1TemplateFn>(g_b1_template_addr);
    void* tmpl = get_template(reinterpret_cast<uint8_t*>(self) + 0x38);
    const bool ctx_ok = ctx && ReadableRange(reinterpret_cast<uintptr_t>(ctx), 1);
    const bool tmpl_ok = tmpl && ReadableRange(reinterpret_cast<uintptr_t>(tmpl), 1);
    Infof("x1.p2clone.pre call=%llu ctx=0x%llx ctx_ok=%d template=0x%llx template_ok=%d",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ctx)), ctx_ok ? 1 : 0,
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(tmpl)), tmpl_ok ? 1 : 0);
    if (!ctx_ok || !tmpl_ok) {
        Warnf("x1.p2clone.abort reason=context_or_template_invalid");
        return;
    }
    auto builder = reinterpret_cast<B1BuilderFn>(g_b1_builder_addr);
    SetStage(kStageSpawnCall);
    void* new_entity = builder(ctx, tmpl);
    SetStage(kStageSpawnReturn);
    const uint64_t new_addr = reinterpret_cast<uint64_t>(new_entity);
    Infof("x1.p2clone.return call=%llu new_entity=0x%llx same_as_current=%d",
          static_cast<unsigned long long>(call_no), static_cast<unsigned long long>(new_addr),
          new_addr && new_addr == current_entity ? 1 : 0);
    if (!new_entity) {
        Warnf("x1.p2clone.abort reason=null_return");
        return;
    }
    uint64_t vtable = 0;
    const bool vt_read = SafeRead(new_addr, vtable);
    const bool vt_ok = vt_read && vtable == g_module_base + kRvaEntityVtable;
    uint64_t id_store = 0;
    uint32_t id_token = 0;
    SafeRead(new_addr + 0xc0, id_store);
    SafeRead(new_addr + 0xc8, id_token);
    const uint64_t resolved = TryResolveEntity(id_store, id_token);
    Infof("x1.p2clone.entity call=%llu vtable_rva=0x%llx vtable_ok=%d id_store=0x%llx "
          "id_token=0x%08x resolved_matches=%d",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(vt_read ? ToRva(vtable) : 0xFFFFFFFFFFFFFFFFull),
          vt_ok ? 1 : 0, static_cast<unsigned long long>(id_store), id_token,
          resolved == new_addr ? 1 : 0);
    uint64_t p2_pl0000 = 0;
    if (resolved == new_addr && g_get_behavior_addr && g_cast_pl0000_addr) {
        using GetBehaviorFn = void* (*)(void*, int);
        using CastPlFn = void* (*)(void*);
        auto get_behavior = reinterpret_cast<GetBehaviorFn>(g_get_behavior_addr);
        void* behavior = get_behavior(reinterpret_cast<uint8_t*>(new_entity) + 0xc0, 0);
        if (behavior) {
            void* p2pl = reinterpret_cast<CastPlFn>(g_cast_pl0000_addr)(behavior);
            p2_pl0000 = reinterpret_cast<uint64_t>(p2pl);
            uint64_t vt = 0;
            if (p2pl) SafeRead(p2_pl0000, vt);
            Infof("x1.p2clone.pl0000 call=%llu behavior=0x%llx pl0000=0x%llx vtable_rva=0x%llx vtable_ok=%d",
                  static_cast<unsigned long long>(call_no),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(behavior)),
                  static_cast<unsigned long long>(p2_pl0000),
                  static_cast<unsigned long long>(vt ? ToRva(vt) : 0xFFFFFFFFFFFFFFFFull),
                  vt == g_module_base + kRvaPl0000WrapperVtable ? 1 : 0);
            if (p2_pl0000) {
                uint64_t p2impl = 0;
                SafeRead(p2_pl0000 + 0x28, p2impl);
                g_x1_p2_wrapper.store(p2_pl0000, std::memory_order_relaxed);
                g_x1_p2_impl.store(p2impl, std::memory_order_relaxed);
            }
        }
    }
    if (p2_pl0000) X1ProbePlayer("p2", nullptr, p2_pl0000, new_addr, call_no);
    B3CopyCurrentPlayerTransform(current_entity, new_addr, call_no);
    Infof("x1.p2clone.done call=%llu new_entity=0x%llx", static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(new_addr));
}


// ===================== X6: minimal bootstrap + snapshot + canary =====================
struct X6Fields {
    uint64_t owner = 0;
    uint64_t handle = 0;
    uint32_t token = 0;
    uint32_t htoken = 0;
    uint32_t ba8 = 0;
    uint32_t state = 0;
    int32_t hp = 0;
    int32_t maxhp = 0;
    uint32_t w50 = 0;
    uint32_t w54 = 0;
    uint32_t w58 = 0;
    uint32_t f3dc = 0;
    uint32_t f41b = 0;
    uint32_t f45a = 0;
    float an78 = 0, an7c = 0, an80 = 0, an84 = 0, an88 = 0, an8c = 0;
};

std::atomic<uint64_t> g_x10_p1_impl{0};
std::atomic<uint64_t> g_x10_p2_impl{0};
std::atomic<bool> g_x10_boot_done{false};
std::atomic<bool> g_x10_canary_armed{false};
std::atomic<uint64_t> g_x10_canary_cleared_at{0};

X6Fields X6ReadFields(uint64_t impl) {
    X6Fields f;
    if (!impl) return f;
    const uint64_t inp = impl + 0xbd0;
    SafeRead(inp + 0x4e8, f.owner);
    SafeRead(inp + 0x4f0, f.token);
    SafeRead(inp + 0x4f8, f.handle);
    SafeRead(inp + 0x500, f.htoken);
    SafeRead(impl + 0xba8, f.ba8);
    SafeRead(impl + 0x140, f.state);
    SafeRead(impl + 0x3c8, f.hp);
    SafeRead(impl + 0x3cc, f.maxhp);
    SafeRead(impl + 0x8050, f.w50);
    SafeRead(impl + 0x8054, f.w54);
    SafeRead(impl + 0x8058, f.w58);
    SafeRead(inp + 0x3dc + 13, f.f3dc);
    SafeRead(inp + 0x41b + 13, f.f41b);
    SafeRead(inp + 0x45a + 13, f.f45a);
    const uint64_t tab = impl + 0x10c8;
    SafeRead(tab + 0x78, f.an78); SafeRead(tab + 0x7c, f.an7c);
    SafeRead(tab + 0x80, f.an80); SafeRead(tab + 0x84, f.an84);
    SafeRead(tab + 0x88, f.an88); SafeRead(tab + 0x8c, f.an8c);
    return f;
}

bool X6WriteU32(uint64_t addr, uint32_t value) {
    if (!ReadableRange(addr, sizeof(value))) return false;
    std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(addr)), &value, sizeof(value));
    uint32_t back = 0;
    SafeRead(addr, back);
    return back == value;
}

void X6LogSnap(const char* tag, uint64_t call_no) {
    const uint64_t p1 = g_x10_p1_impl.load(std::memory_order_relaxed);
    const uint64_t p2 = g_x10_p2_impl.load(std::memory_order_relaxed);
    X6Fields a = X6ReadFields(p1);
    X6Fields b = X6ReadFields(p2);
    Infof("x10.snap tag=%s call=%llu canary=%d "
          "p1{owner=0x%llx tok=%08x handle=0x%llx htok=%08x hp=%d/%d ba8=%08x state=%x w50=%u w54=%u w58=%u f3dc=%08x f41b=%08x f45a=%08x an=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f} "
          "p2{owner=0x%llx tok=%08x handle=0x%llx htok=%08x hp=%d/%d ba8=%08x state=%x w50=%u w54=%u w58=%u f3dc=%08x f41b=%08x f45a=%08x an=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f}",
          tag, static_cast<unsigned long long>(call_no),
          g_x10_canary_armed.load(std::memory_order_relaxed) ? 1 : 0,
          static_cast<unsigned long long>(a.owner), a.token,
          static_cast<unsigned long long>(a.handle), a.htoken, a.hp, a.maxhp, a.ba8, a.state,
          a.w50, a.w54, a.w58, a.f3dc, a.f41b, a.f45a,
          a.an78, a.an7c, a.an80, a.an84, a.an88, a.an8c,
          static_cast<unsigned long long>(b.owner), b.token,
          static_cast<unsigned long long>(b.handle), b.htoken, b.hp, b.maxhp, b.ba8, b.state,
          b.w50, b.w54, b.w58, b.f3dc, b.f41b, b.f45a,
          b.an78, b.an7c, b.an80, b.an84, b.an88, b.an8c);
}

void X6AfterClone(void* self, uint64_t current_entity, uint64_t current_pl0000, uint64_t call_no) {
    (void)self; (void)current_entity;
    if (g_x10_boot_done.exchange(true, std::memory_order_acq_rel)) return;
    uint64_t p1impl = 0;
    SafeRead(current_pl0000 + 0x28, p1impl);
    const uint64_t p2impl = g_x1_p2_impl.load(std::memory_order_relaxed);
    const uint64_t p2wrapper = g_x1_p2_wrapper.load(std::memory_order_relaxed);
    g_x10_p1_impl.store(p1impl, std::memory_order_relaxed);
    g_x10_p2_impl.store(p2impl, std::memory_order_relaxed);
    Infof("x10.boot.begin call=%llu p1impl=0x%llx p2impl=0x%llx p2wrapper=0x%llx",
          static_cast<unsigned long long>(call_no),
          static_cast<unsigned long long>(p1impl), static_cast<unsigned long long>(p2impl),
          static_cast<unsigned long long>(p2wrapper));
    X6LogSnap("pre", call_no);
    if (!p1impl || !p2impl) { Warnf("x10.boot.abort reason=missing_impl"); return; }

    // 1) HP/MaxHP = P1 的 4000
    _Pragma("GCC diagnostic push")
    _Pragma("GCC diagnostic ignored \"-Wint-to-pointer-cast\"")
    int32_t hp1 = 0, mx1 = 0;
    SafeRead(p1impl + 0x3c8, hp1);
    SafeRead(p1impl + 0x3cc, mx1);
    const bool hp_set = X6WriteU32(p2impl + 0x3c8, static_cast<uint32_t>(hp1)) &&
                        X6WriteU32(p2impl + 0x3cc, static_cast<uint32_t>(mx1));
    Infof("x10.hp_set ok=%d p1_hp=%d p1_max=%d", hp_set ? 1 : 0, hp1, mx1);

    // 2) eid = 0x1288A40([p2impl+0xB10]) -> binder 0x613860(p2impl+0xBD0, eid)
    uint64_t wfield = 0;
    SafeRead(p2impl + 0xb10, wfield);
    Infof("x10.b10 wfield=0x%llx wrapper=0x%llx match=%d",
          static_cast<unsigned long long>(wfield), static_cast<unsigned long long>(p2wrapper),
          wfield == p2wrapper ? 1 : 0);
    uint64_t eid = 0;
    if (wfield) {
        using X6EidFn = uint64_t (*)(void*);
        eid = reinterpret_cast<X6EidFn>(g_module_base + 0x1288A40)(reinterpret_cast<void*>(wfield));
    }
    bool eid_ok = false;
    uint64_t eid0 = 0; uint32_t eid_tok = 0;
    if (eid && ReadableRange(eid, 0x10)) {
        eid_ok = true;
        SafeRead(eid, eid0); SafeRead(eid + 8, eid_tok);
    }
    Infof("x10.eid value=0x%llx ok=%d eid0=0x%llx eid_tok=%08x",
          static_cast<unsigned long long>(eid), eid_ok ? 1 : 0,
          static_cast<unsigned long long>(eid0), eid_tok);
    if (eid_ok) {
        using X6BinderFn = void (*)(void*, void*);
        reinterpret_cast<X6BinderFn>(g_module_base + 0x613860)(
            reinterpret_cast<void*>(p2impl + 0xbd0), reinterpret_cast<void*>(eid));
        Infof("x10.binder.return call=%llu", static_cast<unsigned long long>(call_no));
    } else {
        Warnf("x10.binder.skip reason=eid_invalid");
    }
    X6LogSnap("postbind", call_no);
    if (eid_ok && p2wrapper) X1ProbePlayer("p2b", nullptr, p2wrapper, 0, call_no);

    // 3) 0x56ED30 natural-call canary: 把 [p2impl+0xba8] bit21 置 1；它被 0x56ED30 调用后清0
    uint32_t ba8 = 0;
    SafeRead(p2impl + 0xba8, ba8);
    if (X6WriteU32(p2impl + 0xba8, ba8 | 0x200000u)) {
        g_x10_canary_armed.store(true, std::memory_order_release);
        Infof("x10.canary.arm old=0x%x new=0x%x", ba8, ba8 | 0x200000u);
    } else {
        Warnf("x10.canary.arm.failed ba8=0x%x", ba8);
    }
    g_x10_switch_at.store(call_no + 120, std::memory_order_release);
    Infof("x10.arm switch_at=%llu delay_calls=120 (approx 2s)",
          static_cast<unsigned long long>(call_no + 120));
    _Pragma("GCC diagnostic pop")
}

void X6PollAfterPM(uint64_t n) {
    const uint64_t p2 = g_x10_p2_impl.load(std::memory_order_relaxed);
    if (!p2) return;
    const uint64_t sw = g_x10_switch_at.load(std::memory_order_relaxed);
    if (sw != 0 && n >= sw && !g_x10_override_on.exchange(true, std::memory_order_acq_rel)) {
        Infof("x10.override.enabled call=%llu p2table=0x%llx", static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(p2 + 0x10c8));
        X6LogSnap("x10_override_on", n);
    }
    if (g_x10_canary_armed.load(std::memory_order_acquire)) {
        uint32_t ba8 = 0;
        if (SafeRead(p2 + 0xba8, ba8) && (ba8 & 0x200000u) == 0) {
            g_x10_canary_armed.store(false, std::memory_order_release);
            g_x10_canary_cleared_at.store(n, std::memory_order_relaxed);
            Infof("x10.canary.cleared call=%llu ba8=0x%x", static_cast<unsigned long long>(n), ba8);
            X6LogSnap("after_canary_clear", n);
        } else if (n % 120 == 0) {
            Infof("x10.canary.wait call=%llu ba8=0x%x", static_cast<unsigned long long>(n), ba8);
        }
    } else if (g_x10_canary_cleared_at.load(std::memory_order_relaxed) != 0 && (n % 120 == 0)) {
        X6LogSnap("post", n);
    }
}


// ===================== X8: hook 0x6AFD70 -> P2 per-instance action-flag override =====================
HookState g_x10_afd70_hook;
void (*g_x10_afd70_tramp)(void*, float) = nullptr;
std::atomic<bool> g_x10_override_on{false};
std::atomic<uint64_t> g_x10_switch_at{0};
std::atomic<uint64_t> g_x10_hook_calls{0};
std::atomic<uint64_t> g_x10_p2_hits{0};

int X8ZeroFlagVector(uint64_t table, uint64_t off) {
    uint64_t begin = 0, end = 0;
    if (!SafeRead(table + off, begin) || !SafeRead(table + off + 8, end)) return -1;
    if (!begin || end < begin) return -1;
    if (end - begin > 63ull * 24ull) end = begin + 63ull * 24ull;
    const uint64_t cnt = (end - begin) / 24ull;
    if (!cnt || !ReadableRange(begin, (size_t)(end - begin))) return -1;
    int nz = 0;
    for (uint64_t i = 0; i < cnt; ++i) {
        uint8_t* e = reinterpret_cast<uint8_t*>(begin + i * 24ull);
        for (int k = 0; k < 4; ++k) { if (e[0x14 + k]) ++nz; e[0x14 + k] = 0; }
    }
    return nz;
}

extern "C" __attribute__((noinline)) void HookInputFlags(void* table, float dt) {
    const uint64_t n = ++g_x10_hook_calls;
    if (g_x10_afd70_tramp) g_x10_afd70_tramp(table, dt);
    const uint64_t p2 = g_x10_p2_impl.load(std::memory_order_relaxed);
    const bool is_p2 = p2 && reinterpret_cast<uint64_t>(table) == p2 + 0x10c8;
    if (is_p2) {
        if (g_x10_override_on.load(std::memory_order_acquire)) {
            const uint64_t h = ++g_x10_p2_hits;
            int na = X8ZeroFlagVector(reinterpret_cast<uint64_t>(table), 0x48);
            int nb = X8ZeroFlagVector(reinterpret_cast<uint64_t>(table), 0x60);
            const uint64_t abase = reinterpret_cast<uint64_t>(table) + 0x78;
            float av[6] = {}; bool avok = ReadableRange(abase, 24);
            if (avok) { SafeRead(abase, av); for (int i = 0; i < 6; ++i) { if (i == 1 || i == 4 || i == 5) continue; uint32_t z = 0; X6WriteU32(abase + i * 4, z); } }
            if (h <= 5 || h == 6 || (h % 600) == 0) {
                Infof("x10.override call=%llu p2hit=%llu nz48=%d nz60=%d avok=%d an=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f",
                      static_cast<unsigned long long>(n), static_cast<unsigned long long>(h), na, nb, avok ? 1 : 0,
                      av[0], av[1], av[2], av[3], av[4], av[5]);
            }
        } else if ((n % 600) == 1) {
            Infof("x10.p2seen call=%llu override_on=0", static_cast<unsigned long long>(n));
        }
    }
    if ((n % 600) == 1) {
        Infof("x10.calls total=%llu p2hit=%llu override=%d p2tab=0x%llx",
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(g_x10_p2_hits.load()),
              g_x10_override_on.load() ? 1 : 0, static_cast<unsigned long long>(p2 + 0x10c8));
    }
}

void MaybeAttemptSpawnB1(void* self, uint64_t entity, void* pl0000, bool vtable_ok, uint64_t n) {
    if (g_b1_attempted.load(std::memory_order_relaxed)) {
        N1Watch(n);
        return;
    }
    if (!entity || !pl0000 || !vtable_ok) return;
    uint64_t ctx = 0;
    if (g_b1_context_addr) {
        ctx = reinterpret_cast<uint64_t>(
            reinterpret_cast<B1ContextFn>(g_b1_context_addr)(self));
    }
    const uint32_t token = g_last_pm_token.load(std::memory_order_relaxed);
    const bool manual = g_b2_manual.load(std::memory_order_acquire);
    if (g_b2_baseline_token.load(std::memory_order_acquire) == 0) {
        g_b2_baseline_token.store(token, std::memory_order_release);
        g_b2_baseline_ctx.store(ctx, std::memory_order_release);
        Infof("spawn.baseline call=%llu token=0x%08x ctx=0x%llx entity=0x%llx "
              "wait_for_level_change=1",
              static_cast<unsigned long long>(n), token,
              static_cast<unsigned long long>(ctx), static_cast<unsigned long long>(entity));
        if (!manual) return;
    }
    uint64_t armed = g_b1_arm_at.load(std::memory_order_acquire);
    if (!manual) {
        const uint32_t base_token = g_b2_baseline_token.load(std::memory_order_acquire);
        const uint64_t base_ctx = g_b2_baseline_ctx.load(std::memory_order_acquire);
        const bool token_changed = token != base_token;
        const bool ctx_changed = ctx && base_ctx && ctx != base_ctx;
        if (!token_changed && !ctx_changed) return;
        if (armed == 0) {
            uint64_t expected = 0;
            if (g_b1_arm_at.compare_exchange_strong(expected, n, std::memory_order_acq_rel)) {
                Infof("spawn.arm reason=%s call=%llu delay_calls=%llu pm=0x%llx "
                      "current_entity=0x%llx current_pl0000=0x%llx token=0x%08x ctx=0x%llx",
                      (token_changed && ctx_changed) ? "token_and_ctx_changed" :
                      (token_changed ? "token_changed" : "ctx_changed"),
                      static_cast<unsigned long long>(n),
                      static_cast<unsigned long long>(kB1SpawnDelayCalls),
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)),
                      static_cast<unsigned long long>(entity),
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pl0000)),
                      token, static_cast<unsigned long long>(ctx));
            }
            return;
        }
        if (n < armed + kB1SpawnDelayCalls) return;
    }
    Infof("spawn.trigger reason=%s call=%llu token=0x%08x ctx=0x%llx entity=0x%llx "
          "pl0000=0x%llx",
          manual ? "f8_hotkey" : "state_or_ctx_change",
          static_cast<unsigned long long>(n), token, static_cast<unsigned long long>(ctx),
          static_cast<unsigned long long>(entity),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pl0000)));
    RunN1Attempt(self, entity, reinterpret_cast<uint64_t>(pl0000), n);
}

void PutAbsJump(uint8_t* at, uint64_t destination) {
    // FF 25 00 00 00 00 = jmp qword ptr [rip+0], followed by the full target.
    at[0] = 0xFF;
    at[1] = 0x25;
    at[2] = 0;
    at[3] = 0;
    at[4] = 0;
    at[5] = 0;
    std::memcpy(at + 6, &destination, sizeof(destination));
}

bool InstallHook(HookState& hook, uint64_t target, void* detour, size_t steal, const char* name,
                 uint32_t expected_rva, void** trampoline_out) {
    if (hook.installed || !target || !detour || steal < 14 || steal > kMaxStolen) {
        Warnf("hook.install_failed name=%s reason=bad_arguments", name);
        return false;
    }
    uint8_t original_bytes[kMaxStolen]{};
    if (!ReadableRange(static_cast<uintptr_t>(target), steal) ||
        !SafeRead(static_cast<uintptr_t>(target), original_bytes)) {
        Warnf("hook.install_failed name=%s reason=target_unreadable rva=0x%llx", name,
              static_cast<unsigned long long>(expected_rva));
        return false;
    }

    uint8_t* trampoline = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 256, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) {
        Warnf("hook.install_failed name=%s reason=VirtualAlloc_error=%lu", name, GetLastError());
        return false;
    }
    std::memcpy(trampoline, original_bytes, steal);
    PutAbsJump(trampoline + steal, target + steal);
    FlushInstructionCache(GetCurrentProcess(), trampoline, steal + 14);

    DWORD old_protect = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(target), steal, PAGE_EXECUTE_READWRITE, &old_protect)) {
        Warnf("hook.install_failed name=%s reason=VirtualProtect_error=%lu", name, GetLastError());
        VirtualFree(trampoline, 0, MEM_RELEASE);
        return false;
    }
    // Publish the trampoline pointer BEFORE the first byte of the target is
    // patched: another game thread may enter the detour immediately after the
    // jump lands.  Leaving this assignment until InstallHook returns would be
    // a use-before-set race.
    if (trampoline_out) *trampoline_out = trampoline;
    std::memcpy(hook.original, original_bytes, steal);
    PutAbsJump(reinterpret_cast<uint8_t*>(target), reinterpret_cast<uint64_t>(detour));
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(target), steal);
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(reinterpret_cast<void*>(target), steal, old_protect, &ignored);
    if (!restored) {
        Warnf("hook.install_warning name=%s old_protect_restore_failed=%lu", name, GetLastError());
    }

    hook.target = reinterpret_cast<uint8_t*>(target);
    hook.trampoline = trampoline;
    hook.stolen = steal;
    hook.installed = true;
    Infof("hook.install name=%s rva=0x%llx target=0x%llx stolen_bytes=%zu trampoline=0x%llx status=OK",
          name, static_cast<unsigned long long>(expected_rva),
          static_cast<unsigned long long>(target), steal,
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(trampoline)));
    return true;
}

void RestoreHook(HookState& hook, const char* name) {
    if (!hook.installed || !hook.target) return;
    DWORD old_protect = 0;
    if (VirtualProtect(hook.target, hook.stolen, PAGE_EXECUTE_READWRITE, &old_protect)) {
        std::memcpy(hook.target, hook.original, hook.stolen);
        FlushInstructionCache(GetCurrentProcess(), hook.target, hook.stolen);
        DWORD ignored = 0;
        VirtualProtect(hook.target, hook.stolen, old_protect, &ignored);
    } else {
        Warnf("hook.restore_failed name=%s error=%lu", name, GetLastError());
        return;
    }
    // Do not VirtualFree a trampoline that a concurrent game thread may
    // already be executing; it stays in the private 256-byte allocation for
    // process lifetime.  The original target bytes are restored above.
    hook.trampoline = nullptr;
    hook.installed = false;
    Infof("hook.restored name=%s", name);
}

void RestoreAllHooks() {
    RestoreHook(g_pm_hook, "player_manager_update");
    RestoreHook(g_entity_hook, "entity_slot_register");
    RestoreHook(g_factory_hook, "pl0000_factory");
    RestoreHook(g_alloc_hook, "entity_allocator");
    RestoreHook(g_x10_afd70_hook, "x10_action_flags");
}

void BoundReadU64(uintptr_t base, size_t offset, uint64_t& value) {
    if (!SafeRead(base + offset, value)) value = 0;
}

uint64_t FindEntityCaller(uint64_t caller_rva, bool& is_new, uint64_t& count_out) {
    is_new = false;
    count_out = 0;
    uint64_t stat_index = 0xFFFFFFFFFFFFFFFFull;
    AcquireSRWLockExclusive(&g_entity_stats_lock);
    for (size_t i = 0; i < g_entity_caller_count; ++i) {
        if (g_entity_callers[i].rva == caller_rva) {
            stat_index = i;
            break;
        }
    }
    if (stat_index == 0xFFFFFFFFFFFFFFFFull) {
        if (g_entity_caller_count < kMaxEntityCallers) {
            stat_index = g_entity_caller_count++;
            g_entity_callers[stat_index] = CallerStat{};
            g_entity_callers[stat_index].rva = caller_rva;
            is_new = true;
        } else {
            ++g_entity_caller_overflow;
        }
    }
    if (stat_index != 0xFFFFFFFFFFFFFFFFull) {
        ++g_entity_callers[stat_index].count;
        count_out = g_entity_callers[stat_index].count;
    }
    ReleaseSRWLockExclusive(&g_entity_stats_lock);
    return stat_index;
}

void UpdateEntityCaller(uint64_t stat_index, uint64_t entity, uint32_t token, bool ok) {
    if (stat_index == 0xFFFFFFFFFFFFFFFFull) return;
    AcquireSRWLockExclusive(&g_entity_stats_lock);
    if (stat_index < g_entity_caller_count) {
        g_entity_callers[stat_index].last_entity = entity;
        g_entity_callers[stat_index].last_token = token;
        g_entity_callers[stat_index].last_ok = ok ? 1 : 0;
    }
    ReleaseSRWLockExclusive(&g_entity_stats_lock);
}

uint64_t FindFactoryCaller(uint64_t caller_rva, bool& is_new, uint64_t& count_out) {
    is_new = false;
    count_out = 0;
    uint64_t idx = 0xFFFFFFFFFFFFFFFFull;
    AcquireSRWLockExclusive(&g_factory_stats_lock);
    for (size_t i = 0; i < g_factory_caller_count; ++i) {
        if (g_factory_callers[i] == caller_rva) {
            idx = i;
            break;
        }
    }
    if (idx == 0xFFFFFFFFFFFFFFFFull) {
        if (g_factory_caller_count < kMaxFactoryCallers) {
            idx = g_factory_caller_count++;
            g_factory_callers[idx] = caller_rva;
            g_factory_caller_counts[idx] = 0;
            is_new = true;
        } else {
            ++g_factory_caller_overflow;
        }
    }
    if (idx != 0xFFFFFFFFFFFFFFFFull) {
        ++g_factory_caller_counts[idx];
        count_out = g_factory_caller_counts[idx];
    }
    ReleaseSRWLockExclusive(&g_factory_stats_lock);
    return idx;
}

bool FindAllocationByEntity(uint64_t entity, AllocRecord& out);


extern "C" __attribute__((noinline)) void HookPlayerManagerUpdate(void* self) {
    const uint64_t caller_rva = ToRvaPtr(__builtin_return_address(0));
    const uint64_t n = ++g_pm_calls;
    const bool pre_log = n <= 3 || (n % kPmDetailEvery) == 0;
    if (pre_log) {
        SetStage(kStagePmEnter);
        Infof("pm.enter call=%llu self=0x%llx caller_rva=0x%llx",
              static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)),
              static_cast<unsigned long long>(caller_rva));
    }

    SetStage(kStagePmOriginal);
    g_pm_trampoline(self);
    SetStage(kStagePmAfterOriginal);
    X6PollAfterPM(n);

    if (g_observe_disabled.load(std::memory_order_relaxed) || !self) return;

    uint64_t store = 0;
    uint32_t token = 0;
    uint8_t active = 0;
    uint32_t mode = 0;
    const bool fields_ok = SafeReadPtr(reinterpret_cast<const uint8_t*>(self) + 0x2238, store) &&
                           SafeReadPtr(reinterpret_cast<const uint8_t*>(self) + 0x2240, token);
    SafeReadPtr(reinterpret_cast<const uint8_t*>(self) + 0x20, active);
    SafeReadPtr(reinterpret_cast<const uint8_t*>(self) + 0x14BC, mode);
    const bool changed = store != g_last_pm_store.load(std::memory_order_relaxed) ||
                         token != g_last_pm_token.load(std::memory_order_relaxed);
    const bool detail = fields_ok && (n <= 3 || changed || (n % kPmDetailEvery) == 0);

    if (detail) {
        uint64_t backtrace[48]{};
        char backtrace_text[2048]{};
        const int backtrace_count = CaptureBacktraceRvas(backtrace, 48);
        FormatBacktrace(backtrace, backtrace_count, backtrace_text, sizeof(backtrace_text));
        uint64_t entity = TryResolveEntity(store, token);
        void* behavior = nullptr;
        void* pl0000 = nullptr;
        if (entity && store && token) {
            using GetBehaviorFn = void* (*)(void*, int);
            using CastPlFn = void* (*)(void*);
            if (g_get_behavior_addr) {
                auto get_behavior = reinterpret_cast<GetBehaviorFn>(g_get_behavior_addr);
                behavior = get_behavior(reinterpret_cast<uint8_t*>(self) + 0x2238, 0);
            }
            if (behavior && g_cast_pl0000_addr) {
                auto cast_pl = reinterpret_cast<CastPlFn>(g_cast_pl0000_addr);
                pl0000 = cast_pl(behavior);
            }
        }
        uint64_t vtable = 0;
        bool vtable_ok = false;
        if (pl0000 && SafeReadPtr(pl0000, vtable)) {
            vtable_ok = vtable == g_module_base + kRvaPl0000WrapperVtable;
        }
        uint64_t entity_vtable = 0;
        uint64_t behavior_vtable = 0;
        if (entity) SafeRead(entity, entity_vtable);
        if (behavior) SafeReadPtr(behavior, behavior_vtable);
        const uint64_t vt_rva = vtable ? ToRva(vtable) : 0xFFFFFFFFFFFFFFFFull;
        g_last_pm_store.store(store, std::memory_order_relaxed);
        g_last_pm_token.store(token, std::memory_order_relaxed);
        g_last_pm_entity.store(entity, std::memory_order_relaxed);
        g_last_pm_behavior.store(reinterpret_cast<uint64_t>(behavior), std::memory_order_relaxed);
        g_last_pm_pl0000.store(reinterpret_cast<uint64_t>(pl0000), std::memory_order_relaxed);
        g_last_pm_vtable.store(vtable, std::memory_order_relaxed);
        g_last_pm_vtable_rva.store(vt_rva, std::memory_order_relaxed);
        g_last_pm_vtable_ok.store(vtable_ok ? 1 : 0, std::memory_order_relaxed);
        g_last_pm_mode.store(mode, std::memory_order_relaxed);
        g_last_pm_active.store(active, std::memory_order_relaxed);
        ++g_pm_logged;
        Infof("pm.state tid=%lu call=%llu caller_rva=0x%llx backtrace=%s active=%u mode=0x%x entity_id_store=0x%llx "
              "entity_id_token=0x%08x index=%u generation=%u entity=0x%llx entity_vtable_rva=0x%llx "
              "behavior=0x%llx behavior_vtable_rva=0x%llx "
              "pl0000=0x%llx vtable=0x%llx vtable_rva=0x%llx vtable_ok=%d changed=%d",
              static_cast<unsigned long>(GetCurrentThreadId()),
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(caller_rva),
              backtrace_text,
              static_cast<unsigned>(active), static_cast<unsigned>(mode),
              static_cast<unsigned long long>(store), token, token & 0xFFFFFFu, token >> 24,
              static_cast<unsigned long long>(entity),
              static_cast<unsigned long long>(entity_vtable ? ToRva(entity_vtable) : 0xFFFFFFFFFFFFFFFFull),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(behavior)),
              static_cast<unsigned long long>(behavior_vtable ? ToRva(behavior_vtable) : 0xFFFFFFFFFFFFFFFFull),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pl0000)),
              static_cast<unsigned long long>(vtable), static_cast<unsigned long long>(vt_rva),
              vtable_ok ? 1 : 0, changed ? 1 : 0);
        if (changed && entity) {
            AllocRecord hit{};
            const bool found = FindAllocationByEntity(entity, hit);
            Infof("pm.alloc_match call=%llu state_entity=0x%llx found=%d alloc_seq=%llu "
                  "alloc_caller_rva=0x%llx alloc_tid=%lu alloc_rcx=0x%llx alloc_rdx=0x%llx "
                  "alloc_r8=0x%llx alloc_r9=0x%llx alloc_vtable_ok=%u",
                  static_cast<unsigned long long>(n), static_cast<unsigned long long>(entity),
                  found ? 1 : 0, static_cast<unsigned long long>(hit.seq),
                  static_cast<unsigned long long>(hit.caller_rva),
                  static_cast<unsigned long>(hit.tid),
                  static_cast<unsigned long long>(hit.rcx),
                  static_cast<unsigned long long>(hit.rdx),
                  static_cast<unsigned long long>(hit.r8),
                  static_cast<unsigned long long>(hit.r9),
                  static_cast<unsigned>(hit.vtable_ok));
        }
        MaybeAttemptSpawnB1(self, entity, pl0000, vtable_ok, n);
    } else if (!fields_ok && n <= 3) {
        Warnf("pm.fields_unreadable call=%llu self=0x%llx", static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)));
    }
}

extern "C" __attribute__((noinline)) bool HookEntityRegister(void* store, void* entity, void* r8,
                                                              void* r9) {
    const uint64_t caller_rva = ToRvaPtr(__builtin_return_address(0));
    const uint64_t n = ++g_entity_calls;
    const bool pre_log = n <= kEntityFirstFull || (n % kEntityDetailEvery) == 0;
    if (pre_log) {
        SetStage(kStageEntityEnter);
        Infof("entity.enter call=%llu caller_rva=0x%llx store=0x%llx entity=0x%llx r8=0x%llx r9=0x%llx",
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(caller_rva),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(store)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(entity)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(r8)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(r9)));
    }

    SetStage(kStageEntityOriginal);
    const bool ok = g_entity_trampoline(store, entity, r8, r9);
    SetStage(kStageEntityAfterOriginal);

    if (g_observe_disabled.load(std::memory_order_relaxed)) return ok;

    bool is_new_caller = false;
    uint64_t caller_count = 0;
    const uint64_t stat_index = FindEntityCaller(caller_rva, is_new_caller, caller_count);

    uint64_t slot = 0;
    uint32_t token = 0;
    uint64_t entity_store = 0;
    uint64_t entity_vtable = 0;
    uint8_t active = 0;
    bool slot_entity_ok = false;
    if (ok && entity) {
        const uintptr_t entity_addr = reinterpret_cast<uintptr_t>(entity);
        SafeRead(entity_addr, entity_vtable);
        if (SafeRead(entity_addr + 0x260, token) && SafeRead(entity_addr + 0x258, entity_store)) {
            const uint32_t index = token & 0xFFFFFFu;
            const uint8_t generation = static_cast<uint8_t>(token >> 24);
            uint64_t begin = 0;
            uint64_t end = 0;
            if (store && SafeRead(reinterpret_cast<uintptr_t>(store) + 0x10, begin) &&
                SafeRead(reinterpret_cast<uintptr_t>(store) + 0x18, end) &&
                static_cast<uint64_t>(index) * 24 + 24 <= end - begin) {
                slot = begin + static_cast<uint64_t>(index) * 24;
                uint8_t a = 0;
                uint16_t sg = 0;
                uint64_t se = 0;
                if (SafeRead(slot + 0x12, a) && SafeRead(slot + 0x10, sg) && SafeRead(slot, se)) {
                    active = a;
                    slot_entity_ok = a != 0 && (sg & 0xff) == generation && se == entity_addr;
                }
            }
        }
    }
    UpdateEntityCaller(stat_index, reinterpret_cast<uint64_t>(entity), token, ok);
    g_last_entity_ptr.store(reinterpret_cast<uint64_t>(entity), std::memory_order_relaxed);
    g_last_entity_slot.store(slot, std::memory_order_relaxed);
    g_last_entity_token.store(token, std::memory_order_relaxed);
    g_last_entity_ok.store(ok ? 1 : 0, std::memory_order_relaxed);

    if (n <= kEntityFirstFull || (n % kEntityDetailEvery) == 0 || is_new_caller) {
        ++g_entity_logged;
        uint64_t backtrace[48]{};
        char backtrace_text[2048]{};
        const int backtrace_count = CaptureBacktraceRvas(backtrace, 48);
        FormatBacktrace(backtrace, backtrace_count, backtrace_text, sizeof(backtrace_text));
        Infof("entity.register tid=%lu call=%llu caller_rva=0x%llx backtrace=%s entity=0x%llx "
              "entity_vtable=0x%llx entity_vtable_rva=0x%llx store=0x%llx ok=%d "
              "slot=0x%llx token=0x%08x index=%u generation=%u active=%u slot_entity_ok=%d new_caller=%d",
              static_cast<unsigned long>(GetCurrentThreadId()),
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(caller_rva),
              backtrace_text,
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(entity)),
              static_cast<unsigned long long>(entity_vtable),
              static_cast<unsigned long long>(entity_vtable ? ToRva(entity_vtable) : 0xFFFFFFFFFFFFFFFFull),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(store)),
              ok ? 1 : 0, static_cast<unsigned long long>(slot), token, token & 0xFFFFFFu,
              token >> 24, static_cast<unsigned>(active), slot_entity_ok ? 1 : 0,
              is_new_caller ? 1 : 0);
    }
    return ok;
}

extern "C" __attribute__((noinline)) void* HookPl0000Factory(void* out, void* arg) {
    const uint64_t caller_rva = ToRvaPtr(__builtin_return_address(0));
    const uint64_t n = ++g_factory_calls;
    bool is_new_caller = false;
    uint64_t caller_count = 0;
    const uint64_t caller_index = FindFactoryCaller(caller_rva, is_new_caller, caller_count);
    const bool pre_log = n <= 16 || (n % kFactoryDetailEvery) == 0;
    if (pre_log) {
        SetStage(kStageFactoryEnter);
        Infof("factory.enter call=%llu caller_rva=0x%llx out=0x%llx arg=0x%llx",
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(caller_rva),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(out)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(arg)));
    }

    SetStage(kStageFactoryOriginal);
    void* ret_value = g_factory_trampoline(out, arg);
    SetStage(kStageFactoryAfterOriginal);
    if (g_observe_disabled.load(std::memory_order_relaxed)) return ret_value;

    uint64_t holder = 0;
    uint64_t pl0000 = 0;
    uint64_t vtable = 0;
    if (out) {
        SafeReadPtr(reinterpret_cast<uint8_t*>(out) + 0x30, holder);
        if (holder) SafeReadPtr(reinterpret_cast<uint8_t*>(holder) + 8, pl0000);
        if (pl0000) SafeReadPtr(reinterpret_cast<void*>(pl0000), vtable);
    }
    const bool vtable_ok = vtable != 0 && vtable == g_module_base + kRvaPl0000WrapperVtable;
    g_last_factory_pl0000.store(pl0000, std::memory_order_relaxed);
    g_last_factory_holder.store(holder, std::memory_order_relaxed);
    g_last_factory_out.store(reinterpret_cast<uint64_t>(out), std::memory_order_relaxed);
    g_last_factory_ret.store(reinterpret_cast<uint64_t>(ret_value), std::memory_order_relaxed);
    g_last_factory_vtable_ok.store(vtable_ok ? 1 : 0, std::memory_order_relaxed);

    if (n <= 16 || (n % kFactoryDetailEvery) == 0 || is_new_caller) {
        ++g_factory_logged;
        uint64_t backtrace[48]{};
        char backtrace_text[2048]{};
        const int backtrace_count = CaptureBacktraceRvas(backtrace, 48);
        FormatBacktrace(backtrace, backtrace_count, backtrace_text, sizeof(backtrace_text));
        Infof("pl0000.factory tid=%lu call=%llu caller_rva=0x%llx backtrace=%s out=0x%llx ret=0x%llx holder=0x%llx "
              "pl0000=0x%llx vtable=0x%llx vtable_ok=%d new_caller=%d",
              static_cast<unsigned long>(GetCurrentThreadId()),
              static_cast<unsigned long long>(n), static_cast<unsigned long long>(caller_rva),
              backtrace_text,
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(out)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ret_value)),
              static_cast<unsigned long long>(holder),
              static_cast<unsigned long long>(pl0000),
              static_cast<unsigned long long>(vtable), vtable_ok ? 1 : 0,
              is_new_caller ? 1 : 0);
    }
    (void)caller_index;
    return ret_value;
}

uint64_t FindAllocCaller(uint64_t caller_rva, bool& is_new, uint64_t& count_out) {
    is_new = false;
    count_out = 0;
    uint64_t idx = 0xFFFFFFFFFFFFFFFFull;
    AcquireSRWLockExclusive(&g_alloc_stats_lock);
    for (size_t i = 0; i < g_alloc_caller_count; ++i) {
        if (g_alloc_callers[i] == caller_rva) {
            idx = i;
            break;
        }
    }
    if (idx == 0xFFFFFFFFFFFFFFFFull) {
        if (g_alloc_caller_count < kMaxAllocCallers) {
            idx = g_alloc_caller_count++;
            g_alloc_callers[idx] = caller_rva;
            g_alloc_caller_counts[idx] = 0;
            is_new = true;
        } else {
            ++g_alloc_caller_overflow;
        }
    }
    if (idx != 0xFFFFFFFFFFFFFFFFull) {
        ++g_alloc_caller_counts[idx];
        count_out = g_alloc_caller_counts[idx];
    }
    ReleaseSRWLockExclusive(&g_alloc_stats_lock);
    return idx;
}

void RecordAllocation(uint64_t seq, uint64_t entity, uint64_t rcx, uint64_t rdx, uint64_t r8,
                      uint64_t r9, uint64_t vtable, bool vtable_ok, uint64_t caller_rva, DWORD tid) {
    if (!g_alloc_ring || !seq) return;
    AllocRecord rec{};
    rec.seq = seq;
    rec.entity = entity;
    rec.rcx = rcx;
    rec.rdx = rdx;
    rec.r8 = r8;
    rec.r9 = r9;
    rec.vtable = vtable;
    rec.caller_rva = static_cast<uint32_t>(caller_rva);
    rec.tid = static_cast<uint32_t>(tid);
    rec.vtable_ok = vtable_ok ? 1 : 0;
    AcquireSRWLockExclusive(&g_alloc_stats_lock);
    g_alloc_ring[(seq - 1) % kAllocRingSize] = rec;
    ReleaseSRWLockExclusive(&g_alloc_stats_lock);
}

bool FindAllocationByEntity(uint64_t entity, AllocRecord& out) {
    if (!g_alloc_ring || !entity) return false;
    bool found = false;
    AllocRecord best{};
    AcquireSRWLockShared(&g_alloc_stats_lock);
    for (size_t i = 0; i < kAllocRingSize; ++i) {
        const AllocRecord& rec = g_alloc_ring[i];
        if (rec.seq && rec.entity == entity && rec.seq > best.seq) {
            best = rec;
            found = true;
        }
    }
    ReleaseSRWLockShared(&g_alloc_stats_lock);
    if (found) out = best;
    return found;
}

// Hook the ordinary-Entity allocation/construction wrapper discovered from the
// real entity_vtable_rva=0x22e1e40.  It returns the new Entity pointer; log
// its caller, raw arguments and the vtable before letting the caller use it.
// This observer is read-only: it never changes the returned object.
extern "C" __attribute__((noinline)) void* HookEntityAllocator(void* a, void* b, void* c, void* d) {
    const uint64_t caller_rva = ToRvaPtr(__builtin_return_address(0));
    const uint64_t n = ++g_alloc_calls;
    bool is_new_caller = false;
    uint64_t caller_count = 0;
    FindAllocCaller(caller_rva, is_new_caller, caller_count);
    const bool detail = n <= kAllocFirstFull || (n % kAllocDetailEvery) == 0 || is_new_caller;
    if (detail) {
        SetStage(kStageAllocEnter);
        Infof("alloc.enter tid=%lu call=%llu caller_rva=0x%llx rcx=0x%llx rdx=0x%llx r8=0x%llx r9=0x%llx",
              static_cast<unsigned long>(GetCurrentThreadId()), static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(caller_rva),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(a)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(b)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(c)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(d)));
    }
    SetStage(kStageAllocOriginal);
    void* entity = g_alloc_trampoline(a, b, c, d);
    SetStage(kStageAllocAfterOriginal);
    if (g_observe_disabled.load(std::memory_order_relaxed)) return entity;

    uint64_t vtable = 0;
    if (entity) SafeReadPtr(entity, vtable);
    const bool vtable_ok = vtable != 0 && vtable == g_module_base + kRvaEntityVtable;
    const uint64_t entity_addr = reinterpret_cast<uint64_t>(entity);
    const DWORD tid = GetCurrentThreadId();
    g_last_alloc_entity.store(entity_addr, std::memory_order_relaxed);
    g_last_alloc_vtable.store(vtable, std::memory_order_relaxed);
    g_last_alloc_vtable_ok.store(vtable_ok ? 1 : 0, std::memory_order_relaxed);
    RecordAllocation(n, entity_addr, reinterpret_cast<uint64_t>(a), reinterpret_cast<uint64_t>(b),
                     reinterpret_cast<uint64_t>(c), reinterpret_cast<uint64_t>(d), vtable,
                     vtable_ok, caller_rva, tid);
    if (detail) {
        ++g_alloc_logged;
        uint64_t backtrace[48]{};
        char backtrace_text[2048]{};
        const int backtrace_count = CaptureBacktraceRvas(backtrace, 48);
        FormatBacktrace(backtrace, backtrace_count, backtrace_text, sizeof(backtrace_text));
        Infof("entity.alloc tid=%lu call=%llu caller_rva=0x%llx backtrace=%s "
              "rcx=0x%llx rdx=0x%llx r8=0x%llx r9=0x%llx entity=0x%llx "
              "vtable=0x%llx vtable_rva=0x%llx vtable_ok=%d new_caller=%d caller_count=%llu",
              static_cast<unsigned long>(tid), static_cast<unsigned long long>(n),
              static_cast<unsigned long long>(caller_rva), backtrace_text,
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(a)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(b)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(c)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(d)),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(entity)),
              static_cast<unsigned long long>(vtable),
              static_cast<unsigned long long>(vtable ? ToRva(vtable) : 0xFFFFFFFFFFFFFFFFull),
              vtable_ok ? 1 : 0, is_new_caller ? 1 : 0,
              static_cast<unsigned long long>(caller_count));
    }
    return entity;
}

void LogPeriodicSummary(bool force) {
    const uint64_t pc = g_pm_calls.load(std::memory_order_relaxed);
    const uint64_t ec = g_entity_calls.load(std::memory_order_relaxed);
    const uint64_t fc = g_factory_calls.load(std::memory_order_relaxed);
    const uint64_t ac = g_alloc_calls.load(std::memory_order_relaxed);
    if (!force && pc + ec + fc + ac == g_last_summary_calls) return;
    g_last_summary_calls = pc + ec + fc + ac;
    Infof("diag.summary pm_calls=%llu pm_logged=%llu pm_pl0000=0x%llx pm_vtable_ok=%llu "
          "pm_mode=0x%llx entity_calls=%llu entity_logged=%llu entity_last=0x%llx "
          "entity_last_token=0x%08x entity_last_ok=%u factory_calls=%llu factory_logged=%llu "
          "factory_last_pl0000=0x%llx factory_last_vtable_ok=%llu alloc_calls=%llu "
          "alloc_logged=%llu alloc_last=0x%llx alloc_vtable_ok=%llu",
          static_cast<unsigned long long>(pc),
          static_cast<unsigned long long>(g_pm_logged.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_pm_pl0000.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_pm_vtable_ok.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_pm_mode.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(ec),
          static_cast<unsigned long long>(g_entity_logged.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_entity_ptr.load(std::memory_order_relaxed)),
          g_last_entity_token.load(std::memory_order_relaxed),
          g_last_entity_ok.load(std::memory_order_relaxed),
          static_cast<unsigned long long>(fc),
          static_cast<unsigned long long>(g_factory_logged.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_factory_pl0000.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_factory_vtable_ok.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(ac),
          static_cast<unsigned long long>(g_alloc_logged.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_alloc_entity.load(std::memory_order_relaxed)),
          static_cast<unsigned long long>(g_last_alloc_vtable_ok.load(std::memory_order_relaxed)));

    CallerStat local[kMaxEntityCallers];
    size_t local_count = 0;
    uint64_t overflow = 0;
    if (ec) {
        AcquireSRWLockExclusive(&g_entity_stats_lock);
        local_count = g_entity_caller_count;
        std::memcpy(local, g_entity_callers, local_count * sizeof(CallerStat));
        overflow = g_entity_caller_overflow;
        ReleaseSRWLockExclusive(&g_entity_stats_lock);
        char buf[3072];
        int used = std::snprintf(buf, sizeof(buf), "entity.callers distinct=%zu overflow=%llu list=",
                                 local_count, static_cast<unsigned long long>(overflow));
        for (size_t i = 0; i < local_count && used > 0 && static_cast<size_t>(used) + 80 < sizeof(buf); ++i) {
            used += std::snprintf(buf + used, sizeof(buf) - static_cast<size_t>(used),
                                  "%s0x%llx:%llu", i ? "," : "",
                                  static_cast<unsigned long long>(local[i].rva),
                                  static_cast<unsigned long long>(local[i].count));
        }
        ng4coop::LogInfo(buf);
    }
    if (fc) {
        uint64_t factory_callers[kMaxFactoryCallers]{};
        uint64_t factory_counts[kMaxFactoryCallers]{};
        size_t factory_count = 0;
        uint64_t factory_overflow = 0;
        AcquireSRWLockExclusive(&g_factory_stats_lock);
        factory_count = g_factory_caller_count;
        std::memcpy(factory_callers, g_factory_callers, factory_count * sizeof(uint64_t));
        std::memcpy(factory_counts, g_factory_caller_counts, factory_count * sizeof(uint64_t));
        factory_overflow = g_factory_caller_overflow;
        ReleaseSRWLockExclusive(&g_factory_stats_lock);
        char buf[1024];
        int used = std::snprintf(buf, sizeof(buf), "factory.callers distinct=%zu overflow=%llu list=",
                                 factory_count, static_cast<unsigned long long>(factory_overflow));
        for (size_t i = 0; i < factory_count && used > 0 && static_cast<size_t>(used) + 64 < sizeof(buf); ++i) {
            used += std::snprintf(buf + used, sizeof(buf) - static_cast<size_t>(used),
                                  "%s0x%llx:%llu", i ? "," : "",
                                  static_cast<unsigned long long>(factory_callers[i]),
                                  static_cast<unsigned long long>(factory_counts[i]));
        }
        ng4coop::LogInfo(buf);
    }
    if (ac) {
        uint64_t alloc_callers[kMaxAllocCallers]{};
        uint64_t alloc_counts[kMaxAllocCallers]{};
        size_t alloc_count = 0;
        uint64_t alloc_overflow = 0;
        AcquireSRWLockExclusive(&g_alloc_stats_lock);
        alloc_count = g_alloc_caller_count;
        std::memcpy(alloc_callers, g_alloc_callers, alloc_count * sizeof(uint64_t));
        std::memcpy(alloc_counts, g_alloc_caller_counts, alloc_count * sizeof(uint64_t));
        alloc_overflow = g_alloc_caller_overflow;
        ReleaseSRWLockExclusive(&g_alloc_stats_lock);
        char buf[1024];
        int used = std::snprintf(buf, sizeof(buf), "alloc.callers distinct=%zu overflow=%llu list=",
                                 alloc_count, static_cast<unsigned long long>(alloc_overflow));
        for (size_t i = 0; i < alloc_count && used > 0 && static_cast<size_t>(used) + 64 < sizeof(buf); ++i) {
            used += std::snprintf(buf + used, sizeof(buf) - static_cast<size_t>(used),
                                  "%s0x%llx:%llu", i ? "," : "",
                                  static_cast<unsigned long long>(alloc_callers[i]),
                                  static_cast<unsigned long long>(alloc_counts[i]));
        }
        ng4coop::LogInfo(buf);
    }
}

LONG CALLBACK DiagUnhandledFilter(PEXCEPTION_POINTERS info) {
    g_observe_disabled.store(true, std::memory_order_relaxed);
    if (info && info->ExceptionRecord && info->ContextRecord) {
        const auto* er = info->ExceptionRecord;
        const auto* ctx = info->ContextRecord;
        const LONG stage = g_last_stage.load(std::memory_order_relaxed);
        Infof("exception.unhandled code=0x%08lx address=0x%llx rip=0x%llx rip_rva=0x%llx "
              "last_stage=%ld(%s) hooks_disabled=1",
              static_cast<unsigned long>(er->ExceptionCode),
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(er->ExceptionAddress)),
              static_cast<unsigned long long>(ctx->Rip), static_cast<unsigned long long>(ToRva(ctx->Rip)),
              static_cast<long>(stage), StageName(stage));
    } else {
        ng4coop::LogError("exception.unhandled info_missing hooks_disabled=1");
    }
    if (g_prev_unhandled && g_prev_unhandled != DiagUnhandledFilter) return g_prev_unhandled(info);
    return EXCEPTION_CONTINUE_SEARCH;
}

void RestorePreviousUnhandledFilter() {
    if (g_prev_unhandled && g_prev_unhandled != DiagUnhandledFilter) {
        SetUnhandledExceptionFilter(g_prev_unhandled);
    }
    g_prev_unhandled = nullptr;
}

bool LocateMainText(HMODULE module) {
    if (!module) return false;
    g_module_base = reinterpret_cast<uintptr_t>(module);
    const auto* base = reinterpret_cast<const uint8_t*>(module);
    if (!ReadableRange(g_module_base, 64)) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x10000) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    g_module_size = nt->OptionalHeader.SizeOfImage;
    const uint16_t count = nt->FileHeader.NumberOfSections;
    if (count == 0 || count > 128) return false;
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    for (uint16_t i = 0; i < count; ++i) {
        char name[9]{};
        std::memcpy(name, sections[i].Name, 8);
        if (std::strcmp(name, ".text") == 0) {
            g_text_rva = sections[i].VirtualAddress;
            g_text_size = sections[i].Misc.VirtualSize ? sections[i].Misc.VirtualSize : sections[i].SizeOfRawData;
            g_text_ptr = const_cast<uint8_t*>(base + g_text_rva);
            if (!ReadableRange(reinterpret_cast<uintptr_t>(g_text_ptr), g_text_size)) return false;
            return true;
        }
    }
    return false;
}

ScanEval EvaluateOne(const DiagAobRule& rule) {
    ScanEval out;
    const AobScanResult r = ScanAobPattern(g_text_ptr, g_text_size, g_module_base + g_text_rva, rule.pattern);
    out.hit_count = r.hit_count;
    out.first_address = r.first_address;
    out.ok = r.pattern_valid && r.hit_count == 1 && (r.first_address - g_module_base) == rule.expected_rva;
    return out;
}

bool IsRequiredMainRule(const char* id) {
    // These are the only main rules whose bytes are actually executed through
    // this diagnostic: PlayerManager::update, the entity-registration core,
    // and the optional-but-installed Pl0000 factory.  All other main rules are
    // reported and probed, but a miss is advisory for this observation run.
    return std::strcmp(id, "player_manager_update") == 0 ||
           std::strcmp(id, "entity_slot_register") == 0 ||
           std::strcmp(id, "pl0000_factory") == 0;
}

void LogMissingProbe(size_t index, const DiagAobRule& rule, const ScanEval& r) {
    if (r.ok) return;
    const uint64_t expected = g_module_base + rule.expected_rva;
    uint8_t bytes[64]{};
    if (!SafeRead(expected, bytes)) {
        Warnf("aob.probe idx=%02zu id=%s expected_rva=0x%llx readable=0", index, rule.id,
              static_cast<unsigned long long>(rule.expected_rva));
        return;
    }
    char hex[64 * 3 + 1]{};
    size_t pos = 0;
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        pos += static_cast<size_t>(std::snprintf(hex + pos, sizeof(hex) - pos, "%s%02x", i ? " " : "", bytes[i]));
    }
    Infof("aob.probe idx=%02zu id=%s expected_rva=0x%llx addr=0x%llx first_bytes=%s", index, rule.id,
          static_cast<unsigned long long>(rule.expected_rva), static_cast<unsigned long long>(expected), hex);

    uint64_t target = 0;
    if (bytes[0] == 0xE9) {
        int32_t relative = 0;
        std::memcpy(&relative, bytes + 1, sizeof(relative));
        target = expected + 5 + static_cast<int64_t>(relative);
        Infof("aob.probe idx=%02zu patched=1 opcode=E9 rel32=0x%x target=0x%llx target_rva=0x%llx", index,
              static_cast<unsigned>(relative), static_cast<unsigned long long>(target),
              static_cast<unsigned long long>(ToRva(target)));
    } else if (bytes[0] == 0xFF && bytes[1] == 0x25) {
        std::memcpy(&target, bytes + 6, sizeof(target));
        Infof("aob.probe idx=%02zu patched=1 opcode=FF25 target=0x%llx target_rva=0x%llx", index,
              static_cast<unsigned long long>(target), static_cast<unsigned long long>(ToRva(target)));
    }
    if (target) {
        HMODULE owner = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                  GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(target)), &owner) &&
            owner) {
            wchar_t path[1024]{};
            GetModuleFileNameW(owner, path, 1023);
            Infof("aob.probe idx=%02zu target_module_base=0x%llx target_module_rva=0x%llx target_module=%s",
                  index, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(owner)),
                  static_cast<unsigned long long>(target - reinterpret_cast<uintptr_t>(owner)),
                  ng4coop::WideToUtf8(path).c_str());
        }
    }
}

void LogRule(const char* kind, size_t index, const DiagAobRule& rule, const ScanEval& r, bool required) {
    const char* status = !r.ok ? (r.hit_count == 0 ? "MISS" : "MULTI_OR_SHIFTED") : "OK";
    char match[32]{};
    if (r.first_address) {
        std::snprintf(match, sizeof(match), "0x%llx", static_cast<unsigned long long>(r.first_address - g_module_base));
    } else {
        std::snprintf(match, sizeof(match), "none");
    }
    Infof("aob.rule kind=%s idx=%02zu id=%s expected_rva=0x%llx hits=%llu first_rva=%s required=%d status=%s",
          kind, index, rule.id, static_cast<unsigned long long>(rule.expected_rva),
          static_cast<unsigned long long>(r.hit_count), match, required ? 1 : 0, status);
}

}  // namespace

void RunDiagnostic(HMODULE self, std::atomic<bool>* stop) {
    g_self_module = self;
    SetStage(kStageStart);
    const HMODULE main_module = GetModuleHandleW(nullptr);
    wchar_t module_path[1024]{};
    GetModuleFileNameW(main_module, module_path, 1023);
    const std::string module_utf8 = ng4coop::WideToUtf8(module_path);

    Infof("diag.session.start build=N1d spawn_probe_version=0.11.3 pid=%lu main_module=0x%llx path=%s",
          static_cast<unsigned long>(GetCurrentProcessId()),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(main_module)), module_utf8.c_str());

    if (!LocateMainText(main_module)) {
        Warnf("main_module.invalid text_or_pe_missing main=0x%llx hooks_installed=0",
              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(main_module)));
        return;
    }
    Infof("main_module.info base=0x%llx size=0x%llx text_rva=0x%llx text_size=0x%llx",
          static_cast<unsigned long long>(g_module_base), static_cast<unsigned long long>(g_module_size),
          static_cast<unsigned long long>(g_text_rva), static_cast<unsigned long long>(g_text_size));
    Infof("modules.info main=0x%llx dinput8=0x%llx winmm_self=0x%llx",
          static_cast<unsigned long long>(g_module_base),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(GetModuleHandleW(L"DINPUT8.dll"))),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(self)));
    if (!g_alloc_ring) {
        g_alloc_ring = reinterpret_cast<AllocRecord*>(
            VirtualAlloc(nullptr, sizeof(AllocRecord) * kAllocRingSize, MEM_COMMIT | MEM_RESERVE,
                         PAGE_READWRITE));
        if (g_alloc_ring) {
            Infof("alloc.history enabled=1 capacity=%zu record_bytes=%zu", kAllocRingSize,
                  sizeof(AllocRecord));
        } else {
            Warnf("alloc.history enabled=0 reason=VirtualAlloc_failed error=%lu", GetLastError());
        }
    }

    g_prev_unhandled = SetUnhandledExceptionFilter(&DiagUnhandledFilter);
    SetStage(kStageScan);

    ScanEval main_eval[kDiagAobRuleCount]{};
    ScanEval aux_eval[kDiagAuxRuleCount]{};
    bool main_all = false;
    bool aux_all = false;
    bool required_all = false;
    const ULONGLONG scan_start = GetTickCount64();
    bool logged_probe = false;
    for (;;) {
        main_all = true;
        aux_all = true;
        required_all = true;
        for (size_t i = 0; i < kDiagAobRuleCount; ++i) {
            main_eval[i] = EvaluateOne(kDiagAobRules[i]);
            main_all = main_all && main_eval[i].ok;
            if (IsRequiredMainRule(kDiagAobRules[i].id)) required_all = required_all && main_eval[i].ok;
        }
        for (size_t i = 0; i < kDiagAuxRuleCount; ++i) {
            aux_eval[i] = EvaluateOne(kDiagAuxRules[i]);
            aux_all = aux_all && aux_eval[i].ok;
        }
        required_all = required_all && aux_all;
        if (required_all) break;
        if (!logged_probe) {
            size_t main_ok = 0, aux_ok = 0, required_ok = 0, required_total = kDiagAuxRuleCount;
            for (size_t i = 0; i < kDiagAobRuleCount; ++i) {
                main_ok += main_eval[i].ok ? 1 : 0;
                if (IsRequiredMainRule(kDiagAobRules[i].id)) {
                    ++required_total;
                    required_ok += main_eval[i].ok ? 1 : 0;
                }
            }
            for (size_t i = 0; i < kDiagAuxRuleCount; ++i) aux_ok += aux_eval[i].ok ? 1 : 0;
            required_ok += aux_ok;
            Infof("aob.scan_wait main_unique=%zu/%zu aux_unique=%zu/%zu required_unique=%zu/%zu status=WAIT",
                  main_ok, kDiagAobRuleCount, aux_ok, kDiagAuxRuleCount, required_ok, required_total);
            logged_probe = true;
        }
        if (stop && stop->load(std::memory_order_relaxed)) {
            Infof("diag.session.stop reason=stop_requested_during_scan");
            RestorePreviousUnhandledFilter();
            return;
        }
        if (GetTickCount64() - scan_start >= kAobScanTimeoutMs) break;
        Sleep(250);
    }

    for (size_t i = 0; i < kDiagAobRuleCount; ++i) {
        LogRule("main", i, kDiagAobRules[i], main_eval[i], IsRequiredMainRule(kDiagAobRules[i].id));
    }
    for (size_t i = 0; i < kDiagAuxRuleCount; ++i) LogRule("aux", i, kDiagAuxRules[i], aux_eval[i], true);
    size_t main_ok = 0, aux_ok = 0, required_ok = 0, required_total = kDiagAuxRuleCount;
    for (size_t i = 0; i < kDiagAobRuleCount; ++i) {
        main_ok += main_eval[i].ok ? 1 : 0;
        if (IsRequiredMainRule(kDiagAobRules[i].id)) {
            ++required_total;
            required_ok += main_eval[i].ok ? 1 : 0;
        }
    }
    for (size_t i = 0; i < kDiagAuxRuleCount; ++i) aux_ok += aux_eval[i].ok ? 1 : 0;
    required_ok += aux_ok;
    required_all = required_ok == required_total;
    for (size_t i = 0; i < kDiagAobRuleCount; ++i) LogMissingProbe(i, kDiagAobRules[i], main_eval[i]);
    const char* gate = (main_all && aux_all) ? "PASS" : (required_all ? "PASS_WITH_ADVISORY" : "FAIL");
    Infof("aob.summary main_unique=%zu/%zu aux_unique=%zu/%zu required_unique=%zu/%zu all_unique=%d gate=%s",
          main_ok, kDiagAobRuleCount, aux_ok, kDiagAuxRuleCount, required_ok, required_total,
          (main_all && aux_all) ? 1 : 0, gate);

    ScanEval spawn_eval[kSpawnRuleCount]{};
    bool spawn_all = true;
    for (size_t i = 0; i < kSpawnRuleCount; ++i) {
        spawn_eval[i] = EvaluateOne(kSpawnRules[i]);
        LogRule("spawn", i, kSpawnRules[i], spawn_eval[i], true);
        spawn_all = spawn_all && spawn_eval[i].ok;
    }
    Infof("spawn.aob.ready rules=%zu all_unique=%d builder_rva=0x%x context_rva=0x%x template_rva=0x%x",
          kSpawnRuleCount, spawn_all ? 1 : 0, kRvaB1Builder, kRvaB1Context, kRvaB1Template);

    if (!required_all) {
        Warnf("hook.abort reason=required_aob_not_unique hooks_installed=0 ready=0");
        RestorePreviousUnhandledFilter();
        return;
    }
    if (!spawn_all) {
        Warnf("spawn.abort reason=route_aob_not_unique hooks_installed=0 attempted=0");
        RestorePreviousUnhandledFilter();
        return;
    }

    SetStage(kStageInstall);
    // Resolve hook targets from the scanned bytes, never as absolute literals.
    uint64_t pm_target = 0;
    uint64_t entity_target = 0;
    uint64_t factory_target = 0;
    uint64_t get_behavior_target = 0;
    uint64_t cast_pl_target = 0;
    uint64_t alloc_target = 0;
    for (size_t i = 0; i < kDiagAobRuleCount; ++i) {
        if (std::strcmp(kDiagAobRules[i].id, "player_manager_update") == 0) pm_target = main_eval[i].first_address;
        if (std::strcmp(kDiagAobRules[i].id, "entity_slot_register") == 0) entity_target = main_eval[i].first_address;
        if (std::strcmp(kDiagAobRules[i].id, "pl0000_factory") == 0) factory_target = main_eval[i].first_address;
    }
    for (size_t i = 0; i < kDiagAuxRuleCount; ++i) {
        if (std::strcmp(kDiagAuxRules[i].id, "resolve_get_behavior") == 0) get_behavior_target = aux_eval[i].first_address;
        if (std::strcmp(kDiagAuxRules[i].id, "resolve_cast_pl0000") == 0) cast_pl_target = aux_eval[i].first_address;
        if (std::strcmp(kDiagAuxRules[i].id, "entity_allocator") == 0) alloc_target = aux_eval[i].first_address;
    }
    if (!pm_target || !entity_target || !factory_target || !get_behavior_target || !cast_pl_target ||
        !alloc_target) {
        Warnf("hook.abort reason=resolved_target_missing hooks_installed=0 ready=0");
        RestorePreviousUnhandledFilter();
        return;
    }
    g_get_behavior_addr = reinterpret_cast<void*>(get_behavior_target);
    g_cast_pl0000_addr = reinterpret_cast<void*>(cast_pl_target);
    g_b1_builder_addr = reinterpret_cast<void*>(spawn_eval[0].first_address);
    g_b1_context_addr = reinterpret_cast<void*>(spawn_eval[1].first_address);
    g_b1_template_addr = reinterpret_cast<void*>(spawn_eval[2].first_address);
    g_b3_set_position_addr = reinterpret_cast<void*>(spawn_eval[3].first_address);
    g_b3_set_rotation_addr = reinterpret_cast<void*>(spawn_eval[4].first_address);
    if (!g_b1_builder_addr || !g_b1_context_addr || !g_b1_template_addr ||
        !g_b3_set_position_addr || !g_b3_set_rotation_addr) {
        Warnf("spawn.abort reason=route_target_missing hooks_installed=0 attempted=0");
        RestorePreviousUnhandledFilter();
        return;
    }
    Infof("spawn.config enabled=1 trigger=pm.update_after_original delay_calls=%llu "
          "builder=0x%llx context=0x%llx template=0x%llx pm_write=0 transform_copy=1",
          static_cast<unsigned long long>(kB1SpawnDelayCalls),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_b1_builder_addr)),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_b1_context_addr)),
          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_b1_template_addr)));
    Infof("spawn.transform.config set_position_rva=0x%x set_rotation_rva=0x%x "
          "state_read=manual_ptr_chain expected_old_state_rva=0x%x",
          kRvaB3SetPosition, kRvaB3SetRotation, kRvaB3TransformState);

    g_pm_trampoline = nullptr;
    g_entity_trampoline = nullptr;
    g_factory_trampoline = nullptr;
    g_alloc_trampoline = nullptr;
    bool installed = true;
    if (installed) {
        installed = InstallHook(g_pm_hook, pm_target, reinterpret_cast<void*>(&HookPlayerManagerUpdate),
                                kStealPm, "player_manager_update", kRvaPmUpdate,
                                reinterpret_cast<void**>(&g_pm_trampoline));
    }
    if (installed) {
        installed = InstallHook(g_entity_hook, entity_target, reinterpret_cast<void*>(&HookEntityRegister),
                                kStealEntity, "entity_slot_register", kRvaEntityRegister,
                                reinterpret_cast<void**>(&g_entity_trampoline));
    }
    if (installed) {
        installed = InstallHook(g_factory_hook, factory_target, reinterpret_cast<void*>(&HookPl0000Factory),
                                kStealFactory, "pl0000_factory", kRvaPl0000Factory,
                                reinterpret_cast<void**>(&g_factory_trampoline));
    }
    if (installed) {
        installed = InstallHook(g_alloc_hook, alloc_target, reinterpret_cast<void*>(&HookEntityAllocator),
                                kStealAlloc, "entity_allocator", kRvaEntityAllocator,
                                reinterpret_cast<void**>(&g_alloc_trampoline));
    }
    if (installed) {
        installed = InstallHook(g_x10_afd70_hook, g_module_base + 0x6AFD70,
                                reinterpret_cast<void*>(&HookInputFlags), 22,
                                "x10_action_flags", 0x6AFD70u,
                                reinterpret_cast<void**>(&g_x10_afd70_tramp));
    }
    if (!installed) {
        Warnf("hook.rollback reason=partial_install_failed");
        RestoreAllHooks();
        Warnf("hook.abort reason=install_failed hooks_installed=0 ready=0");
        RestorePreviousUnhandledFilter();
        return;
    }
    Infof("hook.ready count=5 read_hooks=1 spawn_n1d_enabled=1 object_writes=npc_manager_spawner_state_trigger x10_action_flags_override=1");
    SetStage(kStageRunning);

    ULONGLONG last_summary = GetTickCount64();
    bool prev_f8_down = false;
    while (!stop || !stop->load(std::memory_order_relaxed)) {
        Sleep(250);
        const bool f8_down = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (f8_down && !prev_f8_down) {
            g_b2_manual.store(true, std::memory_order_release);
            Infof("spawn.hotkey key=F8 pressed=1 attempted=%d",
                  g_b1_attempted.load(std::memory_order_relaxed) ? 1 : 0);
        }
        prev_f8_down = f8_down;
        const ULONGLONG now = GetTickCount64();
        if (now - last_summary >= 10000) {
            last_summary = now;
            LogPeriodicSummary(false);
        }
    }
    LogPeriodicSummary(true);
    Infof("diag.session.stop observers_disabled=%d", g_observe_disabled.load() ? 1 : 0);
    RestoreAllHooks();
    RestorePreviousUnhandledFilter();
}

}  // namespace ng4diag
