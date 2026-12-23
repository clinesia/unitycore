#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace unity::prototype {

enum class LifecyclePhase : std::uint8_t {
    Dormant = 0,
    Prepared = 1,
    GatewayInstalled = 2,
    Active = 3,
    DeviceLost = 4,
    Stopping = 5,
    Stopped = 6,
    Faulted = 7
};

const char* toString(LifecyclePhase phase) noexcept;

enum class RenderPass : std::uint8_t {
    Unknown,
    NormalOpaque,
    Alpha,
    Shadow,
    Deferred,
    Reflection
};

enum class RejectReason : std::uint8_t {
    None,
    WrongThread,
    WrongCaller,
    LifecycleNotActive,
    DeviceNotReady,
    EngineNotReady,
    BackendUnhealthy,
    PatchUncertain,
    ReentrantDraw,
    UnsupportedPass,
    UnsupportedEntityState,
    ForeignHook,
    InvalidModel,
    InvalidEntity,
    MissingStockClump,
    AmbiguousMapping,
    ExternalPredicateRejected
};

const char* toString(RejectReason reason) noexcept;

struct DrawEligibilitySnapshot {
    bool ownerThread{};
    bool callerMatched{};
    bool lifecycleActive{};
    bool deviceReady{};
    bool engineReady{};
    bool backendHealthy{};
    bool patchUncertain{};
    bool reentrantDraw{};
    bool foreignHook{};
    RenderPass pass{RenderPass::Unknown};
    bool isMoving{};
    bool isDamaged{};
    bool hasOpenDoor{};
    bool isUpsideDownOrAirborne{};
    bool hasOccupantOverride{};
    bool hasAlternateCamera{};
    bool hasMaterialOverride{};
    bool entityValid{};
    int baseModel{-1};
    bool hasStockClump{};
    bool hasUniqueMapping{};
};

// Allocation-free, read-only conservative eligibility policy for smoke scope.
// Returns RejectReason::None only when every verified precondition holds simultaneously;
// otherwise returns the first failing RejectReason.
RejectReason evaluateEligibility(const DrawEligibilitySnapshot& snapshot) noexcept;

inline constexpr std::size_t maxShutdownSteps = 6;

enum class ShutdownStep : std::uint8_t {
    None,
    DisableRouting,
    WaitDrawsQuiescent,
    RestoreGateway,
    EndSessionAndDrain,
    ClearReferences,
    VerifyEmpty
};

const char* toString(ShutdownStep step) noexcept;

struct ShutdownReport {
    bool succeeded{};
    ShutdownStep failedStep{ShutdownStep::None};
    std::array<ShutdownStep, maxShutdownSteps> completed{};
    std::size_t completedCount{};
};

// Pure host seam allowing offline verification without touching live GTA state.
//
// Host threading contract:
// - currentThreadId() MUST be safe to call from any thread at any time.
// - Every other ILifecycleHost method (both queries and mutators) is strictly
//   owner-thread only. LifecycleController guarantees it validates thread
//   ownership before invoking any host method other than currentThreadId().
//
// Host lifetime and ownership contract:
// - The ILifecycleHost instance MUST outlive LifecycleController.
// - LifecycleController stores no external callbacks and invokes no host methods
//   in its destructor.
// - On uncertain gateway/initialization/cleanup failure, the controller latches
//   patchUncertain, transitions to Faulted, and blocks destructive cleanup so
//   the host retains ownership until a verified safe retry or process exit.
struct ILifecycleHost {
    virtual ~ILifecycleHost() = default;
    virtual std::uint32_t currentThreadId() const noexcept = 0;
    virtual bool engineReady() const noexcept = 0;
    virtual bool backendHealthy() const noexcept = 0;
    virtual bool assetsActive() const noexcept = 0;
    virtual bool gatewayIntact() const noexcept = 0;
    virtual bool patchUncertain() const noexcept = 0;
    virtual std::uint32_t activeDraws() const noexcept = 0;

    // Owner-thread lifecycle operations executed by the controller in strict order.
    virtual bool pumpVisuals() noexcept = 0;
    virtual bool installGatewayPassthrough() noexcept = 0;
    virtual bool restoreGateway() noexcept = 0;
    virtual void setRoutingEnabled(bool enabled) noexcept = 0;
    virtual bool endSessionAndDrain() noexcept = 0;
    virtual bool clearReferences() noexcept = 0;
    virtual bool verifyEmpty() const noexcept = 0;
};

struct LifecycleStatus {
    LifecyclePhase phase{LifecyclePhase::Dormant};
    bool routingEnabled{};
    bool gatewayInstalled{};
    bool deviceLostPending{};
    bool disablePending{};
    bool patchUncertain{};
    bool faulted{};
    bool liveIntegrationEnabled{};
    std::uint32_t deviceLostCount{};
    std::uint32_t deviceResetCount{};
    ShutdownStep lastFailedStep{ShutdownStep::None};
    const char* lastError{};
};

