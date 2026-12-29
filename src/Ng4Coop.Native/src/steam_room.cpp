#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "ng4coop/steam_room.hpp"

#include "ng4coop/flow.hpp"
#include "ng4coop/log.hpp"
#include "steam/steam_api.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace ng4coop {
namespace {

std::string SafeStr(const char* value) { return value ? std::string(value) : std::string(); }

std::string SteamIdString(CSteamID id) { return std::to_string(id.ConvertToUint64()); }

CSteamID ParseSteamId(const std::string& text) {
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text.c_str(), &end, 10);
    if (!end || *end != '\0' || value == 0) return CSteamID();
    return CSteamID(value);
}

// "+connect_lobby 109775..." is the Steam rich-presence value. Also allow a
// bare numeric lobby id from the clipboard / command line.
bool ExtractLobbyId(const char* text, std::string& out) {
    if (!text) return false;
    const std::string s(text);
    const std::string marker = "+connect_lobby";
    size_t at = s.find(marker);
    size_t pos = at == std::string::npos ? 0 : at + marker.size();
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    const size_t start = pos;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
    if (pos == start) return false;
    if (at == std::string::npos && pos != s.size()) return false; // bare input must be all digits
    out = s.substr(start, pos - start);
    return true;
}

bool ExtractLobbyIdFromCommandLine(std::string& out) {
    const std::wstring line = GetCommandLineW() ? GetCommandLineW() : L"";
    const std::wstring marker = L"+connect_lobby";
    size_t at = line.find(marker);
    if (at == std::wstring::npos) at = line.find(L"+connect_lobby"); // exact is checked above
    if (at == std::wstring::npos) return false;
    size_t pos = at + marker.size();
    while (pos < line.size() && (line[pos] == L' ' || line[pos] == L'\t' || line[pos] == L'"')) ++pos;
    std::wstring digits;
    while (pos < line.size() && line[pos] >= L'0' && line[pos] <= L'9') digits.push_back(line[pos++]);
    if (digits.empty()) return false;
    out.clear();
    for (wchar_t c : digits) out.push_back(static_cast<char>(c));
    return true;
}

std::string MakeCounterValue(bool flag, unsigned& counter) {
    return std::string(flag ? "1" : "0") + "|" + std::to_string(++counter);
}

std::string MakeCounterValue(const std::string& value, unsigned& counter) {
    return value + "|" + std::to_string(++counter);
}

std::string BeforeBar(const std::string& value) {
    const size_t at = value.find('|');
    return at == std::string::npos ? value : value.substr(0, at);
}

class SteamRoomBackend final : public RoomBackend {
public:
    ~SteamRoomBackend() override {
        // Best effort only. Do not call Steam after its API has shut down.
        std::lock_guard<std::recursive_mutex> lock(mu_);
        if (steamResolved_ && (state_ == State::Host || state_ == State::Guest) && lobby_.IsValid()) {
            if (state_ == State::Host) mm_->SetLobbyData(lobby_, "ng4closed", "1");
            mm_->LeaveLobby(lobby_);
        }
        joinRequested_.reset();
    }

