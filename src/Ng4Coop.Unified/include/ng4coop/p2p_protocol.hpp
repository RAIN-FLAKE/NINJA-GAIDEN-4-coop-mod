#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace ng4coop {

constexpr std::uint32_t kP2PMagic = 0x5034474E; // "NG4P" little-endian
constexpr std::uint16_t kP2PProtocolVersion = 7;

constexpr std::uint32_t kPlayerFlagHasWkm = 0x80000000u;
constexpr std::uint32_t kPlayerFlagInLevel = 0x40000000u;
constexpr std::uint32_t kPlayerFlagHasMoveBlock = 0x20000000u;
constexpr std::uint32_t kPlayerFlagDowned = 0x10000000u;
constexpr std::uint32_t kPlayerFlagHasVelocity = 0x08000000u;
constexpr std::uint32_t kPlayerFlagGrounded = 0x04000000u;

enum class P2PPacketKind : std::uint16_t {
    PlayerState = 1,
    Control = 2,
    EnemyBatch = 3,
    EnemyDamage = 4,
    StageSync = 5,
    WorldSignal = 6,
};

constexpr std::uint32_t kStageFlagHostInLevel = 0x00000001u;
constexpr std::uint32_t kStageFlagWorldGatePaused = 0x00000002u;
constexpr std::uint32_t kStageFlagCutsceneSync = 0x00000004u;
constexpr std::uint32_t kStageFlagHostLaunching = 0x00000008u;
constexpr std::uint32_t kStageFlagHostInCutscene = 0x00000010u;
constexpr std::uint32_t kStageFlagHostInBattle = 0x00000020u;
constexpr std::uint32_t kStageFlagBattleCleared = 0x00000040u;
constexpr std::uint32_t kStageFlagHostHasPos = 0x00000080u;
constexpr std::uint32_t kStageFlagCutsceneHold = 0x00000100u;
constexpr std::uint32_t kStageFlagHostChapterEnded = 0x00000200u;
constexpr std::uint32_t kStageFlagForceRally = 0x00000400u;
constexpr std::uint32_t kStageFlagHasProgress = 0x00000800u;

constexpr std::size_t kMaxWorldSignalNameLen = 56;
constexpr std::uint32_t kWorldSigFlagFromHost = 0x00000001u;
constexpr std::uint32_t kWorldSigFlagFromGuest = 0x00000002u;

constexpr std::uint32_t kProtoFlagOutfitValid = 0x80000000u;
constexpr std::uint32_t kProtoFlagWorldGatePaused = 0x00010000u;
constexpr std::uint32_t kProtoFlagHasWeaponSkins = 0x00800000u;

struct PlayerOutfitPayload {
    std::uint32_t characterId = 0;    // 0=Yakumo, 1=Ryu, 2=Ayane, 3=Seori
    std::uint8_t costumeId = 0;       // pm + 0x380
    std::uint8_t weaponSkinMask = 0;  // 6 bits: pm + 0x589 + slot (0,1,2,3,5)
    bool hasWeaponSkins = false;
    bool isSeori = false;
    bool worldGatePaused = false;
    std::uint8_t weaponSlot = 0xDu;
    std::uint8_t weaponPage = 0u;
    std::uint8_t outfitRevision = 0u;
    std::uint32_t equippedWeaponId = 0u;
};

inline void PackPlayerOutfit(const PlayerOutfitPayload& in, std::uint32_t& protoFlags, std::uint64_t& reserved) {
    protoFlags = kProtoFlagOutfitValid |
                 (in.characterId & 0xFFu) |
                 ((static_cast<std::uint32_t>(in.costumeId) & 0xFFu) << 8) |
                 (in.worldGatePaused ? kProtoFlagWorldGatePaused : 0u) |
                 ((static_cast<std::uint32_t>(in.weaponSkinMask) & 0x3Fu) << 17) |
                 (in.hasWeaponSkins ? kProtoFlagHasWeaponSkins : 0u);
    reserved = (static_cast<std::uint64_t>(in.isSeori ? 1u : 0u)) |
               (static_cast<std::uint64_t>(in.weaponSlot) << 8) |
               (static_cast<std::uint64_t>(in.weaponPage) << 16) |
               (static_cast<std::uint64_t>(in.outfitRevision) << 24) |
               (static_cast<std::uint64_t>(in.equippedWeaponId) << 32);
}

