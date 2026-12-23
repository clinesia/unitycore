#pragma once
#include "asset_assignments.h"
#include <variant>

namespace unity::offline {

// Synthetic events are submitted synchronously in delivery order. Open requests
// have an independent nonzero, monotonically increasing request identifier.
struct OpenSessionEvent { std::uint64_t request{}; };
struct CloseSessionEvent { SessionId session{}; };
struct AssignEvent {
    SessionId session{};
    EntityIdentity entity{};
    std::string_view assetId;
    std::uint32_t version{};
    Revision revision{};
};
struct RemoveEvent { SessionId session{}; EntityIdentity entity{}; Revision revision{}; };
struct RetireEvent { SessionId session{}; EntityIdentity entity{}; };
using AssignmentEvent = std::variant<OpenSessionEvent, CloseSessionEvent, AssignEvent, RemoveEvent, RetireEvent>;

enum class EventStatus { Accepted, Rejected, ConsumerRejected, StaleOpenRequest, SessionIdExhausted };
enum class CapacityLimit { None, Sessions, ActiveAssignments, EntityHistory };
struct EventResult {
    EventStatus status{EventStatus::Rejected};
    Result result{Result::Ok};
    CapacityLimit capacity{CapacityLimit::None};
    SessionId session{};
};

struct SnapshotAssignment {
    EntityIdentity entity;
    std::array<char, max_asset_id_length + 1> assetId{};
    std::uint32_t version{};
    Revision revision{};
};
struct SessionSnapshot {
    SessionId id{};
    bool open{};
    std::size_t count{};
    std::array<SnapshotAssignment, AssetAssignments::maxAssignmentsPerSession> assignments{};
};

// Mock consumer contract: replace the entire session snapshot atomically.
// Returning false leaves all consumer state unchanged. Copy any retained data;
// the snapshot reference is valid only for the call. Calls cannot reenter the coordinator.
struct IMockAssignmentConsumer {
    virtual ~IMockAssignmentConsumer() = default;
    virtual bool publish(const SessionSnapshot& snapshot) noexcept = 0;
};

// The coordinator owns its manager and the consumer must outlive it. The owner
// serializes every call. No event queue or external dependencies are involved.
class AssignmentEventCoordinator {
public:
    explicit AssignmentEventCoordinator(IMockAssignmentConsumer& consumer) noexcept : consumer_(consumer) {}
    AssignmentEventCoordinator(const AssignmentEventCoordinator&) = delete;
    AssignmentEventCoordinator& operator=(const AssignmentEventCoordinator&) = delete;

    Result initialize(std::span<const AssetDefinition> catalog) noexcept { return manager_.initialize(catalog); }
    EventResult process(const AssignmentEvent& event) noexcept;
    std::optional<AssignmentInfo> assignment(SessionId session, EntityIdentity entity) const noexcept {
        return manager_.assignment(session, entity);
    }
    std::size_t assignmentCount(SessionId session) const noexcept { return manager_.assignmentCount(session); }

private:
    EventResult open(OpenSessionEvent event) noexcept;
    EventResult close(CloseSessionEvent event) noexcept;
    template<class Event> EventResult entityEvent(const Event& event) noexcept;
    SessionSnapshot snapshot(SessionId id) const noexcept;

    AssetAssignments manager_;
    IMockAssignmentConsumer& consumer_;
    std::uint64_t lastOpenRequest_{};
};

}
