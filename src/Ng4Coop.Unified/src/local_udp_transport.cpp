#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "ng4coop/local_udp_transport.hpp"

#include "ng4coop/log.hpp"

#include <cstring>
#include <deque>
#include <mutex>
#include <string>

namespace ng4coop {

struct LocalUdpTransport::Impl {
    mutable std::mutex mu;
    bool wsaReady = false;
    bool enabled = false;
    int bindPort = 0;
    int peerPort = 0;
    std::string peerHost;
    SOCKET sock = INVALID_SOCKET;
    sockaddr_in peerAddr{};
    bool peerAddrValid = false;

    uint32_t txSeq = 0;
    uint32_t txEnemySeq = 0;
    uint32_t txDmgSeq = 0;
    uint32_t txStageSeq = 0;
    uint32_t txWorldSigSeq = 0;
    uint64_t txPackets = 0;
    uint64_t rxPackets = 0;
    uint64_t txEnemyBatches = 0;
    uint64_t rxEnemyBatches = 0;
    uint64_t txEnemyDamages = 0;
    uint64_t rxEnemyDamages = 0;
    uint64_t rxDropped = 0;
    uint32_t lastRttMs = 0;
    PacketLossEstimator lossEst{};
    ULONGLONG lastRxTick = 0;
    ULONGLONG lastPingTick = 0;

    bool hasRemoteState = false;
    PlayerStatePacket latestRemote{};
    bool hasRemoteEnemyBatch = false;
    EnemyBatchPacket latestRemoteEnemyBatch{};
    std::deque<EnemyDamagePacket> rxDamageQueue;
    std::deque<WorldSignalPacket> rxWorldSigQueue;
    bool hasStageSync = false;
    StageSyncPacket latestStageSync{};

    bool EnsureWsa() {
        if (wsaReady) return true;
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
            wsaReady = true;
        }
        return wsaReady;
    }

    void CloseSocketLocked() {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        peerAddrValid = false;
        hasRemoteState = false;
        hasRemoteEnemyBatch = false;
        hasStageSync = false;
        rxDamageQueue.clear();
        rxWorldSigQueue.clear();
        lossEst.Reset();
        lastRxTick = 0;
        lastRttMs = 0;
    }

    bool OpenSocketLocked(int bPort, const std::string& pHost, int pPort) {
        CloseSocketLocked();
        if (!EnsureWsa()) return false;
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) return false;

