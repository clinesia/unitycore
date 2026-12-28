#include "model_table.h"
#include <algorithm>

namespace unity::models {
void ModelTable::refresh(unsigned kind, std::span<const int> base_models) noexcept {
    if (kind >= kindCount) return;
    auto& entries = entries_[kind];
    const auto known = std::span(entries).first(count_[kind]);
    std::size_t fresh = 0;
    int size = 0;
    if (!base_models.empty() && pools_.slots(pools_.user, kind, flags_, size) && size > 0 && static_cast<std::size_t>(size) <= flags_.size()) {
        for (int slot = 0; slot < size && fresh < capacity; ++slot) {
            if (flags_[slot] & 0x80) continue;
            ModelEntry e;
            e.handle = (static_cast<std::uint32_t>(slot) << 8) | flags_[slot];
            e.entity = pools_.scan(pools_.user, kind, e.handle);
            if (!e.entity) continue;
            e.base_model = pools_.model(pools_.user, kind, e.entity);
            if (std::find(base_models.begin(), base_models.end(), e.base_model) == base_models.end()) continue;
            e.clump = pools_.clump(pools_.user, kind, e.entity);
            if (!e.clump || !pools_.wanted(pools_.user, kind, e.entity)) continue;
            for (const auto& k : known)
                if (k.handle == e.handle && k.entity == e.entity && k.clump == e.clump && k.base_model == e.base_model) { e.rest = k.rest; break; }
            next_[fresh++] = e;
        }
    }
    std::copy_n(next_.begin(), fresh, entries.begin());
    count_[kind] = fresh;
}
void* ModelTable::match(unsigned kind, void* clump, int& base_model) const noexcept {
    if (kind >= kindCount || !clump) return nullptr;
    for (const auto& e : std::span(entries_[kind]).first(count_[kind])) {
        if (e.clump != clump) continue;
        if (pools_.entity(pools_.user, kind, e.handle) != e.entity || pools_.model(pools_.user, kind, e.entity) != e.base_model ||
            pools_.clump(pools_.user, kind, e.entity) != clump) return nullptr;
        base_model = e.base_model;
        return e.entity;
    }
    return nullptr;
}
bool ModelTable::holds(unsigned kind, const void* entity, const void* clump, int base_model) const noexcept {
    if (kind >= kindCount) return false;
    for (const auto& e : std::span(entries_[kind]).first(count_[kind]))
        if (e.entity == entity && e.clump == clump && e.base_model == base_model) return true;
    return false;
}
}
