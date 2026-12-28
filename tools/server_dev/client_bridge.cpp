#include "client_bridge.h"
#include <algorithm>
#include <charconv>

namespace unity::devlink {
using namespace integration;

namespace {
offline::EntityId entityId(AssetKind kind, std::uint16_t serverId) noexcept {
    return serverId + 1 + (kind == AssetKind::Weapon ? weaponOffset : 0);
}

// The server emits space-delimited fields and newline-terminated rows.
std::string_view take(std::string_view& text, char delimiter) noexcept {
    const auto end = text.find(delimiter);
    const auto field = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return field;
}

template<class T>
bool number(std::string_view field, T& value) noexcept {
    if (field.empty()) return false;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

class CurrentSubjects final : public VisibilityGate, public SubjectResolver {
public:
    CurrentSubjects(const SessionId& connection, offline::SessionId session, std::span<const LocalBinding> current)
        : connection_(connection), session_(session), current_(current) {}

    bool visible(offline::EntityIdentity) const noexcept override { return session_ != 0; }

    std::optional<LocalSubject> resolve(offline::EntityIdentity entity) const noexcept override {
        const LocalBinding* match = nullptr;
        for (const auto& binding : current_) {
            if (binding.connection != connection_ || binding.session != session_ ||
                entityId(binding.subject.kind, binding.serverId) != entity.id) continue;
            if (match || binding.generation != entity.generation) return {};
            match = &binding;
        }
        if (!match || !match->subject.handle || !match->subject.lifetime) return {};
        const auto& subject = match->subject;
        if (subject.kind == AssetKind::Weapon && (match->driving || !subject.heldObject)) return {};
        for (const auto& other : current_) {
            if (&other == match || other.connection != connection_ || other.session != session_) continue;
            if (other.subject.handle == subject.handle ||
                (subject.kind == AssetKind::Weapon && other.subject.heldObject == subject.heldObject)) return {};
        }
        return subject;
    }
private:
    const SessionId& connection_;
    offline::SessionId session_;
    std::span<const LocalBinding> current_;
};
}

ClientBridge::ClientBridge(const DevCatalog& catalog, const SessionId& proofSession) : connection_(proofSession) {
    require(connection_ != SessionId{}, "missing authenticated connection identity");
    require(catalog.schema_version == catalogSchemaV2 && catalog.manifest_version <= UINT32_MAX &&
        planner_.setCatalog(catalogAssets(catalog, static_cast<std::uint32_t>(catalog.manifest_version))),
        "catalog outside client assignment limits");
}

bool ClientBridge::accept(std::string_view message) noexcept {
    if (closed_) return false;
    if (message == "pending\n" && !session_) return true;
    if (publish(message)) return true;
    close();
    return false;
}

void ClientBridge::close() noexcept {
    if (closed_) return;
    closed_ = true;
    session_ = 0;
    planner_.publish({});
}

bool ClientBridge::publish(std::string_view message) noexcept {
    if (message.empty() || message.size() > pipeBuffer || message.back() != '\n') return false;
    offline::SessionSnapshot snapshot;
    auto header = take(message, '\n');
    if (take(header, ' ') != "snapshot" || !number(take(header, ' '), snapshot.id) ||
        !snapshot.id || (session_ && snapshot.id != session_) || !number(header, snapshot.count) ||
        snapshot.count > snapshot.assignments.size()) return false;
    snapshot.open = true;
    for (std::size_t i = 0; i < snapshot.count; ++i) {
        auto row = take(message, '\n');
        const auto type = take(row, ' ');
        if (type != "vehicle" && type != "weapon") return false;
        const auto kind = type == "weapon" ? AssetKind::Weapon : AssetKind::Vehicle;
        auto& item = snapshot.assignments[i];
        std::uint16_t id{};
        if (!number(take(row, ' '), id) ||
            !number(take(row, ' '), item.entity.generation) || !item.entity.generation ||
            !number(take(row, ' '), item.revision) || !item.revision ||
            !number(take(row, ' '), item.version) || !valid_asset_id(row) ||
            !planner_.matches(row, kind, item.version)) return false;
        item.entity.id = entityId(kind, id);
        for (std::size_t j = 0; j < i; ++j)
            if (snapshot.assignments[j].entity.id == item.entity.id) return false;
        std::copy(row.begin(), row.end(), item.assetId.begin());
    }
    if (!message.empty() || !planner_.publish(snapshot)) return false;
    session_ = snapshot.id;
    return true;
}

NativePlan ClientBridge::plan(std::span<const LocalBinding> current) const noexcept {
    const CurrentSubjects subjects(connection_, session_, current);
    return planner_.plan(subjects, subjects);
}
}
