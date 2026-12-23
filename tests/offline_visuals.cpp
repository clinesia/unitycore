#include "offline_visuals.hpp"
#include "uc_signing.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <set>
#include <vector>
#include <deque>

using namespace unitycore::p3b;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct Fixture {
    std::filesystem::path game = std::filesystem::temp_directory_path() /
        (L"UnityCoreVisuals-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    unity::AssetRegistry registry;
    Fixture() {
        auto root = game / L"UnityAssets";
        CHECK(std::filesystem::create_directories(root));
        std::ofstream file(root / "manifest.json");
        file << "{\"vehicles\":[";
        for (int i = 0; i < 42; ++i) {
            if (i) file << ',';
            const auto id = i == 0 ? "a" : i == 1 ? "b" : "asset" + std::to_string(i);
            std::ofstream(root / (id + ".dff")).put('x');
            std::ofstream(root / (id + ".txd")).put('x');
            file << "{\"asset_id\":\"" << id << "\",\"base_model\":411,"
                "\"dff\":\"" << id << ".dff\",\"txd\":\"" << id << ".txd\"}";
        }
        file << "]}";
        file.close();
        std::vector<std::uint8_t> privateKey, publicKey;
        CHECK(uc::signing::GenerateKeyPair(privateKey, publicKey) == uc::security::Status::Ok);
        CHECK(uc::signing::SignAssetRoot(root, privateKey, 1) == uc::security::Status::Ok);
        CHECK(std::string_view(registry.load_verified(game, publicKey, {})) == "assets_manifest_loaded");
    }
    ~Fixture() { std::error_code error; std::filesystem::remove_all(game, error); }
};

struct World : IEntityResolver {
    std::map<std::uint16_t, LocalEntity> live;
    std::uint64_t nextLife = 1;
    void spawn(std::uint16_t id, std::uint32_t generation = 1, std::uint64_t session = 1, std::uint16_t model = 411) {
        live[id] = {id, nextLife++, model, {session, id, generation}};
    }
    std::optional<LocalEntity> resolve(const VehicleKey& k) noexcept override {
        auto it = live.find(k.vehicleId);
        if (it == live.end() || it->second.key != k) return std::nullopt;
        return it->second;
    }
};

struct Backend : IAssetBackend {
    std::vector<LoadTicket> pending;
    std::deque<LoadTicket> notifications;
    std::map<LoadTicket, std::optional<TemplateId>> results;
    std::set<TemplateId> templates, dictionaries;
    std::map<CloneId, TemplateId> clones;
    std::uint64_t next = 1;
    int loads = 0, cloneCalls = 0, cancels = 0, releases = 0;
    bool refuseLoad = false, failClone = false, synchronous = false;
    bool beginLoad(const unity::VehicleAsset& asset, LoadTicket t) noexcept override {
        CHECK(asset.asset_version == 1);
        ++loads;
        if (refuseLoad) return false;
        if (synchronous) { complete(t); return true; }
        pending.push_back(t);
        CHECK(pending.size() <= maxPending);
        return true;
    }
    std::optional<LoadTicket> poll() noexcept override {
        if (notifications.empty()) return {};
        const auto t = notifications.front();
        notifications.pop_front();
        return t;
    }
    std::optional<std::optional<TemplateId>> takeResult(LoadTicket t) noexcept override {
        auto it = results.find(t);
        if (it == results.end()) return {};
        auto result = it->second;
        results.erase(it);
        return std::optional<std::optional<TemplateId>>(std::in_place, result);
    }
    void cancel(LoadTicket t) noexcept override {
        ++cancels;
        std::erase(pending, t);
        std::erase(notifications, t);
        if (auto result = takeResult(t); result && *result) releaseTemplate(**result);
    }
    void cancelAll() noexcept override {
        while (!pending.empty()) cancel(pending.back());
        while (!results.empty()) cancel(results.begin()->first);
        notifications.clear();
    }
    std::optional<CloneId> clone(TemplateId t) noexcept override {
        ++cloneCalls;
        CHECK(templates.count(t) && dictionaries.count(t));
        if (failClone) return std::nullopt;
        clones[next] = t;
        CHECK(clones.size() <= maxInstances);
        return next++;
    }
    void destroyClone(CloneId c) noexcept override { CHECK(clones.erase(c) == 1); }
    void releaseTemplate(TemplateId t) noexcept override {
        for (const auto& [c, owner] : clones) CHECK(owner != t);
        CHECK(templates.erase(t) == 1);
        CHECK(dictionaries.erase(t) == 1);
        ++releases;
    }
    LoadTicket finish(bool ok = true, std::size_t i = 0) {
        CHECK(i < pending.size());
        const auto t = pending[i];
        pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(i));
        complete(t, ok);
        return t;
    }
    void complete(LoadTicket t, bool ok = true) {
        CHECK(!results.contains(t));
        std::optional<TemplateId> id;
        if (ok) { id = next++; templates.insert(*id); dictionaries.insert(*id); }
        results.emplace(t, id);
        notifications.push_back(t);
    }
    bool empty() const {
        return templates.empty() && dictionaries.empty() && clones.empty() &&
            pending.empty() && results.empty() && notifications.empty();
    }
};

