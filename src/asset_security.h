// asset_security.h - UnityCore asset manifest security (Security Phase A).
// Windows-only (CNG). Isolated: depends only on the C++20 stdlib, Win32/CNG
// and nlohmann/json (in the .cpp only).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uc::security {

inline constexpr std::size_t kPublicKeyBlobSize = 72;  // BCRYPT_ECCPUBLIC_BLOB, P-256
inline constexpr std::size_t kSignatureSize     = 64;  // raw r||s, P-256
inline constexpr std::size_t kSha256Size        = 32;
inline constexpr std::uint32_t kSchemaVersion   = 1;
inline constexpr std::uint64_t kHardMaxFileBytes = 64ull << 20;  // absolute cap (32-bit process)

enum class Status {
    Ok = 0,
    IoError,
    NotFound,
    LimitExceeded,
    BadKey,
    BadSignatureFormat,
    BadSignature,
    CryptoError,
    BadJson,
    BadSchema,
    BadPath,
    Rollback,
    SizeMismatch,
    HashMismatch,
};
const char* StatusName(Status s) noexcept;

struct Limits {
    std::uint64_t max_manifest_bytes   = 1ull << 20;
    std::uint32_t max_vehicles         = 256;
    std::uint64_t max_file_bytes       = 8ull << 20;    // per DFF/TXD, clamped to kHardMaxFileBytes
    std::uint64_t max_total_bytes      = 256ull << 20;  // sum of declared sizes
    std::uint32_t max_path_length      = 160;
    std::uint32_t max_path_segments    = 8;
    std::uint32_t max_json_depth       = 8;
    std::uint64_t min_manifest_version = 0;  // caller-supplied rollback floor (persistence is deferred)
};

struct FileRef {
    std::string   path;    // relative to the UnityAssets root, '/' separators
    std::uint64_t size = 0;
    std::string   sha256;  // 64 lowercase hex chars
};

struct VehicleAsset {
    std::string   asset_id;
    std::uint32_t base_model = 0;
    FileRef       dff;
    FileRef       txd;
};

struct Manifest {
    std::uint32_t schema_version   = 0;
    std::uint64_t manifest_version = 0;
    std::vector<VehicleAsset> vehicles;
};

// ---- primitives -----------------------------------------------------------
Status      Sha256(std::span<const std::uint8_t> data, std::array<std::uint8_t, kSha256Size>& out);
std::string ToHex(std::span<const std::uint8_t> bytes);
// pub_key: 72-byte BCRYPT_ECCPUBLIC_BLOB (ECDSA P-256). signature: 64 raw bytes.
Status VerifySignature(std::span<const std::uint8_t> pub_key,
                       std::span<const std::uint8_t> data,
                       std::span<const std::uint8_t> signature);

// ---- validation -----------------------------------------------------------
// Generic safe relative path ('/' separated, ASCII [A-Za-z0-9_.-], no reserved names).
Status ValidateRelativePath(std::string_view path, const Limits& lim, std::string* detail = nullptr);
// Strict parse + schema validation. Does NOT check any signature: use VerifyManifest.
Status ParseManifest(std::span<const std::uint8_t> bytes, const Limits& lim, Manifest& out,
                     std::string* detail = nullptr);

// ---- verification ---------------------------------------------------------
// Signature first (over the exact bytes), then strict parse, then rollback floor.
Status VerifyManifest(std::span<const std::uint8_t> manifest_bytes,
                      std::span<const std::uint8_t> signature,
                      std::span<const std::uint8_t> pub_key,
                      const Limits& lim, Manifest& out, std::string* detail = nullptr);
// Reads <assets_root>\manifest.json and manifest.sig, then VerifyManifest.
Status VerifyManifestFile(const std::wstring& assets_root,
                          std::span<const std::uint8_t> pub_key,
                          const Limits& lim, Manifest& out, std::string* detail = nullptr);
// Returns the digest of the same bounded byte buffer that passed signature and
// manifest verification. Both outputs are published only on success.
Status VerifyManifestFileWithDigest(const std::wstring& assets_root,
                                    std::span<const std::uint8_t> pub_key,
                                    const Limits& lim, Manifest& out,
                                    std::array<std::uint8_t, kSha256Size>& digest,
                                    std::string* detail = nullptr);
// Reads one asset with the root/reparse-point checks, checks size and SHA-256 on the
// in-memory buffer, and returns those exact verified bytes (no second read, no TOCTOU).
Status LoadVerifiedFile(const std::wstring& assets_root, const FileRef& file, const Limits& lim,
                        std::vector<std::uint8_t>& out_bytes, std::string* detail = nullptr);
// Verifies every DFF/TXD in the manifest (bytes are discarded after each file).
Status VerifyAllFiles(const std::wstring& assets_root, const Manifest& m, const Limits& lim,
                      std::string* detail = nullptr);

}  // namespace uc::security
