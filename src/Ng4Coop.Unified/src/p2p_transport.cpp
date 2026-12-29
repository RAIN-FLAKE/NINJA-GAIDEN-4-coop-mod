#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "ng4coop/p2p_transport.hpp"

#include "ng4coop/log.hpp"
#include "steam/steam_api.h"
#include "steam/isteamnetworkingsockets.h"
#include "steam/isteamnetworkingutils.h"

#include <atomic>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>

namespace ng4coop {
namespace {

P2PTransport::Impl* g_activeImpl = nullptr;

struct ResolvedSockets {
    HMODULE steamMod = nullptr;
    unsigned (*getHSteamUser)() = nullptr;
    ISteamNetworkingSockets* (*socketsFn)() = nullptr;
    ISteamNetworkingSockets* sockets = nullptr;
    ISteamNetworkingUtils* utils = nullptr;
    ISteamUser* user = nullptr;
    uint64_t (*flatGetSteamId)(ISteamUser*) = nullptr;
    uint64_t localSteamId = 0;
};

bool TryRunSteamCallbacks(ISteamNetworkingSockets* sockets) {
    if (!sockets) return false;
    sockets->RunCallbacks();
    return true;
}

bool TryResolveSockets(ResolvedSockets& out) {
    HMODULE mod = GetModuleHandleW(L"steam_api64.dll");
    if (!mod) return false;
    auto getHSteamUser = reinterpret_cast<unsigned (*)()>(GetProcAddress(mod, "SteamAPI_GetHSteamUser"));
    if (!getHSteamUser || getHSteamUser() == 0) return false;
    using SocketsAccessor = ISteamNetworkingSockets* (*)();
    using UtilsAccessor = ISteamNetworkingUtils* (*)();
    using UserAccessor = ISteamUser* (*)();
    auto socketsFn = reinterpret_cast<SocketsAccessor>(
        GetProcAddress(mod, "SteamAPI_SteamNetworkingSockets_SteamAPI_v012"));
    auto utilsFn = reinterpret_cast<UtilsAccessor>(
        GetProcAddress(mod, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004"));
    auto userFn = reinterpret_cast<UserAccessor>(GetProcAddress(mod, "SteamAPI_SteamUser_v023"));
    auto getSteamId = reinterpret_cast<uint64_t (*)(ISteamUser*)>(
        GetProcAddress(mod, "SteamAPI_ISteamUser_GetSteamID"));
    if (!socketsFn || !utilsFn || !userFn || !getSteamId) return false;
    ISteamNetworkingSockets* sockets = socketsFn();
    ISteamNetworkingUtils* utils = utilsFn();
    ISteamUser* user = userFn();
    if (!sockets || !utils || !user) return false;
    const uint64_t id = getSteamId(user);
    if (!id) return false;
    out.steamMod = mod;
    out.getHSteamUser = getHSteamUser;
    out.socketsFn = socketsFn;
    out.sockets = sockets;
    out.utils = utils;
    out.user = user;
    out.flatGetSteamId = getSteamId;
    out.localSteamId = id;
    return true;
}

struct PeerConn {
    HSteamNetConnection conn = k_HSteamNetConnection_Invalid;
    bool connected = false;
    uint64_t steamId = 0;
    uint32_t lastRttMs = 0;
};

struct RemoteStateEntry {
    PlayerStatePacket pkt{};
    ULONGLONG lastRxTick = 0;
};

} // namespace

struct P2PTransport::Impl {
    mutable std::mutex mu;
    ResolvedSockets steam{};
    bool steamReady = false;
    bool callbackInstalled = false;

    bool desiredEnabled = false;
    bool desiredInRoom = false;
    bool desiredIsHost = false;
    uint64_t desiredHostId = 0;
    int desiredPort = 42424;

    bool isHost = false;
    int activePort = 0;
    uint64_t activeHostId = 0;
    HSteamListenSocket listenSocket = k_HSteamListenSocket_Invalid;
    PeerConn conns[kMaxRemotePeers]{};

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
    ULONGLONG lastPingTick = 0;
    ULONGLONG lastResolveTry = 0;
    ULONGLONG lastConnectTry = 0;

    std::map<uint64_t, RemoteStateEntry> remoteStates;
    bool hasRemoteEnemyBatch = false;
    EnemyBatchPacket latestRemoteEnemyBatch{};
    std::deque<EnemyDamagePacket> rxDamageQueue;
    std::deque<WorldSignalPacket> rxWorldSigQueue;
    bool hasStageSync = false;
    StageSyncPacket latestStageSync{};

    int FindConnIndex(HSteamNetConnection c) const {
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            if (conns[i].conn == c) return static_cast<int>(i);
        }
        return -1;
    }

    int FindFreeConnIndex() const {
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            if (conns[i].conn == k_HSteamNetConnection_Invalid) return static_cast<int>(i);
        }
        return -1;
    }

