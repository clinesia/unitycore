#pragma once
#include "assets.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace unitycore::p3b {

struct VehicleKey {
    std::uint64_t session{};
    std::uint16_t vehicleId{};
    std::uint32_t generation{};
    bool operator==(const VehicleKey&) const = default;
};
struct VariantRef {
    std::string variantId;
    std::uint32_t assetVersion{};
    bool operator<(const VariantRef& o) const {
        return variantId != o.variantId ? variantId < o.variantId : assetVersion < o.assetVersion;
    }
};
struct Assignment {
    VehicleKey key;
    std::uint32_t revision{};
    std::uint16_t baseModel{};
    VariantRef variant;
};
// Only a validated server-spawn correlation may be returned by the resolver.
// Lifetime must change on local entity replacement, even when the handle repeats.
struct LocalEntity {
    std::uint32_t handle{};
    std::uint64_t lifetime{};
    std::uint16_t baseModel{};
    VehicleKey key{};
    bool operator==(const LocalEntity&) const = default;
};

using TemplateId = std::uint64_t;
using CloneId = std::uint64_t;
using LoadTicket = std::uint64_t;

struct IEntityResolver {
    virtual ~IEntityResolver() = default;
    // Must be allocation-free and revalidate the correlated live entity on every call.
    virtual std::optional<LocalEntity> resolve(const VehicleKey&) noexcept = 0;
};

// Owner-thread interface. Workers never receive a VisualSystem pointer.
// Each notification is a ticket; takeResult consumes its owned result at most once.
// cancel is a synchronous barrier: stop/join work for the ticket and release any
// result still owned by the backend. All engine operations occur at safe points.
// The dedicated backend must outlive the system and must copy asset metadata before returning from beginLoad.
// Use the existing native asset preparation/verification path before creating a template.
struct IAssetBackend {
    virtual ~IAssetBackend() = default;
    virtual bool beginLoad(const unity::VehicleAsset&, LoadTicket) noexcept = 0;
    virtual std::optional<LoadTicket> poll() noexcept = 0;
    // Outer optional = no owned result (duplicate/unknown); inner empty = failure.
    virtual std::optional<std::optional<TemplateId>> takeResult(LoadTicket) noexcept = 0;
    virtual void cancel(LoadTicket) noexcept = 0;
    // Session barrier for a dedicated backend: join all workers, release all
    // unclaimed completion resources, clear notifications, then allow new work.
    virtual void cancelAll() noexcept = 0;
    virtual std::optional<CloneId> clone(TemplateId) noexcept = 0;
    virtual void destroyClone(CloneId) noexcept = 0;
    // Release template first, then its texture dictionary.
    virtual void releaseTemplate(TemplateId) noexcept = 0;
};

enum class State { Unbound, AwaitEntity, AwaitAsset, Ready, Active, Fallback, Retiring };
enum class Event { Assigned, EntityBound, ModelMismatch, AssetReady, CloneOk, Failed, EntityLost, Retry, Remove, Released };
enum class Fail { None, ModelMismatch, Load, Clone, Identity, Capacity };
enum class ApplyResult { Accepted, BadInput, WrongSession, StaleGeneration, StaleRevision, Tombstoned, Capacity };
State reduce(State, Event) noexcept;

inline constexpr std::size_t maxInstances = 64;
inline constexpr std::size_t maxTemplates = 32;
inline constexpr std::size_t maxPending = 8;
inline constexpr std::uint64_t loadTimeoutTicks = 120;
inline constexpr std::uint64_t retryDelayTicks = 30;
inline constexpr unsigned maxLoadAttempts = 2;

class AssetCache {
    enum class Status { Loading, Ready, Failed };
    struct Entry {
        Status status{Status::Loading};
        LoadTicket ticket{};
        TemplateId id{};
        std::size_t refs{};
        std::uint64_t started{};
    };
public:
    class Lease {
    public:
        Lease() = default;
        Lease(Lease&& o) noexcept : entry_(std::exchange(o.entry_, nullptr)) {}
        Lease& operator=(Lease&& o) noexcept {
            if (this != &o) { reset(); entry_ = std::exchange(o.entry_, nullptr); }
            return *this;
        }
        ~Lease() { reset(); }
        void reset() noexcept { if (entry_) --std::exchange(entry_, nullptr)->refs; }
        explicit operator bool() const noexcept { return entry_ != nullptr; }
        bool loading() const noexcept { return entry_->status == Status::Loading; }
        bool ready() const noexcept { return entry_->status == Status::Ready; }
        TemplateId templateId() const noexcept { return entry_->id; }
    private:
        friend class AssetCache;
        explicit Lease(Entry& entry) noexcept : entry_(&entry) { ++entry.refs; }
        Entry* entry_{};
    };

