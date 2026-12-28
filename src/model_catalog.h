#pragma once
#include "assets.h"
#include "dev_catalog.h"
#include <filesystem>
#include <span>
#include <vector>

// Phase 5 model-wide catalog: catalog.json (signed asset catalog, schema 2) and
// catalog.sig in the catalog directory. Assets may use a separate root. At most one entry per kind and base model.
namespace unity::models {
struct CatalogModel {
    integration::AssetKind kind{};
    VehicleAsset asset; // bound to its verified file references
};
// Null on success, otherwise a stable reason. Verifies the signature, the schema and
// the size and SHA-256 of every listed file. Outputs are written only on success.
const char* load_catalog(const std::filesystem::path& root, std::span<const std::uint8_t> public_key,
    std::uint32_t& revision, std::vector<CatalogModel>& out,
    const std::filesystem::path& metadata = {}) noexcept;
}
