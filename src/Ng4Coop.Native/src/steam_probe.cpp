// B gate probe: native Steam lobby + native invite dialog + modern SteamNetworkingSockets P2P handshake.
// Run only with the Steamworks SDK 1.62 steam_api64.dll next to this executable.
// This is a test harness, not the in-game co-op mod.

#include <windows.h>

#include "ng4coop/log.hpp"
#include "ng4coop/protocol.hpp"

#include "steam/steam_api.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kDefaultVirtualPort = 42424;
std::atomic<unsigned long long> g_nonceCounter{0x4e4734434f4f5001ULL};

std::string Id64(CSteamID id) { return std::to_string(id.ConvertToUint64()); }

class Probe {
public:
    enum class Role { Host, Client };

    Probe(Role role, int port, int seconds, bool openInvite)
        : role_(role), port_(port), seconds_(seconds), openInvite_(openInvite) {
        nonce_ = g_nonceCounter.fetch_add(0x9e3779b97f4a7c15ULL);
    }

    ~Probe() { g_probe_ = nullptr; }

    int RunHost() {
        g_probe_ = this;
        if (!InitSteam()) return 1;
        auto* mm = SteamMatchmaking();
        auto* friends = SteamFriends();
        if (!mm || !friends) { std::printf("MM_OR_FRIENDS_UNAVAILABLE\n"); return 2; }
        std::printf("STAGE steam_init ok self=%s\n", Id64(SteamUser()->GetSteamID()).c_str());
        std::fflush(stdout);
        const ELobbyType lobbyType = openPublic_ ? k_ELobbyTypePublic : k_ELobbyTypeFriendsOnly;
        lobbyCreated_.Set(mm->CreateLobby(lobbyType, 2), this, &Probe::OnLobbyCreated);
        const auto createdDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!lobbyCallbackDone_ && std::chrono::steady_clock::now() < createdDeadline) {
            SteamAPI_RunCallbacks();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!lobbyOk_ || !lobby_.IsValid()) {
            std::printf("LOBBY_CREATE_FAILED result=%u callback=%d\n", static_cast<unsigned>(lobbyResult_),
                        lobbyCallbackDone_ ? 1 : 0);
            Cleanup();
            return 3;
        }
        lobby_ = CSteamID(lobby_.ConvertToUint64()); // keep explicit
        mm->SetLobbyData(lobby_, "ng4coop", "1");
        mm->SetLobbyData(lobby_, "protocol", "1");
        mm->SetLobbyData(lobby_, "build", "0.1.0-b1");
        friends->SetRichPresence("status", "NG4 Co-op handshake probe");
        const std::string connect = "+connect_lobby " + Id64(lobby_);
        friends->SetRichPresence("connect", connect.c_str());
        std::printf("STAGE lobby_created id=%s type=%s\n", Id64(lobby_).c_str(), openPublic_ ? "public" : "friends");
        std::fflush(stdout);

