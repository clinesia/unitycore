#include "assignment_events.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace unity::offline;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class MockConsumer final : public IMockAssignmentConsumer {
public:
    bool publish(const SessionSnapshot& snapshot) noexcept override {
        ++calls;
        if (failNext) {
            failNext = false;
            return false;
        }
        auto slot = std::ranges::find(sessions, snapshot.id, &SessionSnapshot::id);
        if (slot == sessions.end()) {
            if (!snapshot.open) return false;
            slot = std::ranges::find(sessions, SessionId{}, &SessionSnapshot::id);
            if (slot == sessions.end()) return false;
        }
        *slot = snapshot.open ? snapshot : SessionSnapshot{};
        return true;
    }

    const SessionSnapshot* find(SessionId id) const noexcept {
        const auto slot = std::ranges::find(sessions, id, &SessionSnapshot::id);
        return slot == sessions.end() ? nullptr : &*slot;
    }

    std::array<SessionSnapshot, AssetAssignments::maxSessions> sessions{};
    std::size_t calls{};
    bool failNext{};
};

struct Fixture {
    MockConsumer consumer;
    AssignmentEventCoordinator coordinator{consumer};

    Fixture() {
        const std::array assets{AssetDefinition{"sample", 1}, AssetDefinition{"other", 2}};
        require(coordinator.initialize(assets) == Result::Ok, "catalog initialized");
    }

    EventResult send(const AssignmentEvent& event, EventStatus status = EventStatus::Accepted,
        Result result = Result::Ok, CapacityLimit capacity = CapacityLimit::None) {
        const auto calls = consumer.calls;
        const auto outcome = coordinator.process(event);
        if (outcome.status != status || outcome.result != result || outcome.capacity != capacity) {
            std::cerr << "Unexpected diagnostic: " << static_cast<int>(outcome.status) << ' '
                << static_cast<int>(outcome.result) << ' ' << static_cast<int>(outcome.capacity) << '\n';
            throw std::runtime_error("event diagnostic mismatch");
        }
        const bool published = status == EventStatus::Accepted || status == EventStatus::ConsumerRejected;
        require(consumer.calls == calls + (published ? 1 : 0), "rejected events do not call consumer");
        for (const auto& snapshot : consumer.sessions) {
            if (!snapshot.id) continue;
            require(snapshot.open && snapshot.count == coordinator.assignmentCount(snapshot.id), "snapshot count differs");
            for (std::size_t i = 0; i < snapshot.count; ++i) {
                const auto& entry = snapshot.assignments[i];
                const auto actual = coordinator.assignment(snapshot.id, entry.entity);
                require(actual && actual->assetId == entry.assetId.data() && actual->version == entry.version &&
                    actual->revision == entry.revision, "snapshot assignment differs");
                for (std::size_t j = 0; j < i; ++j)
                    require(snapshot.assignments[j].entity.id != entry.entity.id, "duplicate snapshot entity");
            }
        }
        return outcome;
    }

    SessionId open(std::uint64_t request) {
        const auto session = send(OpenSessionEvent{request}).session;
        require(session && consumer.find(session) && consumer.find(session)->count == 0, "open snapshot");
        return session;
    }

    void close(SessionId session) {
        send(CloseSessionEvent{session});
        require(!consumer.find(session) && coordinator.assignmentCount(session) == 0, "session cleanup");
    }

    void check(SessionId session, EntityIdentity entity, std::string_view asset, Revision revision) const {
        const auto found = coordinator.assignment(session, entity);
        require(found && found->assetId == asset && found->revision == revision, "expected assignment");
    }
};

