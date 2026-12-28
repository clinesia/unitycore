#pragma once
#include "assets.h"
#include <windows.h>
#include <cstdint>
#include <span>
#include <vector>
#include <string_view>
#include <utility>

namespace unity {
using AssetBytes = std::vector<std::uint8_t>;
struct NativeAssetData {
    NativeAssetData() = default;
    NativeAssetData(AssetBytes model, AssetBytes textures) : dff_(std::move(model)), txd_(std::move(textures)) {}
    size_t dff_size() const noexcept { return dff_.size(); }
private:
    AssetBytes dff_;
    AssetBytes txd_;
    bool validated_{};
    bool car_shine_{}; // car runtime: keep the validated reflection data and the damaged parts
    friend const char* validate_native_asset(NativeAssetData&) noexcept;
    friend const char* prepare_asset(const std::filesystem::path&, const VehicleAsset&, NativeAssetData&, bool) noexcept;
    friend const char* prepare_vehicle_visual(NativeAssetData&, float) noexcept;
    friend const char* merge_generic_textures(NativeAssetData&, std::span<const std::uint8_t>, std::uint32_t*) noexcept;
    friend class NativeAssetProbe;
};

// Development vehicle visual subset for a private, independently rendered clone.
// Input must be an already validated clump. Removes damaged (_dam), very-low LOD
// (_vlo) and optional extra* atomics, then attaches the single "wheel" geometry to
// every wheel_{l,r}{f,m,b}_dummy frame through a new child frame carrying the
// IDE wheel scale (left side additionally rotated 180 degrees about Z, matching
// the stock at-rest wheel orientation). Clumps without these conventions are
// re-emitted unchanged in content. Translucent atomics (glass) move behind the opaque
// ones, so that the far side of the car stays visible through the near windows. keep_damaged: the _dam atomics stay, for a caller
// that hides them, unless the clump would then exceed the clone atomic limit (64). The result is revalidated. Pure byte
// transform: no file I/O and no engine calls.
const char* vehicle_visual_subset(std::span<const std::uint8_t> clump, float wheel_scale,
    AssetBytes& out, bool keep_damaged = false) noexcept;
// Applies vehicle_visual_subset to prepared data; data stays validated on success
// and is cleared on failure.
const char* prepare_vehicle_visual(NativeAssetData& data, float wheel_scale) noexcept;

// Preparing an asset performs only file I/O and validation, never engine calls.
// A null reason indicates success. The buffers contain the supported visual data.
const char* prepare_native_asset(const std::filesystem::path& root,
    const VehicleAsset& asset, NativeAssetData& data) noexcept;
// Also keeps the reflection plugins of the materials (environment map and specular).
// A plugin that is not exactly in the supported form is dropped, as all other plugins
// are, and never reaches the engine.
const char* prepare_car_asset(const std::filesystem::path& root,
    const VehicleAsset& asset, NativeAssetData& data) noexcept;
const char* validate_native_asset(NativeAssetData& data) noexcept;

struct RenderWareApi {
    void* (__cdecl* open)(int, int, const void*);
    int (__cdecl* close)(void*, void*);
    int (__cdecl* find)(void*, std::uint32_t, std::uint32_t*, std::uint32_t*);
    void* (__cdecl* read_dictionary)(void*);
    void* (__cdecl* current_dictionary)();
    void* (__cdecl* set_dictionary)(void*);
    int (__cdecl* destroy_dictionary)(void*);
    void* (__cdecl* read_clump)(void*);
    int (__cdecl* destroy_clump)(void*);
};

// One request owns its native resources on the game thread and releases them
// before returning. A second execution is refused even after failure.
struct ResidentNativeAsset {
    void* clump{};
    void* dictionary{};
};

// The caller owns both returned resources and must release clump before dictionary.
class NativeAssetProbe {
public:
    explicit NativeAssetProbe(NativeAssetData data) : data_(std::move(data)) {}
    const char* execute(const RenderWareApi& api, DWORD game_thread) noexcept;
    const char* make_resident(const RenderWareApi& api, DWORD game_thread, ResidentNativeAsset& out) noexcept;
private:
    const char* execute_impl(const RenderWareApi&, DWORD, ResidentNativeAsset*) noexcept;
    NativeAssetData data_;
    bool attempted_{};
};

using NativeDiagnostic = void (*)(std::string_view event, std::string_view asset_id,
    std::string_view reason) noexcept;
void run_native_smoke_test(const AssetRegistry& assets, const std::filesystem::path& root,
    HANDLE stop, NativeDiagnostic diagnostic) noexcept;
}
