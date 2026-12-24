// UnityCoreDevTrust - development-only trust material for server integration testing.
// NOT part of the ASI and never shipped. Owner decision B5: isolated development
// signing and authentication keys, kept separate from production trust material.
//
//   UnityCoreDevTrust keygen OUT_DIR
//       Creates a new, empty OUT_DIR with two independent P-256 key pairs:
//       catalog.key/.public (catalog signing) and session.key/.public (server
//       session proof), plus DEVELOPMENT_ONLY.txt. Refuses an existing non-empty
//       directory, any path inside the UnityCore source tree, and any directory
//       that is (or is inside) a GTA installation (contains gta_sa.exe).
//   UnityCoreDevTrust sign CATALOG_KEY CATALOG_JSON SIG_OUT
//       Verifies CATALOG_JSON against the development catalog schema first, signs
//       its exact bytes, verifies the signature again, writes SIG_OUT (no overwrite).
//   UnityCoreDevTrust verify CATALOG_PUBLIC CATALOG_JSON SIG
//       Signature first, then the versioned schema; prints a summary.
#include "../tests/uc_signing.h"
#include "dev_catalog.h"
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using uc::security::Status;
using namespace unity::integration;

namespace {
int usage() {
    std::cerr << "Usage: UnityCoreDevTrust keygen OUT_DIR | sign CATALOG_KEY CATALOG_JSON SIG_OUT | "
                 "verify CATALOG_PUBLIC CATALOG_JSON SIG\n";
    return 2;
}
int error(const std::string& why) { std::cerr << "error: " << why << '\n'; return 1; }

bool inside(const fs::path& child, const fs::path& parent) {
    auto c = child.lexically_normal().wstring(), p = parent.lexically_normal().wstring();
    for (auto* s : {&c, &p}) for (auto& ch : *s) ch = static_cast<wchar_t>(towlower(ch));
    if (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return c == p || (c.size() > p.size() && c.compare(0, p.size(), p) == 0 && (c[p.size()] == L'\\' || c[p.size()] == L'/'));
}
bool insideGtaInstall(const fs::path& dir) {
    std::error_code ec;
    for (fs::path p = dir; !p.empty(); p = p.parent_path()) {
        if (fs::exists(p / L"gta_sa.exe", ec)) return true;
        if (p == p.parent_path()) break;
    }
    return false;
}
bool writeNew(const fs::path& p, const void* data, std::size_t n) {
    std::error_code ec;
    if (fs::exists(p, ec)) return false;
    return uc::signing::WriteAll(p, data, n);
}

int keygen(const fs::path& requested) {
    std::error_code ec;
    const fs::path out = fs::weakly_canonical(fs::absolute(requested, ec), ec);
    if (ec || out.empty()) return error("cannot resolve output directory");
#ifdef UNITYCORE_SOURCE_DIR
    if (inside(out, fs::weakly_canonical(fs::path(UNITYCORE_SOURCE_DIR), ec))) return error("refusing a path inside the source tree");
#endif
    if (insideGtaInstall(out)) return error("refusing a path inside a GTA installation");
    if (fs::exists(out, ec) && !fs::is_empty(out, ec)) return error("output directory exists and is not empty");
    fs::create_directories(out, ec);
    if (ec) return error("cannot create output directory");
    std::vector<std::uint8_t> cPriv, cPub, sPriv, sPub;
    if (uc::signing::GenerateKeyPair(cPriv, cPub) != Status::Ok || uc::signing::GenerateKeyPair(sPriv, sPub) != Status::Ok)
        return error("key generation failed");
    if (checkDevTrust({cPub, sPub}, {})) return error("generated keys are not separated");
    const std::string marker =
        "UnityCore DEVELOPMENT trust material. Not for production.\r\n"
        "Private keys are plain, unprotected CNG blobs. Do not copy them into the\r\n"
        "repository, a GTA installation or any production system.\r\n";
    if (!writeNew(out / L"catalog.key", cPriv.data(), cPriv.size()) || !writeNew(out / L"catalog.public", cPub.data(), cPub.size()) ||
        !writeNew(out / L"session.key", sPriv.data(), sPriv.size()) || !writeNew(out / L"session.public", sPub.data(), sPub.size()) ||
        !writeNew(out / L"DEVELOPMENT_ONLY.txt", marker.data(), marker.size()))
        return error("cannot write key files");
    std::array<std::uint8_t, uc::security::kSha256Size> c{}, s{};
    uc::security::Sha256(cPub, c);
    uc::security::Sha256(sPub, s);
    std::cout << "dev_trust_created catalog_public_sha256=" << uc::security::ToHex(c)
              << " session_public_sha256=" << uc::security::ToHex(s) << '\n';
    return 0;
}

int sign(const fs::path& keyFile, const fs::path& catalogFile, const fs::path& sigFile) {
    std::vector<std::uint8_t> priv, bytes, pub;
    if (!uc::signing::ReadAll(keyFile, priv) || priv.size() != uc::signing::kPrivateKeyBlobSize) return error("cannot read private key");
    if (uc::signing::PublicFromPrivate(priv, pub) != Status::Ok) return error("invalid private key");
    if (!uc::signing::ReadAll(catalogFile, bytes)) return error("cannot read catalog");
    const auto limits = CatalogLimits::development();
    DevCatalog parsed;
    std::string detail;
    if (const auto st = parseCatalog(bytes, limits, parsed, &detail); st != Status::Ok)
        return error(std::string("catalog rejected: ") + uc::security::StatusName(st) + " " + detail);
    std::array<std::uint8_t, uc::security::kSignatureSize> sig{};
    if (uc::signing::Sign(priv, bytes, sig) != Status::Ok) return error("signing failed");
    DevCatalog verified;
    if (verifyCatalog(bytes, sig, pub, limits, verified, &detail) != Status::Ok) return error("signature self-check failed");
    if (!writeNew(sigFile, sig.data(), sig.size())) return error("signature output exists or cannot be written");
    std::cout << "catalog_signed schema=" << verified.schema_version << " manifest_version=" << verified.manifest_version
              << " vehicles=" << verified.count(AssetKind::Vehicle) << " weapons=" << verified.count(AssetKind::Weapon) << '\n';
    return 0;
}

int verify(const fs::path& keyFile, const fs::path& catalogFile, const fs::path& sigFile) {
    std::vector<std::uint8_t> pub, bytes, sig;
    if (!uc::signing::ReadAll(keyFile, pub) || !uc::signing::ReadAll(catalogFile, bytes) || !uc::signing::ReadAll(sigFile, sig))
        return error("cannot read inputs");
    DevCatalog c;
    std::string detail;
    if (const auto st = verifyCatalog(bytes, sig, pub, CatalogLimits::development(), c, &detail); st != Status::Ok)
        return error(std::string("catalog_rejected ") + uc::security::StatusName(st) + " " + detail);
    std::cout << "catalog_verified schema=" << c.schema_version << " manifest_version=" << c.manifest_version
              << " vehicles=" << c.count(AssetKind::Vehicle) << " weapons=" << c.count(AssetKind::Weapon) << '\n';
    return 0;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc < 2) return usage();
        const std::wstring cmd = argv[1];
        if (cmd == L"keygen" && argc == 3) return keygen(argv[2]);
        if (cmd == L"sign" && argc == 5) return sign(argv[2], argv[3], argv[4]);
        if (cmd == L"verify" && argc == 5) return verify(argv[2], argv[3], argv[4]);
        return usage();
    } catch (...) {
        return error("unexpected exception");
    }
}