        sockets_ = SteamNetworkingSockets();
        if (!sockets_) { std::printf("SOCKETS_UNAVAILABLE\n"); Cleanup(); return 4; }
        if (SteamNetworkingUtils()) {
            SteamNetworkingUtils()->SetGlobalCallback_SteamNetConnectionStatusChanged(&Probe::OnConnectionStatus);
        }
        listen_ = sockets_->CreateListenSocketP2P(port_, 0, nullptr);
        if (listen_ == k_HSteamListenSocket_Invalid) {
            std::printf("LISTEN_SOCKET_FAILED port=%d\n", port_);
            Cleanup();
            return 5;
        }
        std::printf("STAGE listening port=%d\n", port_);
        std::fflush(stdout);
        if (openInvite_) {
            friends->ActivateGameOverlayInviteDialog(lobby_);
            std::printf("STAGE invite_overlay_requested; send a Steam friend invite or join lobby %s\n", Id64(lobby_).c_str());
            std::fflush(stdout);
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds_);
        while (!handshakeOk_ && std::chrono::steady_clock::now() < deadline) {
            Pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (forcedFailure_) break;
        }
        const bool ok = handshakeOk_;
        if (ok) {
            std::printf("HANDSHAKE_OK role=host peer=%llu nonce=%llu\n",
                        static_cast<unsigned long long>(peerSteamId_), static_cast<unsigned long long>(nonce_));
        } else {
            std::printf("HANDSHAKE_TIMEOUT role=host lobby=%s connected=%d\n", Id64(lobby_).c_str(), connected_ ? 1 : 0);
        }
        Cleanup();
        std::printf(ok ? "RESULT PASS\n" : "RESULT FAIL\n");
        std::fflush(stdout);
        return ok ? 0 : 6;
    }

    int RunClient(unsigned long long lobbyId) {
        g_probe_ = this;
        if (!InitSteam()) return 1;
        auto* mm = SteamMatchmaking();
        auto* friends = SteamFriends();
        if (!mm || !friends) { std::printf("MM_OR_FRIENDS_UNAVAILABLE\n"); return 2; }
        std::printf("STAGE steam_init ok self=%s\n", Id64(SteamUser()->GetSteamID()).c_str());
        lobby_ = CSteamID(lobbyId);
        lobbyEnter_.Set(mm->JoinLobby(lobby_), this, &Probe::OnLobbyEntered);
        std::printf("STAGE joining_lobby id=%llu\n", lobbyId);
        std::fflush(stdout);
        const auto joinDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
        while (!lobbyCallbackDone_ && std::chrono::steady_clock::now() < joinDeadline) {
            SteamAPI_RunCallbacks();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!lobbyOk_) {
            std::printf("LOBBY_JOIN_FAILED response=%u callback=%d\n", enterResponse_, lobbyCallbackDone_ ? 1 : 0);
            Cleanup();
            std::printf("RESULT FAIL\n");
            return 3;
        }
        std::printf("STAGE lobby_entered id=%s\n", Id64(lobby_).c_str());
        std::fflush(stdout);
        const CSteamID owner = mm->GetLobbyOwner(lobby_);
        if (!owner.IsValid() || owner.ConvertToUint64() == 0) { std::printf("LOBBY_OWNER_INVALID\n"); Cleanup(); return 4; }
        std::printf("STAGE lobby_owner=%s\n", Id64(owner).c_str());
        std::fflush(stdout);

        sockets_ = SteamNetworkingSockets();
        if (!sockets_) { std::printf("SOCKETS_UNAVAILABLE\n"); Cleanup(); return 5; }
        if (SteamNetworkingUtils()) {
            SteamNetworkingUtils()->SetGlobalCallback_SteamNetConnectionStatusChanged(&Probe::OnConnectionStatus);
        }
        SteamNetworkingIdentity identity{};
        identity.SetSteamID(owner);
        conn_ = sockets_->ConnectP2P(identity, port_, 0, nullptr);
        if (conn_ == k_HSteamNetConnection_Invalid) {
            std::printf("CONNECT_P2P_FAILED port=%d\n", port_);
            Cleanup();
            return 6;
        }
        std::printf("STAGE connecting_p2p owner=%s port=%d\n", Id64(owner).c_str(), port_);
        std::fflush(stdout);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds_);
        bool helloAttempted = false;
        while (!handshakeOk_ && std::chrono::steady_clock::now() < deadline) {
            Pump();
            if (IsConnected() && !helloAttempted) {
                helloAttempted = true;
                SendHello();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (forcedFailure_) break;
        }
        const bool ok = handshakeOk_;
        if (ok) {
            std::printf("HANDSHAKE_OK role=client host=%s nonce=%llu\n",
                        Id64(owner).c_str(), static_cast<unsigned long long>(nonce_));
        } else {
            std::printf("HANDSHAKE_TIMEOUT role=client lobby=%s connected=%d\n", Id64(lobby_).c_str(), connected_ ? 1 : 0);
        }
        Cleanup();
        std::printf(ok ? "RESULT PASS\n" : "RESULT FAIL\n");
        std::fflush(stdout);
        return ok ? 0 : 7;
    }

    void setOpenPublic(bool value) { openPublic_ = value; }