inline bool UnpackPlayerOutfit(std::uint32_t protoFlags, std::uint64_t reserved, PlayerOutfitPayload& out) {
    if ((protoFlags & kProtoFlagOutfitValid) == 0u) return false;
    out.characterId = protoFlags & 0xFFu;
    out.costumeId = static_cast<std::uint8_t>((protoFlags >> 8) & 0xFFu);
    out.worldGatePaused = (protoFlags & kProtoFlagWorldGatePaused) != 0u;
    out.weaponSkinMask = static_cast<std::uint8_t>((protoFlags >> 17) & 0x3Fu);
    out.hasWeaponSkins = (protoFlags & kProtoFlagHasWeaponSkins) != 0u;
    out.isSeori = (reserved & 0xFFu) != 0u;
    out.weaponSlot = static_cast<std::uint8_t>((reserved >> 8) & 0xFFu);
    out.weaponPage = static_cast<std::uint8_t>((reserved >> 16) & 0xFFu);
    out.outfitRevision = static_cast<std::uint8_t>((reserved >> 24) & 0xFFu);
    out.equippedWeaponId = static_cast<std::uint32_t>((reserved >> 32) & 0xFFFFFFFFu);
    return true;
}

constexpr std::size_t kMaxSyncedEnemies = 20;

// EnemyNetEntry::flags layout: bit0=hasPos, bit1=alive, bit2=hasVel, bits3..7=delimbMask(5-bit)
constexpr std::uint8_t kEnemyFlagHasPos = 0x01u;
constexpr std::uint8_t kEnemyFlagAlive = 0x02u;
constexpr std::uint8_t kEnemyFlagHasVel = 0x04u;
constexpr std::uint8_t kEnemyDelimbShift = 3u;

// EnemyDamagePacket::flags layout: bit0=hasPos, bit1=lethal, bit2=hasHostKey, bits8..12=delimbMask(5-bit)
constexpr std::uint32_t kEnemyDmgFlagHasPos = 0x01u;
constexpr std::uint32_t kEnemyDmgFlagLethal = 0x02u;
constexpr std::uint32_t kEnemyDmgFlagHasHostKey = 0x04u;
constexpr std::uint32_t kEnemyDmgDelimbShift = 8u;

enum class ControlSubKind : std::uint16_t {
    Hello = 1,
    Ping = 2,
    Pong = 3,
};

struct InputHistoryFrame {
    std::uint32_t inputSeq = 0;
    std::uint32_t pad = 0;
    std::uint64_t pressedMask = 0;
};
static_assert(sizeof(InputHistoryFrame) == 16, "InputHistoryFrame must stay fixed width");

// Fixed-width 256-byte gameplay + world-space movement + velocity + redundant input snapshot:
// carries Transform + HP/Weapon + all 63x4 action flag bits + analog move stick +
// the 52-byte camera-independent world-space movement block from [inputComp+0x00..0x34] +
// 3D velocity + actionSubState + 3-frame redundant pressedMask history ring.
struct PlayerStatePacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::PlayerState);
    std::uint32_t seq = 0;
    std::uint32_t flags = 0;
    std::uint64_t senderSteamId = 0;
    float pos[4]{0.0f, 0.0f, 0.0f, 1.0f}; // engine Transform state+0x80 (16B)
    float rot[4]{0.0f, 0.0f, 0.0f, 1.0f}; // engine Transform state+0x90 (16B)
    std::int32_t hp = 0;
    std::int32_t maxHp = 0;
    std::uint32_t weaponId = 0;           // impl+0x8054
    std::uint32_t actionState = 0;        // impl+0x140
    std::uint64_t timestampMs = 0;
    // Virtual gamepad payload captured from [inputComp+0x4F8]:
    // bit i of actionMasks[k] == (entry[i].byte[0x14 + k] != 0) for i in 0..62.
    std::uint64_t actionMasks[4]{0, 0, 0, 0};
    float moveStick[3]{0.0f, 0.0f, 0.0f}; // [0]=+0x78 mag, [1]=+0x80 dirX, [2]=+0x84 dirY
    std::uint32_t inputSeq = 0;
    // World-space computed movement vector/angle/dodge/cameraYaw block [inputComp+0x00..0x34]
    // captured AFTER 0x613B80 finishes so remote animation matches world velocity 1:1!
    std::uint8_t moveBlock[52]{};
    std::uint32_t protoFlags = 0;
    std::uint64_t reserved = 0;
    // Protocol v4 additions (64B exact): velocity extrapolation & redundant edge-latch ring.
    float vel[3]{0.0f, 0.0f, 0.0f};
    std::uint32_t actionSubState = 0;     // impl+0x144
    InputHistoryFrame inputHistory[3]{};
};
static_assert(sizeof(PlayerStatePacket) == 256, "PlayerStatePacket must stay fixed width");

