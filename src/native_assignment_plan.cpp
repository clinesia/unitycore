#include "native_assignment_plan.h"
#include <algorithm>

namespace unity::integration {
using offline::EntityIdentity;

const char* toString(Outcome outcome) noexcept {
    switch (outcome) {
    case Outcome::Custom: return "custom";
    case Outcome::NotVisible: return "stock_not_visible";
    case Outcome::UnknownAsset: return "stock_unknown_asset";
    case Outcome::WrongVersion: return "stock_wrong_version";
    case Outcome::Unresolved: return "stock_unresolved_subject";
    case Outcome::KindMismatch: return "stock_kind_mismatch";
    case Outcome::ModelMismatch: return "stock_model_mismatch";
    case Outcome::DuplicateSubject: return "stock_duplicate_subject";
    case Outcome::Capacity: return "stock_capacity";
    }
    return "stock_unknown";
}

std::size_t NativePlan::custom(AssetKind kind) const noexcept {
    std::size_t n = 0;
    for (const auto& slot : slots[static_cast<std::size_t>(kind)]) n += slot.handle != 0;
    return n;
}

std::vector<CatalogAsset> vehicleCatalog(const uc::security::Manifest& manifest, std::uint32_t revision) {
    std::vector<CatalogAsset> result;
    for (const auto& v : manifest.vehicles)
        if (v.base_model >= 400 && v.base_model <= 611)
            result.push_back({v.asset_id, revision, AssetKind::Vehicle, v.base_model});
    return result;
}

bool NativeAssignmentBridge::setCatalog(std::span<const CatalogAsset> catalog) noexcept {
    if (assetCount_ || catalog.empty() || catalog.size() > assets_.size()) return false;
    std::array<Asset, offline::AssetAssignments::maxAssets> staged{};
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        const auto& in = catalog[i];
        if (!unity::valid_asset_id(in.id) || !in.version ||
            (in.kind != AssetKind::Vehicle && in.kind != AssetKind::Weapon)) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (std::string_view(staged[j].id.data()) == in.id) return false;
        std::copy(in.id.begin(), in.id.end(), staged[i].id.begin());
        staged[i].version = in.version;
        staged[i].kind = in.kind;
        staged[i].baseModel = in.baseModel;
    }
    assets_ = staged;
    assetCount_ = catalog.size();
    return true;
}

std::optional<std::size_t> NativeAssignmentBridge::find(std::string_view id) const noexcept {
    for (std::size_t i = 0; i < assetCount_; ++i)
        if (std::string_view(assets_[i].id.data()) == id) return i;
    return std::nullopt;
}

bool NativeAssignmentBridge::matches(std::string_view id, AssetKind kind, std::uint32_t version) const noexcept {
    const auto index = find(id);
    return index && assets_[*index].kind == kind && assets_[*index].version == version;
}

const char* NativeAssignmentBridge::assetId(std::size_t index) const noexcept {
    return index < assetCount_ ? assets_[index].id.data() : "";
}

bool NativeAssignmentBridge::publish(const offline::SessionSnapshot& snapshot) noexcept {
    // Structural check only; per-entity problems degrade that entity to stock at plan time.
    if (!assetCount_ || snapshot.count > snapshot.assignments.size() || (!snapshot.open && snapshot.count)) return false;
    snapshot_ = snapshot;
    ++revision_;
    return true;
}

NativePlan NativeAssignmentBridge::plan(const VisibilityGate& gate, const SubjectResolver& resolver) const noexcept {
    NativePlan plan;
    plan.session = snapshot_.open ? snapshot_.id : 0;
    plan.revision = revision_;
    if (!snapshot_.open) return plan; // closed session: every entity stock
    plan.count = snapshot_.count;
    // Pass 1: per-entity eligibility.
    for (std::size_t i = 0; i < snapshot_.count; ++i) {
        const auto& a = snapshot_.assignments[i];
        auto& e = plan.entries[i];
        e.entity = a.entity;
        if (!gate.visible(a.entity)) { e.outcome = Outcome::NotVisible; continue; }
        const auto index = find(std::string_view(a.assetId.data()));
        if (!index) { e.outcome = Outcome::UnknownAsset; continue; }
        e.asset = *index;
        const auto& asset = assets_[*index];
        e.kind = asset.kind;
        if (a.version != asset.version) { e.outcome = Outcome::WrongVersion; continue; }
        const auto subject = resolver.resolve(a.entity);
        if (!subject || !subject->handle) { e.outcome = Outcome::Unresolved; continue; }
        e.handle = subject->handle;
        if (subject->kind != asset.kind) { e.outcome = Outcome::KindMismatch; continue; }
        if (subject->model != asset.baseModel) { e.outcome = Outcome::ModelMismatch; continue; }
        e.lifetime = subject->lifetime;
        e.heldObject = subject->heldObject;
        e.outcome = Outcome::Custom; // provisional
    }
    // Pass 2: an ambiguous local entity (two server entities bound to it) stays stock.
    for (std::size_t i = 0; i < plan.count; ++i) {
        auto& e = plan.entries[i];
        if (e.outcome != Outcome::Custom && e.outcome != Outcome::DuplicateSubject) continue;
        for (std::size_t j = i + 1; j < plan.count; ++j) {
            auto& f = plan.entries[j];
            if ((f.outcome == Outcome::Custom || f.outcome == Outcome::DuplicateSubject) && f.handle == e.handle)
                e.outcome = f.outcome = Outcome::DuplicateSubject;
        }
    }
    // Pass 3: slots in ascending server entity id (deterministic, independent of delivery order).
    std::array<std::size_t, offline::AssetAssignments::maxAssignmentsPerSession> order{};
    for (std::size_t i = 0; i < plan.count; ++i) order[i] = i;
    std::sort(order.begin(), order.begin() + plan.count, [&](std::size_t l, std::size_t r) {
        return plan.entries[l].entity.id < plan.entries[r].entity.id;
    });
    std::array<std::size_t, kindCount> used{};
    for (std::size_t k = 0; k < plan.count; ++k) {
        auto& e = plan.entries[order[k]];
        if (e.outcome != Outcome::Custom) continue;
        auto& n = used[static_cast<std::size_t>(e.kind)];
        if (n == slotsPerKind) { e.outcome = Outcome::Capacity; continue; }
        e.slot = static_cast<std::uint8_t>(n + 1);
        plan.slots[static_cast<std::size_t>(e.kind)][n] = {e.handle, e.asset, e.entity, e.lifetime, e.heldObject};
        ++n;
    }
    return plan;
}
}