private:
    bool InitSteam() {
        SetEnvironmentVariableW(L"SteamAppId", L"2627260");
        SteamErrMsg err{};
        const ESteamAPIInitResult r = SteamAPI_InitEx(&err);
        if (r != k_ESteamAPIInitResult_OK) {
            std::printf("STEAM_INIT_FAILED code=%d message=%s\n", static_cast<int>(r), err);
            std::fflush(stdout);
            ng4coop::LogError(std::string("steam_init_failed code=") + std::to_string(static_cast<int>(r)) + " message=" + err);
            return false;
        }
        ng4coop::LogInfo("steam_init_ok");
        return true;
    }

    void Cleanup() {
        if (conn_ != k_HSteamNetConnection_Invalid && sockets_) {
            sockets_->CloseConnection(conn_, 0, "probe done", false);
        }
        if (listen_ != k_HSteamListenSocket_Invalid && sockets_) sockets_->CloseListenSocket(listen_);
        if (SteamFriends()) SteamFriends()->ClearRichPresence();
        if (sockets_) sockets_->RunCallbacks();
        SteamAPI_RunCallbacks();
        g_probe_ = nullptr;
        SteamAPI_Shutdown();
        sockets_ = nullptr;
    }

    void OnLobbyCreated(LobbyCreated_t* result, bool ioFailure) {
        lobbyCallbackDone_ = true;
        lobbyResult_ = result ? result->m_eResult : k_EResultFail;
        lobbyOk_ = !ioFailure && result && result->m_eResult == k_EResultOK;
        if (lobbyOk_) lobby_ = CSteamID(result->m_ulSteamIDLobby);
    }

    void OnLobbyEntered(LobbyEnter_t* result, bool ioFailure) {
        lobbyCallbackDone_ = true;
        enterResponse_ = result ? result->m_EChatRoomEnterResponse : 0;
        lobbyOk_ = !ioFailure && result && result->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess;
        if (lobbyOk_) lobby_ = CSteamID(result->m_ulSteamIDLobby);
    }

    static void OnConnectionStatus(SteamNetConnectionStatusChangedCallback_t* status) {
        if (g_probe_) g_probe_->HandleConnectionStatus(status);
    }

    void HandleConnectionStatus(SteamNetConnectionStatusChangedCallback_t* status) {
        const auto state = status->m_info.m_eState;
        if (role_ == Role::Host && state == k_ESteamNetworkingConnectionState_Connecting) {
            if (sockets_) {
                const EResult r = sockets_->AcceptConnection(status->m_hConn);
                std::printf("STAGE incoming_connection=%llu accept=%d\n",
                            static_cast<unsigned long long>(status->m_hConn), static_cast<int>(r));
                std::fflush(stdout);
            }
        }
        if (state == k_ESteamNetworkingConnectionState_Connected && conn_ == k_HSteamNetConnection_Invalid) {
            conn_ = status->m_hConn;
        }
        if (state == k_ESteamNetworkingConnectionState_ClosedByPeer || state == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
            forcedFailure_ = true;
            std::printf("STAGE connection_closed state=%d reason=%d\n", static_cast<int>(state), status->m_info.m_eEndReason);
            std::fflush(stdout);
        }
    }

    bool IsConnected() {
        if (conn_ == k_HSteamNetConnection_Invalid || !sockets_) return false;
        SteamNetConnectionInfo_t info{};
        if (!sockets_->GetConnectionInfo(conn_, &info)) return false;
        const bool connected = info.m_eState == k_ESteamNetworkingConnectionState_Connected;
        if (connected && !connected_) {
            connected_ = true;
            peerSteamId_ = info.m_identityRemote.GetSteamID64();
            std::printf("STAGE p2p_connected peer=%llu\n", static_cast<unsigned long long>(peerSteamId_));
            std::fflush(stdout);
            ng4coop::LogInfo("p2p_connected peer=" + std::to_string(peerSteamId_));
        }
        return connected;
    }

    void SendHello() {
        ng4coop::ProbeMessage hello{};
        hello.kind = 1;
        hello.senderSteamId = SteamUser()->GetSteamID().ConvertToUint64();
        hello.nonce = nonce_;
        hello.processId = GetCurrentProcessId();
        const auto bytes = ng4coop::EncodeProbeMessage(hello);
        int64 out = 0;
        const EResult r = sockets_->SendMessageToConnection(conn_, bytes.data(), static_cast<uint32>(bytes.size()),
                                                            k_nSteamNetworkingSend_Reliable, &out);
        std::printf("STAGE sent_hello result=%d nonce=%llu\n", static_cast<int>(r), static_cast<unsigned long long>(nonce_));
        std::fflush(stdout);
        ng4coop::LogInfo("sent_hello result=" + std::to_string(static_cast<int>(r)));
    }

    void SendWelcome() {
        ng4coop::ProbeMessage welcome{};
        welcome.kind = 2;
        welcome.senderSteamId = SteamUser()->GetSteamID().ConvertToUint64();
        welcome.nonce = nonce_;
        welcome.processId = GetCurrentProcessId();
        const auto bytes = ng4coop::EncodeProbeMessage(welcome);
        int64 out = 0;
        const EResult r = sockets_->SendMessageToConnection(conn_, bytes.data(), static_cast<uint32>(bytes.size()),
                                                            k_nSteamNetworkingSend_Reliable, &out);
        std::printf("STAGE sent_welcome result=%d\n", static_cast<int>(r));
        std::fflush(stdout);
        if (r == k_EResultOK) handshakeOk_ = true;
        ng4coop::LogInfo("sent_welcome result=" + std::to_string(static_cast<int>(r)));
    }

    void PollMessages() {
        if (conn_ == k_HSteamNetConnection_Invalid || !sockets_) return;
        SteamNetworkingMessage_t* messages[16]{};
        const int count = sockets_->ReceiveMessagesOnConnection(conn_, messages, 16);
        for (int i = 0; i < count; ++i) {
            auto* message = messages[i];
            const auto decoded = ng4coop::DecodeProbeMessage(message->GetData(), message->GetSize());
            if (!decoded) {
                std::printf("WARN bad_packet bytes=%d\n", message->GetSize());
                std::fflush(stdout);
            } else if (role_ == Role::Host && decoded->kind == 1) {
                peerSteamId_ = decoded->senderSteamId;
                std::printf("STAGE received_hello peer=%llu nonce=%llu\n",
                            static_cast<unsigned long long>(decoded->senderSteamId),
                            static_cast<unsigned long long>(decoded->nonce));
                std::fflush(stdout);
                SendWelcome();
            } else if (role_ == Role::Client && decoded->kind == 2) {
                const bool match = decoded->nonce == nonce_;
                std::printf("STAGE received_welcome nonce=%llu match=%d\n",
                            static_cast<unsigned long long>(decoded->nonce), match ? 1 : 0);
                std::fflush(stdout);
                if (match) handshakeOk_ = true;
            }
            message->Release();
        }
    }

    void Pump() {
        SteamAPI_RunCallbacks();
        if (sockets_) {
            sockets_->RunCallbacks();
            IsConnected();
            PollMessages();
        }
    }

    Role role_;
    int port_;
    int seconds_;
    bool openInvite_;
    bool openPublic_ = false;
    bool lobbyCallbackDone_ = false;
    bool lobbyOk_ = false;
    bool connected_ = false;
    bool helloAttempted_ = false;
    bool handshakeOk_ = false;
    bool forcedFailure_ = false;
    unsigned int lobbyResult_ = 0;
    unsigned int enterResponse_ = 0;
    unsigned long long nonce_ = 0;
    unsigned long long peerSteamId_ = 0;
    CSteamID lobby_{};
    ISteamNetworkingSockets* sockets_ = nullptr;
    HSteamListenSocket listen_ = k_HSteamListenSocket_Invalid;
    HSteamNetConnection conn_ = k_HSteamNetConnection_Invalid;
    CCallResult<Probe, LobbyCreated_t> lobbyCreated_;
    CCallResult<Probe, LobbyEnter_t> lobbyEnter_;
    static inline Probe* g_probe_ = nullptr;
};

