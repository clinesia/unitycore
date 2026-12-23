// Phase 3B.1 offline lifecycle.
#include "offline_visuals.hpp"

namespace unitycore::p3b {

State reduce(State s, Event e) noexcept {
    if (e == Event::Remove) return s == State::Unbound ? s : State::Retiring;
    switch (s) {
    case State::Unbound:
        if (e == Event::Assigned) return State::AwaitEntity;
        break;
    case State::AwaitEntity:
        if (e == Event::EntityBound) return State::AwaitAsset;
        if (e == Event::ModelMismatch) return State::Fallback;
        break;
    case State::AwaitAsset:
        if (e == Event::AssetReady) return State::Ready;
        if (e == Event::Failed) return State::Fallback;
        if (e == Event::EntityLost) return State::Fallback;
        break;
    case State::Ready:
        if (e == Event::CloneOk) return State::Active;
        if (e == Event::Failed) return State::Fallback;
        if (e == Event::EntityLost) return State::Fallback;
        break;
    case State::Active:
        if (e == Event::Failed) return State::Fallback;
        if (e == Event::EntityLost) return State::Fallback;
        break;
    case State::Fallback:
        if (e == Event::Retry) return State::AwaitEntity;
        if (e == Event::EntityLost) return State::Fallback;
        break;
    case State::Retiring:
        if (e == Event::Released) return State::Unbound;
        break;
    }
    return s;
}

AssetCache::Lease AssetCache::acquire(const VariantRef& ref, const unity::VehicleAsset& asset, std::uint64_t tick) {
    if (auto it = entries_.find(ref); it != entries_.end()) return Lease(it->second);
    std::size_t pending = 0;
    for (const auto& item : entries_) if (item.second.status == Status::Loading) ++pending;
    if (entries_.size() >= maxTemplates || pending >= maxPending || !nextTicket_) return {};
    auto it = entries_.try_emplace(ref).first;
    auto& entry = it->second;
    entry.ticket = nextTicket_++;
    entry.started = tick;
    if (!backend_.beginLoad(asset, entry.ticket)) entry.status = Status::Failed;
    return Lease(entry);
}

void AssetCache::advance(std::uint64_t tick) noexcept {
    // Expire before polling so the timeout boundary has deterministic precedence.
    for (auto& item : entries_) {
        auto& entry = item.second;
        if (entry.status == Status::Loading && tick - entry.started >= loadTimeoutTicks) {
            backend_.cancel(entry.ticket);
            entry.status = Status::Failed;
        }
    }
    for (std::size_t i = 0; i < maxTemplates; ++i) {
        const auto ticket = backend_.poll();
        if (!ticket) break;
        auto result = backend_.takeResult(*ticket);
        if (!result) continue; // Duplicate or unknown notification carries no resource.
        auto found = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.ticket == *ticket && it->second.status == Status::Loading) {
                found = it;
                break;
            }
        }
        if (found == entries_.end() || !found->second.refs) {
            if (*result) backend_.releaseTemplate(**result);
            if (found != entries_.end()) found->second.status = Status::Failed;
            continue;
        }
        auto& entry = found->second;
        entry.status = *result ? Status::Ready : Status::Failed;
        if (*result) entry.id = **result;
    }
}

void AssetCache::collect() noexcept {
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto& e = it->second;
        if (e.refs) { ++it; continue; }
        if (e.status == Status::Loading) backend_.cancel(e.ticket);
        if (e.status == Status::Ready) backend_.releaseTemplate(e.id);
        it = entries_.erase(it);
    }
}

void Graveyard::drain(IAssetBackend& backend) noexcept {
    for (std::size_t i = 0; i < size_; ++i) {
        auto& [id, lease] = dead_[i];
        backend.destroyClone(id);
        lease.reset();
    }
    size_ = 0;
}

VisualSystem::~VisualSystem() {
    endSession();
    drain();
}

bool VisualSystem::beginSession(std::uint64_t session) {
    if (!session || session <= lastSession_) return false;
    endSession();
    session_ = lastSession_ = session;
    return true;
}

void VisualSystem::endSession() {
    session_ = 0;
    sessionBarrierPending_ = true;
    while (!instances_.empty()) retire(instances_.begin()->first);
    records_.clear();
    tombstones_.clear();
}

const unity::VehicleAsset* VisualSystem::asset(const Assignment& a) const {
    const auto* registered = registry_.find(a.variant.variantId);
    return registered && registered->verified_files && registered->base_model == a.baseModel &&
        registered->asset_version == a.variant.assetVersion ? registered : nullptr;
}

ApplyResult VisualSystem::apply(const Assignment& a) {
    const auto id = a.key.vehicleId;
    if (!a.key.generation || !a.revision || a.baseModel < 400 || a.baseModel > 611 ||
        a.variant.variantId.size() > 128 || a.variant.variantId.find('\0') != std::string::npos ||
        (!a.variant.variantId.empty() && (!a.variant.assetVersion || !asset(a))))
        return ApplyResult::BadInput;
    if (!session_ || a.key.session != session_) return ApplyResult::WrongSession;
    if (auto t = tombstones_.find(id); t != tombstones_.end() && a.key.generation <= t->second)
        return ApplyResult::Tombstoned;
    auto r = records_.find(id);
    if (r != records_.end()) {
        if (a.key.generation < r->second.generation) return ApplyResult::StaleGeneration;
        if (a.key.generation == r->second.generation && a.revision <= r->second.revision)
            return ApplyResult::StaleRevision;
    }
    if (!a.variant.variantId.empty() && !instances_.contains(id) && instances_.size() >= maxInstances)
        return ApplyResult::Capacity;
    // Preserve the first observed lifetime throughout revisions of a server spawn.
    auto& record = records_[id];
    if (record.generation != a.key.generation) record.identity.reset();
    record.generation = a.key.generation;
    record.revision = a.revision;
    retire(id);
    if (!a.variant.variantId.empty()) {
        Instance& in = instances_[id];
        in.a = a;
        fire(in, Event::Assigned);
    }
    return ApplyResult::Accepted;
}

