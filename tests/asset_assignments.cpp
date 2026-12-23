#include "asset_assignments.h"
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

using namespace unity::offline;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void expect(Result actual, Result expected, const char* message) {
    if (actual != expected) {
        std::cerr << "Expected " << static_cast<int>(expected) << ", got "
            << static_cast<int>(actual) << '\n';
        throw std::runtime_error(message);
    }
}

SessionId open(AssetAssignments& manager) {
    const auto session = manager.openSession();
    require(session.has_value(), "session opens");
    return *session;
}

void assigned(const AssetAssignments& manager, SessionId session, EntityIdentity entity,
    std::string_view assetId, std::uint32_t version, Revision revision) {
    const auto assignment = manager.assignment(session, entity);
    require(assignment && assignment->assetId == assetId && assignment->version == version &&
        assignment->revision == revision, "assignment metadata mismatch");
}

void catalogValidation() {
    AssetAssignments manager;
    require(!manager.openSession(), "uninitialized manager cannot open sessions");
    expect(manager.assign(1, {1, 1}, "sample", 1, 1), Result::NotInitialized, "uninitialized assign");
    expect(manager.remove(1, {1, 1}, 1), Result::NotInitialized, "uninitialized remove");
    expect(manager.removeEntity(1, {1, 1}), Result::NotInitialized, "uninitialized entity removal");
    const std::array duplicate{AssetDefinition{"sample", 1}, AssetDefinition{"sample", 2}};
    expect(manager.initialize(duplicate), Result::DuplicateAsset, "duplicate IDs regardless of version");
    const std::array zeroVersion{AssetDefinition{"sample", 1}, AssetDefinition{"other", 0}};
    expect(manager.initialize(zeroVersion), Result::InvalidInput, "zero catalog version");
    const std::string tooLong(unity::max_asset_id_length + 1, 'a');
    for (const std::string_view id : {std::string_view{}, std::string_view{"-sample"},
        std::string_view{"sample/other"}, std::string_view{"sample asset"},
        std::string_view{"a\0b", 3}, std::string_view{tooLong}}) {
        const std::array invalid{AssetDefinition{"sample", 1}, AssetDefinition{id, 1}};
        expect(manager.initialize(invalid), Result::InvalidInput, "malformed catalog asset ID");
        require(!manager.openSession(), "failed catalog is never published");
    }
    std::string ownedId(unity::max_asset_id_length, 'x');
    const std::array valid{AssetDefinition{ownedId, 7}, AssetDefinition{"_Sample-2.v1", 3}};
    expect(manager.initialize(valid), Result::Ok, "valid boundary IDs");
    ownedId[0] = 'y';
    const auto session = open(manager);
    expect(manager.assign(session, {1, 1}, std::string(unity::max_asset_id_length, 'x'), 7, 1),
        Result::Ok, "catalog owns its input IDs");
    expect(manager.assign(session, {2, 1}, ownedId, 7, 1), Result::UnknownAsset, "mutated caller data is unknown");
    expect(manager.assign(session, {2, 1}, "sample", 1, 1), Result::UnknownAsset, "failed catalog leaves no entries");
    expect(manager.initialize(duplicate), Result::AlreadyInitialized, "cannot replace catalog");
    require(manager.assignmentCount(session) == 1, "rejected reinitialization preserves state");
}