std::vector<std::string> Arguments() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> out;
    for (int i = 0; i < argc; ++i) out.push_back(ng4coop::WideToUtf8(argv[i]));
    if (argv) LocalFree(argv);
    return out;
}

int SelfCheck() {
    ng4coop::ProbeMessage m{};
    m.kind = 1;
    m.senderSteamId = 123456789;
    m.nonce = 0xABCDEFULL;
    const auto b = ng4coop::EncodeProbeMessage(m);
    const auto d = ng4coop::DecodeProbeMessage(b.data(), b.size());
    if (!d || d->kind != 1 || d->nonce != m.nonce) { std::printf("SELFCHECK_FAIL\n"); return 1; }
    std::printf("SELFCHECK_OK protocol=1 packet_bytes=%zu role_default=HOST\n", b.size());
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    const std::wstring data = ng4coop::ResolveDataDirectory(nullptr);
    ng4coop::LogScope log(data, L"steam_probe", L"STEAM_PROBE");

    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) args.push_back(ng4coop::WideToUtf8(argv[i]));
    if (args.size() < 2) {
        std::printf("NG4 Co-op Steam probe 0.1.0-b1 (SDK 1.62)\n");
        std::printf("usage: steam_probe selfcheck\n");
        std::printf("       steam_probe host [--seconds 90] [--port 42424] [--public] [--no-open-invite]\n");
        std::printf("       steam_probe join <lobby-id> [--seconds 45] [--port 42424]\n");
        return 0;
    }
    int seconds = 90;
    int port = kDefaultVirtualPort;
    bool publicLobby = false;
    bool openInvite = true;
    for (size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--seconds" && i + 1 < args.size()) seconds = std::atoi(args[++i].c_str());
        else if (args[i] == "--port" && i + 1 < args.size()) port = std::atoi(args[++i].c_str());
        else if (args[i] == "--public") publicLobby = true;
        else if (args[i] == "--no-open-invite") openInvite = false;
    }
    if (seconds < 1) seconds = 1;
    if (port < 1 || port > 65535) { std::printf("INVALID_PORT\n"); return 2; }

    if (args[1] == "selfcheck") return SelfCheck();
    if (args[1] == "host") {
        Probe probe(Probe::Role::Host, port, seconds, openInvite);
        probe.setOpenPublic(publicLobby);
        return probe.RunHost();
    }
    if (args[1] == "join" && args.size() >= 3) {
        char* end = nullptr;
        const unsigned long long lobbyId = std::strtoull(args[2].c_str(), &end, 10);
        if (!end || *end != '\0' || lobbyId == 0) { std::printf("INVALID_LOBBY_ID\n"); return 2; }
        Probe probe(Probe::Role::Client, port, seconds, false);
        return probe.RunClient(lobbyId);
    }
    std::printf("UNKNOWN_COMMAND\n");
    return 2;
}