static Assignment make(std::uint16_t id, std::uint32_t rev = 1, std::uint32_t gen = 1,
                       const char* v = "a", std::uint64_t session = 1) {
    return {{session, id, gen}, rev, 411, {v, 1}};
}
struct Rig {
    World w;
    Backend b;
    VisualSystem s;
    explicit Rig(const unity::AssetRegistry& registry) : s(w, b, registry) { CHECK(s.beginSession(1)); }
    void activate(std::uint16_t id) {
        w.spawn(id);
        CHECK(s.apply(make(id)) == ApplyResult::Accepted);
        s.pump();
        if (!b.pending.empty()) b.finish();
        s.pump();
        CHECK(s.state(id) == State::Active);
    }
    void expectClean() {
        s.endSession();
        s.drain();
        CHECK(b.empty() && s.cachedTemplates() == 0 && s.pendingDestroy() == 0);
    }
};

static void testValidation(const unity::AssetRegistry& registry) {
    Rig r(registry);
    CHECK(r.s.apply(make(1, 2)) == ApplyResult::Accepted);
    CHECK(r.s.apply(make(1, 2)) == ApplyResult::StaleRevision);
    CHECK(r.s.apply(make(1, 1)) == ApplyResult::StaleRevision);
    CHECK(r.s.apply(make(1, 1, 2)) == ApplyResult::Accepted);
    CHECK(r.s.apply(make(1, 9, 1)) == ApplyResult::StaleGeneration);
    CHECK(r.s.apply(make(1, 9, 2, "a", 7)) == ApplyResult::WrongSession);
    CHECK(r.s.apply(make(1, 0)) == ApplyResult::BadInput);
    CHECK(r.s.apply(make(1, 3, 2, "missing")) == ApplyResult::BadInput);
    auto bad = make(1, 3, 2); bad.variant.assetVersion = 2;
    CHECK(r.s.apply(bad) == ApplyResult::BadInput);
    bad.variant.assetVersion = 1;
    bad.variant.variantId = std::string("a\0b", 3);
    CHECK(r.s.apply(bad) == ApplyResult::BadInput);
    bad.variant.variantId = "a";
    bad.variant.assetVersion = 0;
    CHECK(r.s.apply(bad) == ApplyResult::BadInput);
    CHECK(r.s.remove({1, 1, 0}) == ApplyResult::BadInput);
    CHECK(r.s.remove({9, 1, 2}) == ApplyResult::WrongSession);
    CHECK(r.s.remove({1, 1, 1}) == ApplyResult::StaleGeneration);
    CHECK(r.s.remove({1, 1, 2}) == ApplyResult::Accepted);
    CHECK(r.s.remove({1, 1, 2}) == ApplyResult::Tombstoned);
    CHECK(r.s.apply(make(1, 9, 2)) == ApplyResult::Tombstoned);
    CHECK(r.s.apply(make(1, 1, 3)) == ApplyResult::Accepted);
    CHECK(!r.s.beginSession(1));
    CHECK(r.s.beginSession(2));
    CHECK(r.s.apply(make(1, 10, 9, "a", 1)) == ApplyResult::WrongSession);
    CHECK(r.s.state(1) == State::Unbound);
    r.expectClean();
}