    int CountConnectedLocked() const {
        int n = 0;
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            if (conns[i].conn != k_HSteamNetConnection_Invalid && conns[i].connected) ++n;
        }
        return n;
    }

    static void OnStatusChanged(SteamNetConnectionStatusChangedCallback_t* info) {
        if (g_activeImpl && info) g_activeImpl->HandleStatus(info);
    }

    void HandleStatus(SteamNetConnectionStatusChangedCallback_t* info) {
        const auto st = info->m_info.m_eState;
        const uint64_t remoteId = info->m_info.m_identityRemote.GetSteamID64();
        if (st == k_ESteamNetworkingConnectionState_Connecting && isHost) {
            const int freeIdx = FindFreeConnIndex();
            if (steam.sockets && freeIdx >= 0) {
                const EResult r = steam.sockets->AcceptConnection(info->m_hConn);
                if (r == k_EResultOK) {
                    conns[freeIdx].conn = info->m_hConn;
                    conns[freeIdx].connected = false;
                    conns[freeIdx].steamId = remoteId;
                    conns[freeIdx].lastRttMs = 0;
                    LogInfo("p2p.host_accepted slot=" + std::to_string(freeIdx) +
                            " conn=" + std::to_string(info->m_hConn) +
                            " peer=" + std::to_string(remoteId));
                } else {
                    steam.sockets->CloseConnection(info->m_hConn, 0, "accept failed", false);
                    LogError("p2p.accept_failed result=" + std::to_string(static_cast<int>(r)));
                }
            } else if (steam.sockets) {
                steam.sockets->CloseConnection(info->m_hConn, 0, "room full (4/4)", false);
            }
        } else if (st == k_ESteamNetworkingConnectionState_Connected) {
            int idx = FindConnIndex(info->m_hConn);
            if (idx < 0 && !isHost) idx = FindFreeConnIndex();
            if (idx >= 0) {
                conns[idx].conn = info->m_hConn;
                conns[idx].connected = true;
                conns[idx].steamId = remoteId;
                LogInfo("p2p.connected role=" + std::string(isHost ? "host" : "guest") +
                        " slot=" + std::to_string(idx) +
                        " peer=" + std::to_string(remoteId) +
                        " peers=" + std::to_string(CountConnectedLocked()));
                SendControlPacketTo(info->m_hConn, ControlSubKind::Hello, GetTickCount64());
            }
        } else if (st == k_ESteamNetworkingConnectionState_ClosedByPeer ||
                   st == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
            const int idx = FindConnIndex(info->m_hConn);
            if (idx >= 0) {
                const uint64_t droppedId = conns[idx].steamId;
                LogInfo("p2p.disconnected slot=" + std::to_string(idx) +
                        " peer=" + std::to_string(droppedId) +
                        " state=" + std::to_string(static_cast<int>(st)) +
                        " reason=" + std::to_string(info->m_info.m_eEndReason));
                if (steam.sockets) steam.sockets->CloseConnection(conns[idx].conn, 0, "cleanup", false);
                conns[idx] = PeerConn{};
                if (droppedId) remoteStates.erase(droppedId);
                if (CountConnectedLocked() == 0) {
                    remoteStates.clear();
                    hasRemoteEnemyBatch = false;
                }
            }
        }
    }

    bool IsSteamStillAlive() const {
        if (!steamReady || !steam.steamMod || !steam.getHSteamUser || !steam.socketsFn || !steam.sockets) {
            return false;
        }
        if (GetModuleHandleW(L"steam_api64.dll") != steam.steamMod) return false;
        if (steam.getHSteamUser() == 0) return false;
        return steam.socketsFn() == steam.sockets;
    }

