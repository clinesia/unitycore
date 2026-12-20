#include "assets.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

void write(const fs::path& path, std::string_view text = {}) {
    std::ofstream output(path, std::ios::binary);
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output << text;
}

int main() {
    const auto game = fs::temp_directory_path() /
        (L"UnityCoreAssets-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(game)) return 1;
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code error; fs::remove_all(path, error); }
    } cleanup{game};
    try {
        unity::AssetRegistry registry;
        const auto root = game / L"UnityAssets";
        const auto manifest = root / L"manifest.json";
        const auto expect = [&](std::string_view json, std::string_view result, size_t count = 0) {
            write(manifest, json);
            require(registry.load(game) == result, result);
            require(registry.size() == count, "registry size");
        };
        require(std::string_view(registry.load(game)) == "assets_manifest_missing", "missing manifest");
        require(fs::is_directory(root), "assets directory created");
        fs::create_directory(root / L"vehicles");
        write(root / L"vehicles/a.dff");
        write(root / L"vehicles/a.txd");
        write(game / L"outside.dff");
        const std::string first = R"({"asset_id":"a","base_model":400,"dff":"vehicles/a.dff","txd":"vehicles/a.txd"})";
        const std::string second = R"({"asset_id":"b","base_model":611,"dff":"vehicles/a.dff","txd":"vehicles/a.txd"})";
        const auto manifest_of = [](const std::string& entries) { return "{\"vehicles\":[" + entries + "]}"; };
        expect(manifest_of(first + "," + second), "assets_manifest_loaded", 2);
        const auto* found = registry.find("a");
        require(found && found->asset_id == "a" && found->base_model == 400 &&
            found->dff == root / L"vehicles/a.dff" && found->txd == root / L"vehicles/a.txd", "lookup metadata");
        require(registry.find("b") && registry.find("b")->base_model == 611, "upper model bound");
        require(!registry.find("missing"), "missing lookup");
        expect(manifest_of(first + "," + first), "assets_duplicate_id");
        require(!registry.find("a"), "failed reload clears previous entries");
        for (const auto* model : {"399", "612", "400.5"}) {
            auto invalid = first;
            invalid.replace(invalid.find("400"), 3, model);
            expect(manifest_of(invalid), "assets_model_invalid");
        }
        for (const auto* path : {"vehicles/missing.dff", "../outside.dff", "..\\\\outside.dff", "vehicles/../vehicles/a.dff", "C:/outside.dff",
            "/outside.dff", "vehicles/a.dff:stream", "vehicles/a.dff.", "vehicles", "vehicles/a.dff\\u0000"}) {
            auto invalid = first;
            invalid.replace(invalid.find("vehicles/a.dff"), 14, path);
            expect(manifest_of(invalid), "assets_file_invalid");
        }
        auto invalid_txd = first;
        invalid_txd.replace(invalid_txd.find("vehicles/a.txd"), 14, "vehicles/missing.txd");
        expect(manifest_of(invalid_txd), "assets_file_invalid");
        if (CreateSymbolicLinkW((root / L"link.dff").c_str(), (game / L"outside.dff").c_str(),
                SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            auto linked = first;
            linked.replace(linked.find("vehicles/a.dff"), 14, "link.dff");
            expect(manifest_of(linked), "assets_file_invalid");
        }
        expect("{", "assets_manifest_invalid");
        expect(manifest_of(first) + "junk", "assets_manifest_invalid");
        expect(R"({"vehicles":{}})", "assets_manifest_invalid");
        expect(R"({"vehicles":[{"asset_id":"a"}]})", "assets_manifest_invalid");
        expect(R"({"vehicles":[]})", "assets_manifest_loaded");
        expect(manifest_of(first), "assets_manifest_loaded", 1);
        fs::remove(manifest);
        require(std::string_view(registry.load(game)) == "assets_manifest_missing" && registry.size() == 0, "missing reload");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

