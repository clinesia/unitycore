#include "native_lifecycle.hpp"
#include "native_visuals.hpp"
#include "native_fixture.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

using namespace unity::prototype;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static_assert(std::is_same_v<decltype(evaluateEligibility(std::declval<const DrawEligibilitySnapshot&>())), RejectReason>);

namespace {

struct FakeHost final : public ILifecycleHost {
    std::atomic<std::uint32_t> ownerTid{0};
    std::atomic<std::uint32_t> overrideTid{0};
    std::atomic<bool> engine{true};
    std::atomic<bool> healthy{true};
    std::atomic<bool> active{true};
    std::atomic<bool> intact{true};
    std::atomic<bool> uncertain{false};
    std::atomic<std::uint32_t> draws{0};

    bool installOk{true};
    bool restoreOk{true};
    bool pumpOk{true};
    bool drainOk{true};
    bool clearOk{true};
    bool emptyOk{true};
    std::atomic<bool> routingFlag{false};

    // Tracks any owner-only host call executed off the registered owner thread.
    std::atomic<std::uint32_t> offThreadOwnerCalls{0};
    std::atomic<std::uint32_t> drainCalls{0};
    std::atomic<std::uint32_t> clearCalls{0};
    std::atomic<std::uint32_t> restoreCalls{0};
    std::atomic<std::uint32_t> setRoutingCalls{0};

    // Optional deterministic sync hooks fired on owner thread.
    std::function<void()> onEngineReadyQuery;
    std::function<void(bool)> onSetRoutingEnabled;
    std::function<void()> onInstallGateway;
    std::vector<std::string> log;

    void recordOwnerOnlyCall() const noexcept {
        const auto owner = ownerTid.load(std::memory_order_acquire);
        if (owner != 0 && currentThreadId() != owner) {
            const_cast<std::atomic<std::uint32_t>&>(offThreadOwnerCalls).fetch_add(1, std::memory_order_relaxed);
        }
    }

    std::uint32_t currentThreadId() const noexcept override {
        const auto ov = overrideTid.load(std::memory_order_acquire);
        return ov != 0 ? ov : static_cast<std::uint32_t>(GetCurrentThreadId());
    }
    bool engineReady() const noexcept override {
        recordOwnerOnlyCall();
        if (onEngineReadyQuery) {
            auto hook = onEngineReadyQuery;
            const_cast<FakeHost*>(this)->onEngineReadyQuery = nullptr;
            hook();
        }
        return engine.load(std::memory_order_acquire);
    }
    bool backendHealthy() const noexcept override {
        recordOwnerOnlyCall();
        return healthy.load(std::memory_order_acquire);
    }
    bool assetsActive() const noexcept override {
        recordOwnerOnlyCall();
        return active.load(std::memory_order_acquire);
    }
    bool gatewayIntact() const noexcept override {
        recordOwnerOnlyCall();
        return intact.load(std::memory_order_acquire);
    }
    bool patchUncertain() const noexcept override {
        recordOwnerOnlyCall();
        return uncertain.load(std::memory_order_acquire);
    }
    std::uint32_t activeDraws() const noexcept override {
        recordOwnerOnlyCall();
        return draws.load(std::memory_order_acquire);
    }