    bool CreateRoom(FlowDirector& flow) override;
    bool JoinRoom(FlowDirector& flow, const std::string& lobbyId) override;
    void LeaveRoom(FlowDirector& flow) override;
    void Invite(FlowDirector& flow) override;
    void SetLocalReady(FlowDirector& flow, bool ready) override;
    void LocalChooseCharacter(FlowDirector& flow, const std::string& characterId) override;
    void LocalLoadoutDirty(FlowDirector& flow) override;
    void LocalLoadoutConfirmed(FlowDirector& flow) override;
    bool Tick(FlowDirector& flow) override;
    std::string LocalId() const override { std::lock_guard<std::recursive_mutex> lock(mu_); return localId_; }
    std::string RoomCode() const override { std::lock_guard<std::recursive_mutex> lock(mu_); return roomCode_; }
    std::string TakeNotice() override;
    bool InActiveRoom() const override {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        return (state_ == State::Host || state_ == State::Guest) && lobby_.IsValid();
    }
    bool IsHost() const override {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        return state_ == State::Host && lobby_.IsValid();
    }
    std::uint64_t HostSteamId() const override {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        if (state_ == State::Host) return mySteamId_.ConvertToUint64();
        if (state_ == State::Guest) return host_.ConvertToUint64();
        return 0;
    }
    std::vector<std::uint64_t> PeerSteamIds() const override {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        std::vector<std::uint64_t> peers;
        if (!steamResolved_ || !mm_ || !flatGetLobbyMemberByIndex_ ||
            (state_ != State::Host && state_ != State::Guest) || !lobby_.IsValid()) {
            return peers;
        }
        const uint64_t self = mySteamId_.ConvertToUint64();
        const int count = mm_->GetNumLobbyMembers(lobby_);
        for (int i = 0; i < count; ++i) {
            const uint64_t member = flatGetLobbyMemberByIndex_(mm_, lobby_.ConvertToUint64(), i);
            if (member && member != self) peers.push_back(member);
        }
        return peers;
    }

private:
    enum class State { Idle, Creating, Joining, Host, Guest };

    void Notify(const std::string& message) {
        if (!message.empty()) notices_.push_back(message);
        if (notices_.size() > 8) notices_.erase(notices_.begin());
    }

    bool EnsureSteamResolved();
    void OnLobbyCreated(LobbyCreated_t* result, bool ioFailure);
    void OnLobbyEntered(LobbyEnter_t* result, bool ioFailure);
    void OnJoinRequested(GameRichPresenceJoinRequested_t* result);
    void OnLobbyJoinRequested(GameLobbyJoinRequested_t* result);

    bool BeginJoin(FlowDirector& flow, const std::string& lobbyId);
    bool PumpHost(FlowDirector& flow);
    bool PumpGuest(FlowDirector& flow);
    void ResetToIdle(FlowDirector& flow);
    void WriteMemberData(const char* key, const std::string& value);

    mutable std::recursive_mutex mu_;
    State state_ = State::Idle;
    bool steamResolved_ = false;
    bool commandLineChecked_ = false;
    ISteamMatchmaking* mm_ = nullptr;
    ISteamFriends* friends_ = nullptr;
    ISteamUser* user_ = nullptr;
    // These flat Steam API wrappers return uint64 (not CSteamID). The build
    // uses clang's GNU Windows target while steam_api64 is MSVC-built; using
    // the flat uint64 signatures for the three CSteamID-returning methods
    // avoids struct-return ABI ambiguity seen in the standalone selftest.
    uint64_t (*flatGetSteamId_)(ISteamUser*) = nullptr;
    uint64_t (*flatGetLobbyOwner_)(ISteamMatchmaking*, uint64_t) = nullptr;
    uint64_t (*flatGetLobbyMemberByIndex_)(ISteamMatchmaking*, uint64_t, int) = nullptr;
    const char* (*flatGetPersonaName_)(ISteamFriends*) = nullptr;
    const char* (*flatGetFriendPersonaName_)(ISteamFriends*, uint64_t) = nullptr;
    bool (*flatSetRichPresence_)(ISteamFriends*, const char*, const char*) = nullptr;
    void (*flatInviteDialog_)(ISteamFriends*, uint64_t) = nullptr;
    CSteamID mySteamId_{};
    CSteamID lobby_{};
    CSteamID host_{};
    std::string myName_;
    std::string localId_;
    std::string roomCode_;
    std::vector<std::string> notices_;

    bool createdCallbackPending_ = false;
    bool createdOk_ = false;
    CSteamID createdLobby_{};
    bool enteredCallbackPending_ = false;
    bool enteredOk_ = false;
    CSteamID enteredLobby_{};
    std::string pendingJoinRequest_;