static void testLifecycle(const unity::AssetRegistry& registry) {
    Rig r(registry);
    CHECK(r.s.apply(make(1)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(r.s.state(1) == State::AwaitEntity);
    r.activate(2);
    r.w.spawn(1);
    r.s.pump();
    CHECK(r.s.state(1) == State::Active);
    CHECK(r.b.loads == 1 && r.b.clones.size() == 2 && r.b.templates.size() == 1);
    CHECK(!r.s.drawSelection(3));
    r.w.spawn(1); // Reused handle and model, even if a resolver repeats the generation.
    CHECK(!r.s.drawSelection(1));
    CHECK(r.b.clones.size() == 2);
    r.s.pump();
    CHECK(r.s.state(1) == State::Fallback && r.b.clones.size() == 1);
    CHECK(r.s.apply(make(1, 2)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(!r.s.drawSelection(1));
    r.w.spawn(1, 2);
    CHECK(r.s.apply(make(1, 3, 1)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(!r.s.drawSelection(1));
    CHECK(r.s.apply(make(1, 1, 2)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(r.s.drawSelection(1));
    const auto live = r.w.live.at(1);
    r.w.live.erase(1);
    CHECK(!r.s.drawSelection(1));
    r.s.pump();
    CHECK(r.s.state(1) == State::Fallback);
    // A verified stream-in of the same lifetime may recover its assignment.
    r.w.live.emplace(1, live);
    r.s.pump();
    CHECK(r.s.drawSelection(1));
    r.w.live[1].baseModel = 400;
    CHECK(!r.s.drawSelection(1));
    r.w.live.erase(1);
    CHECK(r.s.apply(make(2, 2, 1, "")) == ApplyResult::Accepted);
    r.expectClean();
}

static void testStaleCompletion(const unity::AssetRegistry& registry) {
    Rig r(registry);
    r.w.spawn(1);
    r.s.apply(make(1));
    r.s.pump();
    const auto old = r.b.finish();
    r.s.apply(make(1, 2, 1, "b"));
    r.s.pump(); // Cancels abandoned completed result before processing newer assignment.
    CHECK(r.b.templates.empty() && r.b.releases == 1 && r.b.pending.size() == 1);
    r.b.notifications.push_back(old); // Duplicate; no resource transfer.
    r.b.complete(999); // Unknown ticket carries a newly owned result.
    const auto current = r.b.finish();
    r.b.notifications.push_back(current);
    r.s.pump();
    CHECK(r.s.state(1) == State::Active && r.b.templates.size() == 1 && r.b.releases == 2);
    r.expectClean();
}

static void testDisconnectAndReorder(const unity::AssetRegistry& registry) {
    Rig r(registry);
    // A delayed assignment to an unseen old spawn cannot bind a newer correlated entity.
    r.w.spawn(1, 2);
    CHECK(r.s.apply(make(1, 1, 1)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(!r.s.drawSelection(1) && r.b.loads == 0);
    CHECK(r.s.apply(make(1, 1, 2)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(r.b.pending.size() == 1);
    const auto oldTicket = r.b.pending.front();
    CHECK(r.s.beginSession(2));
    r.w.spawn(1, 1, 2);
    CHECK(r.s.apply(make(1, 9, 2)) == ApplyResult::WrongSession);
    CHECK(r.s.apply(make(1, 1, 1, "a", 2)) == ApplyResult::Accepted);
    r.s.pump();
    CHECK(r.b.pending.size() == 1 && r.b.pending.front() != oldTicket);
    CHECK(r.b.cancels == 1);
    r.b.notifications.push_back(oldTicket);
    r.b.finish();
    r.s.pump();
    CHECK(r.s.drawSelection(1));
    r.expectClean();
}

static void testFailures(const unity::AssetRegistry& registry) {
    for (int mode = 0; mode < 4; ++mode) {
        Rig r(registry);
        r.w.spawn(1);
        r.b.refuseLoad = mode == 0;
        r.b.failClone = mode == 2;
        r.s.apply(make(1));
        r.s.pump();
        if (mode == 1 || mode == 2) r.b.finish(mode == 2);
        for (std::uint64_t i = 0; i < 2 * loadTimeoutTicks + retryDelayTicks + 10; ++i) {
            if (mode == 1 && !r.b.pending.empty()) r.b.finish(false);
            r.s.pump();
        }
        CHECK(r.s.state(1) == State::Fallback && !r.s.drawSelection(1));
        CHECK(r.s.failure(1) == (mode == 2 ? Fail::Clone : Fail::Load));
        CHECK(r.b.loads == (mode == 2 ? 1 : static_cast<int>(maxLoadAttempts)) && r.b.cloneCalls == (mode == 2 ? 1 : 0));
        if (mode == 3) CHECK(r.b.cancels == static_cast<int>(maxLoadAttempts) && r.b.pending.empty());
        r.expectClean();
    }
    Rig r(registry);
    r.w.spawn(1, 1, 1, 400);
    r.s.apply(make(1));
    r.s.pump();
    CHECK(r.s.failure(1) == Fail::ModelMismatch && r.b.loads == 0);
}

static void testSynchronousRetryAndLease(const unity::AssetRegistry& registry) {
    {
        Rig r(registry);
        r.b.synchronous = true;
        r.activate(1);
        CHECK(r.b.loads == 1 && r.b.pending.empty());
        r.expectClean();
    }
    {
        Rig r(registry);
        r.w.spawn(1);
        r.b.refuseLoad = true;
        CHECK(r.s.apply(make(1)) == ApplyResult::Accepted);
        r.s.pump();
        CHECK(r.s.state(1) == State::Fallback && r.b.loads == 1);
        r.b.refuseLoad = false;
        for (std::uint64_t i = 1; i < retryDelayTicks; ++i) r.s.pump();
        CHECK(r.b.loads == 1);
        r.s.pump();
        CHECK(r.b.loads == 2 && r.b.pending.size() == 1);
        r.b.finish();
        r.s.pump();
        CHECK(r.s.drawSelection(1));
        r.expectClean();
    }
    {
        Backend b;
        AssetCache cache(b);
        auto first = cache.acquire({"a", 1}, *registry.find("a"), 1);
        auto second = cache.acquire({"b", 1}, *registry.find("b"), 1);
        CHECK(first && second && cache.size() == 2);
        first = std::move(second);
        CHECK(first && !second);
        cache.collect();
        CHECK(cache.size() == 1 && b.pending.size() == 1 && b.cancels == 1);
        b.finish();
        cache.advance(2);
        CHECK(first.ready() && b.templates.size() == 1);
        AssetCache::Lease third;
        third = std::move(first);
        CHECK(third && !first);
        third.reset();
        cache.collect();
        CHECK(b.empty() && cache.size() == 0);
    }
}

static void testVariantChurn(const unity::AssetRegistry& registry) {
    Rig r(registry);
    r.b.synchronous = true;
    r.w.spawn(1);
    for (std::uint32_t revision = 1; revision <= 2000; ++revision) {
        CHECK(r.s.apply(make(1, revision, 1, revision % 2 ? "a" : "b")) == ApplyResult::Accepted);
        r.s.pump();
        r.s.pump();
        CHECK(r.s.drawSelection(1));
        CHECK(r.s.cachedTemplates() <= maxTemplates && r.s.pendingDestroy() <= maxInstances);
        if (revision % 10 == 0) r.s.drain();
    }
    r.expectClean();
}

static void testLimitsAndShutdown(const unity::AssetRegistry& registry) {
    World w;
    Backend b;
    {
        VisualSystem s(w, b, registry);
        CHECK(s.beginSession(1));
        for (std::uint16_t i = 0; i < maxInstances; ++i) {
            w.spawn(i);
            const auto name = "asset" + std::to_string(2 + i % 40);
            CHECK(s.apply(make(i, 1, 1, name.c_str())) == ApplyResult::Accepted);
        }
        CHECK(s.apply(make(100)) == ApplyResult::Capacity);
        s.pump();
        CHECK(b.pending.size() == maxPending && s.cachedTemplates() <= maxTemplates);
        b.finish();
        b.complete(999);
        // Destructor must stop pending work and release an undelivered completion.
    }
    CHECK(b.empty());
    {
        Rig r(registry);
        for (std::uint16_t i = 0; i < maxInstances; ++i) {
            r.w.spawn(i);
            CHECK(r.s.apply(make(i)) == ApplyResult::Accepted);
        }
        r.s.pump();
        r.b.finish();
        r.s.pump();
        CHECK(r.b.clones.size() == maxInstances);
        for (std::uint16_t i = 0; i < maxInstances; ++i) CHECK(r.s.remove({1, i, 1}) == ApplyResult::Accepted);
        CHECK(r.s.pendingDestroy() == maxInstances && r.b.clones.size() == maxInstances);
        r.expectClean();
    }
    {
        Rig r(registry);
        for (std::uint16_t i = 0; i < maxTemplates + 1; ++i) {
            r.w.spawn(i);
            const auto name = "asset" + std::to_string(2 + i);
            CHECK(r.s.apply(make(i, 1, 1, name.c_str())) == ApplyResult::Accepted);
            r.s.pump();
            if (!r.b.pending.empty()) r.b.finish();
            r.s.pump();
        }
        CHECK(r.s.cachedTemplates() == maxTemplates);
        CHECK(r.s.failure(static_cast<std::uint16_t>(maxTemplates)) == Fail::Capacity);
        r.expectClean();
    }
}

static void testRandom(const unity::AssetRegistry& registry) {
    for (unsigned seed = 1; seed <= 5; ++seed) {
        std::mt19937 rng(seed);
        World w;
        Backend b;
        std::size_t transitions = 0;
        {
            VisualSystem s(w, b, registry);
            std::uint64_t session = 1;
            CHECK(s.beginSession(session));
            std::uint32_t gen[4] = {1, 1, 1, 1}, rev = 0;
            for (int step = 0; step < 20000; ++step) {
                const auto id = static_cast<std::uint16_t>(rng() % 4);
                b.refuseLoad = rng() % 15 == 0;
                b.failClone = rng() % 15 == 0;
                switch (rng() % 11) {
                case 0: s.apply(make(id, ++rev, gen[id], rng() % 5 == 0 ? "" : (rng() % 2 ? "a" : "b"), session)); break;
                case 1: w.spawn(id, gen[id], session, rng() % 10 ? 411 : 400); break;
                case 2: w.live.erase(id); break;
                case 3: s.remove({session, id, gen[id]++}); break;
                case 4: if (!b.pending.empty()) b.finish(rng() % 8 != 0, rng() % b.pending.size()); break;
                case 5: s.drain(); break;
                case 6: if (rng() % 40 == 0) CHECK(s.beginSession(++session)); break;
                case 7: if (auto c = s.drawSelection(id)) CHECK(b.clones.count(*c)); break;
                default: s.pump(); break;
                }
                for (std::uint16_t v = 0; v < 4; ++v)
                    if (auto c = s.drawSelection(v)) CHECK(b.clones.count(*c));
                CHECK(s.cachedTemplates() <= maxTemplates && b.pending.size() <= maxPending);
            }
            s.endSession();
            s.drain();
            CHECK(s.pendingDestroy() == 0 && s.cachedTemplates() == 0);
            transitions = s.transitions();
        }
        std::printf("random seed %u: %zu state transitions\n", seed, transitions);
        CHECK(transitions >= 2000);
        CHECK(b.empty());
    }
}

int main() {
    Fixture fixture;
    CHECK(reduce(State::Unbound, Event::CloneOk) == State::Unbound);
    CHECK(reduce(State::Active, Event::Remove) == State::Retiring);
    // A legacy unsigned registry cannot authorize an offline visual assignment.
    unity::AssetRegistry unsignedRegistry;
    CHECK(std::string_view(unsignedRegistry.load(fixture.game)) == "assets_manifest_loaded");
    {
        Rig unsignedRig(unsignedRegistry);
        CHECK(unsignedRig.s.apply(make(1)) == ApplyResult::BadInput);
        unsignedRig.expectClean();
    }
    testValidation(fixture.registry);
    testLifecycle(fixture.registry);
    testStaleCompletion(fixture.registry);
    testDisconnectAndReorder(fixture.registry);
    testFailures(fixture.registry);
    testSynchronousRetryAndLease(fixture.registry);
    testVariantChurn(fixture.registry);
    testLimitsAndShutdown(fixture.registry);
    testRandom(fixture.registry);
    std::puts("all tests passed; resource counters zero");
}

