// uc_signing.h - header-only signing helpers for the CLI and tests.
// NOT part of the ASI: never link or ship this into UnityCore.asi.
// Development keys only: private keys here are plain, unprotected CNG blobs.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "asset_security.h"

namespace uc::signing {
using uc::security::Status;
inline constexpr std::size_t kPrivateKeyBlobSize = 104;  // BCRYPT_ECCPRIVATE_BLOB, P-256

inline Status GenerateKeyPair(std::vector<std::uint8_t>& priv, std::vector<std::uint8_t>& pub);

inline Status PublicFromPrivate(std::span<const std::uint8_t> priv, std::vector<std::uint8_t>& pub) {
    BCRYPT_ECCKEY_BLOB h{};
    if (priv.size() != kPrivateKeyBlobSize) return Status::BadKey;
    std::memcpy(&h, priv.data(), sizeof(h));
    if (h.dwMagic != BCRYPT_ECDSA_PRIVATE_P256_MAGIC || h.cbKey != 32) return Status::BadKey;
    pub.assign(priv.begin(), priv.begin() + uc::security::kPublicKeyBlobSize);  // header + X + Y
    h.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    std::memcpy(pub.data(), &h, sizeof(h));
    return Status::Ok;
}

inline Status GenerateKeyPair(std::vector<std::uint8_t>& priv, std::vector<std::uint8_t>& pub) {
    BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) return Status::CryptoError;
    Status st = Status::CryptoError;
    ULONG cb = 0;
    if (BCryptGenerateKeyPair(alg, &key, 256, 0) >= 0 && BCryptFinalizeKeyPair(key, 0) >= 0 &&
        BCryptExportKey(key, nullptr, BCRYPT_ECCPRIVATE_BLOB, nullptr, 0, &cb, 0) >= 0 && cb == kPrivateKeyBlobSize) {
        priv.assign(cb, 0);
        if (BCryptExportKey(key, nullptr, BCRYPT_ECCPRIVATE_BLOB, priv.data(), cb, &cb, 0) >= 0)
            st = PublicFromPrivate(priv, pub);
    }
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return st;
}

inline Status Sign(std::span<const std::uint8_t> priv, std::span<const std::uint8_t> data,
                   std::array<std::uint8_t, uc::security::kSignatureSize>& sig) {
    std::vector<std::uint8_t> pub;
    if (Status s = PublicFromPrivate(priv, pub); s != Status::Ok) return s;
    std::array<std::uint8_t, uc::security::kSha256Size> digest{};
    if (Status s = uc::security::Sha256(data, digest); s != Status::Ok) return s;
    BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) return Status::CryptoError;
    Status st = Status::CryptoError;
    ULONG cb = 0;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key, const_cast<PUCHAR>(priv.data()),
                            static_cast<ULONG>(priv.size()), 0) >= 0 &&
        BCryptSignHash(key, nullptr, digest.data(), static_cast<ULONG>(digest.size()), sig.data(),
                       static_cast<ULONG>(sig.size()), &cb, 0) >= 0 && cb == sig.size())
        st = Status::Ok;
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return st;
}

inline bool ReadAll(const std::filesystem::path& p, std::vector<std::uint8_t>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
inline bool WriteAll(const std::filesystem::path& p, const void* data, std::size_t n) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(n));
    return static_cast<bool>(f);
}

// Reads <root>/manifest.json (needs vehicles[].asset_id/base_model/dff/txd; any size/sha256
// fields present are ignored and recomputed), fills size+sha256, writes the final
// manifest.json, signs its exact bytes and writes manifest.sig (64 raw bytes).
inline Status SignAssetRoot(const std::filesystem::path& root, std::span<const std::uint8_t> priv,
                            std::uint64_t manifest_version, std::string* detail = nullptr) {
    using nlohmann::json;
    auto fail = [&](Status s, std::string why) { if (detail) *detail = std::move(why); return s; };
    std::vector<std::uint8_t> src;
    if (!ReadAll(root / "manifest.json", src)) return fail(Status::IoError, "cannot read manifest.json");
    uc::security::Limits lim;
    json in = json::parse(src.begin(), src.end(), nullptr, false);
    if (in.is_discarded() || !in.is_object() || !in.contains("vehicles") || !in["vehicles"].is_array())
        return fail(Status::BadJson, "manifest.json must be an object with a vehicles array");
    json out = {{"schema_version", uc::security::kSchemaVersion}, {"manifest_version", manifest_version},
                {"vehicles", json::array()}};
    for (const json& v : in["vehicles"]) {
        if (!v.is_object() || !v.contains("asset_id") || !v.contains("base_model") || !v.contains("dff") || !v.contains("txd") ||
            !v["asset_id"].is_string() || !v["dff"].is_string() || !v["txd"].is_string())
            return fail(Status::BadSchema, "vehicle needs asset_id, base_model, dff, txd");
        json o = {{"asset_id", v["asset_id"]}, {"base_model", v["base_model"]}};
        for (const char* role : {"dff", "txd"}) {
            std::string rel = v[role].get<std::string>();
            if (Status s = uc::security::ValidateRelativePath(rel, lim, detail); s != Status::Ok) return s;
            std::vector<std::uint8_t> bytes;
            if (!ReadAll(root / std::filesystem::path(rel), bytes)) return fail(Status::IoError, "cannot read " + rel);
            std::array<std::uint8_t, uc::security::kSha256Size> h{};
            if (Status s = uc::security::Sha256(bytes, h); s != Status::Ok) return s;
            o[role] = rel;
            o[std::string(role) + "_size"] = static_cast<std::uint64_t>(bytes.size());
            o[std::string(role) + "_sha256"] = uc::security::ToHex(h);
        }
        out["vehicles"].push_back(std::move(o));
    }
    std::string text = out.dump(2) + "\n";  // keys sorted by nlohmann; these exact bytes are signed
    std::array<std::uint8_t, uc::security::kSignatureSize> sig{};
    if (Status s = Sign(priv, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, sig); s != Status::Ok)
        return fail(s, "signing failed");
    if (!WriteAll(root / "manifest.json", text.data(), text.size()) || !WriteAll(root / "manifest.sig", sig.data(), sig.size()))
        return fail(Status::IoError, "cannot write output");
    return Status::Ok;
}

}  // namespace uc::signing