    CCallResult<SteamRoomBackend, LobbyCreated_t> createdCall_;
    CCallResult<SteamRoomBackend, LobbyEnter_t> enteredCall_;
    std::unique_ptr<CCallback<SteamRoomBackend, GameRichPresenceJoinRequested_t, false>> joinRequested_;
    std::unique_ptr<CCallback<SteamRoomBackend, GameLobbyJoinRequested_t, false>> lobbyJoinRequested_;

    std::map<std::string, std::string> seenReady_;
    std::map<std::string, std::string> seenChar_;
    std::map<std::string, std::string> seenLoadout_;
    std::string lastPublishedFlow_;
    std::string lastAppliedFlow_;
    unsigned actionCounter_ = 1;
    int resolveAttempts_ = 0;
};

bool SteamRoomBackend::EnsureSteamResolved() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (steamResolved_) return true;
    auto fail = [&](const std::string& reason) {
        ++resolveAttempts_;
        if (resolveAttempts_ <= 3 || resolveAttempts_ % 80 == 0) {
            LogWarn("steam_room.resolve_fail reason=" + reason + " attempt=" + std::to_string(resolveAttempts_));
        }
        return false;
    };
    HMODULE module = GetModuleHandleW(L"steam_api64.dll");
    if (!module) return fail("no_module");
    // Do not touch the context-caching interfaces accessors before the game
    // has initialized Steam. In a real game they returned null for all three
    // interfaces and stayed null (a poisoned accessor cache), which made the
    // Create Room button do nothing. GetHSteamUser is a plain global read and
    // is 0 until the game's SteamAPI_Init has run.
    auto getHSteamUser = reinterpret_cast<unsigned (*)()>(GetProcAddress(module, "SteamAPI_GetHSteamUser"));
    if (!getHSteamUser || getHSteamUser() == 0) return fail("steam_not_initialized");
    using MmAccessor = ISteamMatchmaking* (*)();
    using FriendsAccessor = ISteamFriends* (*)();
    using UserAccessor = ISteamUser* (*)();
    auto mmAccessor = reinterpret_cast<MmAccessor>(GetProcAddress(module, "SteamAPI_SteamMatchmaking_v009"));
    auto friendsAccessor = reinterpret_cast<FriendsAccessor>(GetProcAddress(module, "SteamAPI_SteamFriends_v017"));
    if (!friendsAccessor) friendsAccessor = reinterpret_cast<FriendsAccessor>(GetProcAddress(module, "SteamAPI_SteamFriends_v018"));
    auto userAccessor = reinterpret_cast<UserAccessor>(GetProcAddress(module, "SteamAPI_SteamUser_v023"));
    if (!mmAccessor || !friendsAccessor || !userAccessor) return fail("missing_accessor");
    auto getSteamId = reinterpret_cast<uint64_t (*)(ISteamUser*)>(GetProcAddress(module, "SteamAPI_ISteamUser_GetSteamID"));
    auto getLobbyOwner = reinterpret_cast<uint64_t (*)(ISteamMatchmaking*, uint64_t)>(
        GetProcAddress(module, "SteamAPI_ISteamMatchmaking_GetLobbyOwner"));
    auto getLobbyMember = reinterpret_cast<uint64_t (*)(ISteamMatchmaking*, uint64_t, int)>(
        GetProcAddress(module, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex"));
    auto getPersonaName = reinterpret_cast<const char* (*)(ISteamFriends*)>(
        GetProcAddress(module, "SteamAPI_ISteamFriends_GetPersonaName"));
    auto getFriendPersonaName = reinterpret_cast<const char* (*)(ISteamFriends*, uint64_t)>(
        GetProcAddress(module, "SteamAPI_ISteamFriends_GetFriendPersonaName"));
    auto setRichPresence = reinterpret_cast<bool (*)(ISteamFriends*, const char*, const char*)>(
        GetProcAddress(module, "SteamAPI_ISteamFriends_SetRichPresence"));
    auto inviteDialog = reinterpret_cast<void (*)(ISteamFriends*, uint64_t)>(
        GetProcAddress(module, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog"));
    if (!getSteamId || !getLobbyOwner || !getLobbyMember || !getPersonaName || !getFriendPersonaName ||
        !setRichPresence || !inviteDialog) return fail("missing_flat_export");
    ISteamMatchmaking* mm = mmAccessor();
    ISteamFriends* friends = friendsAccessor();
    ISteamUser* user = userAccessor();
    if (!mm || !friends || !user) return fail("null_interface mm=" + std::to_string(mm != nullptr) +
                                              " friends=" + std::to_string(friends != nullptr) +
                                              " user=" + std::to_string(user != nullptr));
    const uint64_t me = getSteamId(user);
    if (me == 0) return fail("steamid_zero user=" + std::to_string(reinterpret_cast<std::uintptr_t>(user)));
    mm_ = mm;
    friends_ = friends;
    user_ = user;
    mySteamId_ = CSteamID(me);
    flatGetSteamId_ = getSteamId;
    flatGetLobbyOwner_ = getLobbyOwner;
    flatGetLobbyMemberByIndex_ = getLobbyMember;
    flatGetPersonaName_ = getPersonaName;
    flatGetFriendPersonaName_ = getFriendPersonaName;
    flatSetRichPresence_ = setRichPresence;
    flatInviteDialog_ = inviteDialog;
    myName_ = SafeStr(flatGetPersonaName_(friends_));
    if (myName_.empty()) myName_ = "Player";
    steamResolved_ = true;
    joinRequested_ = std::make_unique<CCallback<SteamRoomBackend, GameRichPresenceJoinRequested_t, false>>(
        this, &SteamRoomBackend::OnJoinRequested);
    // The native "invite a friend to this lobby" dialog (ActivateGameOverlayInviteDialog)
    // delivers GameLobbyJoinRequested_t, NOT GameRichPresenceJoinRequested_t.
    // This was the missing path: accepting an invite did nothing while pasting the
    // lobby ID worked via JoinRoom.
    lobbyJoinRequested_ = std::make_unique<CCallback<SteamRoomBackend, GameLobbyJoinRequested_t, false>>(
        this, &SteamRoomBackend::OnLobbyJoinRequested);
    if (!commandLineChecked_) {
        commandLineChecked_ = true;
        std::string fromCommandLine;
        if (ExtractLobbyIdFromCommandLine(fromCommandLine)) pendingJoinRequest_ = fromCommandLine;
    }
    LogInfo("steam_room.ready user=" + SteamIdString(mySteamId_) + " name=" + myName_);
    return true;
}

void SteamRoomBackend::OnLobbyCreated(LobbyCreated_t* result, bool ioFailure) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    createdCallbackPending_ = true;
    createdOk_ = !ioFailure && result && result->m_eResult == k_EResultOK;
    if (createdOk_) createdLobby_ = CSteamID(result->m_ulSteamIDLobby);
    LogInfo(std::string("steam_room.lobby_created ") + (createdOk_ ? "ok" : "failed") +
            (result ? " result=" + std::to_string(static_cast<int>(result->m_eResult)) : ""));
}

void SteamRoomBackend::OnLobbyEntered(LobbyEnter_t* result, bool ioFailure) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    enteredCallbackPending_ = true;
    enteredOk_ = !ioFailure && result && result->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess;
    if (result) enteredLobby_ = CSteamID(result->m_ulSteamIDLobby);
    LogInfo(std::string("steam_room.lobby_entered ") + (enteredOk_ ? "ok" : "failed"));
}

void SteamRoomBackend::OnJoinRequested(GameRichPresenceJoinRequested_t* result) {
    if (!result) return;
    std::string lobbyId;
    if (!ExtractLobbyId(result->m_rgchConnect, lobbyId)) return;
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Idle) return;
    pendingJoinRequest_ = lobbyId;
    Notify("收到 Steam 好友加入请求，正在进入房间…");
    LogInfo("steam_room.join_requested id=" + lobbyId);
}

