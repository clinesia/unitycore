#pragma once
#include "asset_security.h"
#include "native_assignment_plan.h"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Development server integration only (harness; never linked into the production
// UnityCore.asi). Versioned, signed asset catalog covering vehicles and weapons.
//
// Schema 1 is the existing production manifest and is parsed by the unchanged
// production parser (uc::security::ParseManifest): every schema-1 document that
// production accepts is accepted here with the same result, and every document
// it rejects is rejected. Schema 2 adds a typed "kind" per asset:
//
//   {"schema_version":2,"manifest_version":N,"assets":[{"asset_id","kind","base_model",
//    "dff","dff_size","dff_sha256","txd","txd_size","txd_sha256"}]}
//
// kind "vehicle": base_model 400..611 (production range); kind "weapon": 321..372.
// The ECDSA P-256 signature is verified over the exact bytes before any parsing,
// for both schemas. Per-file size and SHA-256 are enforced later, on the exact
// in-memory bytes, by uc::security::LoadVerifiedFile (unchanged).
namespace unity::integration {

inline constexpr std::uint32_t catalogSchemaV1 = 1;
inline constexpr std::uint32_t catalogSchemaV2 = 2;
inline constexpr std::uint32_t minVehicleModel = 400, maxVehicleModel = 611;
inline constexpr std::uint32_t minWeaponModel = 321, maxWeaponModel = 372;

// Conservative development limits (owner decision B7). Production limits are
// chosen later from collected workload evidence (see Workload below).
struct CatalogLimits {
    uc::security::Limits file{};       // path, size, depth, rollback floor
    std::uint32_t maxVehicles = 16;
    std::uint32_t maxWeapons = 16;
    static CatalogLimits development() noexcept;
};

struct CatalogEntry {
    std::string asset_id;
    AssetKind kind{AssetKind::Vehicle};
    std::uint32_t base_model{};
    uc::security::FileRef dff;
    uc::security::FileRef txd;
};

struct DevCatalog {
    std::uint32_t schema_version{};
    std::uint64_t manifest_version{};
    std::vector<CatalogEntry> entries;
    std::size_t count(AssetKind kind) const noexcept;
};

// Strict parse without signature (tests and inspection only).
uc::security::Status parseCatalog(std::span<const std::uint8_t> bytes, const CatalogLimits& limits,
    DevCatalog& out, std::string* detail = nullptr) noexcept;

// Signature over the exact bytes first, then parseCatalog, then the rollback floor.
// out is written only on success.
uc::security::Status verifyCatalog(std::span<const std::uint8_t> bytes, std::span<const std::uint8_t> signature,
    std::span<const std::uint8_t> publicKey, const CatalogLimits& limits, DevCatalog& out,
    std::string* detail = nullptr) noexcept;

// Bridge view of a verified catalog. The returned ids view into catalog; keep it
// alive until NativeAssignmentBridge::setCatalog has copied them.
std::vector<CatalogAsset> catalogAssets(const DevCatalog& catalog, std::uint32_t revision);

// Development trust separation (owner decision B5): the catalog signing key and the
// session-proof key must be distinct, well-formed P-256 public blobs, and neither
// may equal a key the caller declares as production trust material.
struct DevTrust {
    std::span<const std::uint8_t> catalogKey;
    std::span<const std::uint8_t> sessionKey;
};
const char* checkDevTrust(const DevTrust& trust, std::span<const std::span<const std::uint8_t>> productionKeys) noexcept;

// Workload evidence (owner decision B7): bounded counters over computed plans.
struct Workload {
    std::uint64_t plans{};
    std::size_t peakAssignments{};
    std::array<std::size_t, kindCount> peakCustom{};
    std::array<std::uint64_t, 9> outcomes{}; // indexed by Outcome
    void record(const NativePlan& plan) noexcept;
    std::string report() const;
};
}
