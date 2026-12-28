// UnityCoreCatalogBuild: admin-machine tool. Turns the server's custommodels script and an
// asset folder into a signed model catalog. The private key is only read, never copied.
//   --script custommodels.pwn  lines: CustomModel_Vehicle(560, "id", "Name");  CustomModel_Weapon(30, "id", "Name");
//   --assets DIR   DIR\<id>\model.dff and model.txd
//   --game DIR     clean GTA: data\vehicles.ide, data\default.ide, models\gta3.img
//   --key FILE     P-256 private key blob (UnityCoreDevTrust format)
//   --revision N   greater than every revision already published
//   --out DIR      new or empty directory
#include "dff_bounds.h"
#include "model_catalog.h"
#include "native_weapon_assets.h"
#include "uc_signing.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using unity::integration::AssetKind;
[[noreturn]] void fail(const std::string& why) { throw std::runtime_error(why); }
Bytes read(const fs::path& path) {
    Bytes b;
    if (!uc::signing::ReadAll(path, b)) fail("cannot read " + path.string());
    return b;
}
std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; }

struct Request { AssetKind kind; int base; std::string id; };
// GetWeaponModel in the gamemode (weaponbody.pwn): held weapons 22-38 only.
int weapon_model(int id) {
    if (id >= 22 && id <= 29) return 324 + id;
    if (id == 30 || id == 31) return 325 + id;
    if (id == 32) return 372;
    if (id >= 33 && id <= 38) return 324 + id;
    fail("weapon id " + std::to_string(id) + " is not supported (22-38 only)");
}
std::vector<Request> parse_script(const fs::path& path) {
    std::ifstream in(path);
    if (!in) fail("cannot read " + path.string());
    static const std::regex call(R"re(^\s*CustomModel_(Vehicle|Weapon)\s*\(\s*(\d{1,3})\s*,\s*"([^"]+)"\s*,\s*"([^"]{1,32})"\s*\)\s*;\s*$)re");
    std::vector<Request> out;
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        line = line.substr(0, line.find("//"));
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const auto at = line.find_first_not_of(" \t");
        if (at == std::string::npos || line.compare(at, 12, "CustomModel_") != 0) continue;
        std::smatch m;
        if (!std::regex_match(line, m, call)) fail("script line " + std::to_string(n) + " is not a valid CustomModel entry");
        const bool vehicle = m[1] == "Vehicle";
        const std::string id = m[3];
        if (id.size() > 32 || !std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }))
            fail(id + ": asset id must be 1-32 characters of a-z, 0-9 and _");
        out.push_back({vehicle ? AssetKind::Vehicle : AssetKind::Weapon, vehicle ? std::stoi(m[2]) : weapon_model(std::stoi(m[2])), id});
    }
    if (out.empty()) fail("the script has no CustomModel entries");
    return out;
}
struct Definition { std::string model, type; float wheel{}; };
std::map<int, Definition> definitions(const fs::path& ide, const char* section) {
    std::ifstream in(ide);
    if (!in) fail("cannot read " + ide.string());
    std::map<int, Definition> out;
    std::string line;
    bool active = false;
    while (std::getline(in, line)) {
        std::vector<std::string> f(1);
        for (char c : line) {
            if (c == '#') break;
            if (c == ',') f.emplace_back(); else if (c != ' ' && c != '\t' && c != '\r') f.back() += c;
        }
        if (f.size() == 1) { if (!f[0].empty()) active = lower(f[0]) == section; continue; }
        if (!active) continue;
        try {
            Definition d{lower(f[1]), f.size() > 3 ? lower(f[3]) : ""};
            if (f.size() >= 14) d.wheel = std::stof(f[12]);
            out[std::stoi(f[0])] = d;
        } catch (...) {}
    }
    return out;
}
Bytes stock_model(const fs::path& img, const std::string& name) {
    std::ifstream in(img, std::ios::binary);
    char magic[4]{};
    std::uint32_t count{};
    in.read(magic, 4); in.read(reinterpret_cast<char*>(&count), 4);
    if (!in || std::memcmp(magic, "VER2", 4) || count > 200000) fail("not a GTA SA archive: " + img.string());
    struct Entry { std::uint32_t offset; std::uint16_t size, unused; char name[24]; };
    static_assert(sizeof(Entry) == 32);
    std::vector<Entry> entries(count);
    in.read(reinterpret_cast<char*>(entries.data()), static_cast<std::streamsize>(count * sizeof(Entry)));
    if (!in) fail("truncated archive: " + img.string());
    for (const auto& e : entries) {
        if (lower(std::string(e.name, strnlen(e.name, sizeof(e.name)))) != name) continue;
        Bytes b(e.size * 2048u);
        in.seekg(static_cast<std::streamoff>(e.offset) * 2048);
        if (!in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()))) break;
        return b;
    }
    fail(name + " not found in " + img.string());
}
unity::models::ClumpShape shape(const Bytes& dff, const std::string& what) {
    unity::models::ClumpShape s;
    if (const auto* reason = unity::models::clump_shape(dff, s)) fail(what + ": " + reason);
    return s;
}
void check_size(const std::string& id, const unity::models::ClumpShape& custom, const unity::models::ClumpShape& base, float tolerance) {
    for (int k = 0; k < 3; ++k) {
        const float a = custom.max[k] - custom.min[k], b = base.max[k] - base.min[k];
        if (std::fabs(a - b) <= std::max(b * tolerance, 0.05f)) continue;
        char text[200]{};
        std::snprintf(text, sizeof(text), "%s: size on axis %c is %.2f m, base model is %.2f m (%+.0f%%, allowed %.0f%%)", id.c_str(),
            "XYZ"[k], static_cast<double>(a), static_cast<double>(b), static_cast<double>((a / b - 1) * 100), static_cast<double>(tolerance * 100));
        fail(text);
    }
}
bool inside(const fs::path& file, const fs::path& directory) {
    const auto relative = fs::weakly_canonical(file).lexically_relative(fs::weakly_canonical(directory));
    return !relative.empty() && *relative.begin() != "..";
}
void run(std::map<std::string, std::string>& args) {
    for (const char* required : {"--script", "--assets", "--game", "--key", "--revision", "--out"})
        if (args[required].empty()) fail(std::string("missing ") + required);
    const fs::path assets = args["--assets"], game = args["--game"], key_file = args["--key"], out = args["--out"];
    const float tolerance = args.contains("--tolerance") ? std::stof(args["--tolerance"]) : 0.10f;
    if (!(tolerance >= 0.f && tolerance <= 0.25f)) fail("--tolerance must be between 0 and 0.25");
    const auto revision = std::stoull(args["--revision"]);
    if (!revision || revision > UINT32_MAX) fail("--revision must be between 1 and 4294967295");
    if (inside(key_file, out) || inside(key_file, assets)) fail("the private key must not be inside --out or --assets");
    if (fs::exists(out) && !fs::is_empty(out)) fail("--out must be a new or empty directory");
    const auto requests = parse_script(args["--script"]);
    const auto cars = definitions(game / "data/vehicles.ide", "cars"), weapons = definitions(game / "data/default.ide", "weap");
    std::map<std::string, Bytes> files;
    nlohmann::json entries = nlohmann::json::array();
    std::map<std::pair<AssetKind, int>, std::string> used;
    for (const auto& r : requests) {
        const bool vehicle = r.kind == AssetKind::Vehicle;
        if (const auto [it, added] = used.emplace(std::pair{r.kind, r.base}, r.id); !added)
            fail(r.id + ": base model " + std::to_string(r.base) + " is already used by " + it->second);
        const auto& table = vehicle ? cars : weapons;
        const auto base = table.find(r.base);
        if (base == table.end()) fail(r.id + ": base model " + std::to_string(r.base) + " is not in the game data");
        if (vehicle && base->second.type != "car") fail(r.id + ": base model is not a supported 4-wheel car");
        const auto dff = read(assets / r.id / "model.dff"), txd = read(assets / r.id / "model.txd");
        const auto stock = shape(stock_model(game / "models/gta3.img", base->second.model + ".dff"), base->second.model);
        const auto custom = shape(dff, r.id);
        if (vehicle && !stock.four_wheels) fail(r.id + ": base model is not a supported 4-wheel car");
        if (vehicle && !custom.four_wheels) fail(r.id + ": model.dff needs exactly the four standard wheel dummies");
        if (vehicle && custom.wheel_atomics != 1) fail(r.id + ": model.dff needs exactly one atomic in a frame named wheel");
        if (!vehicle) {
            if (custom.visible_atomics != 1) fail(r.id + ": a weapon needs exactly one visible atomic (found " + std::to_string(custom.visible_atomics) + ")");
            for (int k = 0; k < 12; ++k)
                if (std::fabs(custom.body_frame[k] - stock.body_frame[k]) > (k >= 9 ? 0.01f : 0.001f)) fail(r.id + ": the weapon body frame differs from the stock model");
        }
        check_size(r.id, custom, stock, tolerance);
        unity::NativeAssetData data;
        const char* reason = unity::prepare_weapon_bytes(dff, txd, data); // same preflight for both kinds
        if (!reason && vehicle) {
            unity::AssetBytes visual;
            reason = unity::vehicle_visual_subset(dff, base->second.wheel, visual);
        }
        if (reason) fail(r.id + ": " + reason);
        nlohmann::json e{{"asset_id", r.id}, {"kind", vehicle ? "vehicle" : "weapon"}, {"base_model", r.base}};
        for (const auto& [role, bytes] : {std::pair{std::string("dff"), dff}, {std::string("txd"), txd}}) {
            std::array<std::uint8_t, uc::security::kSha256Size> hash{};
            if (uc::security::Sha256(bytes, hash) != uc::security::Status::Ok) fail("hash failed");
            const auto name = r.id + "." + role;
            if (!files.emplace(name, bytes).second) fail(r.id + ": asset id is used twice");
            e[role] = name; e[role + "_size"] = bytes.size(); e[role + "_sha256"] = uc::security::ToHex(hash);
        }
        entries.push_back(std::move(e));
    }
    const auto text = nlohmann::json{{"schema_version", 2}, {"manifest_version", revision}, {"assets", entries}}.dump(2) + "\n";
    const auto key = read(key_file);
    Bytes pub;
    std::array<std::uint8_t, uc::security::kSignatureSize> sig{};
    if (uc::signing::PublicFromPrivate(key, pub) != uc::security::Status::Ok ||
        uc::signing::Sign(key, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, sig) != uc::security::Status::Ok)
        fail("the private key is not valid");
    fs::create_directories(out);
    bool written = uc::signing::WriteAll(out / "catalog.json", text.data(), text.size()) &&
        uc::signing::WriteAll(out / "catalog.sig", sig.data(), sig.size());
    for (const auto& [name, bytes] : files) written = written && uc::signing::WriteAll(out / name, bytes.data(), bytes.size());
    if (!written) fail("cannot write " + out.string());
    std::uint32_t loaded{};
    std::vector<unity::models::CatalogModel> models;
    if (const auto* reason = unity::models::load_catalog(out, pub, loaded, models)) fail(std::string("written catalog is rejected: ") + reason);
    std::printf("catalog revision %u with %u models written to %s\npublic key %s\n", loaded, static_cast<unsigned>(models.size()),
        out.string().c_str(), uc::security::ToHex(pub).c_str());
}
}
int main(int argc, char** argv) {
    try {
        std::map<std::string, std::string> args;
        for (int i = 1; i < argc; i += 2) {
            static const char* known[]{"--script", "--assets", "--game", "--key", "--revision", "--out", "--tolerance"};
            if (std::none_of(std::begin(known), std::end(known), [&](const char* k) { return !std::strcmp(k, argv[i]); }) || i + 1 >= argc)
                fail(std::string("unknown or incomplete option ") + argv[i]);
            args[argv[i]] = argv[i + 1];
        }
        run(args);
        return 0;
    } catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 1; }
}
