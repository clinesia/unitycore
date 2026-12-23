#include "asset_protocol_adapter.h"

namespace unity::offline::v2 {
namespace {
Diagnostic map(const EventResult& result) noexcept {
    Error error = Error::InternalError;
    if (result.status == EventStatus::Accepted) error = Error::None;
    else if (result.status == EventStatus::ConsumerRejected) error = Error::ConsumerRejected;
    else if (result.status == EventStatus::Rejected) {
        switch (result.result) {
        case Result::UnknownAsset: error = Error::UnknownAsset; break;
        case Result::WrongVersion: error = Error::WrongVersion; break;
        case Result::DuplicateAssignment: error = Error::DuplicateAssignment; break;
        case Result::StaleRevision: error = Error::StaleRevision; break;
        case Result::StaleGeneration: error = Error::StaleGeneration; break;
        case Result::NotAssigned: case Result::UnknownEntity: error = Error::NotAssigned; break;
        case Result::Capacity: error = Error::Capacity; break;
        default: error = Error::Malformed; break;
        }
    }
    return {error, fatalDefault(error), result.capacity};
}
}
bool AssetProtocolAdapter::initialize(const uc::release::ManifestRevisionStore& store,
    const std::filesystem::path& root) {
    if (verified_) return false;
    const auto inspected = store.inspect(root);
    if (inspected.result.status != uc::release::RevisionStatus::Ok || !inspected.manifest ||
        !inspected.result.record) return false;
    const auto& record = *inspected.result.record;
    const auto& manifest = *inspected.manifest;
    if (manifest.manifest_version != record.checkpoint.revision ||
        inspected.digest != record.checkpoint.manifestDigest ||
        manifest.vehicles.size() > AssetAssignments::maxAssets) return false;
    std::array<AssetDefinition, AssetAssignments::maxAssets> definitions{};
    for (std::size_t i = 0; i < manifest.vehicles.size(); ++i)
        definitions[i] = {manifest.vehicles[i].asset_id, record.checkpoint.revision};
    if (coordinator_.initialize(std::span(definitions).first(manifest.vehicles.size())) != Result::Ok)
        return false;
    catalog_ = {record.catalog, record.checkpoint.revision, inspected.digest};
    key_ = record.keyDigest;
    verified_ = true;
    return true;
}
bool AssetProtocolAdapter::publish(const SessionSnapshot& snapshot) noexcept {
    if (!mock_.publish(snapshot)) return false;
    snapshot_ = snapshot;
    return true;
}
Diagnostic AssetProtocolAdapter::open() noexcept {
    if (!verified() || session_ || request_ == UINT64_MAX) return {Error::InternalError, true};
    const auto result = coordinator_.process(OpenSessionEvent{++request_});
    if (result.status != EventStatus::Accepted) return {map(result).error, true, result.capacity};
    session_ = result.session;
    enabled_ = false;
    suppressed_.fill(0);
    return {};
}
Diagnostic AssetProtocolAdapter::close() noexcept {
    enabled_ = false;
    if (!session_) return {};
    const auto result = coordinator_.process(CloseSessionEvent{session_});
    if (result.status == EventStatus::Accepted) {
        session_ = 0;
        suppressed_.fill(0);
    }
    return map(result);
}
void AssetProtocolAdapter::unsuppress(EntityId entity) noexcept {
    for (auto& id : suppressed_) if (id == entity) id = 0;
}
void AssetProtocolAdapter::suppress(EntityIdentity entity, Revision revision) noexcept {
    // Only active assignments can require suppression, so 64 slots suffice.
    for (std::size_t i = 0; i < snapshot_.count; ++i) {
        const auto& current = snapshot_.assignments[i];
        if (current.entity.id != entity.id) continue;
        if (current.entity.generation > entity.generation ||
            (current.entity.generation == entity.generation && revision && revision < current.revision)) return;
        if (std::find(suppressed_.begin(), suppressed_.end(), entity.id) != suppressed_.end()) return;
        const auto free = std::find(suppressed_.begin(), suppressed_.end(), EntityId{});
        if (free != suppressed_.end()) *free = entity.id;
        return;
    }
}
Diagnostic AssetProtocolAdapter::apply(const Message& message) noexcept {
    const auto b = message.body;
    const EntityIdentity entity{number(b.first(8)), number(b.subspan(8,8))};
    Diagnostic result;
    switch (message.kind) {
    case Kind::Assign: {
        const auto version = static_cast<std::uint32_t>(number(b.subspan(24,4)));
        if (version != catalog_.revision) result = {Error::WrongVersion};
        else result = map(coordinator_.process(AssignEvent{session_, entity,
            {reinterpret_cast<const char*>(b.data()+29), b.size()-29}, version, number(b.subspan(16,8))}));
        break;
    }
    case Kind::Remove: result = map(coordinator_.process(RemoveEvent{session_, entity, number(b.subspan(16,8))})); break;
    case Kind::Retire: result = map(coordinator_.process(RetireEvent{session_, entity})); break;
    default: return {Error::Malformed, true};
    }
    if (result.error == Error::None) unsuppress(entity.id);
    if (result.error == Error::UnknownAsset || result.error == Error::WrongVersion ||
        result.error == Error::Capacity || result.error == Error::ConsumerRejected)
        suppress(entity, message.kind == Kind::Retire ? 0 : number(b.subspan(16,8)));
    result.reply = message.sequence;
    return result;
}
bool AssetProtocolAdapter::completeSnapshot(std::size_t count) noexcept {
    if (!session_ || snapshot_.count != count) return false;
    enabled_ = true;
    return true;
}
bool AssetProtocolAdapter::visible(EntityIdentity entity) const noexcept {
    return enabled_ && std::find(suppressed_.begin(), suppressed_.end(), entity.id) == suppressed_.end() &&
        coordinator_.assignment(session_, entity).has_value();
}
}