void SteamRoomBackend::OnLobbyJoinRequested(GameLobbyJoinRequested_t* result) {
    if (!result) return;
    const uint64_t lobby = result->m_steamIDLobby.ConvertToUint64();
    if (!lobby) return;
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Idle) return;
    pendingJoinRequest_ = std::to_string(lobby);
    Notify("收到 Steam 好友邀请，正在进入房间…");
    LogInfo("steam_room.lobby_join_requested id=" + pendingJoinRequest_);
}

bool SteamRoomBackend::CreateRoom(FlowDirector& flow) {
    (void)flow;
    LogInfo("steam_room.create_requested");
    if (!EnsureSteamResolved()) {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        Notify("Steam 尚未就绪，请等游戏完成初始化后再创建房间。");
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Idle) { Notify("已经在房间或正在连接。"); return false; }
    const SteamAPICall_t call = mm_->CreateLobby(k_ELobbyTypeFriendsOnly, 4);
    if (!call) { Notify("调用 Steam CreateLobby 失败。"); return false; }
    state_ = State::Creating;
    createdCallbackPending_ = false;
    createdOk_ = false;
    createdCall_.Set(call, this, &SteamRoomBackend::OnLobbyCreated);
    Notify("正在创建 Steam 好友房间…");
    return true;
}