void ordering() {
    Fixture f;
    const auto session = f.open(1);
    const EntityIdentity a{1, 1}, b{2, 1}, c{3, 1};
    f.send(OpenSessionEvent{1}, EventStatus::StaleOpenRequest);
    f.send(AssignEvent{session, a, "sample", 1, 2});
    f.send(AssignEvent{session, b, "sample", 1, 1});
    f.send(AssignEvent{session, c, "other", 2, 1});
    f.send(AssignEvent{session, a, "sample", 1, 2}, EventStatus::Rejected, Result::DuplicateAssignment);
    f.send(AssignEvent{session, a, "sample", 1, 1}, EventStatus::Rejected, Result::StaleRevision);
    f.send(RemoveEvent{session, a, 1}, EventStatus::Rejected, Result::StaleRevision);
    f.check(session, a, "sample", 2);
    f.send(RemoveEvent{session, a, 2});
    require(!f.coordinator.assignment(session, a), "one shared assignment removed");
    f.check(session, b, "sample", 1);
    f.check(session, c, "other", 1);
    f.send(RemoveEvent{session, a, 2}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, a, "sample", 1, 2}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, a, "other", 2, 3});
    f.send(RemoveEvent{session, a, 4}); // Higher removal watermark suppresses older assignment.
    f.send(AssignEvent{session, a, "sample", 1, 4}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, a, "sample", 1, 5});
    f.send(AssignEvent{session, a, "other", 2, 6}, EventStatus::Rejected, Result::DuplicateAssignment);
    f.send(RemoveEvent{session, a, 5});
    f.send(AssignEvent{session, a, "other", 2, 6}); // Retry after prior assignment removed.
    f.send(RemoveEvent{session, a, 5}, EventStatus::Rejected, Result::StaleRevision);
    f.check(session, a, "other", 6);

    const EntityIdentity unseen{4, 7};
    f.send(RemoveEvent{session, unseen, 3});
    f.send(AssignEvent{session, unseen, "sample", 1, 2}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, unseen, "sample", 1, 3}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, unseen, "sample", 1, 4});
    f.send(RemoveEvent{session, {4, 8}, 1});
    f.send(AssignEvent{session, unseen, "sample", 1, 99}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {4, 8}, "sample", 1, 2});
    f.check(session, {4, 8}, "sample", 2);

    const EntityIdentity retired{5, 3};
    f.send(RetireEvent{session, retired});
    f.send(RetireEvent{session, retired}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, retired, "sample", 1, 1}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {5, 2}, "sample", 1, 99}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {5, 4}, "sample", 1, 1});
    f.send(RetireEvent{session, retired}, EventStatus::Rejected, Result::StaleGeneration);
    f.check(session, {5, 4}, "sample", 1);
    f.send(RetireEvent{session, {5, 5}}); // Newer retirement invalidates earlier generation.
    f.send(AssignEvent{session, {5, 4}, "sample", 1, 2}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {5, 5}, "other", 2, 1}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {5, 6}, "other", 2, 1});
    f.close(session);
}

void sessionLifecycle() {
    Fixture f;
    f.send(OpenSessionEvent{0}, EventStatus::Rejected, Result::InvalidInput);
    const auto first = f.open(10);
    const auto independent = f.open(11);
    f.send(OpenSessionEvent{9}, EventStatus::StaleOpenRequest);
    f.send(AssignEvent{first, {1, 1}, "sample", 1, 1});
    f.send(AssignEvent{independent, {1, 1}, "other", 2, 1});
    const std::array<AssignmentEvent, 3> pending{
        AssignEvent{first, {2, 1}, "sample", 1, 1}, RemoveEvent{first, {1, 1}, 1}, RetireEvent{first, {1, 2}}};
    f.close(first);
    const auto resumed = f.open(12);
    require(resumed > independent, "session identity increases on reconnection");
    f.send(AssignEvent{resumed, {1, 1}, "sample", 1, 1});
    for (const auto& event : pending) f.send(event, EventStatus::Rejected, Result::UnknownSession);
    f.send(CloseSessionEvent{first}, EventStatus::Rejected, Result::UnknownSession);
    f.check(resumed, {1, 1}, "sample", 1);
    f.check(independent, {1, 1}, "other", 1);
    f.close(resumed);
    f.close(independent);
}