struct ControlPacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::Control);
    std::uint16_t subKind = 0;
    std::uint16_t reserved = 0;
    std::uint32_t buildId = 22187166;
    std::uint64_t senderSteamId = 0;
    std::uint64_t nonceOrTickMs = 0;
};
static_assert(sizeof(ControlPacket) == 32, "ControlPacket must stay fixed width");

// Compact per-enemy snapshot packed into EnemyBatchPacket (48B exact).
struct EnemyNetEntry {
    std::uint32_t enemyKey = 0;
    std::uint32_t typeId = 0;     // [emImpl+0x8A8]->+0x370
    float pos[3]{0.0f, 0.0f, 0.0f};
    float vel[3]{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;             // world facing yaw (radians)
    std::int32_t hp = 0;          // emImpl+0x3C8
    std::int32_t maxHp = 0;       // emImpl+0x3CC
    std::uint16_t actionState = 0;// emImpl+0x140
    std::uint8_t extraBars = 0;   // emImpl+0x3D0 (boss multi-phase HP bars)
    std::uint8_t flags = 0;       // bit0=hasPos, bit1=alive, bit2=hasVel, bits3..7=delimbMask
};
static_assert(sizeof(EnemyNetEntry) == 48, "EnemyNetEntry must stay fixed width");

// Host-authoritative snapshot of up to 20 active/recently-dead enemies (992B exact).
struct EnemyBatchPacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::EnemyBatch);
    std::uint32_t seq = 0;
    std::uint16_t count = 0;
    std::uint16_t totalActive = 0;
    std::uint64_t senderSteamId = 0;
    std::uint64_t timestampMs = 0;
    EnemyNetEntry entries[kMaxSyncedEnemies]{};
};
static_assert(sizeof(EnemyBatchPacket) == 992, "EnemyBatchPacket must stay fixed width");

// Combat hit/damage event captured from EmBaseImpl::ApplyHpDamage 0x144500 (64B exact).
struct EnemyDamagePacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::EnemyDamage);
    std::uint32_t seq = 0;
    std::uint32_t enemyKey = 0;
    std::uint32_t typeId = 0;
    std::int32_t rawDamage = 0;
    std::int32_t attackPower = 0;
    std::int32_t actualLost = 0;
    std::int32_t hpAfter = 0;
    std::int32_t maxHp = 0;
    float pos[3]{0.0f, 0.0f, 0.0f};
    std::uint32_t flags = 0;      // bit0=hasPos, bit1=lethal
    std::uint64_t senderSteamId = 0;
};
static_assert(sizeof(EnemyDamagePacket) == 64, "EnemyDamagePacket must stay fixed width");