bool SteamRoomBackend::BeginJoin(FlowDirector& flow, const std::string& lobbyId) {
    (void)flow;
    if (!EnsureSteamResolved()) return false;
    unsigned long long idValue = 0;
    for (char c : lobbyId) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        if (idValue > 100000000000000000ULL) return false;
        idValue = idValue * 10 + static_cast<unsigned>(c - '0');
    }
    if (idValue == 0) return false;
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Idle) { Notify("已经在房间或正在连接。"); return false; }
    state_ = State::Joining;
    enteredCallbackPending_ = false;
    enteredOk_ = false;
    const SteamAPICall_t call = mm_->JoinLobby(CSteamID(idValue));
    if (!call) { state_ = State::Idle; Notify("调用 Steam JoinLobby 失败。"); return false; }
    roomCode_ = lobbyId;
    enteredCall_.Set(call, this, &SteamRoomBackend::OnLobbyEntered);
    Notify("正在加入 Steam 房间 " + lobbyId + " …");
    return true;
}

bool SteamRoomBackend::JoinRoom(FlowDirector& flow, const std::string& lobbyId) {
    std::string extracted;
    if (!ExtractLobbyId(lobbyId.c_str(), extracted) || !BeginJoin(flow, extracted)) {
        std::lock_guard<std::recursive_mutex> lock(mu_);
        if (state_ == State::Idle) Notify("房间 ID 无效。请从好友处复制 64 位 Lobby ID。");
        return false;
    }
    return true;
}

void SteamRoomBackend::ResetToIdle(FlowDirector& flow) {
    state_ = State::Idle;
    lobby_ = CSteamID();
    host_ = CSteamID();
    localId_.clear();
    roomCode_.clear();
    lastPublishedFlow_.clear();
    lastAppliedFlow_.clear();
    seenReady_.clear();
    seenChar_.clear();
    seenLoadout_.clear();
    createdCallbackPending_ = false;
    enteredCallbackPending_ = false;
    flow.EndSession();
}

void SteamRoomBackend::LeaveRoom(FlowDirector& flow) {
    if (!EnsureSteamResolved()) return;
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host && state_ != State::Guest) {
        state_ = State::Idle;
        Notify("当前不在 Steam 房间中。");
        return;
    }
    if (state_ == State::Host && lobby_.IsValid()) mm_->SetLobbyData(lobby_, "ng4closed", "1");
    if (lobby_.IsValid()) mm_->LeaveLobby(lobby_);
    if (state_ == State::Host) Notify("房主已离开，房间已关闭。");
    else Notify("已离开 Steam 房间。");
    ResetToIdle(flow);
}

