#pragma once
#include "pairing_protocol.h"

namespace unity::devlink {

// A single observation from the game owner thread, scoped to a verified pairing.
// Weapons use the ped handle and a separate equipped render-object lifetime.
struct LocalBinding {
    SessionId connection{};
    offline::SessionId session{};
    std::uint16_t serverId{};
    offline::Generation generation{};
    integration::LocalSubject subject{};
    bool driving{};
};

// One instance per authenticated connection, constructed only after proof verification.
// Calls are serialized. A plan is valid only for the current observation, never a draw permit.
class ClientBridge final {
public:
    ClientBridge(const integration::DevCatalog& verifiedCatalog, const SessionId& proofSession);
    ClientBridge(const ClientBridge&) = delete;
    ClientBridge& operator=(const ClientBridge&) = delete;

    // Pending or a complete snapshot. Any invalid message permanently closes the connection.
    bool accept(std::string_view message) noexcept;
    void close() noexcept;
    integration::NativePlan plan(std::span<const LocalBinding> current) const noexcept;

private:
    bool publish(std::string_view message) noexcept;
    integration::NativeAssignmentBridge planner_;
    SessionId connection_{};
    offline::SessionId session_{};
    bool closed_{};
};
}
