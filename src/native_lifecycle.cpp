#include "native_lifecycle.hpp"

namespace unity::prototype {

const char* toString(LifecyclePhase phase) noexcept {
    switch (phase) {
    case LifecyclePhase::Dormant: return "dormant";
    case LifecyclePhase::Prepared: return "prepared";
    case LifecyclePhase::GatewayInstalled: return "gateway_installed";
    case LifecyclePhase::Active: return "active";
    case LifecyclePhase::DeviceLost: return "device_lost";
    case LifecyclePhase::Stopping: return "stopping";
    case LifecyclePhase::Stopped: return "stopped";
    case LifecyclePhase::Faulted: return "faulted";
    }
    return "unknown";
}

const char* toString(RejectReason reason) noexcept {
    switch (reason) {
    case RejectReason::None: return "none";
    case RejectReason::WrongThread: return "wrong_thread";
    case RejectReason::WrongCaller: return "wrong_caller";
    case RejectReason::LifecycleNotActive: return "lifecycle_not_active";
    case RejectReason::DeviceNotReady: return "device_not_ready";
    case RejectReason::EngineNotReady: return "engine_not_ready";
    case RejectReason::BackendUnhealthy: return "backend_unhealthy";
    case RejectReason::PatchUncertain: return "patch_uncertain";
    case RejectReason::ReentrantDraw: return "reentrant_draw";
    case RejectReason::UnsupportedPass: return "unsupported_pass";
    case RejectReason::UnsupportedEntityState: return "unsupported_entity_state";
    case RejectReason::ForeignHook: return "foreign_hook";
    case RejectReason::InvalidModel: return "invalid_model";
    case RejectReason::InvalidEntity: return "invalid_entity";
    case RejectReason::MissingStockClump: return "missing_stock_clump";
    case RejectReason::AmbiguousMapping: return "ambiguous_mapping";
    case RejectReason::ExternalPredicateRejected: return "external_predicate_rejected";
    }
    return "unknown";
}

const char* toString(ShutdownStep step) noexcept {
    switch (step) {
    case ShutdownStep::None: return "none";
    case ShutdownStep::DisableRouting: return "disable_routing";
    case ShutdownStep::WaitDrawsQuiescent: return "wait_draws_quiescent";
    case ShutdownStep::RestoreGateway: return "restore_gateway";
    case ShutdownStep::EndSessionAndDrain: return "end_session_and_drain";
    case ShutdownStep::ClearReferences: return "clear_references";
    case ShutdownStep::VerifyEmpty: return "verify_empty";
    }
    return "unknown";
}

RejectReason evaluateEligibility(const DrawEligibilitySnapshot& s) noexcept {
    if (!s.ownerThread) return RejectReason::WrongThread;
    if (!s.callerMatched) return RejectReason::WrongCaller;
    if (!s.lifecycleActive) return RejectReason::LifecycleNotActive;
    if (!s.deviceReady) return RejectReason::DeviceNotReady;
    if (!s.engineReady) return RejectReason::EngineNotReady;
    if (!s.backendHealthy) return RejectReason::BackendUnhealthy;
    if (s.patchUncertain) return RejectReason::PatchUncertain;
    if (s.reentrantDraw) return RejectReason::ReentrantDraw;
    if (s.foreignHook) return RejectReason::ForeignHook;
    if (s.pass != RenderPass::NormalOpaque) return RejectReason::UnsupportedPass;
    if (s.isMoving || s.isDamaged || s.hasOpenDoor || s.isUpsideDownOrAirborne ||
        s.hasOccupantOverride || s.hasAlternateCamera || s.hasMaterialOverride) {
        return RejectReason::UnsupportedEntityState;
    }
    if (!s.entityValid) return RejectReason::InvalidEntity;
    if (s.baseModel != LifecycleController::kSupportedBaseModel) return RejectReason::InvalidModel;
    if (!s.hasStockClump) return RejectReason::MissingStockClump;
    if (!s.hasUniqueMapping) return RejectReason::AmbiguousMapping;
    return RejectReason::None;
}

LifecycleController::LifecycleController(ILifecycleHost& host) noexcept : host_(host) {}

bool LifecycleController::isOwnerThread() const noexcept {
    const auto owner = ownerThread_.load(std::memory_order_acquire);
    return owner != 0 && owner == host_.currentThreadId();
}

LifecyclePhase LifecycleController::phase() const noexcept {
    return decodePhase(control_.load(std::memory_order_acquire));
}

bool LifecycleController::routingEnabled() const noexcept {
    return (control_.load(std::memory_order_acquire) & kRoutingBit) != 0;
}

bool LifecycleController::gatewayInstalled() const noexcept {
    return (control_.load(std::memory_order_acquire) & kGatewayInstalledBit) != 0;
}

void LifecycleController::latchPatchUncertain() noexcept {
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = (word | kPatchUncertainBit) & ~kRoutingBit;
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return;
        }
    }
}