        u_long nonBlock = 1;
        ioctlsocket(s, FIONBIO, &nonBlock);

        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = htons(static_cast<u_short>(bPort));
        if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
            LogError("local_udp.bind_failed port=" + std::to_string(bPort) +
                     " err=" + std::to_string(WSAGetLastError()));
            closesocket(s);
            return false;
        }

        sockaddr_in peer{};
        peer.sin_family = AF_INET;
        peer.sin_port = htons(static_cast<u_short>(pPort));
        if (inet_pton(AF_INET, pHost.c_str(), &peer.sin_addr) != 1) {
            LogError("local_udp.bad_peer_host host=" + pHost);
            closesocket(s);
            return false;
        }

        sock = s;
        peerAddr = peer;
        peerAddrValid = true;
        LogInfo("local_udp.bound bind=" + std::to_string(bPort) +
                " peer=" + pHost + ":" + std::to_string(pPort));
        return true;
    }

    void SendControlLocked(ControlSubKind sub, uint64_t tickMs) {
        if (sock == INVALID_SOCKET || !peerAddrValid) return;
        ControlPacket pkt{};
        pkt.subKind = static_cast<uint16_t>(sub);
        pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
        pkt.nonceOrTickMs = tickMs;
        const auto bytes = EncodeControl(pkt);
        sendto(sock, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
               reinterpret_cast<const sockaddr*>(&peerAddr), sizeof(peerAddr));
    }

    void PollIncomingLocked() {
        if (sock == INVALID_SOCKET) return;
        uint8_t buf[2048]{};
        for (int iter = 0; iter < 32; ++iter) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            const int n = recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                   reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) break;
            const ULONGLONG now = GetTickCount64();
            if (auto st = DecodePlayerState(buf, static_cast<size_t>(n))) {
                latestRemote = *st;
                hasRemoteState = true;
                lastRxTick = now;
                ++rxPackets;
                lossEst.OnPacket(st->seq);
            } else if (auto eb = DecodeEnemyBatch(buf, static_cast<size_t>(n))) {
                latestRemoteEnemyBatch = *eb;
                hasRemoteEnemyBatch = true;
                lastRxTick = now;
                ++rxEnemyBatches;
            } else if (auto ed = DecodeEnemyDamage(buf, static_cast<size_t>(n))) {
                if (rxDamageQueue.size() >= 32) rxDamageQueue.pop_front();
                rxDamageQueue.push_back(*ed);
                lastRxTick = now;
                ++rxEnemyDamages;
            } else if (auto ss = DecodeStageSync(buf, static_cast<size_t>(n))) {
                latestStageSync = *ss;
                hasStageSync = true;
                lastRxTick = now;
            } else if (auto ws = DecodeWorldSignal(buf, static_cast<size_t>(n))) {
                if (rxWorldSigQueue.size() >= 64) rxWorldSigQueue.pop_front();
                rxWorldSigQueue.push_back(*ws);
                lastRxTick = now;
            } else if (auto ctl = DecodeControl(buf, static_cast<size_t>(n))) {
                lastRxTick = now;
                const auto sub = static_cast<ControlSubKind>(ctl->subKind);
                if (sub == ControlSubKind::Ping) {
                    SendControlLocked(ControlSubKind::Pong, ctl->nonceOrTickMs);
                } else if (sub == ControlSubKind::Pong) {
                    if (now >= ctl->nonceOrTickMs) {
                        lastRttMs = static_cast<uint32_t>(now - ctl->nonceOrTickMs);
                    }
                }
            } else {
                ++rxDropped;
            }
        }
        // Expire stale peer after 3 seconds of silence.
        if (hasRemoteState && lastRxTick && (GetTickCount64() - lastRxTick) > 3000) {
            hasRemoteState = false;
            hasRemoteEnemyBatch = false;
        }
    }
};

LocalUdpTransport::LocalUdpTransport() : impl_(new Impl()) {}

LocalUdpTransport::~LocalUdpTransport() {
    Stop();
    if (impl_->wsaReady) WSACleanup();
    delete impl_;
    impl_ = nullptr;
}

void LocalUdpTransport::Configure(bool enabled, int bindPort, const std::string& peerHost, int peerPort) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    const bool changed = (impl_->enabled != enabled) ||
                         (impl_->bindPort != bindPort) ||
                         (impl_->peerHost != peerHost) ||
                         (impl_->peerPort != peerPort);
    if (!changed) return;
    impl_->enabled = enabled;
    impl_->bindPort = bindPort;
    impl_->peerHost = peerHost;
    impl_->peerPort = peerPort;
    if (!enabled) {
        if (impl_->sock != INVALID_SOCKET) {
            LogInfo("local_udp.stopped");
            impl_->CloseSocketLocked();
        }
        return;
    }
    if (impl_->OpenSocketLocked(bindPort, peerHost, peerPort)) {
        impl_->SendControlLocked(ControlSubKind::Hello, GetTickCount64());
    }
}

void LocalUdpTransport::Tick() {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET) return;
    impl_->PollIncomingLocked();
    const ULONGLONG now = GetTickCount64();
    if (now - impl_->lastPingTick >= 1500) {
        impl_->lastPingTick = now;
        impl_->SendControlLocked(ControlSubKind::Ping, now);
    }
}

bool LocalUdpTransport::SendPlayerState(const PlayerStatePacket& state) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET || !impl_->peerAddrValid) return false;
    PlayerStatePacket pkt = state;
    pkt.seq = ++impl_->txSeq;
    pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodePlayerState(pkt);
    const int sent = sendto(impl_->sock, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&impl_->peerAddr), sizeof(impl_->peerAddr));
    if (sent == static_cast<int>(bytes.size())) {
        ++impl_->txPackets;
        return true;
    }
    return false;
}

bool LocalUdpTransport::SendEnemyBatch(const EnemyBatchPacket& batch) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET || !impl_->peerAddrValid) return false;
    EnemyBatchPacket pkt = batch;
    pkt.seq = ++impl_->txEnemySeq;
    pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodeEnemyBatch(pkt);
    const int sent = sendto(impl_->sock, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&impl_->peerAddr), sizeof(impl_->peerAddr));
    if (sent == static_cast<int>(bytes.size())) {
        ++impl_->txEnemyBatches;
        return true;
    }
    return false;
}

