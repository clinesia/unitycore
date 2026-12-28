#pragma once
#include "model_selection.h"
#include "native_assets.h"
#include <functional>

namespace unity::devlink {
// One per verified connection. Prepared bytes belong to the session and never touch GTA.
class ModelConsumer final {
public:
    ModelConsumer(const integration::DevCatalog& verifiedCatalog, const fs::path& root)
        : catalog_(verifiedCatalog), root_(root) {}
    ModelConsumer(const ModelConsumer&) = delete;
    ModelConsumer& operator=(const ModelConsumer&) = delete;

    using CacheFile = std::function<void(std::uint8_t, security::FileRef&)>;
    bool accept(std::string_view message, const CacheFile& cache = {}) noexcept;
    const NativeAssetData* forModel(integration::AssetKind kind, std::uint32_t model) const noexcept;

private:
    const integration::DevCatalog& catalog_;
    fs::path root_;
    offline::SessionId session_{};
    bool closed_{};
    std::optional<NativeAssetData> sultan_, ak47_;
};
}
