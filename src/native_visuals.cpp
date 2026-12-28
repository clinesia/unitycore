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

const char* FixedCloneSet::load(ResidentBackend& backend, std::uint16_t id, const VehicleAsset& asset) noexcept {
    if (!id || !next_) return "clone_id_invalid";
    for (const auto& e : entries_) if (e.id == id) return "clone_id_duplicate";
    auto slot = std::find_if(entries_.begin(), entries_.end(), [](const auto& e) { return !e.id; });
    if (slot == entries_.end()) return "clone_capacity";
    const auto ticket = next_++;
    // The backend prepares (verified read, native validation) and makes the
    // template resident synchronously inside beginLoad, on this owner thread.
    if (!backend.beginLoad(asset, ticket)) return "load_rejected";
    const auto notified = backend.poll();
    const auto result = backend.takeResult(ticket);
    if (!notified || *notified != ticket || !result) return "load_not_completed";
    if (!*result) return "load_failed";
    const auto owner = **result;
    const auto clone = backend.clone(owner);
    if (!clone) {
        backend.releaseTemplate(owner);
        return "clone_failed";
    }
    *slot = {id, owner, *clone};
    return nullptr;
}
std::optional<CloneId> FixedCloneSet::drawSelection(std::uint16_t id) noexcept {
    for (const auto& e : entries_) if (id && e.id == id) return e.clone;
    return {};
}
bool FixedCloneSet::release(ResidentBackend& backend) noexcept {
    for (auto& e : entries_) if (e.id) {
        backend.destroyClone(e.clone);
        backend.releaseTemplate(e.owner);
        e = {};
    }
    return backend.empty();
}
bool FixedCloneSet::empty() const noexcept {
    return std::none_of(entries_.begin(), entries_.end(), [](const auto& e) { return e.id != 0; });
}

bool LocalResolver::valid(Binding& b) noexcept {
    return b.reference && b.reference == b.original && ops_.lookup(b.handle) == b.reference &&
        ops_.hasRef(b.reference, &b.reference) == 1 && ops_.model(b.reference) == model_;
}
bool LocalResolver::bind(const VehicleKey& key, std::uint32_t handle) noexcept {
    if (GetCurrentThreadId() != thread_ || !key.session || !key.generation || !nextLife_) return false;
    auto* entity = ops_.lookup(handle);
    if (!entity || ops_.model(entity) != model_) return false;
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
    for (auto& b : bindings_) if (b.key == key && valid(b)) return LocalEntity{b.handle, b.lifetime, static_cast<std::uint16_t>(model_), key};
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
std::array<unsigned char, 8> gatewayPatch(std::uintptr_t target, std::uintptr_t entry) noexcept {
    auto bytes = originalEntry;
    bytes[0] = 0xE9;
    const auto displacement = static_cast<std::uint32_t>(target - (entry + 5));
    for (unsigned i = 0; i < 4; ++i) bytes[i+1] = static_cast<unsigned char>(displacement >> (i*8));
    bytes[5] = bytes[6] = 0x90;
    return bytes;
}
std::uintptr_t gatewayTarget(const std::array<unsigned char, 8>& patch, std::uintptr_t entry) noexcept {
    if (patch[0] != 0xE9 || patch[5] != 0x90 || patch[6] != 0x90 || patch[7] != originalEntry[7]) return 0;
    std::uint32_t displacement{};
    for (unsigned i = 0; i < 4; ++i) displacement |= static_cast<std::uint32_t>(patch[i+1]) << (i*8);
    return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(entry + 5 + displacement));
}