    explicit AssetCache(IAssetBackend& b) : backend_(b) {}
    AssetCache(const AssetCache&) = delete;
    AssetCache& operator=(const AssetCache&) = delete;
    Lease acquire(const VariantRef&, const unity::VehicleAsset&, std::uint64_t tick);
    void advance(std::uint64_t tick) noexcept;
    void collect() noexcept;
    std::size_t size() const noexcept { return entries_.size(); }
private:
    IAssetBackend& backend_;
    std::map<VariantRef, Entry> entries_;
    LoadTicket nextTicket_{1};
};

// Fixed storage reserves capacity for every live clone before it is created.
class Graveyard {
public:
    void add(CloneId id, AssetCache::Lease lease) noexcept {
        dead_[size_++] = {id, std::move(lease)};
    }
    void drain(IAssetBackend&) noexcept;
    std::size_t size() const noexcept { return size_; }
private:
    std::array<std::pair<CloneId, AssetCache::Lease>, maxInstances> dead_{};
    std::size_t size_{};
};
class CloneOwner {
public:
    CloneOwner(Graveyard& g, CloneId id, AssetCache::Lease l) noexcept
        : yard_(&g), id_(id), lease_(std::move(l)) {}
    CloneOwner(const CloneOwner&) = delete;
    ~CloneOwner() { yard_->add(id_, std::move(lease_)); }
    CloneId id() const noexcept { return id_; }
private:
    Graveyard* yard_;
    CloneId id_;
    AssetCache::Lease lease_;
};

class VisualSystem {
public:
    VisualSystem(IEntityResolver& e, IAssetBackend& a, const unity::AssetRegistry& registry)
        : entities_(e), backend_(a), registry_(registry), cache_(a) {}
    VisualSystem(const VisualSystem&) = delete;
    VisualSystem& operator=(const VisualSystem&) = delete;
    ~VisualSystem(); // Owner-thread safe point; backend and registry must outlive this object.
    bool beginSession(std::uint64_t session);
    void endSession();
    ApplyResult apply(const Assignment&);
    ApplyResult remove(const VehicleKey&);
    void pump(); // Owner-thread safe point, one logical timeout tick.
    void drain() noexcept; // Never during an in-flight draw.
    std::optional<CloneId> drawSelection(std::uint16_t vehicleId);
    State state(std::uint16_t vehicleId) const;
    Fail failure(std::uint16_t vehicleId) const;
    std::size_t transitions() const noexcept { return transitions_; }
    std::size_t pendingDestroy() const noexcept { return yard_.size(); }
    std::size_t cachedTemplates() const noexcept { return cache_.size(); }
private:
    struct Instance {
        Assignment a;
        State state{State::Unbound};
        Fail fail{Fail::None};
        unsigned loadFailures{};
        std::uint64_t failedAt{};
        std::optional<LocalEntity> entity;
        AssetCache::Lease lease;
        std::optional<CloneOwner> clone;
    };
    struct Record {
        std::uint32_t generation{};
        std::uint32_t revision{};
        std::optional<LocalEntity> identity;
    };
    void fire(Instance&, Event);
    void releaseVisuals(Instance&);
    void loseEntity(Instance&);
    void retire(std::uint16_t vehicleId);
    void step(Instance&);
    bool same(const Instance&) noexcept;
    const unity::VehicleAsset* asset(const Assignment&) const;
    IEntityResolver& entities_;
    IAssetBackend& backend_;
    // Registry is an immutable verified manifest snapshot for this system lifetime.
    const unity::AssetRegistry& registry_;
    AssetCache cache_;
    Graveyard yard_;
    std::map<std::uint16_t, Instance> instances_;
    // Vehicle IDs are uint16_t, so these maps have at most 65,536 entries each.
    std::map<std::uint16_t, Record> records_;
    std::map<std::uint16_t, std::uint32_t> tombstones_;
    std::uint64_t session_{};
    std::uint64_t lastSession_{};
    std::uint64_t tick_{};
    bool sessionBarrierPending_{};
    std::size_t transitions_{};
};
}