void LifecycleController::setFaultOwner(const char* reason, ShutdownStep step,
    bool latchPatchUncertainFlag) noexcept {
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = encodePhase(word, LifecyclePhase::Faulted) & ~kRoutingBit;
        if (latchPatchUncertainFlag) {
            next |= kPatchUncertainBit;
        }
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            break;
        }
    }
    host_.setRoutingEnabled(false);
    lastError_.store(reason, std::memory_order_release);
    lastFailedStep_.store(step, std::memory_order_release);
}

bool LifecycleController::checkQuiescentOwner() noexcept {
    if (!isOwnerThread()) {
        return false;
    }
    if (host_.activeDraws() != 0) {
        lastError_.store("draws_not_quiescent", std::memory_order_release);
        return false;
    }
    return true;
}

bool LifecycleController::reconcilePendingDisableOwner() noexcept {
    bool hadPending = false;
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        if ((word & kDisablePendingBit) == 0) {
            return hadPending;
        }
        hadPending = true;
        auto next = word & ~(kDisablePendingBit | kRoutingBit);
        if (decodePhase(next) == LifecyclePhase::Active) {
            next = encodePhase(next, LifecyclePhase::GatewayInstalled);
        }
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            host_.setRoutingEnabled(false);
            return true;
        }
    }
}

bool LifecycleController::prepare() noexcept {
    const auto tid = host_.currentThreadId();
    if (tid == 0) {
        return false;
    }
    std::uint32_t expectedOwner = 0;
    if (!ownerThread_.compare_exchange_strong(expectedOwner, tid,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        return false;
    }

    // Current thread exclusively owns the controller from this point forward.
    if (decodePhase(control_.load(std::memory_order_acquire)) != LifecyclePhase::Dormant) {
        ownerThread_.store(0, std::memory_order_release);
        return false;
    }
    if (host_.patchUncertain()) {
        setFaultOwner("host_patch_uncertain_on_prepare", ShutdownStep::None, true);
        return false;
    }
    if (!host_.engineReady() || !host_.backendHealthy()) {
        lastError_.store("host_not_ready", std::memory_order_release);
        ownerThread_.store(0, std::memory_order_release);
        return false;
    }

    host_.setRoutingEnabled(false);
    drainCompleted_ = false;
    referencesCleared_ = false;
    lastError_.store(nullptr, std::memory_order_release);
    lastFailedStep_.store(ShutdownStep::None, std::memory_order_release);

    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        // Initialization has not reconciled any deferred notifications. Publish
        // only the phase and disabled routing, preserving the latest atomic
        // readiness and pending bits, including requests received before retry.
        const auto next = nextEpoch(encodePhase(word, LifecyclePhase::Prepared) & ~kRoutingBit);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return true;
        }
    }
}

bool LifecycleController::installGateway() noexcept {
    if (!checkQuiescentOwner()) return false;
    const auto current = control_.load(std::memory_order_acquire);
    if (decodePhase(current) != LifecyclePhase::Prepared || (current & kGatewayInstalledBit) != 0) {
        lastError_.store("invalid_phase_for_gateway", std::memory_order_release);
        return false;
    }
    if ((current & kDeviceReadyBit) == 0 || (current & kDeviceLostPendingBit) != 0) {
        lastError_.store("device_not_ready", std::memory_order_release);
        return false;
    }
    if (host_.patchUncertain() || (current & kPatchUncertainBit) != 0) {
        setFaultOwner("patch_uncertain_for_gateway", ShutdownStep::None, true);
        return false;
    }
    if (!host_.engineReady() || !host_.backendHealthy()) {
        lastError_.store("host_not_ready_for_gateway", std::memory_order_release);
        return false;
    }
    if (!host_.installGatewayPassthrough()) {
        if (host_.patchUncertain()) {
            // Preserve gatewayInstalled bit when patch outcome is uncertain so
            // subsequent shutdown retries never clean up resources prematurely.
            auto word = control_.load(std::memory_order_acquire);
            for (;;) {
                auto next = encodePhase(word, LifecyclePhase::Faulted);
                next |= kGatewayInstalledBit | kPatchUncertainBit;
                next &= ~kRoutingBit;
                next = nextEpoch(next);
                if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
                    break;
                }
            }
            host_.setRoutingEnabled(false);
            lastError_.store("gateway_install_uncertain", std::memory_order_release);
            lastFailedStep_.store(ShutdownStep::None, std::memory_order_release);
        } else {
            lastError_.store("gateway_install_failed", std::memory_order_release);
        }
        return false;
    }

    host_.setRoutingEnabled(false);
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = word | kGatewayInstalledBit;
        next &= ~kRoutingBit;
        if (decodePhase(next) == LifecyclePhase::Prepared) {
            next = encodePhase(next, LifecyclePhase::GatewayInstalled);
        }
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            lastError_.store(nullptr, std::memory_order_release);
            return true;
        }
    }
}