// Host <-> Guest Stage, Encounter, Cutscene, Rally, Progress & Chapter-End sync packet (80B exact).
struct StageSyncPacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::StageSync);
    std::uint32_t seq = 0;
    std::uint32_t flags = 0;       // kStageFlag*
    std::uint64_t senderSteamId = 0;
    std::uint64_t timestampMs = 0;
    std::uint32_t stageToken = 0;  // opaque host stage/entity token
    std::uint8_t readyMask = 0;
    std::uint8_t inLevelCount = 0;
    std::uint8_t totalPeers = 0;
    std::uint8_t hostChapterIndex = 0;
    std::uint32_t cutsceneSkipSeq = 0;
    std::uint32_t hostDifficulty = 0;
    // Phase D additions (16B exact):
    float hostPos[3]{0.0f, 0.0f, 0.0f};
    std::uint16_t rallySeq = 0;
    std::uint8_t encounterSeq = 0;
    std::uint8_t hostAliveEnemies = 0;
    // M1 (0.9.9 / Protocol v7) additions (16B exact):
    std::uint32_t progressMissionId = 0;
    std::int32_t progressStepIdx = -1;
    std::int32_t progressCounterId = -1;
    std::uint32_t worldSigSeq = 0;
};
static_assert(sizeof(StageSyncPacket) == 80, "StageSyncPacket must stay fixed width");

// Reliable BlackboardManager::SendSignal event (96B exact).
struct WorldSignalPacket {
    std::uint32_t magic = kP2PMagic;
    std::uint16_t version = kP2PProtocolVersion;
    std::uint16_t kind = static_cast<std::uint16_t>(P2PPacketKind::WorldSignal);
    std::uint32_t seq = 0;
    std::uint32_t flags = 0; // kWorldSigFlag*
    std::uint64_t senderSteamId = 0;
    std::int32_t value = 0;
    std::int32_t ttlFrames = 12;
    std::uint64_t timestampMs = 0;
    char signalName[kMaxWorldSignalNameLen]{};
};
static_assert(sizeof(WorldSignalPacket) == 96, "WorldSignalPacket must stay fixed width");

inline std::array<std::uint8_t, sizeof(PlayerStatePacket)> EncodePlayerState(const PlayerStatePacket& pkt) {
    std::array<std::uint8_t, sizeof(PlayerStatePacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<PlayerStatePacket> DecodePlayerState(const void* data, std::size_t size) {
    if (!data || size != sizeof(PlayerStatePacket)) return std::nullopt;
    PlayerStatePacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::PlayerState)) return std::nullopt;
    return pkt;
}

inline std::array<std::uint8_t, sizeof(ControlPacket)> EncodeControl(const ControlPacket& pkt) {
    std::array<std::uint8_t, sizeof(ControlPacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<ControlPacket> DecodeControl(const void* data, std::size_t size) {
    if (!data || size != sizeof(ControlPacket)) return std::nullopt;
    ControlPacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::Control)) return std::nullopt;
    return pkt;
}

inline std::array<std::uint8_t, sizeof(EnemyBatchPacket)> EncodeEnemyBatch(const EnemyBatchPacket& pkt) {
    std::array<std::uint8_t, sizeof(EnemyBatchPacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<EnemyBatchPacket> DecodeEnemyBatch(const void* data, std::size_t size) {
    if (!data || size != sizeof(EnemyBatchPacket)) return std::nullopt;
    EnemyBatchPacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::EnemyBatch)) return std::nullopt;
    if (pkt.count > kMaxSyncedEnemies) return std::nullopt;
    return pkt;
}

inline std::array<std::uint8_t, sizeof(EnemyDamagePacket)> EncodeEnemyDamage(const EnemyDamagePacket& pkt) {
    std::array<std::uint8_t, sizeof(EnemyDamagePacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<EnemyDamagePacket> DecodeEnemyDamage(const void* data, std::size_t size) {
    if (!data || size != sizeof(EnemyDamagePacket)) return std::nullopt;
    EnemyDamagePacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::EnemyDamage)) return std::nullopt;
    return pkt;
}

inline std::array<std::uint8_t, sizeof(StageSyncPacket)> EncodeStageSync(const StageSyncPacket& pkt) {
    std::array<std::uint8_t, sizeof(StageSyncPacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<StageSyncPacket> DecodeStageSync(const void* data, std::size_t size) {
    if (!data || size != sizeof(StageSyncPacket)) return std::nullopt;
    StageSyncPacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::StageSync)) return std::nullopt;
    return pkt;
}

