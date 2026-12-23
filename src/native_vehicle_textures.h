#pragma once
#include "native_assets.h"
#include <cstdint>
#include <span>

namespace unity {
// Development vehicle prototype only (not part of the production UnityCore.asi).
//
// Stock vehicle TXDs take shared textures (tyres, lights, dash, plates, generic
// detail) from their parent dictionary models\generic\vehicle.txd. A private
// dictionary has no parent, so copy each texture the prepared clump references
// but the private dictionary lacks from the given generic dictionary bytes. The
// merged dictionary is then revalidated in full by validate_native_asset (every
// native texture, every chunk). Unmatched names stay untextured. On any failure
// the prepared data is left unchanged. Pure byte transform: no file I/O and no
// engine calls.
const char* merge_generic_textures(NativeAssetData& data, std::span<const std::uint8_t> generic,
    std::uint32_t* added = nullptr) noexcept;
}

namespace unity::detail {
// True when a RenderWare chunk with a declared payload size fits the available
// bytes: the full 12-byte header (type, size, version) must be present before the
// size is compared, so 8-11 byte truncated headers cannot underflow.
constexpr bool chunk_fits(std::size_t available, std::uint32_t declared) noexcept {
    return available >= 12 && declared <= available - 12;
}
}
