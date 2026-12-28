// Runs UnityCoreCatalogBuild against a synthetic game directory, and checks clump_shape.
#include "dff_bounds.h"
#include "model_catalog.h"
#include "native_fixture.h"
#include <cmath>
#include <cstdio>
#include <map>
using namespace fixture;
namespace fs = std::filesystem;
static int failures;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failures; } } while (0)
static AssetBytes named(const std::string& name) { return chunk(3, chunk(0x253F2FE, AssetBytes(name.begin(), name.end()))); }
struct Part { std::string frame; std::uint32_t parent; float x, y, z; float half; }; // half > 0: a cube atomic
static AssetBytes clump(const std::vector<Part>& parts) {
    auto frames = words({static_cast<std::uint32_t>(parts.size())});
    AssetBytes names, geometries, atomics;
    std::uint32_t count = 0;
    for (std::uint32_t i = 0; i < parts.size(); ++i) {
        const auto& p = parts[i];
        for (float v : {1.f,0.f,0.f, 0.f,1.f,0.f, 0.f,0.f,1.f, p.x,p.y,p.z}) real(frames, v);
        word(frames, i ? p.parent : UINT32_MAX); word(frames, 0);
        names = join({names, named(p.frame)});
        if (p.half <= 0) continue;
        auto g = words({2, 1, 8, 1});
        g.insert(g.end(), {1,0,0,0,0,0,2,0});
        for (float v : {0.f,0.f,0.f,4.f}) real(g, v);
        word(g, 1); word(g, 0);
        for (int v = 0; v < 8; ++v) for (int k = 0; k < 3; ++k) real(g, v >> k & 1 ? p.half : -p.half);
        auto mat = words({0,0xFFFFFFFF,0,0});
        for (int k = 0; k < 3; ++k) real(mat, 1.f);
        geometries = join({geometries, chunk(15, join({chunk(1, g), chunk(8, join({chunk(1, words({1,UINT32_MAX})), chunk(7, join({chunk(1, mat), chunk(3)}))})), chunk(3)}))});
        atomics = join({atomics, chunk(20, join({chunk(1, words({i, count, 5, 0})), chunk(3)}))});
        ++count;
    }
    return chunk(16, join({chunk(1, words({count,0,0})), chunk(14, join({chunk(1, frames), names})),
        chunk(26, join({chunk(1, words({count})), geometries})), atomics, chunk(3)}));
}
static AssetBytes car(float half = 1.f, bool six = false, bool wheel = true) {
    std::vector<Part> p{{"root",0,0,0,0,0},{"chassis",0,0,0,0,half},{"chassis_vlo",0,0,0,0,9.f},{"bump_dam",0,0,0,0,9.f},
        {"wheel_lf_dummy",0,-.5f,.5f,0,0},{"wheel_rf_dummy",0,.5f,.5f,0,0},{"wheel_lb_dummy",0,-.5f,-.5f,0,0},{"wheel_rb_dummy",0,.5f,-.5f,0,0},
        {"wheel",5,0,0,0,wheel ? .2f : 0.f}};
    if (six) p.push_back({"wheel_lm_dummy",0,-.5f,0,0,0});
    return clump(p);
}
static void text(const fs::path& path, const std::string& s) { CHECK(uc::signing::WriteAll(path, s.data(), s.size())); }
static void image(const fs::path& path, const std::map<std::string, AssetBytes>& files) {
    AssetBytes out{'V','E','R','2'}, body;
    word(out, static_cast<std::uint32_t>(files.size()));
    std::uint32_t sector = 1;
    for (const auto& [name, bytes] : files) {
        const auto size = static_cast<std::uint32_t>((bytes.size() + 2047) / 2048);
        word(out, sector); word(out, size);
        AssetBytes n(name.begin(), name.end()); n.resize(24); out.insert(out.end(), n.begin(), n.end());
        body.insert(body.end(), bytes.begin(), bytes.end()); body.resize((sector - 1 + size) * 2048u);
        sector += size;
    }
    out.resize(2048); out.insert(out.end(), body.begin(), body.end());
    CHECK(uc::signing::WriteAll(path, out.data(), out.size()));
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    unity::models::ClumpShape s;
    CHECK(!unity::models::clump_shape(clump({{"root",0,1,0,0,.5f},{"mid",0,2,0,0,0},{"tip",1,0,3,0,1.f},{"gunflash",0,50,0,0,1.f}}), s));
    CHECK(s.min[0] == .5f && s.max[0] == 4.f && s.min[1] == -.5f && s.max[1] == 4.f && s.min[2] == -1.f && s.max[2] == 1.f && !s.four_wheels);
    auto cut = car(); cut.resize(cut.size() - 40);
    CHECK(unity::models::clump_shape(cut, s) != nullptr);
    CHECK(!unity::models::clump_shape(car(), s) && s.four_wheels && s.max[2] == 1.f);

    const auto root = fs::temp_directory_path() / ("uc-build-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(root / "game/data"); fs::create_directories(root / "game/models");
    text(root / "game/data/vehicles.ide", "cars\n560, sultan, sultan, car, S, S, null, r, 7, 0, 0, -1, 0.7, 0.7, 1\n"
        "522, nrg500, nrg500, bike, N, N, null, r, 7, 0, 0, 16, 0.7, 0.7, 1\n403, linerun, linerun, car, L, L, null, r, 7, 0, 0, -1, 0.7, 0.7, 1\nend\n");
    text(root / "game/data/default.ide", "weap\n355, ak47, ak47, rifle, 1, 90, 0\nend\n");
    const auto gun = clump({{"root",0,0,0,0,.4f}});
    image(root / "game/models/gta3.img", {{"ak47.dff", gun}, {"linerun.dff", car(1.f, true)}, {"nrg500.dff", car()}, {"sultan.dff", car()}});
    std::vector<std::uint8_t> priv, pub;
    CHECK(uc::signing::GenerateKeyPair(priv, pub) == uc::security::Status::Ok);
    CHECK(uc::signing::WriteAll(root / "key.private", priv.data(), priv.size()));
    const auto asset = [&](const char* id, const AssetBytes& dff) {
        fs::create_directories(root / "assets" / id);
        const auto txd = dictionary();
        CHECK(uc::signing::WriteAll(root / "assets" / id / "model.dff", dff.data(), dff.size()));
        CHECK(uc::signing::WriteAll(root / "assets" / id / "model.txd", txd.data(), txd.size()));
    };
    asset("good_car", car(1.05f)); asset("good_gun", clump({{"root",0,0,0,0,.41f}})); asset("wide_car", car(1.11f));
    asset("six_car", car(1.f, true));
    asset("nowheel_car", car(1.f, false, false)); asset("two_part_gun", clump({{"root",0,0,0,0,.4f},{"slide",0,0,0,0,.1f}}));
    asset("moved_gun", clump({{"root",0,.5f,0,0,.4f}}));
    std::string log;
    const auto build = [&](const std::string& script, const char* key = "key.private") {
        std::error_code e; fs::remove_all(root / "out", e);
        text(root / "models.pwn", script);
        const auto q = [&](const char* p) { return " \"" + (root / p).string() + "\""; };
        const auto command = "\"\"" + std::string(argv[1]) + "\" --script" + q("models.pwn") + " --assets" + q("assets") + " --game" + q("game") +
            " --key" + q(key) + " --out" + q("out") + " --revision 7 > " + q("log.txt") + " 2>&1\"";
        const int code = std::system(command.c_str());
        std::vector<std::uint8_t> bytes; uc::signing::ReadAll(root / "log.txt", bytes); log.assign(bytes.begin(), bytes.end());
        return code;
    };
    const auto refused = [&](const std::string& script, const char* needle) {
        const bool ok = build(script) != 0 && log.find(needle) != std::string::npos && !fs::exists(root / "out/catalog.json");
        if (!ok) std::printf("log: %s\n", log.c_str());
        return ok;
    };
    const int good = build("#include <a>\n// CustomModel_Vehicle(1, broken\nCustomModel_Vehicle(560, \"good_car\", \"Good\"); // note\n\tCustomModel_Weapon(30, \"good_gun\", \"Gun\");\n");
    if (good) std::printf("log: %s\n", log.c_str());
    CHECK(good == 0);
    std::uint32_t revision{}; std::vector<unity::models::CatalogModel> models;
    CHECK(!unity::models::load_catalog(root / "out", pub, revision, models) && revision == 7 && models.size() == 2 && models[1].asset.base_model == 355);
    for (const auto& f : fs::directory_iterator(root / "out")) { // no private scalar in any output
        std::vector<std::uint8_t> b; CHECK(uc::signing::ReadAll(f.path(), b));
        CHECK(std::search(b.begin(), b.end(), priv.begin() + 72, priv.end()) == b.end());
    }
    CHECK(refused("CustomModel_Vehicle(560, \"wide_car\", \"W\");", "wide_car: size on axis X"));
    CHECK(refused("CustomModel_Vehicle(522, \"good_car\", \"B\");", "base model is not a supported 4-wheel car"));
    CHECK(refused("CustomModel_Vehicle(403, \"good_car\", \"T\");", "base model is not a supported 4-wheel car"));
    CHECK(refused("CustomModel_Vehicle(560, \"six_car\", \"T\");", "four standard wheel dummies"));
    CHECK(refused("CustomModel_Vehicle(560, \"nowheel_car\", \"N\");", "exactly one atomic in a frame named wheel"));
    CHECK(refused("CustomModel_Weapon(30, \"two_part_gun\", \"G\");", "exactly one visible atomic"));
    CHECK(refused("CustomModel_Weapon(30, \"moved_gun\", \"G\");", "body frame differs from the stock model"));
    CHECK(refused("CustomModel_Vehicle(560, \"absent\", \"A\");", "absent"));
    CHECK(refused("CustomModel_Vehicle(560, \"good_car\" \"A\");", "script line 1"));
    CHECK(refused("CustomModel_Weapon(4, \"good_gun\", \"Knife\");", "weapon id 4"));
    CHECK(refused("CustomModel_Vehicle(560, \"good_car\", \"A\");\nCustomModel_Vehicle(560, \"six_car\", \"B\");", "already used by good_car"));
    fs::copy_file(root / "key.private", root / "assets/key.private");
    CHECK(build("CustomModel_Vehicle(560, \"good_car\", \"A\");", "assets/key.private") != 0 && log.find("private key must not") != std::string::npos);
    fs::remove_all(root);
    std::puts(failures ? "catalog build FAILED" : "catalog build passed");
    return failures != 0;
}