bool entrySpanApproved(const std::array<unsigned char, 16>& live, const std::array<unsigned char, 16>& disk,
    std::uintptr_t entry, std::uintptr_t hook) noexcept {
    if (live == disk) return true;
    if (!hook || !std::equal(originalEntry.begin(), originalEntry.end(), disk.begin())) return false;
    const auto patch = gatewayPatch(hook, entry);
    if (gatewayTarget(patch, entry) != hook) return false;
    return std::equal(patch.begin(), patch.end(), live.begin()) && std::equal(live.begin() + 8, live.end(), disk.begin() + 8);
}
static bool finite(const Matrix& m) noexcept {
    for (const auto* v : {m.right, m.up, m.at, m.pos})
        for (int i = 0; i < 3; ++i) if (!std::isfinite(v[i])) return false;
    return true;
}
int paintSlot(const std::uint8_t* rgb) noexcept {
    if (!rgb) return 0;
    if (std::equal(primaryPaint.begin(), primaryPaint.end(), rgb)) return 1;
    if (std::equal(secondaryPaint.begin(), secondaryPaint.end(), rgb)) return 2;
    return 0;
}
float wheelChildScale(const Matrix& m, float scale) noexcept {
    constexpr float e = 1e-5f;
    if (!finite(m) || !(scale > 0.f)) return 0.f;
    const float r = m.right[0];
    const bool shape = std::fabs(std::fabs(r) - scale) < e && std::fabs(m.up[1] - r) < e && std::fabs(m.at[2] - scale) < e &&
        std::fabs(m.right[1]) < e && std::fabs(m.right[2]) < e && std::fabs(m.up[0]) < e && std::fabs(m.up[2]) < e &&
        std::fabs(m.at[0]) < e && std::fabs(m.at[1]) < e &&
        std::fabs(m.pos[0]) < e && std::fabs(m.pos[1]) < e && std::fabs(m.pos[2]) < e;
    return shape ? r : 0.f;
}
bool presentationComplete(bool stationary, const WheelDiscovery& w) noexcept {
    return stationary || (!w.incomplete && w.expected > 0 && w.found == w.expected && w.mirrored == w.expected);
}
WheelScan scanClone(const void* clump, float scale, ReadMemory read, AtomicVisit visit, void* context) noexcept {
    struct Object { std::uint8_t type, subtype, flags, privateFlags; void* parent; };
    static_assert(sizeof(Object) == 8 && sizeof(void*) == 4, "x86 RenderWare layout");
    constexpr std::uintptr_t listHead = 0x08, clumpLink = 0x40, modelling = 0x10;
    WheelScan scan{};
    if (!clump || !read) return scan;
    const auto head = reinterpret_cast<std::uintptr_t>(clump) + listHead;
    std::uintptr_t link{};
    if (!read(reinterpret_cast<const void*>(head), &link, sizeof(link))) return scan;
    bool readable = true;
    unsigned visited = 0;
    for (; link && link != head && visited < maxCloneAtomics; ++visited) {
        const auto atomic = link - clumpLink;
        Object object{};
        if (!read(reinterpret_cast<const void*>(atomic), &object, sizeof(object))) return scan;
        float lateral = 0.f;
        void* dummy = nullptr;
        Matrix child{};
        Object frame{};
        const auto* parent = static_cast<const std::uint8_t*>(object.parent);
        if (!parent || !read(parent + modelling, &child, sizeof(child)) || !read(parent, &frame, sizeof(frame))) {
            readable = false;
        } else {
            lateral = wheelChildScale(child, scale);
            dummy = frame.parent;
            if (lateral != 0.f && !dummy) readable = false;
        }
        if (lateral != 0.f) ++scan.found;
        if (visit && !visit(context, atomic, lateral, dummy)) { scan.aborted = true; return scan; }
        if (!read(reinterpret_cast<const void*>(link), &link, sizeof(link))) return scan;
    }
    scan.walked = link == head;
    scan.framesReadable = readable;
    return scan;
}
int wheelNode(const Matrix& rest) noexcept {
    if (!finite(rest)) return 0;
    const bool left = rest.pos[0] < 0.f, front = rest.pos[1] >= 0.f;
    return left ? (front ? carWheelLF : carWheelLB) : (front ? carWheelRF : carWheelRB);
}
bool mirroredWheel(const Matrix& stock, const Matrix& rest, float lateral, float scale, float suspension,
    Matrix& out) noexcept {
    if (!finite(stock) || !finite(rest) || !std::isfinite(suspension) || std::fabs(suspension) > 2.f ||
        !(scale > 0.f) || std::fabs(std::fabs(lateral) - scale) > 1e-5f) return false;
    for (const auto* v : {stock.right, stock.up, stock.at}) {
        const float length = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        if (!(length > 0.01f && length < 10.f)) return false;
    }
    out = {};
    // child = diag(r, r, s) without translation, so child^-1 * stock divides the rows.
    for (int i = 0; i < 3; ++i) {
        out.right[i] = stock.right[i] / lateral;
        out.up[i] = stock.up[i] / lateral;
        out.at[i] = stock.at[i] / scale;
        out.pos[i] = rest.pos[i];
    }
    out.pos[2] += suspension;
    out.flags = 0; // general matrix: no orthonormal or identity claim
    return finite(out);
}
void* DrawRouter::draw(void* stock, std::uintptr_t caller, Render original) noexcept {
    if (!original) return stock;
    if (GetCurrentThreadId() != thread_ || !accepts(caller) || !eligible_ ||
        inDraw_ || faults_ || !backend_.healthy()) return original(stock);
    std::uint16_t id{};
    void* entity{};
    if (models_) entity = models_->match(stock, id);
    else if (const auto key = resolver_.match(stock)) { id = key->vehicleId; entity = resolver_.entity(*key); }
    if (!entity || !eligible_(entity, stock)) return original(stock);
    const auto cloneId = selector_ ? selector_->drawSelection(id) : visuals_.drawSelection(id);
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
    bool drawn = false, undone = true;
    if (transformed) {
        PresentationState state;
        const bool presented = !present_ || present_(entity, clone, state);
        if (presented) { original(clone); drawn = true; }
        // Partial presentation is undone even when the clone was not drawn.
        undone = !restore_ || restore_(state);
    }
    const bool restored = ops.transform(target, &saved, 0) && ops.update(target);
    if (drawn && overlay_) undone = overlay_(entity, stock, original) && undone;
    if (ops.streams.current_dictionary() != previousDictionary)
        ops.streams.set_dictionary(previousDictionary);
    const bool dictionaryRestored = ops.streams.current_dictionary() == previousDictionary;
    inDraw_ = false;
    faults_ |= (restored ? 0u : faultRoot) | (dictionaryRestored ? 0u : faultDictionary) | (undone ? 0u : faultPresentation);
    if (faults_) disable();
    return drawn ? stock : original(stock);
}
}



