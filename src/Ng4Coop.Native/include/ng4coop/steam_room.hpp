#pragma once

#include "ng4coop/room_backend.hpp"

#include <memory>

namespace ng4coop {

// Live Steam lobby backend for the in-game WINMM overlay (B2/C2).
// Returns nullptr only if allocation fails; the object retries Steam API
// resolution in Tick() until the game has initialized Steam.
std::unique_ptr<RoomBackend> CreateSteamRoomBackend();

} // namespace ng4coop