void assignmentLifecycle() {
    AssetAssignments manager;
    const std::array assets{AssetDefinition{"sample.a", 2}, AssetDefinition{"sample.b", 1}};
    expect(manager.initialize(assets), Result::Ok, "initialize lifecycle catalog");
    const auto session = open(manager);
    const EntityIdentity a{1, 1}, b{2, 1};
    expect(manager.assign(0, a, "sample.a", 2, 1), Result::InvalidInput, "zero session");
    expect(manager.assign(session + 1, a, "sample.a", 2, 1), Result::UnknownSession, "unknown session");
    expect(manager.assign(session, {0, 1}, "sample.a", 2, 1), Result::InvalidInput, "zero entity ID");
    expect(manager.assign(session, {1, 0}, "sample.a", 2, 1), Result::InvalidInput, "zero generation");
    expect(manager.assign(session, a, "", 2, 1), Result::InvalidInput, "empty ID");
    expect(manager.assign(session, a, "bad/id", 2, 1), Result::InvalidInput, "malformed ID");
    expect(manager.assign(session, a, "sample.a", 0, 1), Result::InvalidInput, "zero version");
    expect(manager.assign(session, a, "sample.a", 2, 0), Result::InvalidInput, "zero revision");
    expect(manager.assign(session, a, "missing", 2, 1), Result::UnknownAsset, "unknown ID");
    expect(manager.assign(session, a, "Sample.a", 2, 1), Result::UnknownAsset, "IDs are case-sensitive");
    expect(manager.assign(session, a, "sample.a", 1, 8), Result::WrongVersion, "old asset version");
    expect(manager.assign(session, a, "sample.a", 3, 8), Result::WrongVersion, "unknown asset version");
    require(manager.assignmentCount(session) == 0, "invalid requests leave no assignments");
    expect(manager.assign(session, a, "sample.a", 2, 2), Result::Ok, "valid assignment");
    expect(manager.assign(session, a, "sample.a", 2, 2), Result::DuplicateAssignment, "duplicate revision");
    expect(manager.assign(session, a, "sample.a", 2, 9), Result::DuplicateAssignment, "duplicate entity at newer revision");
    expect(manager.assign(session, a, "sample.b", 1, 3), Result::DuplicateAssignment, "duplicate entity with different asset");
    expect(manager.assign(session, a, "sample.a", 2, 1), Result::StaleRevision, "older active revision");
    assigned(manager, session, a, "sample.a", 2, 2);
    require(manager.assignmentCount(session) == 1, "duplicate leaves count unchanged");

    expect(manager.remove(session, b, 1), Result::NotAssigned, "never assigned entity");
    expect(manager.remove(session, {0, 1}, 2), Result::InvalidInput, "zero removal entity ID");
    expect(manager.remove(session, {1, 0}, 2), Result::InvalidInput, "zero removal generation");
    expect(manager.remove(session, a, 0), Result::InvalidInput, "zero removal revision");
    expect(manager.remove(session, a, 1), Result::StaleRevision, "old removal revision");
    expect(manager.remove(session, a, 3), Result::StaleRevision, "future removal revision");
    assigned(manager, session, a, "sample.a", 2, 2);
    expect(manager.remove(session, a, 2), Result::Ok, "valid removal");
    require(!manager.assignment(session, a) && manager.assignmentCount(session) == 0, "removed assignment absent");
    expect(manager.remove(session, a, 2), Result::NotAssigned, "duplicate removal");
    expect(manager.assign(session, a, "sample.a", 2, 2), Result::StaleRevision, "removed revision replay");
    expect(manager.assign(session, a, "sample.b", 1, 1), Result::StaleRevision, "older revision replay with a different asset");
    expect(manager.assign(session, a, "sample.b", 1, 3), Result::Ok, "new revision after removal");
    expect(manager.remove(session, a, 2), Result::StaleRevision, "delayed removal after reassignment");
    assigned(manager, session, a, "sample.b", 1, 3);
    const auto highest = std::numeric_limits<Revision>::max();
    expect(manager.assign(session, b, "sample.b", 1, highest), Result::Ok, "maximum revision accepted");
    expect(manager.remove(session, b, highest), Result::Ok, "maximum revision removal");
    expect(manager.assign(session, b, "sample.b", 1, highest), Result::StaleRevision, "maximum revision cannot replay");
}

void sessionIsolation() {
    AssetAssignments manager;
    const std::array assets{AssetDefinition{"sample", 1}};
    expect(manager.initialize(assets), Result::Ok, "initialize isolation catalog");
    const auto first = open(manager);
    const auto second = open(manager);
    const EntityIdentity entity{1, 1};
    require(first != second, "unique active session IDs");
    expect(manager.assign(first, entity, "sample", 1, 7), Result::Ok, "first session assignment");
    require(!manager.assignment(second, entity), "assignment is isolated");
    expect(manager.assign(second, entity, "sample", 1, 1), Result::Ok, "independent session revision");
    expect(manager.assign(first, {2, 3}, "sample", 1, 1), Result::Ok, "second entity in first session");
    expect(manager.removeEntity(first, {2, 3}), Result::Ok, "retired entity in first session");
    expect(manager.assign(second, {2, 1}, "sample", 1, 1), Result::Ok, "generation history is session-local");
    expect(manager.closeSession(first), Result::Ok, "close populated session");
    require(!manager.assignment(first, entity) && manager.assignmentCount(first) == 0, "closed session cleared");
    assigned(manager, second, entity, "sample", 1, 1);
    assigned(manager, second, {2, 1}, "sample", 1, 1);
    expect(manager.closeSession(first), Result::UnknownSession, "duplicate close");
    expect(manager.assign(first, entity, "sample", 1, 8), Result::UnknownSession, "closed session assignment rejected");
    expect(manager.remove(first, entity, 7), Result::UnknownSession, "closed session removal rejected");
    expect(manager.removeEntity(first, entity), Result::UnknownSession, "closed session retirement rejected");
    const auto third = open(manager);
    require(third > second && manager.assignmentCount(third) == 0, "fresh session ID and empty slot");
    expect(manager.assign(third, entity, "sample", 1, 1), Result::Ok, "closed revisions do not leak");
    expect(manager.assign(third, {2, 1}, "sample", 1, 1), Result::Ok, "closed generations do not leak");
    expect(manager.closeSession(second), Result::Ok, "close second session");
    expect(manager.closeSession(third), Result::Ok, "close third session");
}

