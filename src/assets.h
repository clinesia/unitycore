#pragma once
#include "asset_security.h"
#include <optional>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace unity {
struct VerifiedAssetFiles {
    uc::security::FileRef dff;
    uc::security::FileRef txd;
    uc::security::Limits limits;
};
struct VehicleAsset {
    std::string asset_id;
    int base_model;
    std::filesystem::path dff;
    std::filesystem::path txd;
    std::uint32_t asset_version{1};
    std::optional<VerifiedAssetFiles> verified_files{};
};

class AssetRegistry {
public:
    // Loads a complete manifest or leaves an empty registry. Returns a diagnostic event.
    const char* load(const std::filesystem::path& game_directory) noexcept;
    // Signed manifest revision is the asset version for every entry in that manifest.
    const char* load_verified(const std::filesystem::path& game_directory,
        std::span<const std::uint8_t> public_key, const uc::security::Limits& limits) noexcept;
    const VehicleAsset* find(const std::string& asset_id) const;
    size_t size() const noexcept { return vehicles_.size(); }

private:
    std::unordered_map<std::string, VehicleAsset> vehicles_;
};
}