void SteamRoomBackend::Invite(FlowDirector& flow) {
    (void)flow;
    if (!EnsureSteamResolved()) { std::lock_guard<std::recursive_mutex> lock(mu_); Notify("Steam 尚未就绪。"); return; }
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host || !lobby_.IsValid()) { Notify("只有房主可以邀请好友。"); return; }
    // Rich presence is the connect string Steam sends back as
    // GameRichPresenceJoinRequested_t when a friend accepts the invitation.
    flatSetRichPresence_(friends_, "connect", ("+connect_lobby " + roomCode_).c_str());
    flatInviteDialog_(friends_, lobby_.ConvertToUint64());
    Notify("已请求 Steam 原生好友邀请框。");
    LogInfo("steam_room.invite_overlay_requested lobby=" + roomCode_);
}

void SteamRoomBackend::WriteMemberData(const char* key, const std::string& value) {
    if (lobby_.IsValid() && mm_) mm_->SetLobbyMemberData(lobby_, key, value.c_str());
}

void SteamRoomBackend::SetLocalReady(FlowDirector& flow, bool ready) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host && state_ != State::Guest) return;
    if (!flow.SetReady(localId_, ready)) { Notify(flow.LastError()); return; }
    if (state_ == State::Guest) WriteMemberData("ng4ready", MakeCounterValue(ready, actionCounter_));
}

void SteamRoomBackend::LocalChooseCharacter(FlowDirector& flow, const std::string& characterId) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host && state_ != State::Guest) return;
    bool ok = false;
    if (flow.GetPhase() == Phase::RoomWaiting) ok = flow.SetLobbyCharacter(localId_, characterId);
    else if (flow.GetPhase() == Phase::StoryCharacterSelect) ok = flow.ConfirmStoryCharacter(localId_, characterId);
    else if (flow.GetPhase() == Phase::CharacterPreset) ok = flow.ChooseCharacter(localId_, characterId);
    else { Notify("当前阶段不能选择本局角色。"); return; }
    if (!ok) { Notify(flow.LastError()); return; }
    if (state_ == State::Guest) WriteMemberData("ng4char", MakeCounterValue(characterId, actionCounter_));
}

void SteamRoomBackend::LocalLoadoutDirty(FlowDirector& flow) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host && state_ != State::Guest) return;
    if (!flow.MarkLoadoutDirty(localId_)) { Notify(flow.LastError()); return; }
    if (state_ == State::Guest) WriteMemberData("ng4loadout", MakeCounterValue(false, actionCounter_));
}

void SteamRoomBackend::LocalLoadoutConfirmed(FlowDirector& flow) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (state_ != State::Host && state_ != State::Guest) return;
    if (!flow.ConfirmLoadout(localId_)) { Notify(flow.LastError()); return; }
    if (state_ == State::Guest) WriteMemberData("ng4loadout", MakeCounterValue(true, actionCounter_));
}

