#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ng4coop {

class FlowDirector;

// Transport-neutral boundary between the Win32 overlay and a live room
// provider. DevHost has no backend and uses the local F1/F2 simulation.
// WINMM attaches SteamRoomBackend (B2/C2 live Steam lobby).
class RoomBackend {
public:
    virtual ~RoomBackend() = default;

    virtual bool CreateRoom(FlowDirector& flow) = 0;
    virtual bool JoinRoom(FlowDirector& flow, const std::string& lobbyId) = 0;
    virtual void LeaveRoom(FlowDirector& flow) = 0;
    virtual void Invite(FlowDirector& flow) = 0;

    virtual void SetLocalReady(FlowDirector& flow, bool ready) = 0;
    virtual void LocalChooseCharacter(FlowDirector& flow, const std::string& characterId) = 0;
    virtual void LocalLoadoutDirty(FlowDirector& flow) = 0;
    virtual void LocalLoadoutConfirmed(FlowDirector& flow) = 0;

    // Pump Steam callbacks / lobby state. Returns true when the FlowDirector
    // was changed and the overlay should repaint.
    virtual bool Tick(FlowDirector& flow) = 0;
    // Local member id currently represented in FlowDirector ("host"/Steam ID
    // on the host; local Steam ID on a guest). Empty while not in a room.
    virtual std::string LocalId() const = 0;
    virtual std::string RoomCode() const = 0;
    // One-shot user-facing status (create/join/disconnect/invite result).
    virtual std::string TakeNotice() = 0;
    virtual bool IsLocalTest() const { return false; }
    // Read-only Steam Lobby metadata used by the unified P2P transport layer.
    virtual bool InActiveRoom() const { return false; }
    virtual bool IsHost() const { return false; }
    virtual std::uint64_t HostSteamId() const { return 0; }
    virtual std::vector<std::uint64_t> PeerSteamIds() const { return {}; }
};

} // namespace ng4coop