void invalidEvents() {
    MockConsumer mock;
    AssignmentEventCoordinator uninitialized(mock);
    require(uninitialized.process(OpenSessionEvent{1}).result == Result::NotInitialized, "uninitialized open");
    require(uninitialized.process(CloseSessionEvent{1}).result == Result::NotInitialized, "uninitialized close");
    require(uninitialized.process(AssignEvent{1, {1, 1}, "sample", 1, 1}).result == Result::NotInitialized, "uninitialized assign");
    require(mock.calls == 0, "uninitialized coordinator never publishes");
    Fixture f;
    const auto session = f.open(1);
    f.send(AssignEvent{session, {1, 1}, "sample", 1, 1});
    f.send(AssignEvent{session, {1, 2}, "sample", 2, 1}, EventStatus::Rejected, Result::WrongVersion);
    f.send(AssignEvent{session, {0, 1}, "sample", 1, 1}, EventStatus::Rejected, Result::InvalidInput);
    f.send(RemoveEvent{session, {1, 1}, 0}, EventStatus::Rejected, Result::InvalidInput);
    f.send(RetireEvent{session, {1, 0}}, EventStatus::Rejected, Result::InvalidInput);
    f.check(session, {1, 1}, "sample", 1);
    f.close(session);
}

void consumerFailure() {
    Fixture f;
    f.consumer.failNext = true;
    f.send(OpenSessionEvent{1}, EventStatus::ConsumerRejected);
    const auto session = f.open(1);
    const EntityIdentity entity{1, 1};
    f.consumer.failNext = true;
    f.send(AssignEvent{session, entity, "sample", 1, 1}, EventStatus::ConsumerRejected);
    require(!f.coordinator.assignment(session, entity), "failed assign rolls back");
    f.send(AssignEvent{session, entity, "sample", 1, 1});
    f.consumer.failNext = true;
    f.send(AssignEvent{session, {1, 2}, "other", 2, 1}, EventStatus::ConsumerRejected);
    f.check(session, entity, "sample", 1);
    f.send(AssignEvent{session, {1, 2}, "missing", 1, 1}, EventStatus::Rejected, Result::UnknownAsset);
    f.send(AssignEvent{session, {1, 2}, "other", 2, 1});
    f.consumer.failNext = true;
    f.send(RemoveEvent{session, {1, 2}, 1}, EventStatus::ConsumerRejected);
    f.check(session, {1, 2}, "other", 1);
    f.send(RemoveEvent{session, {1, 2}, 1});
    f.consumer.failNext = true;
    f.send(RetireEvent{session, {1, 2}}, EventStatus::ConsumerRejected);
    f.send(RetireEvent{session, {1, 2}});
    f.send(AssignEvent{session, {1, 2}, "sample", 1, 2}, EventStatus::Rejected, Result::StaleGeneration);
    f.consumer.failNext = true;
    f.send(RetireEvent{session, {9, 2}}, EventStatus::ConsumerRejected);
    f.send(RetireEvent{session, {9, 2}});
    f.send(AssignEvent{session, {9, 2}, "sample", 1, 1}, EventStatus::Rejected, Result::StaleGeneration);
    f.consumer.failNext = true;
    f.send(RemoveEvent{session, {10, 2}, 4}, EventStatus::ConsumerRejected);
    f.send(RemoveEvent{session, {10, 2}, 4});
    f.send(AssignEvent{session, {10, 2}, "sample", 1, 4}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, {1, 3}, "sample", 1, 1});
    f.consumer.failNext = true;
    f.send(CloseSessionEvent{session}, EventStatus::ConsumerRejected);
    f.check(session, {1, 3}, "sample", 1);
    f.send(AssignEvent{session, {9, 2}, "sample", 1, 2}, EventStatus::Rejected, Result::StaleGeneration);
    f.close(session);
    const auto fresh = f.open(2);
    f.send(AssignEvent{fresh, {9, 2}, "sample", 1, 1});
    f.close(fresh);
}