bool SteamRoomBackend::PumpHost(FlowDirector& flow) {
    bool changed = false;
    if (!mm_ || !lobby_.IsValid()) return false;
    const int count = mm_->GetNumLobbyMembers(lobby_);
    std::set<std::string> live;
    for (int i = 0; i < count; ++i) {
        const uint64_t member = flatGetLobbyMemberByIndex_(mm_, lobby_.ConvertToUint64(), i);
        if (member == 0 || member == mySteamId_.ConvertToUint64()) continue;
        live.insert(std::to_string(member));
    }
    for (const auto& m : flow.Snapshot()) {
        if (m.isHost || live.count(m.id)) continue;
        if (flow.LeaveRoom(m.id)) changed = true;
        seenReady_.erase(m.id);
        seenChar_.erase(m.id);
        seenLoadout_.erase(m.id);
    }
    for (const auto& id : live) {
        if (flow.FindMember(id)) continue;
        if (flow.GetPhase() != Phase::RoomWaiting) continue; // MVP: only add new guests while waiting
        std::string name = SafeStr(flatGetFriendPersonaName_(friends_, ParseSteamId(id).ConvertToUint64()));
        if (name.empty()) name = "好友";
        if (flow.AddGuest(id, name)) changed = true;
    }
    for (const auto& m : flow.Snapshot()) {
        if (m.isHost) continue;
        const CSteamID sid = ParseSteamId(m.id);
        if (!sid.IsValid()) continue;
        const std::string ready = SafeStr(mm_->GetLobbyMemberData(lobby_, sid, "ng4ready"));
        if (!seenReady_.count(m.id) || seenReady_[m.id] != ready) {
            seenReady_[m.id] = ready;
            if (!ready.empty() && flow.GetPhase() == Phase::RoomWaiting) {
                if (flow.SetReady(m.id, ready[0] == '1')) changed = true;
            }
        }
        const std::string choice = SafeStr(mm_->GetLobbyMemberData(lobby_, sid, "ng4char"));
        if (!seenChar_.count(m.id) || seenChar_[m.id] != choice) {
            seenChar_[m.id] = choice;
            const std::string characterId = BeforeBar(choice);
            if (!characterId.empty()) {
                bool ok = false;
                if (flow.GetPhase() == Phase::RoomWaiting) ok = flow.SetLobbyCharacter(m.id, characterId);
                else if (flow.GetPhase() == Phase::StoryCharacterSelect) ok = flow.ConfirmStoryCharacter(m.id, characterId);
                else if (flow.GetPhase() == Phase::CharacterPreset) ok = flow.ChooseCharacter(m.id, characterId);
                if (ok) changed = true;
            }
        }
        const std::string loadout = SafeStr(mm_->GetLobbyMemberData(lobby_, sid, "ng4loadout"));
        if (!seenLoadout_.count(m.id) || seenLoadout_[m.id] != loadout) {
            seenLoadout_[m.id] = loadout;
            if (!loadout.empty() && flow.GetPhase() == Phase::SortieSetup) {
                const bool confirmed = loadout[0] == '1';
                const bool ok = confirmed ? flow.ConfirmLoadout(m.id) : flow.MarkLoadoutDirty(m.id);
                if (ok) changed = true;
            }
        }
    }
    const std::string snapshot = flow.SerializeState();
    if (snapshot != lastPublishedFlow_) {
        if (mm_->SetLobbyData(lobby_, "ng4flow", snapshot.c_str())) lastPublishedFlow_ = snapshot;
    }
    return changed;
}

bool SteamRoomBackend::PumpGuest(FlowDirector& flow) {
    bool changed = false;
    if (!mm_ || !lobby_.IsValid()) return false;
    if (flatGetLobbyOwner_(mm_, lobby_.ConvertToUint64()) != host_.ConvertToUint64() ||
        std::string(SafeStr(mm_->GetLobbyData(lobby_, "ng4closed"))) == "1") {
        mm_->LeaveLobby(lobby_);
        Notify("房主已离开，房间已关闭。");
        ResetToIdle(flow);
        return true;
    }
    const std::string snapshot = SafeStr(mm_->GetLobbyData(lobby_, "ng4flow"));
    if (!snapshot.empty() && snapshot != lastAppliedFlow_) {
        FlowDirector next;
        if (next.DeserializeState(snapshot) && next.HostId() == SteamIdString(host_)) {
            flow = std::move(next);
            lastAppliedFlow_ = snapshot;
            changed = true;
        }
    }
    return changed;
}