void sharedAssetsAndGenerations() {
    AssetAssignments manager;
    const std::array assets{AssetDefinition{"shared", 2}, AssetDefinition{"other", 5}};
    expect(manager.initialize(assets), Result::Ok, "initialize shared catalog");
    const auto session = open(manager);
    const EntityIdentity first{101, 4}, second{202, 1}, third{303, 7};
    expect(manager.assign(session, first, "shared", 2, 9), Result::Ok, "first asset user");
    expect(manager.assign(session, second, "shared", 2, 1), Result::Ok, "second asset user");
    expect(manager.assign(session, third, "other", 5, 3), Result::Ok, "different asset user");
    require(manager.assignmentCount(session) == 3, "each entity counts independently");
    assigned(manager, session, first, "shared", 2, 9);
    assigned(manager, session, second, "shared", 2, 1);
    assigned(manager, session, third, "other", 5, 3);
    expect(manager.remove(session, first, 9), Result::Ok, "remove one shared asset user");
    require(!manager.assignment(session, first) && manager.assignmentCount(session) == 2, "one user removed");
    assigned(manager, session, second, "shared", 2, 1);
    assigned(manager, session, third, "other", 5, 3);
    expect(manager.removeEntity(session, {999, 1}), Result::UnknownEntity, "unknown retirement");
    expect(manager.removeEntity(session, {0, 1}), Result::InvalidInput, "invalid retirement ID");
    expect(manager.removeEntity(session, {101, 0}), Result::InvalidInput, "invalid retirement generation");
    expect(manager.removeEntity(session, first), Result::Ok, "retire inactive entity");
    expect(manager.removeEntity(session, first), Result::StaleGeneration, "duplicate retirement");
    expect(manager.assign(session, first, "shared", 2, 10), Result::StaleGeneration, "retired generation cannot return");
    expect(manager.assign(session, {101, 3}, "shared", 2, 99), Result::StaleGeneration, "older generation cannot return");

    const EntityIdentity reused{101, 5};
    expect(manager.assign(session, reused, "other", 5, 1), Result::Ok, "reuse ID at new generation and revision");
    expect(manager.remove(session, first, 9), Result::StaleGeneration, "old removal cannot affect reused ID");
    expect(manager.removeEntity(session, first), Result::StaleGeneration, "old retirement cannot affect reused ID");
    expect(manager.removeEntity(session, {101, 6}), Result::StaleGeneration, "future retirement rejected");
    expect(manager.remove(session, {101, 6}, 1), Result::StaleGeneration, "future assignment removal rejected");
    require(!manager.assignment(session, first), "old identity absent after reuse");
    assigned(manager, session, reused, "other", 5, 1);

    const EntityIdentity next{101, 6};
    expect(manager.assign(session, next, "other", 4, 1), Result::WrongVersion, "invalid new generation version");
    expect(manager.assign(session, next, "missing", 1, 1), Result::UnknownAsset, "invalid new generation asset");
    expect(manager.assign(session, next, "shared", 2, 0), Result::InvalidInput, "invalid new generation revision");
    assigned(manager, session, reused, "other", 5, 1);
    require(manager.assignmentCount(session) == 3, "failed generation changes preserve count");
    expect(manager.assign(session, next, "shared", 2, 1), Result::Ok, "valid generation replaces active assignment");
    require(!manager.assignment(session, reused) && manager.assignmentCount(session) == 3, "replacement keeps active count");
    assigned(manager, session, next, "shared", 2, 1);
    expect(manager.removeEntity(session, next), Result::Ok, "retire active entity");
    require(!manager.assignment(session, next) && manager.assignmentCount(session) == 2, "active retirement frees one assignment");
    assigned(manager, session, second, "shared", 2, 1);
    assigned(manager, session, third, "other", 5, 3);
    const EntityIdentity highest{101, std::numeric_limits<Generation>::max()};
    expect(manager.assign(session, highest, "other", 5, 1), Result::Ok, "maximum generation accepted");
    expect(manager.removeEntity(session, highest), Result::Ok, "maximum generation retired");
    expect(manager.assign(session, highest, "other", 5, 2), Result::StaleGeneration, "maximum generation remains retired");
    expect(manager.assign(session, {101, 1}, "other", 5, 1), Result::StaleGeneration, "generation cannot wrap");
}

