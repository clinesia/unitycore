#pragma once
#include "native_assets.h"
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// Development weapon prototype only (not part of the production UnityCore.asi).
//
// The production signed manifest (uc::security::ParseManifest) authorizes vehicle
// models 400..611 only, and the production artifact must stay unchanged. Weapon
// appearances are therefore authorized by a separate development manifest with
// the same security model: an ECDSA P-256 signature over the exact bytes is
// checked first, then a strict schema, then each DFF/TXD is loaded through the
// existing uc::security::LoadVerifiedFile (size and SHA-256 on the in-memory
// buffer) and the existing native preflight. Production integration of weapon
// authorization is a separate, owner-approved schema change.
namespace unity {
// GTA SA weapon model id range 321..372 (plugin-sdk eModelID weapon block,
// e.g. MODEL_DESERT_EAGLE 348, MODEL_AK47 355, MODEL_M4 356).
inline constexpr std::uint32_t min_weapon_model = 321, max_weapon_model = 372;
inline constexpr std::uint32_t weapon_schema_version = 1;
inline constexpr std::uint32_t max_weapon_entries = 16;

struct WeaponManifest {
    std::uint64_t manifest_version{};
    std::vector<uc::security::VehicleAsset> weapons; // same file reference record as vehicles
};

// Signature over the exact bytes first, then a strict parse:
// {"schema_version":1,"manifest_version":N,"weapons":[{"asset_id","base_model",
//  "dff","dff_size","dff_sha256","txd","txd_size","txd_sha256"}]}
// Exact keys, no duplicate keys, bounded depth, valid asset ids, base_model in the
// weapon model range, safe relative paths with .dff/.txd extensions, sizes within
// the limits, lowercase SHA-256, unique ids and paths, rollback floor.
uc::security::Status verify_weapon_manifest(std::span<const std::uint8_t> manifest,
    std::span<const std::uint8_t> signature, std::span<const std::uint8_t> public_key,
    const uc::security::Limits& limits, WeaponManifest& out, std::string* detail = nullptr) noexcept;

// Reads <assets_root>\weapons.json and weapons.sig (bounded, no reparse points,
// resolved inside the root), verifies them, and returns asset records bound to
// their verified file references for the existing native preparation path
// (prepare_weapon_asset loads them through LoadVerifiedFile). Null on success.
const char* load_weapon_assets(const std::filesystem::path& assets_root, std::span<const std::uint8_t> public_key,
    const uc::security::Limits& limits, std::vector<VehicleAsset>& out) noexcept;

// Weapon visual subset for a private, independently rendered clone. Removes the
// atomics of the "gunflash" frame: the game drives muzzle-flash alpha only on the
// stock weapon clump (CPed::SetGunFlashAlpha / ResetGunFlashAlpha), so on the
// clone it would show permanently. Everything else is re-emitted unchanged; bytes
// after the root clump chunk are not part of the streamed clump and are dropped.
// Bounded, defensive parse of untrusted input; the result is NOT validated here
// (prepare_weapon_bytes validates it). Pure byte transform.
const char* weapon_visual_subset(std::span<const std::uint8_t> clump, AssetBytes& out,
    std::uint32_t* removed = nullptr) noexcept;
// The original DFF/TXD must pass the existing native preflight unchanged; the
// gunflash subset of that DFF is then validated again, in full, together with the
// TXD (validate_native_asset). data receives only the validated result.
const char* prepare_weapon_bytes(std::span<const std::uint8_t> dff, std::span<const std::uint8_t> txd,
    NativeAssetData& data, std::uint32_t* removed = nullptr) noexcept;
// ResidentBackend preparation for a weapon record: same root-directory rule as
// prepare_native_asset, files only through uc::security::LoadVerifiedFile (size
// and SHA-256 of the exact in-memory bytes), then prepare_weapon_bytes. Uses only
// the public native asset interface, so the production sources stay unchanged.
const char* prepare_weapon_asset(const std::filesystem::path& root, const VehicleAsset& asset,
    NativeAssetData& data, std::uint32_t* removed = nullptr) noexcept;
}