    void ResetDeadSteamLocked() {
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            conns[i] = PeerConn{};
        }
        listenSocket = k_HSteamListenSocket_Invalid;
        remoteStates.clear();
        hasRemoteEnemyBatch = false;
        hasStageSync = false;
        rxDamageQueue.clear();
        rxWorldSigQueue.clear();
        lossEst.Reset();
        isHost = false;
        activePort = 0;
        activeHostId = 0;
        steamReady = false;
        steam = {};
    }

    void CloseSessionLocked() {
        if (!IsSteamStillAlive()) {
            ResetDeadSteamLocked();
            return;
        }
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            if (conns[i].conn != k_HSteamNetConnection_Invalid && steam.sockets) {
                steam.sockets->CloseConnection(conns[i].conn, 0, "session closed", false);
            }
            conns[i] = PeerConn{};
        }
        if (listenSocket != k_HSteamListenSocket_Invalid && steam.sockets) {
            steam.sockets->CloseListenSocket(listenSocket);
        }
        listenSocket = k_HSteamListenSocket_Invalid;
        remoteStates.clear();
        hasRemoteEnemyBatch = false;
        hasStageSync = false;
        rxDamageQueue.clear();
        rxWorldSigQueue.clear();
        lossEst.Reset();
        isHost = false;
        activePort = 0;
        activeHostId = 0;
    }

    void SendControlPacketTo(HSteamNetConnection target, ControlSubKind sub, uint64_t tickMs) {
        if (!steam.sockets || target == k_HSteamNetConnection_Invalid) return;
        ControlPacket pkt{};
        pkt.subKind = static_cast<uint16_t>(sub);
        pkt.senderSteamId = steam.localSteamId;
        pkt.nonceOrTickMs = tickMs;
        const auto bytes = EncodeControl(pkt);
        steam.sockets->SendMessageToConnection(target, bytes.data(), static_cast<uint32>(bytes.size()),
                                               k_nSteamNetworkingSend_ReliableNoNagle, nullptr);
    }

    void EnsureSteam() {
        if (steamReady) return;
        const ULONGLONG now = GetTickCount64();
        if (now - lastResolveTry < 1000) return;
        lastResolveTry = now;
        ResolvedSockets r{};
        if (!TryResolveSockets(r)) return;
        steam = r;
        steamReady = true;
        if (!callbackInstalled) {
            g_activeImpl = this;
            steam.utils->SetGlobalCallback_SteamNetConnectionStatusChanged(&Impl::OnStatusChanged);
            callbackInstalled = true;
        }
        if (steam.utils) {
            steam.utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_NagleTime, 0);
            steam.utils->SetGlobalConfigValueInt32(
                k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable,
                k_nSteamNetworkingConfig_P2P_Transport_ICE_Enable_All);
            steam.utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendRateMin, 256 * 1024);
            steam.utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendRateMax, 512 * 1024);
            LogInfo("p2p.low_latency_tuned nagle=0 ice=all rate_min=262144 rate_max=524288");
        }
        LogInfo("p2p.steam_ready local=" + std::to_string(steam.localSteamId));
    }

    void ReconcileSession() {
        if (!steamReady) return;
        if (!desiredEnabled || !desiredInRoom) {
            bool anyOpen = listenSocket != k_HSteamListenSocket_Invalid;
            for (size_t i = 0; i < kMaxRemotePeers; ++i) {
                if (conns[i].conn != k_HSteamNetConnection_Invalid) anyOpen = true;
            }
            if (anyOpen) {
                LogInfo("p2p.session_teardown");
                CloseSessionLocked();
            }
            return;
        }
        if (desiredIsHost) {
            if (!isHost || activePort != desiredPort || listenSocket == k_HSteamListenSocket_Invalid) {
                CloseSessionLocked();
                isHost = true;
                activePort = desiredPort;
                listenSocket = steam.sockets->CreateListenSocketP2P(desiredPort, 0, nullptr);
                LogInfo("p2p.listen port=" + std::to_string(desiredPort) +
                        " ok=" + (listenSocket != k_HSteamListenSocket_Invalid ? "1" : "0"));
            }
        } else if (desiredHostId != 0 && desiredHostId != steam.localSteamId) {
            const ULONGLONG now = GetTickCount64();
            const bool needReconnect = (isHost || activeHostId != desiredHostId || activePort != desiredPort ||
                                        (conns[0].conn == k_HSteamNetConnection_Invalid && now - lastConnectTry >= 2500));
            if (needReconnect) {
                CloseSessionLocked();
                isHost = false;
                activeHostId = desiredHostId;
                activePort = desiredPort;
                lastConnectTry = now;
                SteamNetworkingIdentity id{};
                id.SetSteamID64(desiredHostId);
                conns[0].conn = steam.sockets->ConnectP2P(id, desiredPort, 0, nullptr);
                conns[0].steamId = desiredHostId;
                LogInfo("p2p.connect host=" + std::to_string(desiredHostId) +
                        " port=" + std::to_string(desiredPort) +
                        " ok=" + (conns[0].conn != k_HSteamNetConnection_Invalid ? "1" : "0"));
            }
        }
    }

    void PollMessages() {
        if (!steam.sockets) return;
        const ULONGLONG now = GetTickCount64();
        for (size_t idx = 0; idx < kMaxRemotePeers; ++idx) {
            if (conns[idx].conn == k_HSteamNetConnection_Invalid) continue;
            SteamNetworkingMessage_t* msgs[16]{};
            const int n = steam.sockets->ReceiveMessagesOnConnection(conns[idx].conn, msgs, 16);
            for (int i = 0; i < n; ++i) {
                SteamNetworkingMessage_t* m = msgs[i];
                if (!m) continue;
                if (auto st = DecodePlayerState(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    const uint64_t senderId = st->senderSteamId ? st->senderSteamId : conns[idx].steamId;
                    if (senderId != steam.localSteamId) {
                        st->senderSteamId = senderId;
                        remoteStates[senderId] = RemoteStateEntry{*st, now};
                        ++rxPackets;
                        if (idx == 0) lossEst.OnPacket(st->seq);
                        // Star relay on Host: forward guest idx's state to all other connected guests!
                        if (isHost) {
                            const auto raw = EncodePlayerState(*st);
                            for (size_t j = 0; j < kMaxRemotePeers; ++j) {
                                if (j == idx || !conns[j].connected || conns[j].conn == k_HSteamNetConnection_Invalid) {
                                    continue;
                                }
                                steam.sockets->SendMessageToConnection(
                                    conns[j].conn, raw.data(), static_cast<uint32>(raw.size()),
                                    k_nSteamNetworkingSend_UnreliableNoNagle, nullptr);
                            }
                        }
                    }
                } else if (auto eb = DecodeEnemyBatch(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    latestRemoteEnemyBatch = *eb;
                    hasRemoteEnemyBatch = true;
                    ++rxEnemyBatches;
                } else if (auto ed = DecodeEnemyDamage(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    if (rxDamageQueue.size() >= 64) rxDamageQueue.pop_front();
                    rxDamageQueue.push_back(*ed);
                    ++rxEnemyDamages;
                } else if (auto ss = DecodeStageSync(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    latestStageSync = *ss;
                    hasStageSync = true;
                } else if (auto ws = DecodeWorldSignal(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    if (rxWorldSigQueue.size() >= 64) rxWorldSigQueue.pop_front();
                    rxWorldSigQueue.push_back(*ws);
                    if (isHost) {
                        const auto raw = EncodeWorldSignal(*ws);
                        for (size_t j = 0; j < kMaxRemotePeers; ++j) {
                            if (j == idx || !conns[j].connected || conns[j].conn == k_HSteamNetConnection_Invalid) {
                                continue;
                            }
                            steam.sockets->SendMessageToConnection(
                                conns[j].conn, raw.data(), static_cast<uint32>(raw.size()),
                                k_nSteamNetworkingSend_ReliableNoNagle, nullptr);
                        }
                    }
                } else if (auto ctl = DecodeControl(m->m_pData, static_cast<size_t>(m->m_cbSize))) {
                    const auto sub = static_cast<ControlSubKind>(ctl->subKind);
                    if (sub == ControlSubKind::Ping) {
                        SendControlPacketTo(conns[idx].conn, ControlSubKind::Pong, ctl->nonceOrTickMs);
                    } else if (sub == ControlSubKind::Pong) {
                        if (now >= ctl->nonceOrTickMs) {
                            const uint32_t rtt = static_cast<uint32_t>(now - ctl->nonceOrTickMs);
                            conns[idx].lastRttMs = rtt;
                            lastRttMs = rtt;
                        }
                    } else if (sub == ControlSubKind::Hello) {
                        LogInfo("p2p.hello slot=" + std::to_string(idx) +
                                " peer=" + std::to_string(ctl->senderSteamId) +
                                " build=" + std::to_string(ctl->buildId));
                    }
                } else {
                    ++rxDropped;
                }
                m->Release();
            }
        }

        // Expire any stale remote state older than 4 seconds.
        for (auto it = remoteStates.begin(); it != remoteStates.end();) {
            if (now - it->second.lastRxTick > 4000) it = remoteStates.erase(it);
            else ++it;
        }
    }
};

P2PTransport::P2PTransport() : impl_(new Impl()) {}

P2PTransport::~P2PTransport() {
    Disconnect();
    if (g_activeImpl == impl_) g_activeImpl = nullptr;
    delete impl_;
    impl_ = nullptr;
}

void P2PTransport::UpdateDesiredSession(bool enabled, bool inRoom, bool isHost,
                                        std::uint64_t hostSteamId, int virtualPort) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->desiredEnabled = enabled;
    impl_->desiredInRoom = inRoom;
    impl_->desiredIsHost = isHost;
    impl_->desiredHostId = hostSteamId;
    impl_->desiredPort = virtualPort;
}

void P2PTransport::Tick() {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->EnsureSteam();
    if (!impl_->steamReady) return;
    if (!impl_->IsSteamStillAlive()) {
        LogWarn("p2p.steam_shutdown_detected");
        impl_->ResetDeadSteamLocked();
        return;
    }
    impl_->ReconcileSession();
    if (!TryRunSteamCallbacks(impl_->steam.sockets)) {
        LogWarn("p2p.steam_callbacks_fault");
        impl_->ResetDeadSteamLocked();
        return;
    }
    impl_->PollMessages();
    const ULONGLONG now = GetTickCount64();
    if (now - impl_->lastPingTick >= 2000) {
        impl_->lastPingTick = now;
        for (size_t i = 0; i < kMaxRemotePeers; ++i) {
            if (impl_->conns[i].connected && impl_->conns[i].conn != k_HSteamNetConnection_Invalid) {
                impl_->SendControlPacketTo(impl_->conns[i].conn, ControlSubKind::Ping, now);
            }
        }
    }
}

bool P2PTransport::SendPlayerState(const PlayerStatePacket& state) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->steamReady) return false;
    if (!impl_->IsSteamStillAlive()) {
        impl_->ResetDeadSteamLocked();
        return false;
    }
    PlayerStatePacket pkt = state;
    pkt.seq = ++impl_->txSeq;
    pkt.senderSteamId = impl_->steam.localSteamId;
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodePlayerState(pkt);
    bool sentAny = false;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (!impl_->conns[i].connected || impl_->conns[i].conn == k_HSteamNetConnection_Invalid) continue;
        const EResult r = impl_->steam.sockets->SendMessageToConnection(
            impl_->conns[i].conn, bytes.data(), static_cast<uint32>(bytes.size()),
            k_nSteamNetworkingSend_UnreliableNoNagle, nullptr);
        if (r == k_EResultOK) sentAny = true;
    }
    if (sentAny) ++impl_->txPackets;
    return sentAny;
}

