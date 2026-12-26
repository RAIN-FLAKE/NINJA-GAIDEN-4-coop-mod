#pragma once

#include "ng4coop/room_backend.hpp"

#include <memory>

namespace ng4coop {

// Offline local-loopback room backend. Enabled by NG4COOP_TRANSPORT=local.
// Host binds 127.0.0.1:<port> (NG4COOP_LOCAL_PORT, default 47777); guest
// joins by pasting "127.0.0.1:47777" or just "47777" in the same UI path.
// It never calls Steam and uses the same FlowDirector state/snapshot as Steam.
std::unique_ptr<RoomBackend> CreateLocalRoomBackend();

} // namespace ng4coop