    bool pumpVisuals() noexcept override {
        recordOwnerOnlyCall();
        log.emplace_back("pump");
        return pumpOk;
    }
    bool installGatewayPassthrough() noexcept override {
        recordOwnerOnlyCall();
        log.emplace_back("install");
        if (onInstallGateway) {
            auto hook = onInstallGateway;
            onInstallGateway = nullptr;
            hook();
        }
        return installOk;
    }
    bool restoreGateway() noexcept override {
        recordOwnerOnlyCall();
        restoreCalls.fetch_add(1, std::memory_order_relaxed);
        log.emplace_back("restore");
        return restoreOk;
    }
    void setRoutingEnabled(bool enabled) noexcept override {
        recordOwnerOnlyCall();
        setRoutingCalls.fetch_add(1, std::memory_order_relaxed);
        routingFlag.store(enabled, std::memory_order_release);
        log.emplace_back(enabled ? "routing_on" : "routing_off");
        if (onSetRoutingEnabled) {
            auto hook = onSetRoutingEnabled;
            onSetRoutingEnabled = nullptr;
            hook(enabled);
        }
    }
    bool endSessionAndDrain() noexcept override {
        recordOwnerOnlyCall();
        drainCalls.fetch_add(1, std::memory_order_relaxed);
        log.emplace_back("drain");
        return drainOk;
    }
    bool clearReferences() noexcept override {
        recordOwnerOnlyCall();
        clearCalls.fetch_add(1, std::memory_order_relaxed);
        log.emplace_back("clear_refs");
        return clearOk;
    }
    bool verifyEmpty() const noexcept override {
        recordOwnerOnlyCall();
        return emptyOk;
    }
};

DrawEligibilitySnapshot baselineSnapshot() noexcept {
    DrawEligibilitySnapshot s{};
    s.ownerThread = true;
    s.callerMatched = true;
    s.lifecycleActive = true;
    s.deviceReady = true;
    s.engineReady = true;
    s.backendHealthy = true;
    s.patchUncertain = false;
    s.reentrantDraw = false;
    s.foreignHook = false;
    s.pass = RenderPass::NormalOpaque;
    s.entityValid = true;
    s.baseModel = 560;
    s.hasStockClump = true;
    s.hasUniqueMapping = true;
    return s;
}

void testEligibilityPolicyAndF07() {
    CHECK(evaluateEligibility(baselineSnapshot()) == RejectReason::None);

    auto s = baselineSnapshot(); s.ownerThread = false;
    CHECK(evaluateEligibility(s) == RejectReason::WrongThread);
    s = baselineSnapshot(); s.callerMatched = false;
    CHECK(evaluateEligibility(s) == RejectReason::WrongCaller);
    s = baselineSnapshot(); s.lifecycleActive = false;
    CHECK(evaluateEligibility(s) == RejectReason::LifecycleNotActive);
    s = baselineSnapshot(); s.deviceReady = false;
    CHECK(evaluateEligibility(s) == RejectReason::DeviceNotReady);
    s = baselineSnapshot(); s.engineReady = false;
    CHECK(evaluateEligibility(s) == RejectReason::EngineNotReady);
    s = baselineSnapshot(); s.backendHealthy = false;
    CHECK(evaluateEligibility(s) == RejectReason::BackendUnhealthy);
    s = baselineSnapshot(); s.patchUncertain = true;
    CHECK(evaluateEligibility(s) == RejectReason::PatchUncertain);
    s = baselineSnapshot(); s.reentrantDraw = true;
    CHECK(evaluateEligibility(s) == RejectReason::ReentrantDraw);
    s = baselineSnapshot(); s.foreignHook = true;
    CHECK(evaluateEligibility(s) == RejectReason::ForeignHook);

    for (auto pass : {RenderPass::Unknown, RenderPass::Alpha, RenderPass::Shadow,
             RenderPass::Deferred, RenderPass::Reflection}) {
        s = baselineSnapshot(); s.pass = pass;
        CHECK(evaluateEligibility(s) == RejectReason::UnsupportedPass);
    }

    s = baselineSnapshot(); s.isMoving = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.isDamaged = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.hasOpenDoor = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.isUpsideDownOrAirborne = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.hasOccupantOverride = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.hasAlternateCamera = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);
    s = baselineSnapshot(); s.hasMaterialOverride = true;
    CHECK(evaluateEligibility(s) == RejectReason::UnsupportedEntityState);

    s = baselineSnapshot(); s.entityValid = false;
    CHECK(evaluateEligibility(s) == RejectReason::InvalidEntity);
    s = baselineSnapshot(); s.baseModel = 411;
    CHECK(evaluateEligibility(s) == RejectReason::InvalidModel);
    s = baselineSnapshot(); s.hasStockClump = false;
    CHECK(evaluateEligibility(s) == RejectReason::MissingStockClump);
    s = baselineSnapshot(); s.hasUniqueMapping = false;
    CHECK(evaluateEligibility(s) == RejectReason::AmbiguousMapping);

