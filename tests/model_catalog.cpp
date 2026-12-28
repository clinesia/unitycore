#include "model_catalog.h"
#include "uc_signing.h"
#include <cstdio>
#include <functional>
#include <string_view>
using namespace unity;
using nlohmann::json;
namespace fs = std::filesystem;
static int failures;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failures; } } while (0)
static fs::path root;
static std::vector<std::uint8_t> priv, pub;
static json entry(const char* id, const char* kind, int model) {
    json e{{"asset_id", id}, {"kind", kind}, {"base_model", model}};
    for (const std::string role : {"dff", "txd"}) {
        const std::string file = std::string(id) + "." + role, text = file + " bytes";
        uc::signing::WriteAll(root / file, text.data(), text.size());
        std::array<std::uint8_t, 32> hash{};
        uc::security::Sha256({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, hash);
        e[role] = file; e[role + "_size"] = text.size(); e[role + "_sha256"] = uc::security::ToHex(hash);
    }
    return e;
}
static void publish(const json& assets, std::uint32_t revision = 3) {
    const auto text = json{{"schema_version", 2}, {"manifest_version", revision}, {"assets", assets}}.dump();
    std::array<std::uint8_t, 64> sig{};
    uc::signing::Sign(priv, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, sig);
    uc::signing::WriteAll(root / "catalog.json", text.data(), text.size());
    uc::signing::WriteAll(root / "catalog.sig", sig.data(), sig.size());
}
static std::string load(std::vector<models::CatalogModel>& out, std::uint32_t& revision) {
    const auto* reason = models::load_catalog(root, pub, revision, out);
    return reason ? reason : "ok";
}
int main() {
    root = fs::temp_directory_path() / ("uc-catalog-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(root);
    CHECK(uc::signing::GenerateKeyPair(priv, pub) == uc::security::Status::Ok);
    std::vector<models::CatalogModel> out;
    std::uint32_t revision{};
    CHECK(load(out, revision) == "catalog_missing");
    publish({entry("bmw_m3", "vehicle", 560), entry("ak", "weapon", 355)});
    CHECK(load(out, revision) == "ok" && revision == 3 && out.size() == 2);
    CHECK(out.size() == 2 && out[0].asset.asset_id == "bmw_m3" && out[0].asset.base_model == 560 && out[0].asset.verified_files &&
        out[0].kind == integration::AssetKind::Vehicle && out[1].kind == integration::AssetKind::Weapon);
    const auto assets = root / "models";
    fs::create_directory(assets);
    for (auto name : {"bmw_m3.dff", "bmw_m3.txd", "ak.dff", "ak.txd"})
        fs::rename(root / name, assets / name);
    CHECK(!models::load_catalog(assets, pub, revision, out, root) && out.size() == 2 && revision == 3);
    const auto rejected = [&](const json& assets, const char* reason) {
        publish(assets);
        out.assign(1, {}); revision = 9;
        const auto got = load(out, revision);
        if (got != reason) std::printf("got %s\n", got.c_str());
        CHECK(got == reason && out.empty() && revision == 0);
    };
    rejected({entry("a", "vehicle", 560), entry("b", "vehicle", 560)}, "catalog_duplicate_base_model");
    json many = json::array();
    for (int i = 0; i < 17; ++i) many.push_back(entry(("v" + std::to_string(i)).c_str(), "vehicle", 400 + i));
    rejected(many, "LimitExceeded");
    auto bad = entry("a", "vehicle", 560); bad["dff"] = "..\\a.dff"; rejected(json::array({bad}), "BadPath");
    bad = entry("a", "vehicle", 560); bad["txd_sha256"] = std::string(64, '0'); rejected(json::array({bad}), "HashMismatch");
    bad = entry("a", "vehicle", 560); bad["extra"] = 1; rejected(json::array({bad}), "BadSchema");
    rejected(json::array({entry("a", "vehicle", 612)}), "BadSchema");
    publish(json::array({entry("a", "vehicle", 560)}));
    fs::remove(root / "a.txd");
    CHECK(load(out, revision) == "NotFound" && out.empty());
    publish(json::array({entry("a", "vehicle", 560)}));
    { std::fstream f(root / "catalog.json", std::ios::in | std::ios::out | std::ios::binary); f.seekp(5); f.put('X'); }
    CHECK(load(out, revision) == "BadSignature" && out.empty());
    fs::remove_all(root);
    std::puts(failures ? "model catalog FAILED" : "model catalog passed");
    return failures != 0;
}
