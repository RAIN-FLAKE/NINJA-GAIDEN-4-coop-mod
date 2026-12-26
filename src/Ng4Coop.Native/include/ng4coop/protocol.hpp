#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>

namespace ng4coop {

// Deliberately tiny fixed-width handshake for the B probe. The real protocol
// will be a separate versioned schema; nothing from game memory is copied in.
struct ProbeMessage {
    std::uint32_t magic = 0x3443474E; // bytes: N G C 4
    std::uint16_t version = 1;
    std::uint16_t kind = 0;           // 1 = hello from client, 2 = welcome from host
    std::uint64_t senderSteamId = 0;
    std::uint64_t nonce = 0;
    std::uint32_t processId = 0;
    std::uint32_t reserved = 0;
};
static_assert(sizeof(ProbeMessage) == 32, "ProbeMessage must stay fixed width");

inline std::array<std::uint8_t, 32> EncodeProbeMessage(const ProbeMessage& message) {
    std::array<std::uint8_t, 32> bytes{};
    std::memcpy(bytes.data(), &message, sizeof(message));
    return bytes;
}

inline std::optional<ProbeMessage> DecodeProbeMessage(const void* data, std::size_t size) {
    if (!data || size != 32) return std::nullopt;
    ProbeMessage message{};
    std::memcpy(&message, data, sizeof(message));
    if (message.magic != 0x3443474E || message.version != 1) return std::nullopt;
    if (message.kind != 1 && message.kind != 2) return std::nullopt;
    return message;
}

} // namespace ng4coop