    FakeHost host;
    LifecycleController lc(host);
    CHECK(!LifecycleController::kLiveIntegrationEnabled);
    CHECK(!lc.status().liveIntegrationEnabled);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::LifecycleNotActive);
    CHECK(lc.prepare());
    host.ownerTid.store(host.currentThreadId());
    CHECK(lc.installGateway());
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::LifecycleNotActive);
    CHECK(lc.enable(true));
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::None);
    CHECK(lc.checkDraw(baselineSnapshot(), false) == RejectReason::ExternalPredicateRejected);

    // F07: Host patch uncertainty immediately rejects draws.
    host.uncertain.store(true);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::PatchUncertain);
    host.uncertain.store(false);

    s = baselineSnapshot(); s.isMoving = true;
    CHECK(lc.checkDraw(s, true) == RejectReason::UnsupportedEntityState);
    host.intact.store(false);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::ForeignHook);
    host.intact.store(true);
    CHECK(lc.stop().succeeded);
    CHECK(host.offThreadOwnerCalls.load() == 0);
}

void testOffThreadContractAndF04F05F06() {
    FakeHost host;
    LifecycleController lc(host);
    CHECK(lc.prepare());
    host.ownerTid.store(host.currentThreadId());
    CHECK(lc.installGateway());
    CHECK(lc.enable(true));

    const auto routingCallsBefore = host.setRoutingCalls.load();
    std::atomic<bool> workerDone{false};
    std::thread worker([&] {
        CHECK(!lc.prepare());
        CHECK(!lc.installGateway());
        CHECK(!lc.enable(true));
        CHECK(!lc.pump());
        CHECK(!lc.onDeviceLost());
        CHECK(!lc.onDeviceReset(true, true, true));
        const auto sr = lc.stop();
        CHECK(!sr.succeeded);
        // F05/F06: Off-thread disable & requestDeviceLost must NOT call host_.setRoutingEnabled().
        lc.disable();
        lc.requestDeviceLost();
        workerDone.store(true);
    });
    worker.join();
    CHECK(workerDone.load());

    // ZERO off-thread calls to owner-only ILifecycleHost methods!
    CHECK(host.offThreadOwnerCalls.load() == 0);
    CHECK(host.setRoutingCalls.load() == routingCallsBefore);

    // Routing is already blocked atomically before owner-thread reconciliation.
    CHECK(!lc.routingEnabled());
    const auto st = lc.status();
    CHECK(st.disablePending);
    CHECK(st.deviceLostPending);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::DeviceNotReady);

    // Owner-thread pump reconciles deferred device-loss and disable.
    CHECK(!lc.pump());
    CHECK(lc.phase() == LifecyclePhase::DeviceLost);
    CHECK(!lc.status().deviceLostPending);
    CHECK(!lc.status().disablePending);
    CHECK(!host.routingFlag.load());

    // F04: Off-thread checkDraw() while Active must return WrongThread with zero off-thread host calls.
    {
        FakeHost drawHost;
        LifecycleController drawLc(drawHost);
        CHECK(drawLc.prepare());
        drawHost.ownerTid.store(drawHost.currentThreadId());
        CHECK(drawLc.installGateway());
        CHECK(drawLc.enable(true));
        std::thread drawWorker([&] {
            CHECK(drawLc.checkDraw(baselineSnapshot(), true) == RejectReason::WrongThread);
        });
        drawWorker.join();
        CHECK(drawHost.offThreadOwnerCalls.load() == 0);
        CHECK(drawLc.stop().succeeded);
    }

    CHECK(lc.stop().succeeded);
    CHECK(host.offThreadOwnerCalls.load() == 0);
}

void testDeterministicEnableRaceRollbackF01() {
    // 1. Concurrent off-thread requestDeviceLost() inside setRoutingEnabled(true).
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        host.onSetRoutingEnabled = [&](bool enabled) {
            if (enabled) {
                std::thread t([&] { lc.requestDeviceLost(); });
                t.join();
            }
        };
        CHECK(!lc.enable(true));
        CHECK(lc.phase() == LifecyclePhase::DeviceLost);
        CHECK(!lc.routingEnabled());
        CHECK(!host.routingFlag.load());
        CHECK(host.offThreadOwnerCalls.load() == 0);
        CHECK(lc.stop().succeeded);
    }

    // 2. Concurrent off-thread disable() inside setRoutingEnabled(true).
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        host.onSetRoutingEnabled = [&](bool enabled) {
            if (enabled) {
                std::thread t([&] { lc.disable(); });
                t.join();
            }
        };
        CHECK(!lc.enable(true));
        CHECK(lc.phase() == LifecyclePhase::GatewayInstalled);
        CHECK(!lc.routingEnabled());
        CHECK(!host.routingFlag.load());
        CHECK(!lc.status().disablePending);
        CHECK(host.offThreadOwnerCalls.load() == 0);
        CHECK(lc.stop().succeeded);
    }
}