ApplyResult VisualSystem::remove(const VehicleKey& k) {
    if (!k.generation) return ApplyResult::BadInput;
    if (!session_ || k.session != session_) return ApplyResult::WrongSession;
    if (auto r = records_.find(k.vehicleId); r != records_.end() && k.generation < r->second.generation)
        return ApplyResult::StaleGeneration;
    auto& tomb = tombstones_[k.vehicleId];
    if (k.generation <= tomb) return ApplyResult::Tombstoned;
    tomb = k.generation;
    records_.erase(k.vehicleId);
    retire(k.vehicleId);
    return ApplyResult::Accepted;
}

void VisualSystem::fire(Instance& in, Event e) {
    const State next = reduce(in.state, e);
    if (next != in.state) { in.state = next; ++transitions_; }
}

void VisualSystem::releaseVisuals(Instance& in) {
    in.clone.reset();
    in.lease.reset();
}

void VisualSystem::loseEntity(Instance& in) {
    releaseVisuals(in);
    in.entity.reset();
    in.fail = Fail::Identity;
    // A replacement lifetime requires a fresh server generation. A temporary absence can recover.
    if (in.state != State::Fallback) { in.state = State::Fallback; ++transitions_; }
}

void VisualSystem::retire(std::uint16_t vehicleId) {
    auto it = instances_.find(vehicleId);
    if (it == instances_.end()) return;
    fire(it->second, Event::Remove);
    releaseVisuals(it->second);
    fire(it->second, Event::Released);
    instances_.erase(it);
}

bool VisualSystem::same(const Instance& in) noexcept {
    const auto current = entities_.resolve(in.a.key);
    return in.entity && current && *current == *in.entity;
}

void VisualSystem::step(Instance& in) {
    if (in.entity && !same(in)) loseEntity(in);
    if (in.state == State::Fallback) {
        if (in.fail == Fail::Identity) {
            const auto found = entities_.resolve(in.a.key);
            const auto& pinned = records_.at(in.a.key.vehicleId).identity;
            if (!found || !pinned || *found != *pinned) return;
            if (in.loadFailures >= maxLoadAttempts) return;
            if (in.loadFailures && tick_ - in.failedAt < retryDelayTicks) return;
            fire(in, Event::Retry);
        } else if (in.fail == Fail::Load && in.loadFailures < maxLoadAttempts &&
            tick_ - in.failedAt >= retryDelayTicks && same(in)) {
            fire(in, Event::Retry);
        }
    }
    if (in.state == State::AwaitEntity) {
        const auto found = entities_.resolve(in.a.key);
        if (!found || found->key != in.a.key || !found->lifetime) return;
        auto& pinned = records_.at(in.a.key.vehicleId).identity;
        if (pinned && *pinned != *found) { loseEntity(in); return; }
        pinned = found;
        in.entity = found;
        if (found->baseModel != in.a.baseModel) {
            in.fail = Fail::ModelMismatch;
            fire(in, Event::ModelMismatch);
            return;
        }
        const auto* registered = asset(in.a);
        if (!registered) { loseEntity(in); return; }
        fire(in, Event::EntityBound);
        in.lease = cache_.acquire(in.a.variant, *registered, tick_);
        if (!in.lease) {
            in.fail = Fail::Capacity;
            fire(in, Event::Failed);
            return;
        }
    }
    if (in.state == State::AwaitAsset) {
        if (in.lease.loading()) return;
        if (!in.lease.ready()) {
            in.fail = Fail::Load;
            ++in.loadFailures;
            in.failedAt = tick_;
            in.lease.reset();
            fire(in, Event::Failed);
            return;
        }
        fire(in, Event::AssetReady);
    }
    if (in.state == State::Ready) {
        std::size_t owned = yard_.size();
        for (const auto& item : instances_) if (item.second.clone) ++owned;
        if (owned >= maxInstances) {
            in.fail = Fail::Capacity;
            in.lease.reset();
            fire(in, Event::Failed);
            return;
        }
        const auto made = backend_.clone(in.lease.templateId());
        if (!made) {
            in.fail = Fail::Clone;
            in.lease.reset();
            fire(in, Event::Failed);
            return;
        }
        in.clone.emplace(yard_, *made, std::move(in.lease));
        in.loadFailures = 0;
        in.fail = Fail::None;
        fire(in, Event::CloneOk);
    }
}

void VisualSystem::pump() {
    drain();
    cache_.advance(++tick_);
    for (auto& item : instances_) step(item.second);
}

void VisualSystem::drain() noexcept {
    yard_.drain(backend_);
    cache_.collect();
    if (sessionBarrierPending_) {
        backend_.cancelAll();
        sessionBarrierPending_ = false;
    }
}

std::optional<CloneId> VisualSystem::drawSelection(std::uint16_t vehicleId) {
    auto it = instances_.find(vehicleId);
    if (it == instances_.end() || it->second.state != State::Active) return std::nullopt;
    Instance& in = it->second;
    if (!same(in)) { loseEntity(in); return std::nullopt; }
    return in.clone->id();
}

State VisualSystem::state(std::uint16_t vehicleId) const {
    auto it = instances_.find(vehicleId);
    return it == instances_.end() ? State::Unbound : it->second.state;
}
Fail VisualSystem::failure(std::uint16_t vehicleId) const {
    auto it = instances_.find(vehicleId);
    return it == instances_.end() ? Fail::None : it->second.fail;
}
}