bool P2PTransport::SendEnemyBatch(const EnemyBatchPacket& batch) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->steamReady) return false;
    if (!impl_->IsSteamStillAlive()) {
        impl_->ResetDeadSteamLocked();
        return false;
    }
    EnemyBatchPacket pkt = batch;
    pkt.seq = ++impl_->txEnemySeq;
    pkt.senderSteamId = impl_->steam.localSteamId;
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodeEnemyBatch(pkt);
    bool sentAny = false;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (!impl_->conns[i].connected || impl_->conns[i].conn == k_HSteamNetConnection_Invalid) continue;
        const EResult r = impl_->steam.sockets->SendMessageToConnection(
            impl_->conns[i].conn, bytes.data(), static_cast<uint32>(bytes.size()),
            k_nSteamNetworkingSend_UnreliableNoNagle, nullptr);
        if (r == k_EResultOK) sentAny = true;
    }
    if (sentAny) ++impl_->txEnemyBatches;
    return sentAny;
}

bool P2PTransport::SendEnemyDamage(const EnemyDamagePacket& dmg) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->steamReady) return false;
    if (!impl_->IsSteamStillAlive()) {
        impl_->ResetDeadSteamLocked();
        return false;
    }
    EnemyDamagePacket pkt = dmg;
    pkt.seq = ++impl_->txDmgSeq;
    pkt.senderSteamId = impl_->steam.localSteamId;
    const auto bytes = EncodeEnemyDamage(pkt);
    bool sentAny = false;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (!impl_->conns[i].connected || impl_->conns[i].conn == k_HSteamNetConnection_Invalid) continue;
        const EResult r = impl_->steam.sockets->SendMessageToConnection(
            impl_->conns[i].conn, bytes.data(), static_cast<uint32>(bytes.size()),
            k_nSteamNetworkingSend_ReliableNoNagle, nullptr);
        if (r == k_EResultOK) sentAny = true;
    }
    if (sentAny) ++impl_->txEnemyDamages;
    return sentAny;
}