// Development-only offline lifecycle controller.
//
// Initialization contract:
// - Starts in Dormant with routing disabled, no owner thread, and no hooks.
// - prepare() atomically claims the calling thread as owner exactly once.
// - Pending device-loss and disable requests survive initialization (including
//   a readiness-check retry) until owner-thread reconciliation.
// - Unverified live engine integration and live rendering remain disabled.
//
// Threading contract:
// - disable() and requestDeviceLost() are lock-free and safe from any thread.
//   When called off-thread, they update only the atomic control word and defer
//   owner-thread host reconciliation (never invoking host_.setRoutingEnabled()).
// - prepare(), installGateway(), enable(), onDeviceLost(), onDeviceReset(),
//   pump(), and stop() require the owner thread before accessing owner-only
//   state or mutating host methods.
// - checkDraw() and status() are lock-free, allocation-free, and safe to read.
//
// Shutdown retry contract:
// - stop() is idempotent once Stopped.
// - If stop() fails (e.g., draws in flight, gateway restore failure, drain/clear
//   failure), the controller transitions to Faulted and preserves completed step
//   progress. Retrying stop() on the owner thread skips already-completed steps
//   and refuses to run EndSessionAndDrain or ClearReferences while gateway
//   ownership remains uncertain or unrestored.
class LifecycleController {
public:
    static constexpr bool kLiveIntegrationEnabled = false;
    static constexpr std::uint16_t kSupportedBaseModel = 560;

    explicit LifecycleController(ILifecycleHost& host) noexcept;
    LifecycleController(const LifecycleController&) = delete;
    LifecycleController& operator=(const LifecycleController&) = delete;
    ~LifecycleController() = default;

    // Atomically claims the calling thread as owner and enters Prepared state
    // with routing disabled. Pending notifications retain their usual meaning.
    bool prepare() noexcept;

    // Installs the gateway in passthrough-only mode (routing remains disabled).
    bool installGateway() noexcept;

    // Explicitly enables custom routing after gateway installation, active
    // assets, healthy engine/backend, no pending disable/device-loss, no patch
    // uncertainty, and a validated policy predicate.
    bool enable(bool hasValidatedPredicate) noexcept;

    // Immediately clears routing (safe from any thread, zero off-thread host calls).
    // Off-thread calls set disablePending for owner-thread reconciliation.
    void disable() noexcept;

    // Immediately clears routing and marks device lost pending (safe from any
    // thread, zero off-thread host calls). Never lost during reset.
    void requestDeviceLost() noexcept;

    // Synchronous owner-thread device-loss transition. Off-thread calls defer
    // via requestDeviceLost() without touching owner-only state or host methods.
    bool onDeviceLost() noexcept;

    // Attempts recovery from DeviceLost on the owner thread. Uses an exact-epoch
    // CAS requiring deviceLostPending == 0 so concurrent device-loss events are
    // never dropped. Never auto-enables routing.
    bool onDeviceReset(bool resetSucceeded, bool engineValid, bool assetsIntact) noexcept;

    // Owner-thread safe-point pump. Reconciles pending disable/device-loss,
    // verifies engine/gateway/patch/backend health, and pumps visuals.
    bool pump() noexcept;

    // Strict ordered shutdown sequence with fail-closed fault handling and safe
    // owner-thread retry semantics. Off-thread calls defer routing disable only
    // and return failure without touching owner-only state or host methods.
    ShutdownReport stop() noexcept;

    // Evaluates the conservative policy using live atomic controller state,
    // patch-uncertainty checks, and an optional narrowing external predicate.
    RejectReason checkDraw(DrawEligibilitySnapshot snapshot, bool externalPredicateAllowed = true) const noexcept;

    LifecyclePhase phase() const noexcept;
    bool routingEnabled() const noexcept;
    bool gatewayInstalled() const noexcept;
    bool isOwnerThread() const noexcept;
    LifecycleStatus status() const noexcept;

private:
    static constexpr std::uint64_t kPhaseMask = 0xFull;
    static constexpr std::uint64_t kRoutingBit = 1ull << 4;
    static constexpr std::uint64_t kDeviceReadyBit = 1ull << 5;
    static constexpr std::uint64_t kDeviceLostPendingBit = 1ull << 6;
    static constexpr std::uint64_t kDisablePendingBit = 1ull << 7;
    static constexpr std::uint64_t kGatewayInstalledBit = 1ull << 8;
    static constexpr std::uint64_t kPatchUncertainBit = 1ull << 9;
    static constexpr std::uint64_t kEpochShift = 16;
    static constexpr std::uint64_t kEpochStep = 1ull << kEpochShift;

    static LifecyclePhase decodePhase(std::uint64_t word) noexcept {
        return static_cast<LifecyclePhase>(word & kPhaseMask);
    }
    static std::uint64_t encodePhase(std::uint64_t word, LifecyclePhase phase) noexcept {
        return (word & ~kPhaseMask) | static_cast<std::uint64_t>(phase);
    }
    static std::uint64_t nextEpoch(std::uint64_t word) noexcept {
        return word + kEpochStep;
    }

    void setFaultOwner(const char* reason, ShutdownStep step = ShutdownStep::None,
        bool latchPatchUncertain = false) noexcept;
    bool checkQuiescentOwner() noexcept;
    bool reconcilePendingDisableOwner() noexcept;
    void latchPatchUncertain() noexcept;

    ILifecycleHost& host_;
    std::atomic<std::uint32_t> ownerThread_{0};
    std::atomic<std::uint64_t> control_{kDeviceReadyBit};
    std::atomic<std::uint32_t> deviceLostCount_{0};
    std::atomic<std::uint32_t> deviceResetCount_{0};
    std::atomic<ShutdownStep> lastFailedStep_{ShutdownStep::None};
    std::atomic<const char*> lastError_{nullptr};

    // Owner-thread-only shutdown progress tracking for safe retry semantics.
    bool drainCompleted_{false};
    bool referencesCleared_{false};
};

} // namespace unity::prototype