void testOffThreadDisableReconciliationF05() {
    FakeHost host;
    LifecycleController lc(host);
    CHECK(lc.prepare());
    host.ownerTid.store(host.currentThreadId());
    CHECK(lc.installGateway());
    CHECK(lc.enable(true));

    const auto routingCallsBefore = host.setRoutingCalls.load();
    std::thread t([&] { lc.disable(); });
    t.join();

    // No off-thread host call; routing immediately false; disablePending set.
    CHECK(host.offThreadOwnerCalls.load() == 0);
    CHECK(host.setRoutingCalls.load() == routingCallsBefore);
    CHECK(!lc.routingEnabled());
    CHECK(lc.status().disablePending);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::LifecycleNotActive);

    // Owner-thread enable() consumes the deferred disable conservatively and returns false.
    CHECK(!lc.enable(true));
    CHECK(lc.phase() == LifecyclePhase::GatewayInstalled);
    CHECK(!lc.status().disablePending);
    CHECK(!host.routingFlag.load());
    CHECK(host.setRoutingCalls.load() > routingCallsBefore);

    // Subsequent explicit owner-thread enable() succeeds cleanly.
    CHECK(lc.enable(true));
    CHECK(lc.phase() == LifecyclePhase::Active);
    CHECK(lc.routingEnabled());
    CHECK(lc.stop().succeeded);
    CHECK(host.offThreadOwnerCalls.load() == 0);
}

void testNotificationsDuringPrepare() {
    // Device loss arriving while the owner is checking readiness must survive
    // publication of Prepared. A second thread cannot claim initialization.
    {
        FakeHost host;
        LifecycleController lc(host);
        host.ownerTid.store(host.currentThreadId());
        host.onEngineReadyQuery = [&] {
            std::thread worker([&] {
                CHECK(!lc.prepare());
                lc.requestDeviceLost();
                CHECK(lc.status().deviceLostPending);
                CHECK(lc.phase() == LifecyclePhase::Dormant);
            });
            worker.join();
        };
        CHECK(lc.prepare());
        CHECK(lc.isOwnerThread());
        const auto st = lc.status();
        CHECK(st.phase == LifecyclePhase::Prepared);
        CHECK(st.deviceLostPending);
        CHECK(!st.routingEnabled && !st.gatewayInstalled && !st.liveIntegrationEnabled);
        CHECK(lc.checkDraw(baselineSnapshot()) == RejectReason::DeviceNotReady);
        CHECK(!lc.pump());
        CHECK(lc.phase() == LifecyclePhase::DeviceLost);
        CHECK(!lc.status().deviceLostPending);
        CHECK(lc.status().deviceLostCount == 1);
        CHECK(!host.routingFlag.load());
        CHECK(host.offThreadOwnerCalls.load() == 0);
        CHECK(lc.stop().succeeded);
    }

    // An off-thread disable during the final initialization host call remains
    // pending until the owner explicitly reconciles it.
    {
        FakeHost host;
        LifecycleController lc(host);
        host.ownerTid.store(host.currentThreadId());
        host.onSetRoutingEnabled = [&](bool enabled) {
            CHECK(!enabled);
            const auto calls = host.setRoutingCalls.load();
            std::thread worker([&] { lc.disable(); });
            worker.join();
            CHECK(lc.status().disablePending);
            CHECK(host.setRoutingCalls.load() == calls);
        };
        CHECK(lc.prepare());
        CHECK(lc.isOwnerThread());
        CHECK(lc.phase() == LifecyclePhase::Prepared);
        CHECK(lc.status().disablePending);
        CHECK(!lc.status().deviceLostPending);
        CHECK(!lc.routingEnabled() && !host.routingFlag.load());
        CHECK(lc.pump());
        CHECK(!lc.status().disablePending);
        CHECK(lc.phase() == LifecyclePhase::Prepared);
        CHECK(host.offThreadOwnerCalls.load() == 0);
        CHECK(lc.stop().succeeded);
    }

    // A failed readiness check releases the initialization claim. Neither
    // notification may be erased by the subsequent successful attempt.
    {
        FakeHost host;
        LifecycleController lc(host);
        host.ownerTid.store(host.currentThreadId());
        host.engine.store(false);
        host.onEngineReadyQuery = [&] {
            std::thread worker([&] { lc.disable(); lc.requestDeviceLost(); });
            worker.join();
        };
        CHECK(!lc.prepare());
        CHECK(!lc.isOwnerThread());
        CHECK(lc.phase() == LifecyclePhase::Dormant);
        CHECK(lc.status().disablePending && lc.status().deviceLostPending);
        host.engine.store(true);
        CHECK(lc.prepare());
        CHECK(lc.status().disablePending && lc.status().deviceLostPending);
        CHECK(!lc.routingEnabled());
        CHECK(!lc.pump());
        CHECK(lc.phase() == LifecyclePhase::DeviceLost);
        CHECK(!lc.status().disablePending && !lc.status().deviceLostPending);
        CHECK(host.offThreadOwnerCalls.load() == 0);
        CHECK(lc.stop().succeeded);
    }
}