namespace unity::prototype {
bool SessionDispatch::attach(Session session, DrawRouter& router) noexcept {
    const auto i = index(session);
    if (routers_[i].load()) return false;
    for (std::size_t other = 0; other < sessionCount; ++other) {
        const auto* attached = routers_[other].load();
        if (!attached || other == i) continue;
        for (const auto caller : router.callers())
            if (attached->accepts(caller)) return false; // overlapping call sites
    }
    routing_[i].store(false);
    routers_[i].store(&router);
    return true;
}
bool SessionDispatch::detach(Session session) noexcept {
    const auto i = index(session);
    if (routing_[i].load()) return false;
    routers_[i].store(nullptr);
    return true;
}
bool SessionDispatch::route(Session session, bool on) noexcept {
    const auto i = index(session);
    if (on && (!routers_[i].load() || sharedFault_.load())) return false;
    routing_[i].store(on);
    return true;
}
bool SessionDispatch::othersAttached(Session session) const noexcept {
    for (std::size_t i = 0; i < sessionCount; ++i)
        if (i != index(session) && routers_[i].load()) return true;
    return false;
}
bool SessionDispatch::any() const noexcept {
    for (const auto& r : routers_) if (r.load()) return true;
    return false;
}
void* SessionDispatch::draw(void* stock, std::uintptr_t caller, Render original) noexcept {
    if (!original) return stock;
    for (std::size_t i = 0; i < sessionCount; ++i) {
        if (!routing_[i].load()) continue;
        auto* router = routers_[i].load();
        if (!router || !router->accepts(caller)) continue;
        auto* result = router->draw(stock, caller, original);
        if (router->faults() & faultDictionary) { sharedFault_.store(true); routeNone(); } // shared engine state uncertain
        return result;
    }
    return original(stock);
}
}
