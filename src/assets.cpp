#include "assets.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace unity {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

bool plain_directory(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool plain_file(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && fs::is_regular_file(path);
}

// Refuse rooted paths, Windows alternate streams, ambiguous names and reparse points.
fs::path resolve_asset(const fs::path& root, const std::string& name) {
    if (name.empty() || name.find(':') != std::string::npos ||
        name.find('\0') != std::string::npos) return {};
    const fs::path relative(std::u8string(name.begin(), name.end()));
    if (relative.has_root_path() || !relative.has_filename()) return {};
    auto current = root;
    for (auto part = relative.begin(); part != relative.end(); ++part) {
        const auto component = part->wstring();
        if (component.empty() || component.back() == L'.' || component.back() == L' ' ||
            component.find_first_of(L"<>\"|?*") != std::wstring::npos) return {};
        current /= *part;
        if (std::next(part) != relative.end() && !plain_directory(current)) return {};
    }
    return plain_file(current) ? current : fs::path{};
}

}

const char* AssetRegistry::load(const fs::path& game_directory) noexcept {
    vehicles_.clear();
    try {
        const auto root = game_directory / L"UnityAssets";
        std::error_code error;
        fs::create_directories(root, error);
        if (error || !plain_directory(root)) return "assets_directory_invalid";
        const auto manifest = root / L"manifest.json";
        if (!fs::exists(manifest)) return "assets_manifest_missing";
        if (!plain_file(manifest)) return "assets_manifest_invalid";

        std::ifstream input(manifest, std::ios::binary);
        if (!input) return "assets_manifest_invalid";
        std::string contents((std::istreambuf_iterator<char>(input)), {});
        if (input.bad() || contents.find('\0') != std::string::npos) return "assets_manifest_invalid";
        if (contents.starts_with("\xEF\xBB\xBF")) contents.erase(0, 3);
        const auto document = json::parse(contents, [](int depth, json::parse_event_t, json&) {
            if (depth > 64) throw std::runtime_error("manifest nesting too deep");
            return true;
        });
        const auto& vehicles = document.at("vehicles");
        if (!vehicles.is_array()) return "assets_manifest_invalid";
        decltype(vehicles_) loaded;
        for (const auto& vehicle : vehicles) {
            const auto id = vehicle.at("asset_id").get<std::string>();
            const auto& base_model = vehicle.at("base_model");
            if (!base_model.is_number()) return "assets_model_invalid";
            const double model = base_model.get<double>();
            if (id.empty() || id.find('\0') != std::string::npos) return "assets_id_invalid";
            if (loaded.contains(id)) return "assets_duplicate_id";
            if (!(model >= 400 && model <= 611) || model != static_cast<int>(model)) return "assets_model_invalid";
            auto dff = resolve_asset(root, vehicle.at("dff").get<std::string>());
            auto txd = resolve_asset(root, vehicle.at("txd").get<std::string>());
            if (dff.empty() || txd.empty()) return "assets_file_invalid";
            loaded.emplace(id, VehicleAsset{id, static_cast<int>(model), std::move(dff), std::move(txd)});
        }
        vehicles_.swap(loaded);
        return "assets_manifest_loaded";
    } catch (...) {
        return "assets_manifest_invalid";
    }
}

const char* AssetRegistry::load_verified(const std::filesystem::path& game_directory,
    std::span<const std::uint8_t> public_key, const uc::security::Limits& limits) noexcept {
    vehicles_.clear();
    try {
        const auto root = game_directory / L"UnityAssets";
        uc::security::Manifest manifest;
        const auto status = uc::security::VerifyManifestFile(root.wstring(), public_key, limits, manifest);
        if (status != uc::security::Status::Ok) return uc::security::StatusName(status);
        if (!manifest.manifest_version || manifest.manifest_version > UINT32_MAX)
            return "assets_version_invalid";
        decltype(vehicles_) loaded;
        for (const auto& asset : manifest.vehicles) {
            auto dff = resolve_asset(root, asset.dff.path);
            auto txd = resolve_asset(root, asset.txd.path);
            if (dff.empty() || txd.empty()) return "assets_file_invalid";
            loaded.emplace(asset.asset_id, VehicleAsset{asset.asset_id, static_cast<int>(asset.base_model),
                std::move(dff), std::move(txd), static_cast<std::uint32_t>(manifest.manifest_version),
                VerifiedAssetFiles{asset.dff, asset.txd, limits}});
        }
        vehicles_.swap(loaded);
        return "assets_manifest_loaded";
    } catch (...) { return "assets_manifest_invalid"; }
}

const VehicleAsset* AssetRegistry::find(const std::string& asset_id) const {
    const auto found = vehicles_.find(asset_id);
    return found == vehicles_.end() ? nullptr : &found->second;
}
}