void testConcurrentEnableDisableDeviceLossF01() {
    for (int iter = 0; iter < 50; ++iter) {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());

        std::atomic<bool> start{false};
        std::atomic<bool> stopThreads{false};

        std::thread disabler([&] {
            while (!start.load(std::memory_order_acquire)) {}
            for (int i = 0; i < 200; ++i) {
                lc.disable();
                std::this_thread::yield();
            }
        });
        std::thread loser([&] {
            while (!start.load(std::memory_order_acquire)) {}
            for (int i = 0; i < 50; ++i) {
                lc.requestDeviceLost();
                std::this_thread::yield();
            }
        });

        start.store(true, std::memory_order_release);
        for (int i = 0; i < 200; ++i) {
            const bool enabled = lc.enable(true);
            if (enabled) {
                // Whenever enable() claims success, checkDraw() must not be stuck
                // returning true if deviceLostPending is set.
                const auto st = lc.status();
                if (st.deviceLostPending || st.disablePending) {
                    CHECK(lc.checkDraw(baselineSnapshot(), true) != RejectReason::None);
                }
            }
            lc.disable();
            if (i % 10 == 0) {
                lc.pump();
                if (lc.phase() == LifecyclePhase::DeviceLost) {
                    lc.onDeviceReset(true, true, true);
                }
            }
        }
        stopThreads.store(true);
        disabler.join();
        loser.join();

        CHECK(host.offThreadOwnerCalls.load() == 0);
        // Reconcile and verify clean shutdown or safe faulted state.
        lc.pump();
        CHECK(lc.stop().succeeded);
        CHECK(lc.phase() == LifecyclePhase::Stopped);
        CHECK(!lc.routingEnabled());
        CHECK(!host.routingFlag.load());
    }
}

void testLostDeviceLossDuringResetF03() {
    FakeHost host;
    LifecycleController lc(host);
    CHECK(lc.prepare());
    host.ownerTid.store(host.currentThreadId());
    CHECK(lc.installGateway());
    CHECK(lc.enable(true));
    CHECK(lc.onDeviceLost());
    CHECK(lc.phase() == LifecyclePhase::DeviceLost);

    // Deterministically inject an async requestDeviceLost() from another thread
    // *inside* onDeviceReset()'s host_.engineReady() verification step!
    host.onEngineReadyQuery = [&] {
        std::thread asyncLoss([&] { lc.requestDeviceLost(); });
        asyncLoss.join();
    };

    // Exact-epoch CAS MUST fail and MUST NOT clear deviceLostPending!
    CHECK(!lc.onDeviceReset(true, true, true));
    CHECK(lc.phase() == LifecyclePhase::DeviceLost);
    CHECK(lc.status().deviceLostPending);
    CHECK(!lc.routingEnabled());
    CHECK(host.offThreadOwnerCalls.load() == 0);
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::DeviceNotReady);

    // Next pump acknowledges the pending device loss.
    CHECK(!lc.pump());
    CHECK(lc.phase() == LifecyclePhase::DeviceLost);
    CHECK(!lc.status().deviceLostPending);

    // Now a clean reset succeeds and returns to passthrough (never auto-enables).
    CHECK(lc.onDeviceReset(true, true, true));
    CHECK(lc.phase() == LifecyclePhase::GatewayInstalled);
    CHECK(!lc.routingEnabled());
    CHECK(!host.routingFlag.load());
    CHECK(lc.stop().succeeded);
}

