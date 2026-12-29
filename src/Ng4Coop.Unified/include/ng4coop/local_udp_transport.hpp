#pragma once

#include "ng4coop/p2p_protocol.hpp"

#include <cstdint>
#include <string>

namespace ng4coop {

struct LocalUdpStats {
    bool active = false;
    bool peerAlive = false;
    int bindPort = 0;
    int peerPort = 0;
    std::uint64_t txPackets = 0;
    std::uint64_t rxPackets = 0;
    std::uint64_t txEnemyBatches = 0;
    std::uint64_t rxEnemyBatches = 0;
    std::uint64_t txEnemyDamages = 0;
    std::uint64_t rxEnemyDamages = 0;
    std::uint64_t rxDropped = 0;
    std::uint32_t lastRttMs = 0;
    float packetLossPct = 0.0f;
};

// Zero-Steam local UDP loopback / LAN transport speaking the exact same
// 128-byte PlayerStatePacket and 32-byte ControlPacket wire protocol as
// SteamNetworkingSockets. Works with either a second game instance (LAN/VM)
// or the standalone Ng4Coop.LocalPeerSim.exe simulator on 127.0.0.1.
class LocalUdpTransport {
public:
    LocalUdpTransport();
    ~LocalUdpTransport();
    LocalUdpTransport(const LocalUdpTransport&) = delete;
    LocalUdpTransport& operator=(const LocalUdpTransport&) = delete;

    void Configure(bool enabled, int bindPort, const std::string& peerHost, int peerPort);
    void Tick();
    bool SendPlayerState(const PlayerStatePacket& state);
    bool SendEnemyBatch(const EnemyBatchPacket& batch);
    bool SendEnemyDamage(const EnemyDamagePacket& dmg);
    bool SendStageSync(const StageSyncPacket& sync);
    bool SendWorldSignal(const WorldSignalPacket& sig);
    bool TryGetLatestRemoteState(PlayerStatePacket& out) const;
    bool TryGetLatestRemoteEnemyBatch(EnemyBatchPacket& out) const;
    bool TryPopRemoteEnemyDamage(EnemyDamagePacket& out);
    bool TryGetLatestStageSync(StageSyncPacket& out) const;
    bool TryPopRemoteWorldSignal(WorldSignalPacket& out);
    void Stop();
    LocalUdpStats GetStats() const;

    struct Impl;

private:
    Impl* impl_ = nullptr;
};

} // namespace ng4coop
