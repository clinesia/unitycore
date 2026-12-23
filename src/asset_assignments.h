#pragma once
#include "asset_id.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace unity::offline {

class AssignmentEventCoordinator;

using SessionId = std::uint64_t;
using Revision = std::uint64_t;
using EntityId = std::uint64_t;
using Generation = std::uint64_t;

struct EntityIdentity {
    EntityId id{};
    Generation generation{};
};

struct AssetDefinition {
    std::string_view id;
    std::uint32_t version;
};

struct AssignmentInfo {
    std::string_view assetId;
    std::uint32_t version;
    Revision revision;
};

enum class Result {
    Ok, NotInitialized, AlreadyInitialized, InvalidInput, DuplicateAsset,
    UnknownAsset, WrongVersion, UnknownSession, DuplicateAssignment,
    StaleRevision, NotAssigned, Capacity, StaleGeneration, UnknownEntity
};

// Standalone metadata-only manager. Calls must be serialized by the owner.
// Each session has at most one active assignment per synthetic entity ID.
// IDs, generations and revisions are nonzero. Generations increase per ID;
// revisions increase within a generation, including after assignment removal.
class AssetAssignments {
public:
    static constexpr std::size_t maxAssets = 256;
    static constexpr std::size_t maxSessions = 8;
    static constexpr std::size_t maxAssignmentsPerSession = 64;
    // Distinct IDs tracked over a session's lifetime, including retired IDs.
    // Reusing an ID with a higher generation does not consume another record.
    static constexpr std::size_t maxEntitiesPerSession = 256;

    AssetAssignments() = default;
    AssetAssignments(const AssetAssignments&) = delete;
    AssetAssignments& operator=(const AssetAssignments&) = delete;

    // Copies a validated, immutable synthetic catalog. A rejected catalog can be retried.
    Result initialize(std::span<const AssetDefinition> catalog) noexcept;
    // IDs increase for this manager's lifetime. Empty means unavailable or exhausted.
    std::optional<SessionId> openSession() noexcept;
    Result closeSession(SessionId session) noexcept;
    // A valid newer generation replaces any previous assignment atomically.
    // Within a generation, remove the active assignment before assigning again.
    Result assign(SessionId session, EntityIdentity entity, std::string_view assetId, std::uint32_t version,
        Revision revision) noexcept;
    Result remove(SessionId session, EntityIdentity entity, Revision expectedRevision) noexcept;
    // Retires an observed generation, including one with no active assignment.
    // Only the current generation can be retired. Reuse requires a higher generation.
    Result removeEntity(SessionId session, EntityIdentity entity) noexcept;
    // Snapshot values are copied; assetId views the immutable catalog and is
    // valid until the manager is destroyed. No internal record pointers escape.
    std::optional<AssignmentInfo> assignment(SessionId session, EntityIdentity entity) const noexcept;
    std::size_t assignmentCount(SessionId session) const noexcept;

private:
    friend class AssignmentEventCoordinator;
    struct Asset {
        std::array<char, max_asset_id_length + 1> id{};
        std::uint32_t version{};
    };
    enum class RecordState { Inactive, Active, Retired };
    struct Record {
        EntityId id{};
        Generation generation{};
        Revision revision{};
        std::size_t assetIndex{};
        RecordState state{RecordState::Inactive};
    };
    struct Session {
        SessionId id{};
        std::size_t count{};
        std::array<Record, maxEntitiesPerSession> records{};
    };

    std::optional<std::size_t> findAsset(std::string_view id) const noexcept;
    const Session* findSession(SessionId id) const noexcept;
    Session* findSession(SessionId id) noexcept;
    static const Record* findRecord(const Session& session, EntityId id) noexcept;
    static Record* findRecord(Session& session, EntityId id) noexcept;
    static Record* freeRecord(Session& session) noexcept;
    // Event delivery may observe an absence before an assignment. Preserve that
    // watermark without changing the strict direct-call removal contract.
    Result recordAbsence(SessionId id, EntityIdentity entity, Revision revision, RecordState state) noexcept;

    std::array<Asset, maxAssets> assets_{};
    std::array<Session, maxSessions> sessions_{};
    std::size_t assetCount_{};
    bool initialized_{};
    SessionId lastSession_{};
};

}