void testShutdownFailClosedAndRetryF02() {
    // 1. Uncertain gateway ownership blocks drain/clear both initially AND on retry.
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        CHECK(lc.enable(true));
        host.restoreOk = false;

        const auto r1 = lc.stop();
        CHECK(!r1.succeeded);
        CHECK(r1.failedStep == ShutdownStep::RestoreGateway);
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(lc.status().patchUncertain);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
        CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::PatchUncertain);

        // Retry even with restoreOk flipped back true: patchUncertain is latched,
        // so drain and clear MUST remain blocked!
        host.restoreOk = true;
        const auto r2 = lc.stop();
        CHECK(!r2.succeeded);
        CHECK(r2.failedStep == ShutdownStep::RestoreGateway);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
    }

    // 2. Draws in flight fail closed; retry after draws quiesce succeeds cleanly.
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        CHECK(lc.enable(true));
        host.draws.store(1);

        const auto r1 = lc.stop();
        CHECK(!r1.succeeded);
        CHECK(r1.failedStep == ShutdownStep::WaitDrawsQuiescent);
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(lc.gatewayInstalled());
        CHECK(host.restoreCalls.load() == 0);
        CHECK(host.drainCalls.load() == 0);

        host.draws.store(0);
        const auto r2 = lc.stop();
        CHECK(r2.succeeded);
        CHECK(lc.phase() == LifecyclePhase::Stopped);
        CHECK(!lc.gatewayInstalled());
        CHECK(host.restoreCalls.load() == 1);
        CHECK(host.drainCalls.load() == 1);
        CHECK(host.clearCalls.load() == 1);
    }

    // 3. Partial cleanup retry skips already-completed RestoreGateway and EndSessionAndDrain.
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        host.clearOk = false;

        const auto r1 = lc.stop();
        CHECK(!r1.succeeded);
        CHECK(r1.failedStep == ShutdownStep::ClearReferences);
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(!lc.gatewayInstalled());
        CHECK(host.restoreCalls.load() == 1);
        CHECK(host.drainCalls.load() == 1);
        CHECK(host.clearCalls.load() == 1);

        host.clearOk = true;
        const auto r2 = lc.stop();
        CHECK(r2.succeeded);
        CHECK(lc.phase() == LifecyclePhase::Stopped);
        // No duplicate restore or drain!
        CHECK(host.restoreCalls.load() == 1);
        CHECK(host.drainCalls.load() == 1);
        CHECK(host.clearCalls.load() == 2);
    }

    // 4. VerifyEmpty failure records exact step and transitions to Faulted.
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        CHECK(lc.installGateway());
        host.emptyOk = false;
        const auto r = lc.stop();
        CHECK(!r.succeeded);
        CHECK(r.failedStep == ShutdownStep::VerifyEmpty);
        CHECK(lc.phase() == LifecyclePhase::Faulted);
    }

    // 5. Idempotent stop from Dormant.
    {
        FakeHost host;
        LifecycleController lc(host);
        const auto r1 = lc.stop();
        CHECK(r1.succeeded);
        CHECK(lc.phase() == LifecyclePhase::Stopped);
        const auto r2 = lc.stop();
        CHECK(r2.succeeded);
        CHECK(r2.completedCount == 0);
    }

    // 6. Unsuccessful prepare() with patchUncertain latches Faulted and blocks cleanup.
    {
        FakeHost host;
        host.uncertain.store(true);
        LifecycleController lc(host);
        CHECK(!lc.prepare());
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(lc.status().patchUncertain);
        CHECK(!lc.prepare());
        host.uncertain.store(false);
        const auto r = lc.stop();
        CHECK(!r.succeeded);
        CHECK(r.failedStep == ShutdownStep::RestoreGateway);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
    }

    // 7a. patchUncertain already true before installGateway() faults without calling install and blocks cleanup.
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        host.uncertain.store(true);
        CHECK(!lc.installGateway());
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(!lc.gatewayInstalled());
        CHECK(lc.status().patchUncertain);
        host.uncertain.store(false);
        const auto r = lc.stop();
        CHECK(!r.succeeded);
        CHECK(r.failedStep == ShutdownStep::RestoreGateway);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
    }

    // 7b. installGatewayPassthrough() fails and becomes uncertain: retains gatewayInstalled and blocks repeated stop().
    {
        FakeHost host;
        LifecycleController lc(host);
        CHECK(lc.prepare());
        host.ownerTid.store(host.currentThreadId());
        host.installOk = false;
        host.onInstallGateway = [&] { host.uncertain.store(true); };
        CHECK(!lc.installGateway());
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(lc.gatewayInstalled());
        CHECK(lc.status().patchUncertain);

        host.uncertain.store(false);
        const auto r1 = lc.stop();
        CHECK(!r1.succeeded);
        CHECK(r1.failedStep == ShutdownStep::RestoreGateway);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);

        const auto r2 = lc.stop();
        CHECK(!r2.succeeded);
        CHECK(r2.failedStep == ShutdownStep::RestoreGateway);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
    }

    // 8. stop() from Dormant with patchUncertain fails closed to Faulted.
    {
        FakeHost host;
        host.uncertain.store(true);
        LifecycleController lc(host);
        const auto r = lc.stop();
        CHECK(!r.succeeded);
        CHECK(r.failedStep == ShutdownStep::RestoreGateway);
        CHECK(lc.phase() == LifecyclePhase::Faulted);
        CHECK(lc.status().patchUncertain);
        CHECK(host.drainCalls.load() == 0);
        CHECK(host.clearCalls.load() == 0);
    }
}