bool SteamRoomBackend::Tick(FlowDirector& flow) {
    if (!steamResolved_) EnsureSteamResolved();
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (!steamResolved_) return false;
    if (state_ == State::Idle && !pendingJoinRequest_.empty()) {
        const std::string lobbyId = pendingJoinRequest_;
        pendingJoinRequest_.clear();
        BeginJoin(flow, lobbyId);
    }
    if (state_ == State::Creating) {
        if (!createdCallbackPending_) return false;
        createdCallbackPending_ = false;
        if (!createdOk_ || !createdLobby_.IsValid()) {
            state_ = State::Idle;
            Notify("创建 Steam 房间失败。");
            return false;
        }
        lobby_ = createdLobby_;
        host_ = mySteamId_;
        localId_ = SteamIdString(mySteamId_);
        roomCode_ = std::to_string(lobby_.ConvertToUint64());
        state_ = State::Host;
        lastPublishedFlow_.clear();
        flow.CreateRoom(localId_, myName_);
        mm_->SetLobbyData(lobby_, "ng4coop", "1");
        mm_->SetLobbyData(lobby_, "ng4proto", "1");
        mm_->SetLobbyData(lobby_, "ng4build", "22187166");
        mm_->SetLobbyData(lobby_, "ng4host", myName_.c_str());
        WriteMemberData("ng4ready", "");
        WriteMemberData("ng4char", "");
        WriteMemberData("ng4loadout", "");
        Notify("Steam 好友房间已创建。可点“邀请好友”，或复制房间 ID 发给好友。");
        LogInfo("steam_room.host_ready lobby=" + roomCode_ + " user=" + localId_);
        return true;
    }
    if (state_ == State::Joining) {
        if (!enteredCallbackPending_) return false;
        enteredCallbackPending_ = false;
        if (!enteredOk_ || !enteredLobby_.IsValid()) {
            state_ = State::Idle;
            Notify("加入 Steam 房间失败（房间不存在/已关闭/连接被拒）。");
            return false;
        }
        lobby_ = enteredLobby_;
        host_ = CSteamID(flatGetLobbyOwner_(mm_, lobby_.ConvertToUint64()));
        if (!host_.IsValid() || host_.ConvertToUint64() == 0) { state_ = State::Idle; Notify("无法读取房主。"); return false; }
        if (std::string(SafeStr(mm_->GetLobbyData(lobby_, "ng4coop"))) != "1") {
            mm_->LeaveLobby(lobby_);
            state_ = State::Idle;
            Notify("这个房间不是 NG4 Co-op 房间。");
            return false;
        }
        localId_ = SteamIdString(mySteamId_);
        roomCode_ = std::to_string(lobby_.ConvertToUint64());
        std::string hostName = SafeStr(mm_->GetLobbyData(lobby_, "ng4host"));
        if (hostName.empty()) hostName = SafeStr(flatGetFriendPersonaName_(friends_, host_.ConvertToUint64()));
        if (hostName.empty()) hostName = "房主";
        flow.CreateRoom(SteamIdString(host_), hostName);
        flow.AddGuest(localId_, myName_);
        state_ = State::Guest;
        lastAppliedFlow_.clear();
        WriteMemberData("ng4ready", "");
        WriteMemberData("ng4char", "");
        WriteMemberData("ng4loadout", "");
        Notify("已加入 Steam 房间。等待房主/成员状态同步。");
        LogInfo("steam_room.guest_joined lobby=" + roomCode_ + " host=" + SteamIdString(host_));
        return true;
    }
    if (state_ == State::Host) return PumpHost(flow);
    if (state_ == State::Guest) return PumpGuest(flow);
    return false;
}

std::string SteamRoomBackend::TakeNotice() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (notices_.empty()) return {};
    std::string out;
    for (size_t i = 0; i < notices_.size(); ++i) {
        if (i) out += "\n";
        out += notices_[i];
    }
    notices_.clear();
    return out;
}

} // namespace

std::unique_ptr<RoomBackend> CreateSteamRoomBackend() {
    return std::make_unique<SteamRoomBackend>();
}

} // namespace ng4coop