bool LifecycleController::enable(bool hasValidatedPredicate) noexcept {
    if (!checkQuiescentOwner()) return false;

    // Reconcile any deferred off-thread disable conservatively without re-enabling.
    if (reconcilePendingDisableOwner()) {
        lastError_.store("disable_pending_reconciled", std::memory_order_release);
        return false;
    }
    const auto snapshot = control_.load(std::memory_order_acquire);
    if ((snapshot & kDeviceLostPendingBit) != 0 || (snapshot & kDeviceReadyBit) == 0) {
        lastError_.store("device_not_ready", std::memory_order_release);
        return false;
    }
    if (decodePhase(snapshot) != LifecyclePhase::GatewayInstalled) {
        lastError_.store("invalid_phase_for_enable", std::memory_order_release);
        return false;
    }
    if (!hasValidatedPredicate) {
        lastError_.store("missing_validated_predicate", std::memory_order_release);
        return false;
    }
    if ((snapshot & kGatewayInstalledBit) == 0 || !host_.gatewayIntact() ||
        host_.patchUncertain() || (snapshot & kPatchUncertainBit) != 0) {
        setFaultOwner("gateway_not_intact", ShutdownStep::None, host_.patchUncertain());
        return false;
    }
    if (!host_.engineReady() || !host_.backendHealthy() || !host_.assetsActive()) {
        lastError_.store("preconditions_not_met_for_enable", std::memory_order_release);
        return false;
    }

    // Atomically transition to Active only if no concurrent disable or device loss occurred.
    auto expected = snapshot;
    const auto desired = nextEpoch(encodePhase(expected, LifecyclePhase::Active) | kRoutingBit);
    if (!control_.compare_exchange_strong(expected, desired,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        lastError_.store("concurrent_state_change_during_enable", std::memory_order_release);
        return false;
    }

    host_.setRoutingEnabled(true);

    // Re-check after host publication: if disable() or requestDeviceLost() raced
    // after the CAS, immediately withdraw host routing and reconcile phase so
    // routingEnabled and phase remain consistent.
    const auto after = control_.load(std::memory_order_acquire);
    if (decodePhase(after) != LifecyclePhase::Active || (after & kRoutingBit) == 0 ||
        (after & kDisablePendingBit) != 0 || (after & kDeviceLostPendingBit) != 0 ||
        (after & kDeviceReadyBit) == 0 || (after & kPatchUncertainBit) != 0) {
        host_.setRoutingEnabled(false);
        if ((after & kDeviceLostPendingBit) != 0 || (after & kDeviceReadyBit) == 0) {
            onDeviceLost();
        } else {
            reconcilePendingDisableOwner();
        }
        lastError_.store("concurrent_disable_or_device_loss", std::memory_order_release);
        return false;
    }

    lastError_.store(nullptr, std::memory_order_release);
    return true;
}

void LifecycleController::disable() noexcept {
    const bool onOwner = isOwnerThread();
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = word & ~kRoutingBit;
        if (onOwner) {
            next &= ~kDisablePendingBit;
            if (decodePhase(next) == LifecyclePhase::Active) {
                next = encodePhase(next, LifecyclePhase::GatewayInstalled);
            }
        } else {
            next |= kDisablePendingBit;
        }
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            break;
        }
    }
    if (onOwner) {
        host_.setRoutingEnabled(false);
    }
}

void LifecycleController::requestDeviceLost() noexcept {
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = (word | kDeviceLostPendingBit) & ~(kRoutingBit | kDeviceReadyBit);
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return;
        }
    }
}

