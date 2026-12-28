#include "model_consumer.h"
#include "native_weapon_assets.h"
#include <sstream>

namespace unity::devlink {
using integration::AssetKind;

namespace {
std::optional<NativeAssetData> prepare(const fs::path& root, const integration::DevCatalog& catalog,
    const std::string& id, AssetKind kind, std::uint32_t model, const ModelConsumer::CacheFile& cache) {
    const auto* entry = selectedAsset(catalog, id, kind, model);
    if (!entry) return {};
    VehicleAsset asset{entry->asset_id, static_cast<int>(model), {}, {},
        static_cast<std::uint32_t>(catalog.manifest_version),
        VerifiedAssetFiles{entry->dff, entry->txd, integration::CatalogLimits::development().file}};
    if (cache) {
        const std::uint8_t slot = kind == AssetKind::Vehicle ? 1 : 3;
        cache(slot, asset.verified_files->dff);
        cache(slot + 1, asset.verified_files->txd);
    }
    NativeAssetData data;
    const auto* error = kind == AssetKind::Weapon ? prepare_weapon_asset(root, asset, data)
                                                 : prepare_native_asset(root, asset, data);
    require(!error, "selected model failed verified DFF/TXD preparation");
    return data;
}
}

bool ModelConsumer::accept(std::string_view message, const CacheFile& cache) noexcept {
    if (closed_) return false;
    if (!session_ && message == "pending\n") return true;
    try {
        require(message.size() <= pipeBuffer, "oversized model response");
        std::istringstream input{std::string(message)};
        std::string type;
        offline::SessionId session{};
        std::uint64_t version{};
        ModelSelection selection;
        require(static_cast<bool>(input >> type >> session >> version >> selection.sultan >> selection.ak47) &&
            type == "models" && session && (!session_ || session_ == session) &&
            version == catalog_.manifest_version && message == modelSnapshot(catalog_, session, selection),
            "invalid model response");
        auto sultan = prepare(root_, catalog_, selection.sultan, AssetKind::Vehicle, sultanModel, cache);
        auto ak47 = prepare(root_, catalog_, selection.ak47, AssetKind::Weapon, ak47Model, cache);
        sultan_ = std::move(sultan);
        ak47_ = std::move(ak47);
        session_ = session;
        return true;
    } catch (...) {
        closed_ = true;
        sultan_.reset();
        ak47_.reset();
        return false;
    }
}

const NativeAssetData* ModelConsumer::forModel(AssetKind kind, std::uint32_t model) const noexcept {
    if (kind == AssetKind::Vehicle && model == sultanModel && sultan_) return &*sultan_;
    if (kind == AssetKind::Weapon && model == ak47Model && ak47_) return &*ak47_;
    return nullptr;
}
}