// Signed-fixture offline orchestration check using real ResidentBackend, LocalResolver, VisualSystem.
struct SimClump { Matrix matrix{}; void* dict{}; };
struct SimEntity { SimClump stock; void** ref{}; int model{560}; bool live{true}; };
SimEntity simVehicles[2];
std::map<SimClump*, bool> simClumps;
std::map<void*, bool> simDicts;
void* simCurrent{};
void* __cdecl simOpen(int, int, const void*) { return reinterpret_cast<void*>(1); }
int __cdecl simClose(void*, void*) { return 1; }
int __cdecl simFind(void*, std::uint32_t, std::uint32_t*, std::uint32_t*) { return 1; }
void* __cdecl simReadDict(void*) { auto* p = new int; simDicts[p] = true; return p; }
void* __cdecl simGetDict() { return simCurrent; }
void* __cdecl simSetDict(void* p) { return simCurrent = p; }
int __cdecl simDestroyDict(void* p) {
    CHECK(simCurrent != p && simDicts.erase(p) == 1);
    delete static_cast<int*>(p);
    return 1;
}
void* __cdecl simReadClump(void*) { auto* p = new SimClump{}; p->dict = simCurrent; simClumps[p] = true; return p; }
int __cdecl simDestroyClump(void* p) {
    CHECK(simClumps.erase(static_cast<SimClump*>(p)) == 1);
    delete static_cast<SimClump*>(p);
    return 1;
}
void* __cdecl simClone(void* p) { auto* c = new SimClump(*static_cast<SimClump*>(p)); simClumps[c] = true; return c; }
void* simFrame(void* p) noexcept { return p; }
Matrix* __cdecl simLtm(void* p) { return &static_cast<SimClump*>(p)->matrix; }
void* __cdecl simTransform(void* p, const Matrix* m, int) { *simLtm(p) = *m; return p; }
void* __cdecl simUpdate(void* p) { return p; }
void* simLookup(std::uint32_t h) noexcept { return h < 2 && simVehicles[h].live ? &simVehicles[h] : nullptr; }
int simModel(void* p) noexcept { return static_cast<SimEntity*>(p)->model; }
void* simStock(void* p) noexcept { return &static_cast<SimEntity*>(p)->stock; }
void simReg(void* p, void** r) noexcept { static_cast<SimEntity*>(p)->ref = r; }
int simHas(void* p, void** r) noexcept { return static_cast<SimEntity*>(p)->ref == r; }
void simUnreg(void* p, void** r) noexcept { CHECK(simHas(p, r)); static_cast<SimEntity*>(p)->ref = nullptr; }

struct AdapterHost final : public ILifecycleHost {
    ResidentBackend& backend;
    LocalResolver& resolver;
    VisualSystem& visuals;
    DrawRouter& router;
    bool installed{false};
    bool routing{false};

    AdapterHost(ResidentBackend& b, LocalResolver& r, VisualSystem& v, DrawRouter& d)
        : backend(b), resolver(r), visuals(v), router(d) {}

