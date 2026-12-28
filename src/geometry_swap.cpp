#include "geometry_swap.h"
#include <algorithm>

namespace unity::models {
void GeometrySwap::sync(ModelTable& table, std::span<const std::pair<int, void*>> base_to_custom, bool wanted, Filter filter) noexcept {
    for (auto& r : records_) {
        if (!r.atomic) continue;
        // The atomic may only be read while its owner is still in the table.
        const bool alive = table.holds(r.kind, r.entity, r.clump, r.base_model) && ops_.geometry(r.atomic) == r.custom;
        if (alive && wanted && (!filter || filter(r.kind, r.entity, r.base_model))) continue;
        if (alive) { ops_.set(r.atomic, r.original); ++counters_.restored; }
        else ++counters_.dropped;
        ops_.release(r.original);
        r = {};
        --counters_.active;
    }
    if (!wanted) return;
    for (const unsigned kind : {heldWeaponKind, objectKind}) table.each(kind, [&](const ModelEntry& e) {
        if (filter && !filter(kind, e.entity, e.base_model)) return;
        const auto custom = std::find_if(base_to_custom.begin(), base_to_custom.end(), [&](const auto& c) { return c.first == e.base_model; });
        if (custom == base_to_custom.end() || !custom->second) return;
        auto slot = records_.end();
        for (auto r = records_.begin(); r != records_.end(); ++r) {
            if (r->atomic && r->kind == kind && r->entity == e.entity && r->clump == e.clump) return;
            if (!r->atomic && slot == records_.end()) slot = r;
        }
        auto* atomic = ops_.body(e.clump);
        auto* original = atomic ? ops_.geometry(atomic) : nullptr;
        if (slot == records_.end() || !original || original == custom->second) return;
        ops_.add_ref(original);
        ops_.set(atomic, custom->second);
        *slot = {kind, e.entity, e.clump, e.base_model, atomic, original, custom->second};
        ++counters_.swapped;
        ++counters_.active;
    });
}
}