bool LocalUdpTransport::SendEnemyDamage(const EnemyDamagePacket& dmg) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET || !impl_->peerAddrValid) return false;
    EnemyDamagePacket pkt = dmg;
    pkt.seq = ++impl_->txDmgSeq;
    pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
    const auto bytes = EncodeEnemyDamage(pkt);
    const int sent = sendto(impl_->sock, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&impl_->peerAddr), sizeof(impl_->peerAddr));
    if (sent == static_cast<int>(bytes.size())) {
        ++impl_->txEnemyDamages;
        return true;
    }
    return false;
}

bool LocalUdpTransport::SendStageSync(const StageSyncPacket& sync) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET || !impl_->peerAddrValid) return false;
    StageSyncPacket pkt = sync;
    pkt.seq = ++impl_->txStageSeq;
    pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodeStageSync(pkt);
    const int sent = sendto(impl_->sock, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&impl_->peerAddr), sizeof(impl_->peerAddr));
    return sent == static_cast<int>(bytes.size());
}

bool LocalUdpTransport::SendWorldSignal(const WorldSignalPacket& sig) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->enabled || impl_->sock == INVALID_SOCKET || !impl_->peerAddrValid) return false;
    WorldSignalPacket pkt = sig;
    pkt.seq = ++impl_->txWorldSigSeq;
    pkt.senderSteamId = static_cast<uint64_t>(GetCurrentProcessId());
    pkt.timestampMs = GetTickCount64();
    pkt.signalName[kMaxWorldSignalNameLen - 1] = '\0';
    if (pkt.signalName[0] == '\0') return false;
    const auto bytes = EncodeWorldSignal(pkt);
    const int sent = sendto(impl_->sock, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&impl_->peerAddr), sizeof(impl_->peerAddr));
    return sent == static_cast<int>(bytes.size());
}

bool LocalUdpTransport::TryGetLatestRemoteState(PlayerStatePacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->hasRemoteState) return false;
    out = impl_->latestRemote;
    return true;
}

bool LocalUdpTransport::TryGetLatestRemoteEnemyBatch(EnemyBatchPacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->hasRemoteEnemyBatch) return false;
    out = impl_->latestRemoteEnemyBatch;
    return true;
}

bool LocalUdpTransport::TryPopRemoteEnemyDamage(EnemyDamagePacket& out) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->rxDamageQueue.empty()) return false;
    out = impl_->rxDamageQueue.front();
    impl_->rxDamageQueue.pop_front();
    return true;
}

bool LocalUdpTransport::TryGetLatestStageSync(StageSyncPacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->hasStageSync) return false;
    out = impl_->latestStageSync;
    return true;
}

bool LocalUdpTransport::TryPopRemoteWorldSignal(WorldSignalPacket& out) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->rxWorldSigQueue.empty()) return false;
    out = impl_->rxWorldSigQueue.front();
    impl_->rxWorldSigQueue.pop_front();
    return true;
}

void LocalUdpTransport::Stop() {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->enabled = false;
    impl_->CloseSocketLocked();
}

LocalUdpStats LocalUdpTransport::GetStats() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    LocalUdpStats s{};
    s.active = impl_->enabled && impl_->sock != INVALID_SOCKET;
    s.peerAlive = s.active && impl_->lastRxTick != 0 && (GetTickCount64() - impl_->lastRxTick) <= 3000;
    s.bindPort = impl_->bindPort;
    s.peerPort = impl_->peerPort;
    s.txPackets = impl_->txPackets;
    s.rxPackets = impl_->rxPackets;
    s.txEnemyBatches = impl_->txEnemyBatches;
    s.rxEnemyBatches = impl_->rxEnemyBatches;
    s.txEnemyDamages = impl_->txEnemyDamages;
    s.rxEnemyDamages = impl_->rxEnemyDamages;
    s.rxDropped = impl_->rxDropped;
    s.lastRttMs = impl_->lastRttMs;
    s.packetLossPct = impl_->lossEst.LossPercent();
    return s;
}

} // namespace ng4coop
