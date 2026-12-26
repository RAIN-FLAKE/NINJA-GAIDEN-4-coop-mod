#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "ng4coop/local_room.hpp"

#include "ng4coop/flow.hpp"
#include "ng4coop/log.hpp"

#include <cstdlib>
#include <string>
#include <vector>

namespace ng4coop {
namespace {

std::string Before(const std::string& s, char c) { return s.substr(0, s.find(c)); }

std::vector<std::string> SplitPipe(const std::string& s) {
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= s.size()) {
        size_t q = s.find('|', p);
        if (q == std::string::npos) q = s.size();
        out.push_back(s.substr(p, q - p));
        if (q == s.size()) break;
        p = q + 1;
    }
    return out;
}

unsigned short LocalPort() {
    wchar_t value[16]{};
    if (GetEnvironmentVariableW(L"NG4COOP_LOCAL_PORT", value, 15) > 0) {
        const int n = _wtoi(value);
        if (n > 0 && n <= 65535) return static_cast<unsigned short>(n);
    }
    return 47777;
}

unsigned short ParsePort(const std::string& input) {
    const size_t colon = input.rfind(':');
    std::string part = colon == std::string::npos ? input : input.substr(colon + 1);
    while (!part.empty() && (part.back() == '\r' || part.back() == '\n' || part.back() == ' ')) part.pop_back();
    if (part.empty()) return 0;
    for (char c : part) if (c < '0' || c > '9') return 0;
    const unsigned long n = std::strtoul(part.c_str(), nullptr, 10);
    return n > 0 && n <= 65535 ? static_cast<unsigned short>(n) : 0;
}

class LocalRoomBackend final : public RoomBackend {
public:
    ~LocalRoomBackend() override {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        if (wsaStarted_) WSACleanup();
    }

    bool IsLocalTest() const override { return true; }

    bool CreateRoom(FlowDirector& flow) override {
        if (state_ != State::Idle) { Notify("已经在本地房间中。"); return false; }
        if (!EnsureWsa()) return false;
        const unsigned short port = LocalPort();
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_ == INVALID_SOCKET) { Notify("本地测试：创建 UDP socket 失败。"); return false; }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (bind(socket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            closesocket(socket_);
            socket_ = INVALID_SOCKET;
            Notify("本地测试：端口 " + std::to_string(port) + " 已被占用或无法绑定。");
            return false;
        }
        u_long nonBlocking = 1;
        ioctlsocket(socket_, FIONBIO, &nonBlocking);
        state_ = State::Host;
        localId_ = "host";
        roomCode_ = "127.0.0.1:" + std::to_string(port);
        flow.CreateRoom("host", "本地房主");
        Notify("本地回环房间已创建：" + roomCode_ + "。打开第二个游戏窗口，在加入页从剪贴板加入。");
        return true;
    }

    bool JoinRoom(FlowDirector& flow, const std::string& lobbyId) override {
        if (state_ != State::Idle) { Notify("已经在本地房间中。"); return false; }
        const unsigned short port = ParsePort(lobbyId);
        if (port == 0) { Notify("本地房间码无效。应为 47777 或 127.0.0.1:47777。"); return false; }
        if (!EnsureWsa()) return false;
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_ == INVALID_SOCKET) { Notify("本地测试：创建 UDP socket 失败。"); return false; }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (connect(socket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            closesocket(socket_); socket_ = INVALID_SOCKET;
            Notify("本地测试：连接本地房主失败。");
            return false;
        }
        u_long nonBlocking = 1;
        ioctlsocket(socket_, FIONBIO, &nonBlocking);
        state_ = State::Guest;
        localId_ = "friend";
        roomCode_ = "127.0.0.1:" + std::to_string(port);
        flow.CreateRoom("host", "本地房主");
        flow.AddGuest("friend", "本地好友");
        Send("NG4L1|JOIN");
        lastRecvTick_ = GetTickCount64();
        Notify("已向本地房主 " + roomCode_ + " 发送加入请求。");
        return true;
    }

