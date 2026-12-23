#include "assignment_events.h"
#include <limits>
#include <type_traits>

namespace unity::offline {

EventResult AssignmentEventCoordinator::process(const AssignmentEvent& event) noexcept {
    return std::visit([this](const auto& value) -> EventResult {
        using Event = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Event, OpenSessionEvent>) return open(value);
        else if constexpr (std::is_same_v<Event, CloseSessionEvent>) return close(value);
        else return entityEvent(value);
    }, event);
}

EventResult AssignmentEventCoordinator::open(OpenSessionEvent event) noexcept {
    if (!manager_.initialized_) return {EventStatus::Rejected, Result::NotInitialized};
    if (!event.request) return {EventStatus::Rejected, Result::InvalidInput};
    if (event.request <= lastOpenRequest_) return {EventStatus::StaleOpenRequest};
    if (manager_.lastSession_ == std::numeric_limits<SessionId>::max()) return {EventStatus::SessionIdExhausted};
    const auto session = manager_.openSession();
    if (!session) return {EventStatus::Rejected, Result::Capacity, CapacityLimit::Sessions};
    if (!consumer_.publish(snapshot(*session))) {
        manager_.closeSession(*session);
        return {EventStatus::ConsumerRejected};
    }
    lastOpenRequest_ = event.request;
    return {EventStatus::Accepted, Result::Ok, CapacityLimit::None, *session};
}

EventResult AssignmentEventCoordinator::close(CloseSessionEvent event) noexcept {
    if (!manager_.initialized_) return {EventStatus::Rejected, Result::NotInitialized, CapacityLimit::None, event.session};
    auto* session = manager_.findSession(event.session);
    if (!session) return {EventStatus::Rejected, Result::UnknownSession, CapacityLimit::None, event.session};
    const auto previous = *session;
    manager_.closeSession(event.session);
    if (!consumer_.publish(snapshot(event.session))) {
        *session = previous;
        return {EventStatus::ConsumerRejected, Result::Ok, CapacityLimit::None, event.session};
    }
    return {EventStatus::Accepted, Result::Ok, CapacityLimit::None, event.session};
}

template<class Event>
EventResult AssignmentEventCoordinator::entityEvent(const Event& event) noexcept {
    if (!manager_.initialized_) return {EventStatus::Rejected, Result::NotInitialized, CapacityLimit::None, event.session};
    if (!event.session) return {EventStatus::Rejected, Result::InvalidInput};
    auto* session = manager_.findSession(event.session);
    if (!session) return {EventStatus::Rejected, Result::UnknownSession, CapacityLimit::None, event.session};
    // A fixed-size copy provides rollback without allocating or duplicating the
    // manager's validation or ordering logic. Publish only accepted transitions.
    const auto previous = *session;
    Result result;
    if constexpr (std::is_same_v<Event, AssignEvent>)
        result = manager_.assign(event.session, event.entity, event.assetId, event.version, event.revision);
    else if constexpr (std::is_same_v<Event, RemoveEvent>)
        result = manager_.recordAbsence(event.session, event.entity, event.revision, AssetAssignments::RecordState::Inactive);
    else
        result = manager_.recordAbsence(event.session, event.entity, 0, AssetAssignments::RecordState::Retired);

    if (result != Result::Ok) {
        auto capacity = CapacityLimit::None;
        if (result == Result::Capacity) {
            capacity = CapacityLimit::EntityHistory;
            if constexpr (std::is_same_v<Event, AssignEvent>) {
                if (previous.count == AssetAssignments::maxAssignmentsPerSession)
                    capacity = CapacityLimit::ActiveAssignments;
            }
        }
        return {EventStatus::Rejected, result, capacity, event.session};
    }
    if (!consumer_.publish(snapshot(event.session))) {
        *session = previous;
        return {EventStatus::ConsumerRejected, Result::Ok, CapacityLimit::None, event.session};
    }
    return {EventStatus::Accepted, Result::Ok, CapacityLimit::None, event.session};
}

SessionSnapshot AssignmentEventCoordinator::snapshot(SessionId id) const noexcept {
    SessionSnapshot result;
    result.id = id;
    const auto* session = manager_.findSession(id);
    if (!session) return result;
    result.open = true;
    for (const auto& record : session->records) {
        if (record.state != AssetAssignments::RecordState::Active) continue;
        const auto& asset = manager_.assets_[record.assetIndex];
        result.assignments[result.count++] = {{record.id, record.generation}, asset.id, asset.version, record.revision};
    }
    return result;
}

}
