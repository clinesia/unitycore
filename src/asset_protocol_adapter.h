#pragma once
#include "assignment_events.h"
#include "manifest_revision_store.h"
#include "protocol_v2_offline.h"

namespace unity::offline::v2 {
struct Catalog {
    Id id{};
    std::uint32_t revision{};
    uc::release::Digest digest{};
    bool operator==(const Catalog&) const = default;
};
struct Diagnostic {
    Error error{Error::None};
    bool fatal{};
    CapacityLimit capacity{CapacityLimit::None};
    std::uint64_t reply{};
    bool cleanupPending{};
};
// One immutable verified catalog, one synthetic manager session. The caller
// serializes access and keeps the mock consumer alive. No runtime publication.
class AssetProtocolAdapter final : private IMockAssignmentConsumer {
public:
    explicit AssetProtocolAdapter(IMockAssignmentConsumer& mock) : mock_(mock), coordinator_(*this) {}
    bool initialize(const uc::release::ManifestRevisionStore& store, const std::filesystem::path& root);
    bool verified() const noexcept { return verified_ && !invalidated_; }
    Catalog catalog() const noexcept { return catalog_; }
    uc::release::Digest catalogKey() const noexcept { return key_; }
private:
    friend class AssetSession;
    void invalidate() noexcept { invalidated_ = true; }
    Diagnostic open() noexcept;
    Diagnostic close() noexcept;
    // Only messages returned by decodeMessage, of assignment-event kinds.
    Diagnostic apply(const Message& message) noexcept;
    bool completeSnapshot(std::size_t count) noexcept;
    bool visible(EntityIdentity entity) const noexcept;
    std::size_t count() const noexcept { return snapshot_.count; }
    bool publish(const SessionSnapshot& snapshot) noexcept override;
    void suppress(EntityIdentity entity, Revision revision) noexcept;
    void unsuppress(EntityId entity) noexcept;
    IMockAssignmentConsumer& mock_;
    AssignmentEventCoordinator coordinator_;
    Catalog catalog_{};
    uc::release::Digest key_{};
    bool verified_{};
    bool invalidated_{};
    bool enabled_{};
    SessionId session_{};
    std::uint64_t request_{};
    SessionSnapshot snapshot_{};
    std::array<EntityId, AssetAssignments::maxAssignmentsPerSession> suppressed_{};
};
}