    void LeaveRoom(FlowDirector& flow) override {
        if (state_ == State::Guest) Send("NG4L1|LEAVE");
        if (socket_ != INVALID_SOCKET) { closesocket(socket_); socket_ = INVALID_SOCKET; }
        if (state_ != State::Idle) Notify("已离开本地回环房间。");
        state_ = State::Idle;
        localId_.clear(); roomCode_.clear(); peer_ = {};
        peerSet_ = false; lastPublished_.clear();
        hasPendingReady_ = hasPendingChar_ = hasPendingLoadout_ = false;
        pendingChar_.clear();
        flow.EndSession();
    }

    void Invite(FlowDirector& flow) override {
        (void)flow;
        Notify(roomCode_.empty() ? "先创建本地回环房间。" : "本地测试：复制房间码 " + roomCode_ + "，在另一窗口的加入页从剪贴板加入。");
    }

    void SetLocalReady(FlowDirector& flow, bool ready) override {
        if (state_ == State::Idle) return;
        if (!flow.SetReady(localId_, ready)) Notify(flow.LastError());
        if (state_ == State::Guest) { pendingReady_ = ready; hasPendingReady_ = true; }
    }
    void LocalChooseCharacter(FlowDirector& flow, const std::string& characterId) override {
        if (state_ == State::Idle) return;
        bool ok = false;
        if (flow.GetPhase() == Phase::StoryCharacterSelect) ok = flow.ConfirmStoryCharacter(localId_, characterId);
        else if (flow.GetPhase() == Phase::CharacterPreset) ok = flow.ChooseCharacter(localId_, characterId);
        else { Notify("当前阶段不能选本局角色。"); return; }
        if (!ok) Notify(flow.LastError());
        if (ok && state_ == State::Guest) { pendingChar_ = characterId; hasPendingChar_ = true; }
    }
    void LocalLoadoutDirty(FlowDirector& flow) override {
        if (state_ == State::Idle) return;
        if (!flow.MarkLoadoutDirty(localId_)) Notify(flow.LastError());
        else if (state_ == State::Guest) { pendingLoadout_ = false; hasPendingLoadout_ = true; }
    }
    void LocalLoadoutConfirmed(FlowDirector& flow) override {
        if (state_ == State::Idle) return;
        if (!flow.ConfirmLoadout(localId_)) Notify(flow.LastError());
        else if (state_ == State::Guest) { pendingLoadout_ = true; hasPendingLoadout_ = true; }
    }

    bool Tick(FlowDirector& flow) override {
        if (state_ == State::Host) return TickHost(flow);
        if (state_ == State::Guest) return TickGuest(flow);
        return false;
    }

    std::string LocalId() const override { return localId_; }
    std::string RoomCode() const override { return roomCode_; }
    std::string TakeNotice() override { std::string n = std::move(notice_); notice_.clear(); return n; }

private:
    enum class State { Idle, Host, Guest };

    bool EnsureWsa() {
        if (wsaStarted_) return true;
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) { Notify("本地测试：WSAStartup 失败。"); return false; }
        wsaStarted_ = true;
        return true;
    }
    void Notify(const std::string& s) { if (!s.empty()) notice_ += (notice_.empty() ? "" : "\n") + s; }

    void Send(const std::string& msg) {
        if (socket_ == INVALID_SOCKET) return;
        if (state_ == State::Host) {
            if (peerSet_) sendto(socket_, msg.data(), static_cast<int>(msg.size()), 0,
                                 reinterpret_cast<const sockaddr*>(&peer_), sizeof(peer_));
        } else {
            send(socket_, msg.data(), static_cast<int>(msg.size()), 0);
        }
    }