bool P2PTransport::SendStageSync(const StageSyncPacket& sync) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->steamReady) return false;
    if (!impl_->IsSteamStillAlive()) {
        impl_->ResetDeadSteamLocked();
        return false;
    }
    StageSyncPacket pkt = sync;
    pkt.seq = ++impl_->txStageSeq;
    pkt.senderSteamId = impl_->steam.localSteamId;
    pkt.timestampMs = GetTickCount64();
    const auto bytes = EncodeStageSync(pkt);
    bool sentAny = false;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (!impl_->conns[i].connected || impl_->conns[i].conn == k_HSteamNetConnection_Invalid) continue;
        const EResult r = impl_->steam.sockets->SendMessageToConnection(
            impl_->conns[i].conn, bytes.data(), static_cast<uint32>(bytes.size()),
            k_nSteamNetworkingSend_ReliableNoNagle, nullptr);
        if (r == k_EResultOK) sentAny = true;
    }
    return sentAny;
}

bool P2PTransport::SendWorldSignal(const WorldSignalPacket& sig) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->steamReady) return false;
    if (!impl_->IsSteamStillAlive()) {
        impl_->ResetDeadSteamLocked();
        return false;
    }
    WorldSignalPacket pkt = sig;
    pkt.seq = ++impl_->txWorldSigSeq;
    pkt.senderSteamId = impl_->steam.localSteamId;
    pkt.timestampMs = GetTickCount64();
    pkt.signalName[kMaxWorldSignalNameLen - 1] = '\0';
    if (pkt.signalName[0] == '\0') return false;
    const auto bytes = EncodeWorldSignal(pkt);
    bool sentAny = false;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (!impl_->conns[i].connected || impl_->conns[i].conn == k_HSteamNetConnection_Invalid) continue;
        const EResult r = impl_->steam.sockets->SendMessageToConnection(
            impl_->conns[i].conn, bytes.data(), static_cast<uint32>(bytes.size()),
            k_nSteamNetworkingSend_ReliableNoNagle, nullptr);
        if (r == k_EResultOK) sentAny = true;
    }
    return sentAny;
}

