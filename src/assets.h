#pragma once
#include <filesystem>
#include <string>
#include <unordered_map>

namespace unity {
struct VehicleAsset {
    std::string asset_id;
    int base_model;
    std::filesystem::path dff;
    std::filesystem::path txd;
};

class AssetRegistry {
public:
    // Loads a complete manifest or leaves an empty registry. Returns a diagnostic event.
    const char* load(const std::filesystem::path& game_directory) noexcept;
    const VehicleAsset* find(const std::string& asset_id) const;
    size_t size() const noexcept { return vehicles_.size(); }

private:
    std::unordered_map<std::string, VehicleAsset> vehicles_;
};
}