    bool TickHost(FlowDirector& flow) {
        bool changed = false;
        for (;;) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            char buffer[16384];
            const int n = recvfrom(socket_, buffer, sizeof(buffer) - 1, 0,
                                   reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) break;
            const std::string msg(buffer, static_cast<size_t>(n));
            if (msg == "NG4L1|JOIN") {
                peer_ = from; peerSet_ = true;
                if (!flow.FindMember("friend")) {
                    if (flow.GetPhase() == Phase::RoomWaiting && flow.AddGuest("friend", "本地好友")) changed = true;
                }
                SendSnapshot(flow);
                continue;
            }
            if (msg.rfind("NG4L1|STATE|", 0) == 0) {
                const auto p = SplitPipe(msg.substr(12));
                if (p.size() != 3) continue;
                const bool ready = !p[0].empty() && p[0][0] == '1';
                const bool loadout = !p[2].empty() && p[2][0] == '1';
                const std::string& charId = p[1];
                const MemberView* m = flow.FindMember("friend");
                if (!m) continue;
                if (flow.GetPhase() == Phase::RoomWaiting && m->ready != ready)
                    changed |= flow.SetReady("friend", ready);
                if (!charId.empty() && m->characterId != charId) {
                    if (flow.GetPhase() == Phase::StoryCharacterSelect)
                        changed |= flow.ConfirmStoryCharacter("friend", charId);
                    else if (flow.GetPhase() == Phase::CharacterPreset)
                        changed |= flow.ChooseCharacter("friend", charId);
                }
                m = flow.FindMember("friend");
                if (m && flow.GetPhase() == Phase::SortieSetup && m->loadoutConfirmed != loadout)
                    changed |= loadout ? flow.ConfirmLoadout("friend") : flow.MarkLoadoutDirty("friend");
                continue;
            }
            if (msg == "NG4L1|LEAVE") {
                flow.LeaveRoom("friend");
                peer_ = {}; peerSet_ = false; lastPublished_.clear();
                changed = true;
                Notify("本地好友已离开。");
                continue;
            }
        }
        if (peerSet_) SendSnapshot(flow);
        return changed;
    }

    void SendSnapshot(FlowDirector& flow) {
        const std::string snap = flow.SerializeState();
        if (snap != lastPublished_) lastPublished_ = snap;
        // Loopback UDP is cheap; send every tick so JOIN/reconnect gets state
        // without a separate acknowledgement protocol.
        Send("NG4L1|SNAP|" + snap);
    }

    bool TickGuest(FlowDirector& flow) {
        bool changed = false;
        char buffer[16384];
        for (;;) {
            const int n = recv(socket_, buffer, sizeof(buffer) - 1, 0);
            if (n <= 0) break;
            lastRecvTick_ = GetTickCount64();
            const std::string msg(buffer, static_cast<size_t>(n));
            if (msg.rfind("NG4L1|SNAP|", 0) == 0) {
                FlowDirector next;
                if (next.DeserializeState(msg.substr(11))) {
                    flow = std::move(next);
                    changed = true;
                }
            }
        }
        const MemberView* m = flow.FindMember("friend");
        if (m) {
            if (hasPendingReady_ && m->ready == pendingReady_) hasPendingReady_ = false;
            if (hasPendingChar_ && m->characterId == pendingChar_) hasPendingChar_ = false;
            if (hasPendingLoadout_ && m->loadoutConfirmed == pendingLoadout_) hasPendingLoadout_ = false;
            const bool sendReady = hasPendingReady_ ? pendingReady_ : m->ready;
            const std::string sendChar = hasPendingChar_ ? pendingChar_ : m->characterId;
            const bool sendLoadout = hasPendingLoadout_ ? pendingLoadout_ : m->loadoutConfirmed;
            const std::string state = std::string("NG4L1|STATE|") + (sendReady ? "1" : "0") + "|" +
                                      sendChar + "|" + (sendLoadout ? "1" : "0");
            Send(state);
        } else {
            // The host may still be on its initial one-member RoomWaiting
            // snapshot; re-announce until its snapshot includes our member.
            Send("NG4L1|JOIN");
        }
        if (GetTickCount64() - lastRecvTick_ > 8000) {
            Notify("本地房主 8 秒无响应，已退出本地房间。");
            if (socket_ != INVALID_SOCKET) { closesocket(socket_); socket_ = INVALID_SOCKET; }
            state_ = State::Idle; localId_.clear(); roomCode_.clear();
            flow.EndSession();
            return true;
        }
        return changed;
    }

    State state_ = State::Idle;
    SOCKET socket_ = INVALID_SOCKET;
    bool wsaStarted_ = false;
    sockaddr_in peer_{};
    bool peerSet_ = false;
    std::string localId_;
    std::string roomCode_;
    std::string lastPublished_;
    std::string notice_;
    ULONGLONG lastRecvTick_ = 0;
    bool hasPendingReady_ = false, pendingReady_ = false;
    bool hasPendingChar_ = false; std::string pendingChar_;
    bool hasPendingLoadout_ = false, pendingLoadout_ = false;
};

} // namespace

std::unique_ptr<RoomBackend> CreateLocalRoomBackend() { return std::make_unique<LocalRoomBackend>(); }

} // namespace ng4coop
