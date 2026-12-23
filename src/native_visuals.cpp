#include "native_visuals.hpp"
#include <cmath>
#include <algorithm>

namespace unity::prototype {
bool ResidentBackend::beginLoad(const VehicleAsset& asset, LoadTicket ticket) noexcept {
    if (!owner() || !healthy_ || !ticket || !asset.verified_files || !next_) return false;
    auto result = std::find_if(results_.begin(), results_.end(), [](const auto& r) { return !r.ticket; });
    auto slot = std::find_if(templates_.begin(), templates_.end(), [](const auto& t) { return !t.id; });
    if (result == results_.end() || slot == templates_.end()) return false;
    *result = {ticket, {}, false};
    NativeAssetData data;
    if (prepare_(root_, asset, data)) return true;
    NativeAssetProbe probe(std::move(data));
    if (const auto* reason = probe.make_resident(ops_.streams, thread_, slot->resource)) {
        if (std::string_view(reason) == "native_cleanup_failed") healthy_ = false;
        return true;
    }
    slot->id = next_++;
    result->id = slot->id;
    return true;
}
std::optional<LoadTicket> ResidentBackend::poll() noexcept {
    if (!owner()) return {};
    for (auto& result : results_) if (result.ticket && !result.notified) {
        result.notified = true;
        return result.ticket;
    }
    return {};
}
std::optional<std::optional<TemplateId>> ResidentBackend::takeResult(LoadTicket ticket) noexcept {
    if (!owner() || !ticket) return {};
    for (auto& result : results_) if (result.ticket == ticket) {
        auto id = result.id;
        result = {};
        return std::optional<std::optional<TemplateId>>(std::in_place, id);
    }
    return {};
}
void ResidentBackend::cancel(LoadTicket ticket) noexcept {
    if (auto result = takeResult(ticket); result && *result) releaseTemplate(**result);
}
void ResidentBackend::cancelAll() noexcept {
    if (!owner()) return;
    for (auto& result : results_) if (result.ticket) cancel(result.ticket);
}
std::optional<CloneId> ResidentBackend::clone(TemplateId id) noexcept {
    if (!owner() || !healthy_ || !id || !next_ || !ops_.cloneClump || !ops_.frame) return {};
    auto slot = std::find_if(clones_.begin(), clones_.end(), [](const auto& c) { return !c.id; });
    if (slot == clones_.end()) return {};
    for (auto& t : templates_) if (t.id == id) {
        const auto root = ops_.frame(t.resource.clump);
        if (!root) return {};
        auto* copy = ops_.cloneClump(t.resource.clump);
        if (!copy) return {};
        if (copy == t.resource.clump ||
            std::any_of(clones_.begin(), clones_.end(), [copy](const auto& c) { return c.ptr == copy; })) {
            healthy_ = false;
            return {};
        }
        const auto copyRoot = ops_.frame(copy);
        if (!copyRoot || copyRoot == root) {
            // Ownership is uncertain. Preserve the template and disable routing.
            *slot = {next_++, id, copy};
            healthy_ = false;
            return {};
        }
        *slot = {next_++, id, copy};
        return slot->id;
    }
    return {};
}
void ResidentBackend::destroyClone(CloneId id) noexcept {
    if (!owner() || !id) return;
    for (auto& c : clones_) if (c.id == id) {
        if (ops_.streams.destroy_clump(c.ptr)) c = {};
        else healthy_ = false;
        return;
    }
}
void ResidentBackend::releaseTemplate(TemplateId id) noexcept {
    if (!owner() || !id) return;
    for (auto& t : templates_) if (t.id == id) {
        for (const auto& c : clones_) if (c.owner == id) { healthy_ = false; return; }
        if (t.resource.clump) {
            if (!ops_.streams.destroy_clump(t.resource.clump)) { healthy_ = false; return; }
            t.resource.clump = nullptr;
        }
        if (ops_.streams.current_dictionary() == t.resource.dictionary ||
            !ops_.streams.destroy_dictionary(t.resource.dictionary)) { healthy_ = false; return; }
        t = {};
        return;
    }
}
void* ResidentBackend::clump(CloneId id) const noexcept {
    if (!owner() || !healthy_ || !id) return nullptr;
    for (const auto& c : clones_) if (c.id == id) return c.ptr;
    return nullptr;
}
bool ResidentBackend::empty() const noexcept {
    for (const auto& c : clones_) if (c.id) return false;
    for (const auto& t : templates_) if (t.id) return false;
    for (const auto& r : results_) if (r.ticket) return false;
    return healthy_;
}

bool LocalResolver::valid(Binding& b) noexcept {
    return b.reference && b.reference == b.original && ops_.lookup(b.handle) == b.reference &&
        ops_.hasRef(b.reference, &b.reference) == 1 && ops_.model(b.reference) == 560;
}
bool LocalResolver::bind(const VehicleKey& key, std::uint32_t handle) noexcept {
    if (GetCurrentThreadId() != thread_ || !key.session || !key.generation || !nextLife_) return false;
    auto* entity = ops_.lookup(handle);
    if (!entity || ops_.model(entity) != 560) return false;
    for (auto& b : bindings_) if (b.key.session && (b.key.vehicleId == key.vehicleId || b.original == entity)) return false;
    for (auto& b : bindings_) if (!b.key.session) {
        b = {key, handle, nextLife_++, entity, entity};
        ops_.registerRef(entity, &b.reference);
        const int membership = ops_.hasRef(entity, &b.reference);
        if (membership == 1) return true;
        if (membership == 0) b = {};
        // Registration can fail silently. Leave storage reserved until shutdown.
        return false;
    }
    return false;
}
std::optional<LocalEntity> LocalResolver::resolve(const VehicleKey& key) noexcept {
    if (GetCurrentThreadId() != thread_) return {};
    for (auto& b : bindings_) if (b.key == key && valid(b)) return LocalEntity{b.handle, b.lifetime, 560, key};
    return {};
}
void* LocalResolver::entity(const VehicleKey& key) noexcept {
    if (!resolve(key)) return nullptr;
    for (auto& b : bindings_) if (b.key == key) return b.reference;
    return nullptr;
}
std::optional<VehicleKey> LocalResolver::match(void* stock) noexcept {
    if (GetCurrentThreadId() != thread_ || !stock) return {};
    std::optional<VehicleKey> found;
    for (auto& b : bindings_) if (b.key.session && valid(b) && ops_.stock(b.reference) == stock) {
        if (found) return {};
        found = b.key;
    }
    return found;
}
bool LocalResolver::clear() noexcept {
    if (GetCurrentThreadId() != thread_) return false;
    bool ok = true;
    for (auto& b : bindings_) {
        if (!b.key.session) continue;
        if (b.reference) {
            if (ops_.lookup(b.handle) != b.reference) { ok = false; continue; }
            // The engine may have exhausted references or registration may be uncertain.
            // Only clear storage after a verified removal; otherwise retain it.
            if (ops_.hasRef(b.reference, &b.reference) != 1) { ok = false; continue; }
            ops_.unregisterRef(b.reference, &b.reference);
            if (ops_.hasRef(b.original, &b.reference) != 0) { ok = false; continue; }
        }
        b = {};
    }
    return ok;
}
std::array<unsigned char, 8> gatewayPatch(std::uintptr_t target) noexcept {
    auto bytes = originalEntry;
    bytes[0] = 0xE9;
    const auto displacement = static_cast<std::uint32_t>(target - (drawEntry + 5));
    for (unsigned i = 0; i < 4; ++i) bytes[i+1] = static_cast<unsigned char>(displacement >> (i*8));
    bytes[5] = bytes[6] = 0x90;
    return bytes;
}

static bool finite(const Matrix& m) noexcept {
    for (const auto* v : {m.right, m.up, m.at, m.pos})
        for (int i = 0; i < 3; ++i) if (!std::isfinite(v[i])) return false;
    return true;
}
void* DrawRouter::draw(void* stock, std::uintptr_t caller, Render original) noexcept {
    if (!original) return stock;
    if (GetCurrentThreadId() != thread_ || caller != drawCaller || !eligible_ ||
        inDraw_ || !backend_.healthy()) return original(stock);
    const auto key = resolver_.match(stock);
    if (!key || !eligible_(resolver_.entity(*key), stock)) return original(stock);
    const auto cloneId = visuals_.drawSelection(key->vehicleId);
    if (!cloneId) return original(stock);
    const auto clone = backend_.clump(*cloneId);
    const auto& ops = backend_.ops();
    if (!clone || clone == stock || !ops.frame || !ops.ltm || !ops.transform || !ops.update) return original(stock);
    auto* source = ops.frame(stock);
    auto* target = ops.frame(clone);
    if (!source || !target || source == target) return original(stock);
    const auto* sourceMatrix = ops.ltm(source);
    const auto* targetMatrix = ops.ltm(target);
    if (!sourceMatrix || !targetMatrix || !finite(*sourceMatrix) || !finite(*targetMatrix)) return original(stock);
    const Matrix live = *sourceMatrix;
    const Matrix saved = *targetMatrix;
    auto* previousDictionary = ops.streams.current_dictionary();
    inDraw_ = true;
    const bool transformed = ops.transform(target, &live, 0) && ops.update(target);
    if (transformed) original(clone);
    const bool restored = ops.transform(target, &saved, 0) && ops.update(target);
    if (ops.streams.current_dictionary() != previousDictionary)
        ops.streams.set_dictionary(previousDictionary);
    const bool dictionaryRestored = ops.streams.current_dictionary() == previousDictionary;
    inDraw_ = false;
    if (!restored || !dictionaryRestored) disable();
    return transformed ? stock : original(stock);
}
}


