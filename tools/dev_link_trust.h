#pragma once
#ifdef _WIN32
#include "../tests/uc_signing.h"
#else
#include "server_dev/openssl_p256.h"
#include <openssl/rand.h>
#include <filesystem>
#include <fstream>
#endif
#include "dev_catalog.h"
#include <array>
#include <stdexcept>

namespace unity::devlink {
namespace fs = std::filesystem;
namespace security = uc::security;
using Bytes = std::span<const std::uint8_t>;
using Digest = std::array<std::uint8_t, security::kSha256Size>;
using Nonce = std::array<std::uint8_t, 32>;
using SessionId = std::array<std::uint8_t, 16>;
using Signature = std::array<std::uint8_t, security::kSignatureSize>;

inline void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

inline std::vector<std::uint8_t> readBounded(const fs::path& path, std::uint64_t maximum) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size <= 0 || static_cast<std::uint64_t>(size) > maximum)
        throw std::runtime_error("missing or oversized development input: " + path.filename().string());
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    require(static_cast<bool>(input.read(reinterpret_cast<char*>(bytes.data()), size)), "cannot read development input");
    return bytes;
}

struct Trust {
    unity::integration::DevCatalog catalog;
    Digest digest{};
    std::vector<std::uint8_t> catalogPublic;
    std::vector<std::uint8_t> sessionPublic;
    std::vector<std::uint8_t> signedCatalog;
};

inline Trust loadPins(const fs::path& root) {
    using namespace unity::integration;
    Trust trust;
    trust.catalogPublic = readBounded(root / L"catalog.public", security::kPublicKeyBlobSize);
    trust.sessionPublic = readBounded(root / L"session.public", security::kPublicKeyBlobSize);
    require(!checkDevTrust({trust.catalogPublic, trust.sessionPublic}, {}), "development trust keys rejected");
    return trust;
}

inline void verifySignedCatalog(Trust& trust) {
    using namespace unity::integration;
    const Bytes bundle(trust.signedCatalog);
    require(bundle.size() > security::kSignatureSize, "truncated signed catalog");
    const auto manifest = bundle.first(bundle.size() - security::kSignatureSize);
    require(verifyCatalog(manifest, bundle.last(security::kSignatureSize), trust.catalogPublic,
        CatalogLimits::development(), trust.catalog) == security::Status::Ok &&
        trust.catalog.schema_version == catalogSchemaV2 && trust.catalog.manifest_version &&
        trust.catalog.manifest_version <= UINT32_MAX, "signed schema-2 catalog rejected");
    require(security::Sha256(manifest, trust.digest) == security::Status::Ok, "cannot hash catalog");
}

inline Trust loadTrust(const fs::path& root) {
    const auto limits = integration::CatalogLimits::development();
    auto trust = loadPins(root);
    trust.signedCatalog = readBounded(root / L"catalog.json", limits.file.max_manifest_bytes);
    const auto signature = readBounded(root / L"catalog.sig", security::kSignatureSize);
    require(signature.size() == security::kSignatureSize, "invalid catalog signature length");
    trust.signedCatalog.insert(trust.signedCatalog.end(), signature.begin(), signature.end());
    verifySignedCatalog(trust);
    for (const auto& entry : trust.catalog.entries) {
        std::vector<std::uint8_t> bytes;
        require(security::LoadVerifiedFile(root.wstring(), entry.dff, limits.file, bytes) == security::Status::Ok &&
            security::LoadVerifiedFile(root.wstring(), entry.txd, limits.file, bytes) == security::Status::Ok,
            "catalog asset failed size, path or hash verification");
    }
    return trust;
}

inline void random(std::span<std::uint8_t> bytes) {
#ifdef _WIN32
    require(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0,
        "cannot generate a fresh challenge or session ID");
#else
    require(RAND_bytes_ex(nullptr, bytes.data(), bytes.size(), 0) == 1,
        "cannot generate a fresh challenge or session ID");
#endif
}

inline std::vector<std::uint8_t> proofInput(const Nonce& challenge, const SessionId& session, const Digest& catalog,
    std::string_view domain, Bytes binding = {}) {
    std::vector<std::uint8_t> bytes(domain.begin(), domain.end());
    for (Bytes field : {Bytes(challenge), Bytes(session), Bytes(catalog), binding}) bytes.insert(bytes.end(), field.begin(), field.end());
    return bytes;
}

}