std::size_t P2PTransport::GetLatestRemoteStates(std::vector<PlayerStatePacket>& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    out.clear();
    for (const auto& kv : impl_->remoteStates) {
        if (out.size() >= kMaxRemotePeers) break;
        out.push_back(kv.second.pkt);
    }
    return out.size();
}

bool P2PTransport::TryGetLatestRemoteState(PlayerStatePacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->remoteStates.empty()) return false;
    out = impl_->remoteStates.begin()->second.pkt;
    return true;
}

bool P2PTransport::TryGetLatestRemoteEnemyBatch(EnemyBatchPacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->hasRemoteEnemyBatch) return false;
    out = impl_->latestRemoteEnemyBatch;
    return true;
}

bool P2PTransport::TryPopRemoteEnemyDamage(EnemyDamagePacket& out) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->rxDamageQueue.empty()) return false;
    out = impl_->rxDamageQueue.front();
    impl_->rxDamageQueue.pop_front();
    return true;
}

bool P2PTransport::TryGetLatestStageSync(StageSyncPacket& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (!impl_->hasStageSync) return false;
    out = impl_->latestStageSync;
    return true;
}

bool P2PTransport::TryPopRemoteWorldSignal(WorldSignalPacket& out) {
    std::lock_guard<std::mutex> lock(impl_->mu);
    if (impl_->rxWorldSigQueue.empty()) return false;
    out = impl_->rxWorldSigQueue.front();
    impl_->rxWorldSigQueue.pop_front();
    return true;
}

void P2PTransport::Disconnect() {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->CloseSessionLocked();
}

P2PStats P2PTransport::GetStats() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    P2PStats s{};
    s.steamReady = impl_->steamReady;
    s.listening = impl_->listenSocket != k_HSteamListenSocket_Invalid;
    s.connectedPeers = impl_->CountConnectedLocked();
    s.connected = s.connectedPeers > 0;
    s.isHost = impl_->isHost;
    for (size_t i = 0; i < kMaxRemotePeers; ++i) {
        if (impl_->conns[i].connected && impl_->conns[i].steamId) {
            s.peerSteamId = impl_->conns[i].steamId;
            break;
        }
    }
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