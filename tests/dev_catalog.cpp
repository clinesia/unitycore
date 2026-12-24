// Development catalog (schema 1 + 2), development trust separation, workload
// evidence and the UnityCoreDevTrust CLI. Harness only.
#include "uc_signing.h"
#include "dev_catalog.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)

namespace fs = std::filesystem;
using nlohmann::json;
using uc::security::Status;
using namespace unity::integration;
using unity::offline::EntityIdentity;
using unity::offline::SessionSnapshot;

namespace {
const std::string hexA(64, 'a');
std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
std::vector<std::uint8_t> bytes(const json& j) { return bytes(j.dump()); }

json fileFields(json o, const std::string& stem) {
    o["dff"] = stem + ".dff"; o["dff_size"] = 100; o["dff_sha256"] = hexA;
    o["txd"] = stem + ".txd"; o["txd_size"] = 100; o["txd_sha256"] = hexA;
    return o;
}
json v1Vehicle(const std::string& id, unsigned model) { return fileFields({{"asset_id", id}, {"base_model", model}}, "vehicles/" + id); }
json v1(json vehicles, unsigned version = 3) {
    return {{"schema_version", 1}, {"manifest_version", version}, {"vehicles", std::move(vehicles)}};
}
json v2Asset(const std::string& id, const char* kind, unsigned model) {
    return fileFields({{"asset_id", id}, {"kind", kind}, {"base_model", model}}, std::string(kind) + "s/" + id);
}
json v2(json assets, unsigned version = 4) {
    return {{"schema_version", 2}, {"manifest_version", version}, {"assets", std::move(assets)}};
}
json mixed() {
    return v2(json::array({v2Asset("car_a", "vehicle", 560), v2Asset("car_b", "vehicle", 411),
                           v2Asset("gun_a", "weapon", 355), v2Asset("gun_b", "weapon", 348)}));
}
Status parse(const std::vector<std::uint8_t>& b, DevCatalog* out = nullptr) {
    DevCatalog c;
    const auto s = parseCatalog(b, CatalogLimits::development(), c);
    if (out) *out = std::move(c);
    return s;
}
// Schema-1 backward compatibility: same decision as the production parser under the same limits.
void sameAsProduction(const std::vector<std::uint8_t>& b) {
    const auto limits = CatalogLimits::development();
    auto prodLimits = limits.file;
    prodLimits.max_vehicles = limits.maxVehicles;
    uc::security::Manifest m;
    const auto prod = uc::security::ParseManifest(b, prodLimits, m);
    DevCatalog c;
    const auto dev = parseCatalog(b, limits, c);
    CHECK(prod == dev);
    if (prod == Status::Ok) {
        CHECK(c.schema_version == 1 && c.manifest_version == m.manifest_version && c.entries.size() == m.vehicles.size());
        for (std::size_t i = 0; i < m.vehicles.size(); ++i) {
            const auto& e = c.entries[i];
            const auto& v = m.vehicles[i];
            CHECK(e.kind == AssetKind::Vehicle && e.asset_id == v.asset_id && e.base_model == v.base_model);
            CHECK(e.dff.path == v.dff.path && e.dff.size == v.dff.size && e.dff.sha256 == v.dff.sha256);
            CHECK(e.txd.path == v.txd.path && e.txd.size == v.txd.size && e.txd.sha256 == v.txd.sha256);
        }
    }
}

struct Gate : VisibilityGate { bool visible(EntityIdentity) const noexcept override { return true; } };
struct Resolver : SubjectResolver {
    std::optional<LocalSubject> resolve(EntityIdentity e) const noexcept override {
        if (e.id == 1) return LocalSubject{0x100, AssetKind::Vehicle, 560};
        if (e.id == 2) return LocalSubject{0x200, AssetKind::Weapon, 355};
        if (e.id == 3) return LocalSubject{0x300, AssetKind::Weapon, 348};
        if (e.id == 4) return LocalSubject{0x400, AssetKind::Weapon, 355}; // model 355, asset gun_b is 348
        return std::nullopt;
    }
};
void assign(SessionSnapshot& s, std::uint64_t entity, const char* asset, std::uint32_t version) {
    auto& a = s.assignments[s.count++];
    a.entity = {entity, 1};
    const std::string_view id(asset);
    std::copy(id.begin(), id.end(), a.assetId.begin());
    a.version = version;
    a.revision = 1;
}

int run(const std::wstring& line) {
    const std::wstring wrapped = L"\"" + line + L"\" >NUL 2>NUL";
    return _wsystem(wrapped.c_str());
}
std::wstring q(const fs::path& p) { return L"\"" + p.wstring() + L"\""; }
}

