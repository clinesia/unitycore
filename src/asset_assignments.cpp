#include "asset_assignments.h"
#include <algorithm>
#include <limits>
#include <utility>

namespace unity::offline {

Result AssetAssignments::initialize(std::span<const AssetDefinition> catalog) noexcept {
    if (initialized_) return Result::AlreadyInitialized;
    if (catalog.size() > maxAssets) return Result::Capacity;
    // Validate everything before publishing any entries.
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        const auto& asset = catalog[i];
        if (!valid_asset_id(asset.id) || !asset.version) return Result::InvalidInput;
        for (const auto& previous : catalog.first(i)) {
            if (asset.id == previous.id) return Result::DuplicateAsset;
        }
    }
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        std::ranges::copy(catalog[i].id, assets_[i].id.begin());
        assets_[i].version = catalog[i].version;
    }
    assetCount_ = catalog.size();
    initialized_ = true;
    return Result::Ok;
}

std::optional<SessionId> AssetAssignments::openSession() noexcept {
    if (!initialized_ || lastSession_ == std::numeric_limits<SessionId>::max()) return {};
    for (auto& session : sessions_) {
        if (!session.id) {
            session.id = ++lastSession_;
            return session.id;
        }
    }
    return {};
}

Result AssetAssignments::closeSession(SessionId id) noexcept {
    auto* session = findSession(id);
    if (!session) return Result::UnknownSession;
    *session = {};
    return Result::Ok;
}

Result AssetAssignments::assign(SessionId id, EntityIdentity entity, std::string_view assetId, std::uint32_t version,
    Revision revision) noexcept {
    if (!initialized_) return Result::NotInitialized;
    if (!id || !entity.id || !entity.generation || !valid_asset_id(assetId) || !version || !revision)
        return Result::InvalidInput;
    auto* session = findSession(id);
    if (!session) return Result::UnknownSession;
    const auto asset = findAsset(assetId);
    if (!asset) return Result::UnknownAsset;
    if (assets_[*asset].version != version) return Result::WrongVersion;
    auto* record = findRecord(*session, entity.id);
    const bool wasActive = record && record->state == RecordState::Active;
    if (record) {
        if (entity.generation < record->generation) return Result::StaleGeneration;
        if (entity.generation == record->generation) {
            if (record->state == RecordState::Retired) return Result::StaleGeneration;
            if (revision < record->revision || (revision == record->revision && !wasActive))
                return Result::StaleRevision;
            if (wasActive) return Result::DuplicateAssignment;
        }
    }
    if (!wasActive && session->count >= maxAssignmentsPerSession) return Result::Capacity;
    if (!record) {
        // Empty records have ID zero. History is retained through session close.
        record = freeRecord(*session);
        if (!record) return Result::Capacity;
    }
    *record = {entity.id, entity.generation, revision, *asset, RecordState::Active};
    if (!wasActive) ++session->count;
    return Result::Ok;
}

Result AssetAssignments::remove(SessionId id, EntityIdentity entity, Revision expectedRevision) noexcept {
    if (!initialized_) return Result::NotInitialized;
    if (!id || !entity.id || !entity.generation || !expectedRevision) return Result::InvalidInput;
    auto* session = findSession(id);
    if (!session) return Result::UnknownSession;
    auto* record = findRecord(*session, entity.id);
    if (!record) return Result::NotAssigned;
    if (record->generation != entity.generation || record->state == RecordState::Retired)
        return Result::StaleGeneration;
    if (record->state != RecordState::Active) return Result::NotAssigned;
    if (expectedRevision != record->revision) return Result::StaleRevision;
    record->state = RecordState::Inactive;
    --session->count;
    return Result::Ok;
}

Result AssetAssignments::removeEntity(SessionId id, EntityIdentity entity) noexcept {
    if (!initialized_) return Result::NotInitialized;
    if (!id || !entity.id || !entity.generation) return Result::InvalidInput;
    auto* session = findSession(id);
    if (!session) return Result::UnknownSession;
    auto* record = findRecord(*session, entity.id);
    if (!record) return Result::UnknownEntity;
    if (record->generation != entity.generation || record->state == RecordState::Retired)
        return Result::StaleGeneration;
    if (record->state == RecordState::Active) --session->count;
    record->state = RecordState::Retired;
    return Result::Ok;
}

Result AssetAssignments::recordAbsence(SessionId id, EntityIdentity entity, Revision revision,
    RecordState state) noexcept {
    if (!initialized_) return Result::NotInitialized;
    if (!id || !entity.id || !entity.generation || (state == RecordState::Inactive && !revision))
        return Result::InvalidInput;
    auto* session = findSession(id);
    if (!session) return Result::UnknownSession;
    auto* record = findRecord(*session, entity.id);
    if (record) {
        if (entity.generation < record->generation) return Result::StaleGeneration;
        if (entity.generation == record->generation) {
            if (record->state == RecordState::Retired) return Result::StaleGeneration;
            if (state == RecordState::Inactive && (revision < record->revision ||
                (revision == record->revision && record->state == RecordState::Inactive)))
                return Result::StaleRevision;
        }
    } else {
        record = freeRecord(*session);
        if (!record) return Result::Capacity;
    }
    if (record->state == RecordState::Active) --session->count;
    *record = {entity.id, entity.generation, revision, 0, state};
    return Result::Ok;
}

std::optional<AssignmentInfo> AssetAssignments::assignment(SessionId id, EntityIdentity entity) const noexcept {
    const auto* session = findSession(id);
    if (!session || !entity.id || !entity.generation) return {};
    const auto* record = findRecord(*session, entity.id);
    if (!record || record->generation != entity.generation || record->state != RecordState::Active) return {};
    const auto& asset = assets_[record->assetIndex];
    return AssignmentInfo{asset.id.data(), asset.version, record->revision};
}

std::size_t AssetAssignments::assignmentCount(SessionId id) const noexcept {
    const auto* session = findSession(id);
    return session ? session->count : 0;
}

std::optional<std::size_t> AssetAssignments::findAsset(std::string_view id) const noexcept {
    if (!valid_asset_id(id)) return {};
    for (std::size_t i = 0; i < assetCount_; ++i) {
        if (id == assets_[i].id.data()) return i;
    }
    return {};
}

const AssetAssignments::Session* AssetAssignments::findSession(SessionId id) const noexcept {
    if (!id) return nullptr;
    for (const auto& session : sessions_) {
        if (session.id == id) return &session;
    }
    return nullptr;
}

AssetAssignments::Session* AssetAssignments::findSession(SessionId id) noexcept {
    return const_cast<Session*>(std::as_const(*this).findSession(id));
}

const AssetAssignments::Record* AssetAssignments::findRecord(const Session& session, EntityId id) noexcept {
    const auto found = std::ranges::find(session.records, id, &Record::id);
    return found == session.records.end() ? nullptr : &*found;
}

AssetAssignments::Record* AssetAssignments::findRecord(Session& session, EntityId id) noexcept {
    return const_cast<Record*>(findRecord(std::as_const(session), id));
}

AssetAssignments::Record* AssetAssignments::freeRecord(Session& session) noexcept {
    const auto found = std::ranges::find(session.records, EntityId{}, &Record::id);
    return found == session.records.end() ? nullptr : &*found;
}

}