    std::uint32_t currentThreadId() const noexcept override { return GetCurrentThreadId(); }
    bool engineReady() const noexcept override { return true; }
    bool backendHealthy() const noexcept override { return backend.healthy(); }
    bool assetsActive() const noexcept override {
        return visuals.state(1) == State::Active && visuals.state(2) == State::Active;
    }
    bool gatewayIntact() const noexcept override { return installed; }
    bool patchUncertain() const noexcept override { return false; }
    std::uint32_t activeDraws() const noexcept override { return router.drawing() ? 1u : 0u; }
    bool pumpVisuals() noexcept override { visuals.pump(); return backend.healthy(); }
    bool installGatewayPassthrough() noexcept override { installed = true; return true; }
    bool restoreGateway() noexcept override { installed = false; return true; }
    void setRoutingEnabled(bool enabled) noexcept override {
        routing = enabled;
        if (!enabled) router.disable();
    }
    bool endSessionAndDrain() noexcept override { visuals.endSession(); visuals.drain(); return true; }
    bool clearReferences() noexcept override { return resolver.clear(); }
    bool verifyEmpty() const noexcept override { return backend.empty() && !installed; }
};

void testSignedFixtureOrchestration() {
    auto root = std::filesystem::temp_directory_path() /
        (L"uc-lifecycle-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    CHECK(fixture::create(root));
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() { std::error_code e; std::filesystem::remove_all(p, e); }
    } cleanup{root};

    std::vector<std::uint8_t> key;
    CHECK(uc::signing::ReadAll(root / "fixture.public", key));
    unity::AssetRegistry registry;
    CHECK(std::string_view(registry.load_verified(root, key, {})) == "assets_manifest_loaded");

    NativeOps ops{{simOpen, simClose, simFind, simReadDict, simGetDict, simSetDict,
        simDestroyDict, simReadClump, simDestroyClump}, simClone, simFrame, simLtm, simTransform, simUpdate};
    ResidentBackend backend(ops, GetCurrentThreadId(), root / "UnityAssets");
    LocalResolver resolver({simLookup, simModel, simStock, simReg, simHas, simUnreg}, GetCurrentThreadId());
    VisualSystem visuals(resolver, backend, registry);
    DrawRouter router(resolver, backend, visuals, GetCurrentThreadId());
    AdapterHost host(backend, resolver, visuals, router);
    LifecycleController lc(host);

    CHECK(lc.prepare());
    CHECK(visuals.beginSession(1));
    CHECK(resolver.bind({1, 1, 1}, 0) && resolver.bind({1, 2, 1}, 1));
    CHECK(visuals.apply({{1, 1, 1}, 1, 560, {"variant_a", 1}}) == ApplyResult::Accepted);
    CHECK(visuals.apply({{1, 2, 1}, 1, 560, {"variant_b", 1}}) == ApplyResult::Accepted);
    CHECK(lc.pump() && lc.pump());
    CHECK(host.assetsActive());
    CHECK(simClumps.size() == 4 && simDicts.size() == 2);

    CHECK(lc.installGateway());
    CHECK(lc.enable(true));
    CHECK(lc.onDeviceLost());
    CHECK(lc.checkDraw(baselineSnapshot(), true) == RejectReason::DeviceNotReady);
    CHECK(lc.onDeviceReset(true, true, true));
    CHECK(lc.phase() == LifecyclePhase::GatewayInstalled);
    CHECK(!lc.routingEnabled());
    CHECK(lc.enable(true));

    const auto report = lc.stop();
    CHECK(report.succeeded);
    CHECK(lc.phase() == LifecyclePhase::Stopped);
    CHECK(backend.empty() && simClumps.empty() && simDicts.empty() && simCurrent == nullptr);
}

} // namespace

int wmain() {
    testEligibilityPolicyAndF07();
    testOffThreadContractAndF04F05F06();
    testOffThreadDisableReconciliationF05();
    testNotificationsDuringPrepare();
    testDeterministicEnableRaceRollbackF01();
    testConcurrentEnableDisableDeviceLossF01();
    testLostDeviceLossDuringResetF03();
    testShutdownFailClosedAndRetryF02();
    testSignedFixtureOrchestration();
    std::puts("offline lifecycle F01-F08 remediation, concurrency, ownership retry and fixture orchestration passed");
    return 0;
}