void capacity() {
    AssetAssignments manager;
    std::array<std::string, AssetAssignments::maxAssets + 1> ids;
    std::array<AssetDefinition, AssetAssignments::maxAssets + 1> assets;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        ids[i] = "synthetic_" + std::to_string(i);
        assets[i] = {ids[i], 1};
    }
    expect(manager.initialize(assets), Result::Capacity, "catalog capacity exceeded");
    require(!manager.openSession(), "failed capacity initialization is atomic");
    expect(manager.initialize(std::span(assets).first(AssetAssignments::maxAssets)), Result::Ok, "catalog exact capacity");

    std::array<SessionId, AssetAssignments::maxSessions> sessions{};
    for (auto& session : sessions) session = open(manager);
    require(!manager.openSession(), "session capacity exceeded");
    for (const auto session : sessions) {
        for (std::size_t i = 0; i < AssetAssignments::maxAssignmentsPerSession; ++i)
            expect(manager.assign(session, {i + 1, 1}, ids[0], 1, 1), Result::Ok, "shared asset assignment exact capacity");
        const EntityIdentity extra{AssetAssignments::maxAssignmentsPerSession + 1, 1};
        expect(manager.assign(session, extra, ids.back(), 1, 1), Result::UnknownAsset, "catalog rejects extra ID");
        expect(manager.assign(session, extra, ids[1], 1, 5),
            Result::Capacity, "assignment capacity exceeded");
        require(manager.assignmentCount(session) == AssetAssignments::maxAssignmentsPerSession, "capacity preserves count");
        require(!manager.assignment(session, extra), "failed assignment has no record");
        expect(manager.assign(session, {1, 2}, ids[1], 1, 1), Result::Ok, "new generation at active capacity");
        require(manager.assignmentCount(session) == AssetAssignments::maxAssignmentsPerSession, "replacement does not exceed capacity");
        expect(manager.remove(session, {1, 2}, 1), Result::Ok, "remove frees capacity");
        expect(manager.assign(session, extra, ids[1], 1, 5),
            Result::Ok, "capacity failure can be retried");
        expect(manager.remove(session, extra, 5), Result::Ok, "free retry slot");
        expect(manager.assign(session, {1, 2}, ids[1], 1, 1), Result::StaleRevision, "freed slots retain revision");
        expect(manager.assign(session, {1, 2}, ids[1], 1, 2), Result::Ok, "new revision reuses capacity");
    }
    const auto retired = sessions.front();
    expect(manager.closeSession(retired), Result::Ok, "full session cleanup");
    const auto replacement = open(manager);
    require(replacement > sessions.back(), "session IDs do not recycle");
    for (std::size_t i = 0; i < AssetAssignments::maxAssets; ++i) {
        expect(manager.assign(replacement, {1, 1}, ids[i], 1, i + 1), Result::Ok, "catalog asset usable after cleanup");
        expect(manager.remove(replacement, {1, 1}, i + 1), Result::Ok, "remove catalog asset");
    }
    for (std::size_t i = 0; i < AssetAssignments::maxEntitiesPerSession; ++i) {
        expect(manager.assign(replacement, {i + 1, 2}, ids[0], 1, 1), Result::Ok, "track distinct entity ID");
        expect(manager.removeEntity(replacement, {i + 1, 2}), Result::Ok, "retain retired generation");
    }
    const EntityIdentity overflow{AssetAssignments::maxEntitiesPerSession + 1, 1};
    require(manager.assignmentCount(replacement) == 0, "retired entities are inactive");
    expect(manager.assign(replacement, overflow, ids[0], 1, 1), Result::Capacity, "history capacity exhausted");
    require(!manager.assignment(replacement, overflow), "history capacity failure has no assignment");
    for (std::size_t i = 0; i < AssetAssignments::maxEntitiesPerSession; ++i)
        expect(manager.assign(replacement, {i + 1, 2}, ids[0], 1, 9), Result::StaleGeneration, "every retired ID retains history");
    expect(manager.assign(replacement, {1, 3}, ids[0], 1, 1), Result::Ok, "reuse existing ID at history capacity");
    expect(manager.closeSession(replacement), Result::Ok, "clear full entity history");
    const auto fresh = open(manager);
    expect(manager.assign(fresh, overflow, ids[0], 1, 1), Result::Ok, "new ID after cleanup");
    expect(manager.assign(fresh, {1, 1}, ids[0], 1, 1), Result::Ok, "old ID can start at generation one in fresh session");
}

}

int main() {
    try {
        catalogValidation();
        assignmentLifecycle();
        sessionIsolation();
        sharedAssetsAndGenerations();
        capacity();
        std::cout << "Asset assignment tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
