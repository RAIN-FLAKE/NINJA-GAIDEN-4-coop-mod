#pragma once

#include "ng4coop/p2p_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ng4coop {

constexpr std::size_t kMaxRemotePeers = 3; // Host + up to 3 Guests = 4 players total

struct P2PStats {
    bool steamReady = false;
    bool listening = false;
    bool connected = false;
    bool isHost = false;
    int connectedPeers = 0;
    std::uint64_t peerSteamId = 0;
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

// Modern SteamNetworkingSockets P2P transport hosted inside WINMM.dll.
// Supports 2 to 4 players in a star topology: Host listens on virtualPort and
// accepts up to 3 Guests, relaying PlayerStatePackets across all peers and
// broadcasting authoritative EnemyBatchPackets; Guests connect to Host and
// forward EnemyDamagePackets to Host.
class P2PTransport {
public:
    P2PTransport();
    ~P2PTransport();
    P2PTransport(const P2PTransport&) = delete;
    P2PTransport& operator=(const P2PTransport&) = delete;

    // Synchronize desired topology with the active Steam Lobby.
    void UpdateDesiredSession(bool enabled, bool inRoom, bool isHost,
                              std::uint64_t hostSteamId, int virtualPort);

    // Pump SteamNetworkingSockets callbacks, receive/relay packets, send keepalive pings.
    void Tick();

    // Broadcast local player's state snapshot to all connected peers (Host) or Host (Guest).
    bool SendPlayerState(const PlayerStatePacket& state);
    bool SendEnemyBatch(const EnemyBatchPacket& batch);
    bool SendEnemyDamage(const EnemyDamagePacket& dmg);
    bool SendStageSync(const StageSyncPacket& sync);
    bool SendWorldSignal(const WorldSignalPacket& sig);

    // Retrieve latest received remote player states (one per active remote peer, up to 3).
    std::size_t GetLatestRemoteStates(std::vector<PlayerStatePacket>& out) const;
    bool TryGetLatestRemoteState(PlayerStatePacket& out) const;
    bool TryGetLatestRemoteEnemyBatch(EnemyBatchPacket& out) const;
    bool TryPopRemoteEnemyDamage(EnemyDamagePacket& out);
    bool TryGetLatestStageSync(StageSyncPacket& out) const;
    bool TryPopRemoteWorldSignal(WorldSignalPacket& out);

    // Shutdown all active sockets/connections cleanly.
    void Disconnect();

    P2PStats GetStats() const;

    struct Impl;

private:
    Impl* impl_ = nullptr;
};

} // namespace ng4coop