int main(int argc, char** argv) {
    // ---- schema 1: identical decisions to the production parser ----
    sameAsProduction(bytes(v1(json::array({v1Vehicle("car_a", 560), v1Vehicle("car_b", 411)}))));
    sameAsProduction(bytes(v1(json::array())));
    {
        auto extra = v1(json::array({v1Vehicle("car_a", 560)})); extra["extra"] = 1;
        sameAsProduction(bytes(extra));
        auto badModel = v1(json::array({v1Vehicle("car_a", 355)}));
        sameAsProduction(bytes(badModel));
        auto badHash = v1(json::array({v1Vehicle("car_a", 560)})); badHash["vehicles"][0]["dff_sha256"] = std::string(64, 'A');
        sameAsProduction(bytes(badHash));
        auto badPath = v1(json::array({v1Vehicle("car_a", 560)})); badPath["vehicles"][0]["dff"] = "../x.dff";
        sameAsProduction(bytes(badPath));
        auto schema3 = v1(json::array()); schema3["schema_version"] = 3;
        sameAsProduction(bytes(schema3));
        auto schemaText = v2(json::array({v2Asset("car_a", "vehicle", 560)})); schemaText["schema_version"] = "2";
        sameAsProduction(bytes(schemaText)); // not an unsigned 2: production decides (rejects)
        json many = json::array();
        for (int i = 0; i < 17; ++i) many.push_back(v1Vehicle("car_" + std::to_string(i), 560));
        sameAsProduction(bytes(v1(many)));   // over the development vehicle cap: both LimitExceeded
        sameAsProduction(bytes(std::string("{\"schema_version\":1,\"schema_version\":1,\"manifest_version\":1,\"vehicles\":[]}")));
        sameAsProduction(bytes(std::string("\xEF\xBB\xBF") + v1(json::array()).dump()));
        sameAsProduction(bytes(std::string("[[[[[[[[[[1]]]]]]]]]]")));
        sameAsProduction(bytes(std::string("{\"schema_version\":2,\"manifest_version\":1,\"assets\":[[[[[1]]]]]}")));
        sameAsProduction(bytes(std::string("not json")));
        sameAsProduction({});
    }

    // ---- schema 2: vehicles and weapons ----
    {
        DevCatalog c;
        CHECK(parse(bytes(mixed()), &c) == Status::Ok);
        CHECK(c.schema_version == 2 && c.manifest_version == 4 && c.entries.size() == 4);
        CHECK(c.count(AssetKind::Vehicle) == 2 && c.count(AssetKind::Weapon) == 2);
        CHECK(c.entries[2].asset_id == "gun_a" && c.entries[2].kind == AssetKind::Weapon && c.entries[2].base_model == 355);
        CHECK(c.entries[2].dff.path == "weapons/gun_a.dff" && c.entries[2].txd.sha256 == hexA);
    }
    auto rejects = [](json doc, Status expected) { CHECK(parse(bytes(doc)) == expected); };
    rejects(v2(json::array({v2Asset("x", "ped", 100)})), Status::BadSchema);         // unsupported kind
    rejects(v2(json::array({v2Asset("x", "weapon", 560)})), Status::BadSchema);      // vehicle model as weapon
    rejects(v2(json::array({v2Asset("x", "vehicle", 355)})), Status::BadSchema);     // weapon model as vehicle
    rejects(v2(json::array({v2Asset("x", "weapon", 320)})), Status::BadSchema);
    rejects(v2(json::array({v2Asset("x", "weapon", 373)})), Status::BadSchema);
    rejects(v2(json::array()), Status::BadSchema);                                    // empty
    {
        auto noKind = v2(json::array({v2Asset("x", "weapon", 355)})); noKind["assets"][0].erase("kind");
        rejects(noKind, Status::BadSchema);
        auto extra = v2(json::array({v2Asset("x", "weapon", 355)})); extra["assets"][0]["extra"] = 1;
        rejects(extra, Status::BadSchema);
        auto top = mixed(); top["vehicles"] = json::array();
        rejects(top, Status::BadSchema);
        auto kindNum = v2(json::array({v2Asset("x", "weapon", 355)})); kindNum["assets"][0]["kind"] = 1;
        rejects(kindNum, Status::BadSchema);
        auto dupId = v2(json::array({v2Asset("x", "weapon", 355), v2Asset("x", "vehicle", 560)}));
        rejects(dupId, Status::BadSchema);
        auto dupPath = v2(json::array({v2Asset("x", "weapon", 355), v2Asset("y", "weapon", 355)}));
        dupPath["assets"][1]["dff"] = "WEAPONS/X.DFF";
        rejects(dupPath, Status::BadSchema);
        auto badPath = v2(json::array({v2Asset("x", "weapon", 355)})); badPath["assets"][0]["txd"] = "../x.txd";
        CHECK(parse(bytes(badPath)) != Status::Ok);
        auto badExt = v2(json::array({v2Asset("x", "weapon", 355)})); badExt["assets"][0]["dff"] = "weapons/x.txt";
        rejects(badExt, Status::BadPath);
        auto upper = v2(json::array({v2Asset("x", "weapon", 355)})); upper["assets"][0]["dff_sha256"] = std::string(64, 'A');
        rejects(upper, Status::BadSchema);
        auto zero = v2(json::array({v2Asset("x", "weapon", 355)})); zero["assets"][0]["txd_size"] = 0;
        rejects(zero, Status::BadSchema);
        auto huge = v2(json::array({v2Asset("x", "weapon", 355)})); huge["assets"][0]["dff_size"] = (8ull << 20) + 1;
        rejects(huge, Status::LimitExceeded);
        json many = json::array();
        for (int i = 0; i < 17; ++i) many.push_back(v2Asset("gun_" + std::to_string(i), "weapon", 355));
        rejects(v2(many), Status::LimitExceeded);                                     // per-kind cap
        json total = json::array();
        for (int i = 0; i < 16; ++i) {
            auto a = v2Asset("car_" + std::to_string(i), "vehicle", 560);
            a["dff_size"] = 8ull << 20; a["txd_size"] = 1;
            total.push_back(a);
        }
        rejects(v2(total), Status::LimitExceeded);                                    // 128 MiB total cap
        const std::string dupKey = "{\"schema_version\":2,\"manifest_version\":1,\"manifest_version\":2,\"assets\":[]}";
        CHECK(parse(bytes(dupKey)) == Status::BadJson);
    }

    // ---- signature first, rollback floor, no partial output ----
    std::vector<std::uint8_t> priv, pub, otherPriv, otherPub;
    CHECK(uc::signing::GenerateKeyPair(priv, pub) == Status::Ok);
    CHECK(uc::signing::GenerateKeyPair(otherPriv, otherPub) == Status::Ok);
    const auto doc = bytes(mixed());
    std::array<std::uint8_t, uc::security::kSignatureSize> sig{};
    CHECK(uc::signing::Sign(priv, doc, sig) == Status::Ok);
    {
        DevCatalog c;
        CHECK(verifyCatalog(doc, sig, pub, CatalogLimits::development(), c) == Status::Ok && c.entries.size() == 4);
        DevCatalog untouched; untouched.manifest_version = 77;
        auto tampered = doc; tampered[tampered.size() / 2] ^= 1;
        CHECK(verifyCatalog(tampered, sig, pub, CatalogLimits::development(), untouched) == Status::BadSignature);
        CHECK(verifyCatalog(doc, sig, otherPub, CatalogLimits::development(), untouched) == Status::BadSignature);
        auto floor = CatalogLimits::development(); floor.file.min_manifest_version = 5;
        CHECK(verifyCatalog(doc, sig, pub, floor, untouched) == Status::Rollback);
        // A validly signed document that fails the schema is still rejected.
        const auto badDoc = bytes(v2(json::array({v2Asset("x", "ped", 1)})));
        std::array<std::uint8_t, uc::security::kSignatureSize> badSig{};
        CHECK(uc::signing::Sign(priv, badDoc, badSig) == Status::Ok);
        CHECK(verifyCatalog(badDoc, badSig, pub, CatalogLimits::development(), untouched) == Status::BadSchema);
        CHECK(untouched.manifest_version == 77 && untouched.entries.empty());
        // Schema 1 signed manifests keep verifying.
        const auto old = bytes(v1(json::array({v1Vehicle("car_a", 560)})));
        CHECK(uc::signing::Sign(priv, old, badSig) == Status::Ok);
        CHECK(verifyCatalog(old, badSig, pub, CatalogLimits::development(), c) == Status::Ok && c.schema_version == 1);
    }

    // ---- bridge reuse: weapons and vehicles from one verified catalog ----
    {
        DevCatalog c;
        CHECK(verifyCatalog(doc, sig, pub, CatalogLimits::development(), c) == Status::Ok);
        const auto assets = catalogAssets(c, 4);
        NativeAssignmentBridge bridge;
        CHECK(bridge.setCatalog(assets));
        SessionSnapshot s; s.id = 9; s.open = true;
        assign(s, 1, "car_a", 4);
        assign(s, 2, "gun_a", 4);
        assign(s, 3, "gun_b", 4);
        assign(s, 4, "gun_b", 4);   // model mismatch: stays stock
        assign(s, 5, "gun_a", 3);   // stale version: stays stock
        CHECK(bridge.publish(s));
        Gate gate; Resolver resolver;
        const auto plan = bridge.plan(gate, resolver);
        CHECK(plan.count == 5 && plan.custom(AssetKind::Vehicle) == 1 && plan.custom(AssetKind::Weapon) == 2);
        CHECK(plan.entries[0].outcome == Outcome::Custom && plan.entries[1].outcome == Outcome::Custom);
        CHECK(plan.entries[2].outcome == Outcome::Custom && plan.entries[3].outcome == Outcome::ModelMismatch);
        CHECK(plan.entries[4].outcome == Outcome::WrongVersion);
        CHECK(std::strcmp(bridge.assetId(plan.slots[1][0].asset), "gun_a") == 0);

        // ---- workload evidence ----
        Workload w;
        w.record(plan);
        SessionSnapshot closed; closed.id = 9; closed.open = false;
        CHECK(bridge.publish(closed));
        w.record(bridge.plan(gate, resolver));
        CHECK(w.plans == 2 && w.peakAssignments == 5 && w.peakCustom[0] == 1 && w.peakCustom[1] == 2);
        CHECK(w.outcomes[static_cast<std::size_t>(Outcome::Custom)] == 3);
        CHECK(w.outcomes[static_cast<std::size_t>(Outcome::ModelMismatch)] == 1);
        CHECK(w.outcomes[static_cast<std::size_t>(Outcome::WrongVersion)] == 1);
        CHECK(w.report().find("plans=2 peak_assignments=5") == 0);
    }

    // ---- development trust separation ----
    {
        std::vector<std::uint8_t> sPriv, sPub;
        CHECK(uc::signing::GenerateKeyPair(sPriv, sPub) == Status::Ok);
        CHECK(checkDevTrust({pub, sPub}, {}) == nullptr);
        CHECK(std::strcmp(checkDevTrust({pub, pub}, {}), "keys_not_separated") == 0);
        const std::span<const std::uint8_t> production[] = {otherPub};
        CHECK(checkDevTrust({pub, sPub}, production) == nullptr);
        const std::span<const std::uint8_t> leaked[] = {sPub};
        CHECK(std::strcmp(checkDevTrust({pub, sPub}, leaked), "production_key_in_development") == 0);
        const std::vector<std::uint8_t> shortKey(10, 1);
        CHECK(std::strcmp(checkDevTrust({shortKey, sPub}, {}), "catalog_key_invalid") == 0);
        CHECK(std::strcmp(checkDevTrust({pub, shortKey}, {}), "session_key_invalid") == 0);
    }

    // ---- UnityCoreDevTrust CLI ----
    if (argc >= 2) {
        const fs::path tool = fs::path(argv[1]);
        const fs::path base = fs::temp_directory_path() / ("unitycore-devtrust-" + std::to_string(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(base, ec);
        fs::create_directories(base);
        const fs::path keys = base / "keys";
        CHECK(run(q(tool) + L" keygen " + q(keys)) == 0);
        for (const char* f : {"catalog.key", "catalog.public", "session.key", "session.public", "DEVELOPMENT_ONLY.txt"})
            CHECK(fs::is_regular_file(keys / f));
        CHECK(fs::file_size(keys / "catalog.key") == uc::signing::kPrivateKeyBlobSize);
        CHECK(fs::file_size(keys / "catalog.public") == uc::security::kPublicKeyBlobSize);
        std::vector<std::uint8_t> cPub, sPub;
        CHECK(uc::signing::ReadAll(keys / "catalog.public", cPub) && uc::signing::ReadAll(keys / "session.public", sPub));
        CHECK(checkDevTrust({cPub, sPub}, {}) == nullptr);
        CHECK(run(q(tool) + L" keygen " + q(keys)) != 0);                          // existing, non-empty
#ifdef UNITYCORE_SOURCE_DIR
        CHECK(run(q(tool) + L" keygen " + q(fs::path(UNITYCORE_SOURCE_DIR) / "build" / "devtrust-refused")) != 0);
        CHECK(!fs::exists(fs::path(UNITYCORE_SOURCE_DIR) / "build" / "devtrust-refused"));
#endif
        const fs::path fakeGta = base / "fake-gta";
        fs::create_directories(fakeGta);
        uc::signing::WriteAll(fakeGta / "gta_sa.exe", "x", 1);
        CHECK(run(q(tool) + L" keygen " + q(fakeGta / "trust")) != 0);           // inside a GTA installation
        CHECK(!fs::exists(fakeGta / "trust"));

        const std::string text = mixed().dump();
        uc::signing::WriteAll(base / "catalog.json", text.data(), text.size());
        CHECK(run(q(tool) + L" sign " + q(keys / "catalog.key") + L" " + q(base / "catalog.json") + L" " + q(base / "catalog.sig")) == 0);
        CHECK(run(q(tool) + L" sign " + q(keys / "catalog.key") + L" " + q(base / "catalog.json") + L" " + q(base / "catalog.sig")) != 0);
        CHECK(run(q(tool) + L" verify " + q(keys / "catalog.public") + L" " + q(base / "catalog.json") + L" " + q(base / "catalog.sig")) == 0);
        CHECK(run(q(tool) + L" verify " + q(keys / "session.public") + L" " + q(base / "catalog.json") + L" " + q(base / "catalog.sig")) != 0);
        const std::string bad = v2(json::array({v2Asset("x", "ped", 1)})).dump();
        uc::signing::WriteAll(base / "bad.json", bad.data(), bad.size());
        CHECK(run(q(tool) + L" sign " + q(keys / "catalog.key") + L" " + q(base / "bad.json") + L" " + q(base / "bad.sig")) != 0);
        CHECK(!fs::exists(base / "bad.sig"));
        fs::remove_all(base, ec);
    }
    std::puts("dev_catalog: all checks passed");
    return 0;
}