bool LifecycleController::onDeviceLost() noexcept {
    if (!isOwnerThread()) {
        requestDeviceLost();
        return false;
    }

    host_.setRoutingEnabled(false);
    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        const auto current = decodePhase(word);
        if (current == LifecyclePhase::Dormant || current == LifecyclePhase::Stopped ||
            current == LifecyclePhase::Faulted || current == LifecyclePhase::Stopping) {
            return false;
        }
        auto next = encodePhase(word, LifecyclePhase::DeviceLost);
        next &= ~(kRoutingBit | kDeviceReadyBit | kDeviceLostPendingBit | kDisablePendingBit);
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            if (current != LifecyclePhase::DeviceLost) {
                deviceLostCount_.fetch_add(1, std::memory_order_relaxed);
            }
            lastError_.store("device_lost", std::memory_order_release);
            return true;
        }
    }
}

bool LifecycleController::onDeviceReset(bool resetSucceeded, bool engineValid, bool assetsIntact) noexcept {
    if (!checkQuiescentOwner()) return false;

    const auto startWord = control_.load(std::memory_order_acquire);
    if (decodePhase(startWord) != LifecyclePhase::DeviceLost) {
        lastError_.store("not_in_device_lost", std::memory_order_release);
        return false;
    }
    host_.setRoutingEnabled(false);

    // If a new async device-loss notification arrived while already in DeviceLost,
    // refuse recovery and preserve the pending loss marker.
    if ((startWord & kDeviceLostPendingBit) != 0) {
        lastError_.store("device_lost_pending_during_reset", std::memory_order_release);
        return false;
    }

    if (!resetSucceeded || !engineValid || !assetsIntact || !host_.engineReady() ||
        !host_.backendHealthy() || host_.patchUncertain() || (startWord & kPatchUncertainBit) != 0) {
        setFaultOwner("device_reset_failed", ShutdownStep::None, host_.patchUncertain());
        return false;
    }
    if ((startWord & kGatewayInstalledBit) != 0 && !host_.gatewayIntact()) {
        setFaultOwner("gateway_corrupted_during_reset", ShutdownStep::None, true);
        return false;
    }

    // Exact-epoch CAS: if requestDeviceLost() or disable() ran concurrently during
    // verification, this CAS fails and never drops the pending notification.
    const auto targetPhase = (startWord & kGatewayInstalledBit) != 0
        ? LifecyclePhase::GatewayInstalled
        : LifecyclePhase::Prepared;
    auto expected = startWord;
    auto desired = encodePhase(expected, targetPhase);
    desired |= kDeviceReadyBit;
    desired &= ~(kRoutingBit | kDisablePendingBit);
    desired = nextEpoch(desired);
    if (!control_.compare_exchange_strong(expected, desired,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        lastError_.store("concurrent_device_loss_during_reset", std::memory_order_release);
        return false;
    }

    deviceResetCount_.fetch_add(1, std::memory_order_relaxed);
    lastError_.store(nullptr, std::memory_order_release);
    return true;
}

bool LifecycleController::pump() noexcept {
    if (!isOwnerThread()) {
        return false;
    }

    const auto startWord = control_.load(std::memory_order_acquire);
    if ((startWord & kDeviceLostPendingBit) != 0) {
        onDeviceLost();
        return false;
    }

    reconcilePendingDisableOwner();

    const auto current = phase();
    if (current == LifecyclePhase::DeviceLost) {
        host_.setRoutingEnabled(false);
        return false;
    }
    if (current != LifecyclePhase::Prepared && current != LifecyclePhase::GatewayInstalled &&
        current != LifecyclePhase::Active) {
        return false;
    }
    if (!host_.engineReady() || host_.patchUncertain() ||
        (control_.load(std::memory_order_acquire) & kPatchUncertainBit) != 0) {
        setFaultOwner("engine_or_patch_lost", ShutdownStep::None, host_.patchUncertain());
        return false;
    }
    if (gatewayInstalled() && !host_.gatewayIntact()) {
        setFaultOwner("foreign_hook_detected", ShutdownStep::None, true);
        return false;
    }
    if (!host_.backendHealthy()) {
        setFaultOwner("backend_unhealthy");
        return false;
    }
    if (!host_.pumpVisuals() || !host_.backendHealthy()) {
        setFaultOwner("pump_failed");
        return false;
    }
    // Re-check pending device-loss / disable after pumping visuals.
    if ((control_.load(std::memory_order_acquire) & kDeviceLostPendingBit) != 0) {
        onDeviceLost();
        return false;
    }
    reconcilePendingDisableOwner();

    if (phase() == LifecyclePhase::Active && !host_.assetsActive()) {
        disable();
    }
    return true;
}

ShutdownReport LifecycleController::stop() noexcept {
    ShutdownReport report{};
    const auto record = [&report](ShutdownStep step) {
        if (report.completedCount < maxShutdownSteps) {
            report.completed[report.completedCount++] = step;
        }
    };

    const auto currentWord = control_.load(std::memory_order_acquire);
    const auto current = decodePhase(currentWord);
    if (current == LifecyclePhase::Stopped) {
        report.succeeded = true;
        return report;
    }

    if (current == LifecyclePhase::Dormant) {
        // Claim shutdown cleanly only if no thread owns prepare().
        std::uint32_t expectedOwner = 0;
        const auto tid = host_.currentThreadId();
        if (!ownerThread_.compare_exchange_strong(expectedOwner, tid,
                std::memory_order_acq_rel, std::memory_order_acquire)) {
            report.failedStep = ShutdownStep::WaitDrawsQuiescent;
            return report;
        }
        if ((control_.load(std::memory_order_acquire) & kPatchUncertainBit) != 0 ||
            host_.patchUncertain()) {
            report.failedStep = ShutdownStep::RestoreGateway;
            setFaultOwner("stop_dormant_patch_uncertain", ShutdownStep::RestoreGateway, true);
            return report;
        }
        auto word = control_.load(std::memory_order_acquire);
        for (;;) {
            auto next = encodePhase(word, LifecyclePhase::Stopped) & ~(kRoutingBit | kDisablePendingBit);
            next = nextEpoch(next);
            if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
                break;
            }
        }
        lastError_.store(nullptr, std::memory_order_release);
        lastFailedStep_.store(ShutdownStep::None, std::memory_order_release);
        ownerThread_.store(0, std::memory_order_release);
        record(ShutdownStep::DisableRouting);
        report.succeeded = true;
        return report;
    }

    // Off-thread stop() must NEVER call owner-only host methods or mutate owner state.
    if (!isOwnerThread()) {
        disable();
        report.failedStep = ShutdownStep::WaitDrawsQuiescent;
        return report;
    }

    // Step 1: Disable routing immediately on owner thread.
    disable();
    record(ShutdownStep::DisableRouting);

    auto word = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = encodePhase(word, LifecyclePhase::Stopping) & ~(kRoutingBit | kDisablePendingBit);
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            break;
        }
    }

    // Step 2: Confirm no active draws are in flight before touching gateway/resources.
    if (host_.activeDraws() != 0) {
        report.failedStep = ShutdownStep::WaitDrawsQuiescent;
        setFaultOwner("stop_draws_in_flight", ShutdownStep::WaitDrawsQuiescent);
        return report;
    }
    record(ShutdownStep::WaitDrawsQuiescent);

    // Step 3: Restore owned gateway bytes if installed. Never clean up resources
    // while gateway ownership, initialization, or patch state is uncertain.
    const auto gwWord = control_.load(std::memory_order_acquire);
    if ((gwWord & kPatchUncertainBit) != 0 || host_.patchUncertain()) {
        report.failedStep = ShutdownStep::RestoreGateway;
        setFaultOwner("stop_patch_uncertain", ShutdownStep::RestoreGateway, true);
        return report;
    }
    if ((gwWord & kGatewayInstalledBit) != 0) {
        if (!host_.gatewayIntact() || !host_.restoreGateway()) {
            report.failedStep = ShutdownStep::RestoreGateway;
            setFaultOwner("stop_gateway_restore_failed", ShutdownStep::RestoreGateway, true);
            return report;
        }
        auto clrWord = control_.load(std::memory_order_acquire);
        for (;;) {
            auto next = nextEpoch(clrWord & ~kGatewayInstalledBit);
            if (control_.compare_exchange_weak(clrWord, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
                break;
            }
        }
    }
    record(ShutdownStep::RestoreGateway);

    // Step 4: Cancel pending loads, end session, and drain clones -> templates -> TXDs.
    if (!drainCompleted_) {
        if (!host_.engineReady() || !host_.endSessionAndDrain()) {
            report.failedStep = ShutdownStep::EndSessionAndDrain;
            setFaultOwner("stop_drain_failed", ShutdownStep::EndSessionAndDrain);
            return report;
        }
        drainCompleted_ = true;
    }
    record(ShutdownStep::EndSessionAndDrain);

    // Step 5: Unregister entity references while pools are still valid.
    if (!referencesCleared_) {
        if (!host_.clearReferences()) {
            report.failedStep = ShutdownStep::ClearReferences;
            setFaultOwner("stop_clear_references_failed", ShutdownStep::ClearReferences);
            return report;
        }
        referencesCleared_ = true;
    }
    record(ShutdownStep::ClearReferences);

    // Step 6: Verify zero live ownership and healthy shutdown state.
    if ((control_.load(std::memory_order_acquire) & kPatchUncertainBit) != 0 ||
        host_.patchUncertain() || !host_.verifyEmpty()) {
        report.failedStep = ShutdownStep::VerifyEmpty;
        setFaultOwner("stop_verify_empty_failed", ShutdownStep::VerifyEmpty, host_.patchUncertain());
        return report;
    }
    record(ShutdownStep::VerifyEmpty);

    auto doneWord = control_.load(std::memory_order_acquire);
    for (;;) {
        auto next = encodePhase(doneWord, LifecyclePhase::Stopped);
        next &= ~(kRoutingBit | kDeviceReadyBit | kDeviceLostPendingBit | kDisablePendingBit | kGatewayInstalledBit);
        next = nextEpoch(next);
        if (control_.compare_exchange_weak(doneWord, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            break;
        }
    }
    lastError_.store(nullptr, std::memory_order_release);
    lastFailedStep_.store(ShutdownStep::None, std::memory_order_release);
    ownerThread_.store(0, std::memory_order_release);
    report.succeeded = true;
    return report;
}

RejectReason LifecycleController::checkDraw(DrawEligibilitySnapshot snapshot,
    bool externalPredicateAllowed) const noexcept {
    const auto word = control_.load(std::memory_order_acquire);
    const auto current = decodePhase(word);

    // Check atomic controller state first (zero host calls).
    if (snapshot.patchUncertain || (word & kPatchUncertainBit) != 0) {
        return RejectReason::PatchUncertain;
    }

    snapshot.deviceReady = snapshot.deviceReady &&
        (word & kDeviceReadyBit) != 0 && (word & kDeviceLostPendingBit) == 0;
    if (!snapshot.deviceReady) return RejectReason::DeviceNotReady;

    snapshot.lifecycleActive = snapshot.lifecycleActive &&
        current == LifecyclePhase::Active &&
        (word & kRoutingBit) != 0 &&
        (word & kDisablePendingBit) == 0;
    if (!snapshot.lifecycleActive) return RejectReason::LifecycleNotActive;

    // Enforce strict thread-affinity before querying ANY owner-only host method.
    snapshot.ownerThread = snapshot.ownerThread && isOwnerThread();
    if (!snapshot.ownerThread) return RejectReason::WrongThread;

    snapshot.patchUncertain = host_.patchUncertain();
    if (snapshot.patchUncertain) return RejectReason::PatchUncertain;

    snapshot.engineReady = snapshot.engineReady && host_.engineReady();
    snapshot.backendHealthy = snapshot.backendHealthy && host_.backendHealthy();
    snapshot.foreignHook = snapshot.foreignHook ||
        ((word & kGatewayInstalledBit) != 0 && !host_.gatewayIntact());

    const auto reason = evaluateEligibility(snapshot);
    if (reason != RejectReason::None) return reason;
    if (!externalPredicateAllowed) return RejectReason::ExternalPredicateRejected;
    return RejectReason::None;
}

LifecycleStatus LifecycleController::status() const noexcept {
    const auto word = control_.load(std::memory_order_acquire);
    const auto current = decodePhase(word);
    return {
        current,
        (word & kRoutingBit) != 0,
        (word & kGatewayInstalledBit) != 0,
        (word & kDeviceLostPendingBit) != 0,
        (word & kDisablePendingBit) != 0,
        (word & kPatchUncertainBit) != 0,
        current == LifecyclePhase::Faulted,
        kLiveIntegrationEnabled,
        deviceLostCount_.load(std::memory_order_relaxed),
        deviceResetCount_.load(std::memory_order_relaxed),
        lastFailedStep_.load(std::memory_order_acquire),
        lastError_.load(std::memory_order_acquire)
    };
}

} // namespace unity::prototype