void capacity() {
    Fixture f;
    std::array<SessionId, AssetAssignments::maxSessions> sessions{};
    for (std::size_t i = 0; i < sessions.size(); ++i) sessions[i] = f.open(i + 1);
    f.send(OpenSessionEvent{sessions.size() + 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::Sessions);
    const auto session = sessions.front();
    for (std::size_t i = 1; i <= AssetAssignments::maxAssignmentsPerSession; ++i)
        f.send(AssignEvent{session, {i, 1}, "sample", 1, 1});
    const EntityIdentity extra{AssetAssignments::maxAssignmentsPerSession + 1, 1};
    f.send(AssignEvent{session, extra, "sample", 1, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::ActiveAssignments);
    f.send(AssignEvent{session, {1, 2}, "other", 2, 1});
    f.send(RemoveEvent{session, {1, 2}, 1});
    f.send(AssignEvent{session, extra, "sample", 1, 1});
    f.send(RetireEvent{session, extra});
    for (std::size_t i = 1; i <= AssetAssignments::maxEntitiesPerSession; ++i)
        f.send(RetireEvent{session, {i, 3}});
    require(f.coordinator.assignmentCount(session) == 0, "retirement clears active capacity");
    const EntityIdentity overflow{AssetAssignments::maxEntitiesPerSession + 1, 1};
    f.send(RetireEvent{session, overflow}, EventStatus::Rejected, Result::Capacity, CapacityLimit::EntityHistory);
    f.send(RemoveEvent{session, overflow, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::EntityHistory);
    f.send(AssignEvent{session, overflow, "sample", 1, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::EntityHistory);
    f.send(AssignEvent{session, {1, 3}, "sample", 1, 1}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {1, 4}, "sample", 1, 1});
    f.close(session);
    const auto fresh = f.open(sessions.size() + 1);
    f.send(AssignEvent{fresh, overflow, "sample", 1, 1});
    f.close(fresh);
    for (std::size_t i = 1; i < sessions.size(); ++i) f.close(sessions[i]);
}

void rollbackAtCapacity() {
    Fixture f;
    const auto session = f.open(1);
    const auto independent = f.open(2);
    f.send(AssignEvent{independent, {1, 1}, "other", 2, 1});
    for (EntityId id = 1; id <= AssetAssignments::maxAssignmentsPerSession; ++id)
        f.send(AssignEvent{session, {id, 1}, "sample", 1, 1});

    f.consumer.failNext = true;
    f.send(AssignEvent{session, {1, 2}, "other", 2, 1}, EventStatus::ConsumerRejected);
    f.check(session, {1, 1}, "sample", 1);
    require(!f.coordinator.assignment(session, {1, 2}), "failed replacement preserves generation at capacity");
    f.consumer.failNext = true;
    f.send(RemoveEvent{session, {1, 1}, 1}, EventStatus::ConsumerRejected);
    const EntityIdentity extra{AssetAssignments::maxAssignmentsPerSession + 1, 1};
    f.send(AssignEvent{session, extra, "sample", 1, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::ActiveAssignments);
    f.send(RemoveEvent{session, {1, 1}, 1});
    f.send(AssignEvent{session, extra, "sample", 1, 1});

    for (EntityId id = 1; id < AssetAssignments::maxEntitiesPerSession; ++id)
        f.send(RetireEvent{session, {id, 2}});
    require(f.coordinator.assignmentCount(session) == 0, "history nearly full, active count zero");

    const EntityIdentity failed{AssetAssignments::maxEntitiesPerSession, 1};
    const EntityIdentity last{AssetAssignments::maxEntitiesPerSession + 1, 1};
    f.consumer.failNext = true;
    f.send(RetireEvent{session, failed}, EventStatus::ConsumerRejected);
    f.send(RemoveEvent{session, last, 1});
    f.send(AssignEvent{session, failed, "sample", 1, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::EntityHistory);
    f.send(AssignEvent{session, last, "sample", 1, 1}, EventStatus::Rejected, Result::StaleRevision);

    f.consumer.failNext = true;
    f.send(CloseSessionEvent{session}, EventStatus::ConsumerRejected);
    require(f.consumer.find(session) && f.coordinator.assignmentCount(session) == 0, "failed empty close remains open");
    f.send(AssignEvent{session, failed, "sample", 1, 1}, EventStatus::Rejected, Result::Capacity, CapacityLimit::EntityHistory);
    f.send(AssignEvent{session, {1, 2}, "sample", 1, 1}, EventStatus::Rejected, Result::StaleGeneration);
    f.check(independent, {1, 1}, "other", 1);
    f.close(session);
    const auto fresh = f.open(3);
    f.send(AssignEvent{fresh, failed, "sample", 1, 1});
    f.check(independent, {1, 1}, "other", 1);
    f.close(fresh);
    f.close(independent);
}

void numericBoundaries() {
    Fixture f;
    const auto session = f.open(1);
    const auto maxRevision = std::numeric_limits<Revision>::max();
    const auto maxGeneration = std::numeric_limits<Generation>::max();
    const EntityIdentity entity{std::numeric_limits<EntityId>::max(), maxGeneration};
    f.send(RemoveEvent{session, entity, maxRevision});
    f.send(AssignEvent{session, entity, "sample", 1, maxRevision}, EventStatus::Rejected, Result::StaleRevision);
    f.send(AssignEvent{session, {entity.id, maxGeneration - 1}, "sample", 1, maxRevision},
        EventStatus::Rejected, Result::StaleGeneration);
    f.send(RetireEvent{session, entity});
    f.send(AssignEvent{session, entity, "sample", 1, maxRevision}, EventStatus::Rejected, Result::StaleGeneration);
    f.send(AssignEvent{session, {entity.id, 0}, "sample", 1, 1}, EventStatus::Rejected, Result::InvalidInput);
    f.close(session);
    const auto last = f.open(std::numeric_limits<std::uint64_t>::max());
    f.send(OpenSessionEvent{std::numeric_limits<std::uint64_t>::max()}, EventStatus::StaleOpenRequest);
    f.send(OpenSessionEvent{1}, EventStatus::StaleOpenRequest);
    f.close(last);
}

void simulation() {
    Fixture f;
    SessionId previous{};
    for (std::uint64_t round = 1; round <= 40; ++round) {
        const auto session = f.open(round);
        if (previous) f.send(AssignEvent{previous, {1, 1}, "sample", 1, 1}, EventStatus::Rejected, Result::UnknownSession);
        for (EntityId id = 1; id <= 24; ++id) {
            f.send(AssignEvent{session, {id, 1}, "sample", 1, 1});
            f.send(AssignEvent{session, {id, 1}, "sample", 1, 1}, EventStatus::Rejected, Result::DuplicateAssignment);
            f.send(RemoveEvent{session, {id, 1}, 2});
            f.send(AssignEvent{session, {id, 1}, "sample", 1, 2}, EventStatus::Rejected, Result::StaleRevision);
            f.send(AssignEvent{session, {id, 1}, "other", 2, 3});
            f.send(RetireEvent{session, {id, 2}});
            f.send(AssignEvent{session, {id, 2}, "sample", 1, 1}, EventStatus::Rejected, Result::StaleGeneration);
            f.send(AssignEvent{session, {id, 3}, "sample", 1, 1});
        }
        require(f.coordinator.assignmentCount(session) == 24, "simulation active count");
        f.close(session);
        previous = session;
    }
    require(std::ranges::all_of(f.consumer.sessions, [](const auto& session) { return !session.id; }), "all simulation sessions cleared");
}

}

int main() {
    try {
        ordering();
        sessionLifecycle();
        invalidEvents();
        consumerFailure();
        capacity();
        rollbackAtCapacity();
        numericBoundaries();
        simulation();
        std::cout << "Win32 storage sizes (bytes): manager=" << sizeof(AssetAssignments)
            << ", coordinator=" << sizeof(AssignmentEventCoordinator)
            << ", snapshot entry=" << sizeof(SnapshotAssignment)
            << ", session snapshot=" << sizeof(SessionSnapshot)
            << ", mock consumer=" << sizeof(MockConsumer)
            << ", synthetic event=" << sizeof(AssignmentEvent) << '\n';
        std::cout << "Assignment event tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
