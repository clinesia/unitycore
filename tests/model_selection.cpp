#include "model_consumer.h"
#include "model_cache.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace unity::devlink;
using namespace unity::integration;

namespace {
void cacheRegression(const fs::path& first, const fs::path& second) {
    const auto v1 = loadTrust(first);
    const auto v2 = loadTrust(second);
    Nonce nonce{};
    random(nonce);
    const auto root = fs::current_path() / ("cache-test-" + security::ToHex(nonce));
    CHECK(fs::create_directory(root));
    const auto index = root / "model-cache" / "catalog.bin";
    const auto sync = [&](const Trust& trust, const fs::path& files, std::string_view id, bool damage) {
        const ModelSelection selection{std::string(id), "weapon_a"};
        const auto* car = selectedAsset(trust.catalog, id, AssetKind::Vehicle, sultanModel);
        const auto* gun = selectedAsset(trust.catalog, "weapon_a", AssetKind::Weapon, ak47Model);
        const security::FileRef* refs[] = {&car->dff, &car->txd, &gun->dff, &gun->txd};
        return syncModels(root, v1, trust.digest, modelSnapshot(trust.catalog, 1, selection),
            [&](Bytes request, auto& reply) {
                CHECK(request.size() == 6 && request[0] == 'F' && request[1] <= 4);
                const auto slot = request[1];
                const auto bytes = slot ? readBounded(files / refs[slot - 1]->path, refs[slot - 1]->size)
                                        : trust.signedCatalog;
                std::uint32_t offset{};
                for (unsigned i = 0; i < 4; ++i) offset |= static_cast<std::uint32_t>(request[2 + i]) << (8 * i);
                CHECK(offset < bytes.size());
                const auto count = std::min(chunkSize, bytes.size() - offset);
                reply[0] = offset + count < bytes.size();
                std::copy_n(bytes.begin() + offset, count, reply.begin() + 1);
                if (damage && slot == 2) reply[1] ^= 1;
                return count + 1;
            });
    };
    const auto firstRun = sync(v1, first, "variant_a", false);
    CHECK(firstRun.catalogDownloaded && firstRun.downloads == 4);
    bool rejected = false;
    try { sync(v2, second, "variant_b", true); } catch (const std::runtime_error&) { rejected = true; }
    CHECK(rejected && readBounded(index, 1 << 20) == v1.signedCatalog);
    const auto update = sync(v2, second, "variant_a", false);
    CHECK(update.catalogDownloaded && update.downloads == 0 && update.hits == 4);
    const auto changed = sync(v2, second, "variant_b", false);
    CHECK(!changed.catalogDownloaded && changed.downloads == 1 && changed.hits == 3);
    rejected = false;
    try { sync(v1, first, "variant_a", false); } catch (const std::runtime_error&) { rejected = true; }
    CHECK(rejected && readBounded(index, 1 << 20) == v2.signedCatalog);
    for (const auto& file : fs::directory_iterator(index.parent_path())) {
        CHECK(file.path().extension() != ".tmp");
        fs::remove(file.path());
    }
    fs::remove(index.parent_path());
    fs::remove(root);
    std::puts("Cache update, failed transfer and rollback tests passed");
}
}

int wmain(int argc, wchar_t** argv) {
    const DevCatalog catalog{catalogSchemaV2, 1, {
        {"variant_a", AssetKind::Vehicle, 560, {}, {}},
        {"weapon_a", AssetKind::Weapon, 355, {}, {}},
        {"other", AssetKind::Vehicle, 411, {}, {}}
    }};
    CHECK(modelSnapshot(catalog, 7, {"variant_a", "weapon_a"}) == "models 7 1 variant_a weapon_a\n");
    ModelConsumer stock(catalog, {});
    CHECK(stock.accept("pending\n"));
    CHECK(stock.accept(modelSnapshot(catalog, 7, {"-", "-"})));
    CHECK(!stock.forModel(AssetKind::Vehicle, 560) && !stock.forModel(AssetKind::Weapon, 355));
    CHECK(!stock.accept("pending\n") && !stock.accept("models 7 1 - -\n"));
    for (const auto message : {
        "models 0 1 - -\n", "models 8 1 - -\n", "models 7 2 - -\n", "models 7 1 - -",
        "models 7 1 - - extra\n", "models 7 1 weapon_a -\n", "models 7 1 other -\n",
        "models 7 1 - missing\n", "models 7 1 variant_a weapon_a\n", "snapshot 7 0\n"
    }) {
        ModelConsumer consumer(catalog, {});
        CHECK(consumer.accept("models 7 1 - -\n"));
        CHECK(!consumer.accept(message) && !consumer.accept("models 7 1 - -\n"));
    }
    if (argc >= 2) {
        // Explicit fixture run. Load the signed development catalog and verify the real asset bytes.
        const auto trust = loadTrust(argv[1]);
        ModelConsumer consumer(trust.catalog, argv[1]);
        CHECK(consumer.accept(modelSnapshot(trust.catalog, 1, {"variant_a", "weapon_a"})));
        const auto* sultan = consumer.forModel(AssetKind::Vehicle, 560);
        CHECK(sultan && sultan == consumer.forModel(AssetKind::Vehicle, 560));
        CHECK(consumer.forModel(AssetKind::Weapon, 355));
        CHECK(!consumer.forModel(AssetKind::Vehicle, 411) && !consumer.forModel(AssetKind::Weapon, 30));
        CHECK(consumer.accept(modelSnapshot(trust.catalog, 1, {"-", "weapon_b"})));
        CHECK(!consumer.forModel(AssetKind::Vehicle, 560) && consumer.forModel(AssetKind::Weapon, 355));
        CHECK(consumer.accept(modelSnapshot(trust.catalog, 1, {"variant_b", "-"})));
        CHECK(consumer.forModel(AssetKind::Vehicle, 560) && !consumer.forModel(AssetKind::Weapon, 355));
        CHECK(!consumer.accept(modelSnapshot(trust.catalog, 2, {"variant_a", "weapon_a"})));
        CHECK(!consumer.forModel(AssetKind::Vehicle, 560) && !consumer.forModel(AssetKind::Weapon, 355));
        std::puts("Signed model fixtures passed");
    }
    if (argc == 3) cacheRegression(argv[1], argv[2]);
    std::puts("Model selection tests passed");
}
