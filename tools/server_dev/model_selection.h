#pragma once
#include "pairing_protocol.h"
#include <algorithm>

namespace unity::devlink {
// V1 has one global selection per stock model. The AK-47 gameplay ID is 30.
inline constexpr std::uint32_t sultanModel = 560, ak47Model = 355;
inline constexpr std::string_view modelRequest = "M";
// File 0 is the signed catalog. The next four slots are the selected DFF/TXD pairs.
inline constexpr std::size_t chunkSize = pipeBuffer - 3;
inline std::array<std::uint8_t, 6> fileRequest(std::uint8_t slot, std::uint32_t offset) {
    return {'F', slot, static_cast<std::uint8_t>(offset), static_cast<std::uint8_t>(offset >> 8),
        static_cast<std::uint8_t>(offset >> 16), static_cast<std::uint8_t>(offset >> 24)};
}

struct ModelSelection {
    std::string sultan;
    std::string ak47;
};

// Both endpoints check the same signed catalog. A dash explicitly selects stock.
inline const integration::CatalogEntry* selectedAsset(const integration::DevCatalog& catalog,
    std::string_view id, integration::AssetKind kind, std::uint32_t model) {
    if (id == "-") return nullptr;
    require(valid_asset_id(id), "invalid model asset ID");
    const auto it = std::find_if(catalog.entries.begin(), catalog.entries.end(), [&](const auto& entry) {
        return entry.asset_id == id && entry.kind == kind && entry.base_model == model;
    });
    require(it != catalog.entries.end(), "model selection outside signed catalog");
    return &*it;
}

inline std::string modelSnapshot(const integration::DevCatalog& catalog, offline::SessionId session,
    const ModelSelection& selection) {
    require(session && catalog.schema_version == integration::catalogSchemaV2 &&
        catalog.manifest_version && catalog.manifest_version <= UINT32_MAX, "invalid model session or catalog");
    selectedAsset(catalog, selection.sultan, integration::AssetKind::Vehicle, sultanModel);
    selectedAsset(catalog, selection.ak47, integration::AssetKind::Weapon, ak47Model);
    return "models " + std::to_string(session) + " " + std::to_string(catalog.manifest_version) +
        " " + selection.sultan + " " + selection.ak47 + "\n";
}
}
