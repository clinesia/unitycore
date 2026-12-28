#include "model_catalog.h"
#include <fstream>
#include <iterator>
#include <set>
#include <utility>

namespace unity::models {
namespace {
bool read_file(const std::filesystem::path& path, std::uint64_t limit, std::vector<std::uint8_t>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file ? static_cast<std::streamoff>(file.tellg()) : std::streamoff{-1};
    if (size < 0 || static_cast<std::uint64_t>(size) > limit) return false;
    out.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}
}
const char* load_catalog(const std::filesystem::path& root, std::span<const std::uint8_t> public_key,
    std::uint32_t& revision, std::vector<CatalogModel>& out,
    const std::filesystem::path& metadata) noexcept {
    const auto& folder = metadata.empty() ? root : metadata;
    using uc::security::Status;
    revision = 0;
    out.clear();
    try {
        const auto limits = integration::CatalogLimits::development();
        std::vector<std::uint8_t> document, signature;
        if (!read_file(folder / L"catalog.json", limits.file.max_manifest_bytes, document) ||
            !read_file(folder / L"catalog.sig", uc::security::kSignatureSize, signature)) return "catalog_missing";
        integration::DevCatalog catalog;
        if (const auto s = integration::verifyCatalog(document, signature, public_key, limits, catalog); s != Status::Ok)
            return uc::security::StatusName(s);
        if (catalog.schema_version != integration::catalogSchemaV2 || !catalog.manifest_version ||
            catalog.manifest_version > UINT32_MAX) return "catalog_version_invalid";
        const auto version = static_cast<std::uint32_t>(catalog.manifest_version);
        std::set<std::pair<int, std::uint32_t>> bases;
        std::vector<CatalogModel> loaded;
        for (const auto& e : catalog.entries) {
            if (!bases.emplace(static_cast<int>(e.kind), e.base_model).second) return "catalog_duplicate_base_model";
            for (const auto* file : {&e.dff, &e.txd}) {
                std::vector<std::uint8_t> bytes;
                if (const auto s = uc::security::LoadVerifiedFile(root.wstring(), *file, limits.file, bytes); s != Status::Ok)
                    return uc::security::StatusName(s);
            }
            loaded.push_back({e.kind, VehicleAsset{e.asset_id, static_cast<int>(e.base_model), root / e.dff.path, root / e.txd.path,
                version, VerifiedAssetFiles{e.dff, e.txd, limits.file}}});
        }
        out = std::move(loaded);
        revision = version;
        return nullptr;
    } catch (...) { out.clear(); return "catalog_invalid"; }
}
}