inline std::array<std::uint8_t, sizeof(WorldSignalPacket)> EncodeWorldSignal(const WorldSignalPacket& pkt) {
    std::array<std::uint8_t, sizeof(WorldSignalPacket)> out{};
    std::memcpy(out.data(), &pkt, sizeof(pkt));
    return out;
}

inline std::optional<WorldSignalPacket> DecodeWorldSignal(const void* data, std::size_t size) {
    if (!data || size != sizeof(WorldSignalPacket)) return std::nullopt;
    WorldSignalPacket pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != kP2PMagic || pkt.version != kP2PProtocolVersion) return std::nullopt;
    if (pkt.kind != static_cast<std::uint16_t>(P2PPacketKind::WorldSignal)) return std::nullopt;
    pkt.signalName[kMaxWorldSignalNameLen - 1] = '\0';
    if (pkt.signalName[0] == '\0') return std::nullopt;
    return pkt;
}

// Rolling sequence-gap packet-loss estimator for real-time PING/Loss HUD.
class PacketLossEstimator {
public:
    void Reset() {
        hasSeq_ = false;
        lastSeq_ = 0;
        winRecv_ = 0;
        winLost_ = 0;
        lossPct_ = 0.0f;
    }

    void OnPacket(std::uint32_t seq) {
        if (!hasSeq_) {
            hasSeq_ = true;
            lastSeq_ = seq;
            winRecv_ = 1;
            winLost_ = 0;
            lossPct_ = 0.0f;
            return;
        }
        if (seq == lastSeq_) return;
        // Handle peer restart or wrap cleanly.
        if (seq < lastSeq_) {
            if (lastSeq_ - seq > 1000u) {
                Reset();
                OnPacket(seq);
            }
            return;
        }
        const std::uint32_t delta = seq - lastSeq_;
        lastSeq_ = seq;
        if (delta > 64u) {
            // Large gap after idle/pause: don't spike to 99%.
            ++winRecv_;
        } else {
            ++winRecv_;
            if (delta > 1u) winLost_ += (delta - 1u);
        }
        const std::uint32_t total = winRecv_ + winLost_;
        if (total >= 1u) {
            lossPct_ = (static_cast<float>(winLost_) * 100.0f) / static_cast<float>(total);
        }
        // Decay window smoothly every ~120 packets so recent quality responds fast.
        if (total >= 120u) {
            winRecv_ /= 2u;
            winLost_ /= 2u;
        }
    }

    float LossPercent() const { return lossPct_; }

private:
    bool hasSeq_ = false;
    std::uint32_t lastSeq_ = 0;
    std::uint32_t winRecv_ = 0;
    std::uint32_t winLost_ = 0;
    float lossPct_ = 0.0f;
};

// Single-player ring buffer feeding the exact same PlayerStatePacket pipeline
// into P2 with a configurable delay and lateral offset (inspired by nier-online's
// Mirror test so interpolation & Transform driving can be tested solo).
class MirrorBuffer {
public:
    explicit MirrorBuffer(std::size_t capacity = 128) : ring_(capacity ? capacity : 1) {}

    void Clear() {
        count_ = 0;
        write_ = 0;
    }

    void Push(const PlayerStatePacket& sample) {
        ring_[write_] = sample;
        write_ = (write_ + 1) % ring_.size();
        if (count_ < ring_.size()) ++count_;
    }

    bool SampleDelayed(std::size_t delayFrames, float offsetX, PlayerStatePacket& out) const {
        if (count_ == 0) return false;
        const std::size_t maxBack = count_ - 1;
        const std::size_t back = delayFrames < maxBack ? delayFrames : maxBack;
        const std::size_t idx = (write_ + ring_.size() - 1 - back) % ring_.size();
        out = ring_[idx];
        out.pos[0] += offsetX;
        return true;
    }

    std::size_t Size() const { return count_; }

private:
    std::vector<PlayerStatePacket> ring_;
    std::size_t write_ = 0;
    std::size_t count_ = 0;
};

} // namespace ng4coop
