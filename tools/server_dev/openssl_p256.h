#pragma once

#include "asset_security.h"
#include <openssl/core_names.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <algorithm>
#include <memory>

namespace unity::devlink {
template<class T, auto Free>
using Owned = std::unique_ptr<T, decltype(Free)>;

// The existing development catalog format uses CNG's P-256 blob layout.
inline Owned<EVP_PKEY, EVP_PKEY_free> importP256(std::span<const std::uint8_t> blob, bool privateKey) {
    const auto magic = privateKey ? '2' : '1';
    Owned<EVP_PKEY, EVP_PKEY_free> key(nullptr, EVP_PKEY_free);
    if (blob.size() != (privateKey ? 104u : 72u) || blob[0] != 'E' || blob[1] != 'C' ||
        blob[2] != 'S' || blob[3] != magic || blob[4] != 32 || blob[5] || blob[6] || blob[7]) return key;

    std::array<unsigned char, 65> point{4};
    std::copy_n(blob.begin() + 8, 64, point.begin() + 1);
    Owned<BIGNUM, BN_clear_free> scalar(privateKey ? BN_bin2bn(blob.data() + 72, 32, nullptr) : nullptr, BN_clear_free);
    Owned<OSSL_PARAM_BLD, OSSL_PARAM_BLD_free> builder(OSSL_PARAM_BLD_new(), OSSL_PARAM_BLD_free);
    if (!builder || !OSSL_PARAM_BLD_push_utf8_string(builder.get(), OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0) ||
        !OSSL_PARAM_BLD_push_octet_string(builder.get(), OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size()) ||
        (privateKey && (!scalar || !OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_PRIV_KEY, scalar.get())))) return key;
    Owned<OSSL_PARAM, OSSL_PARAM_free> params(OSSL_PARAM_BLD_to_param(builder.get()), OSSL_PARAM_free);
    Owned<EVP_PKEY_CTX, EVP_PKEY_CTX_free> ctx(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr), EVP_PKEY_CTX_free);
    EVP_PKEY* raw = nullptr;
    if (params && ctx && EVP_PKEY_fromdata_init(ctx.get()) == 1 &&
        EVP_PKEY_fromdata(ctx.get(), &raw, privateKey ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params.get()) == 1)
        key.reset(raw);
    Owned<EVP_PKEY_CTX, EVP_PKEY_CTX_free> check(key ? EVP_PKEY_CTX_new(key.get(), nullptr) : nullptr, EVP_PKEY_CTX_free);
    if (!check || (privateKey ? EVP_PKEY_pairwise_check(check.get()) : EVP_PKEY_public_check(check.get())) != 1)
        key.reset();
    return key;
}

inline uc::security::Status signP256(std::span<const std::uint8_t> blob, std::span<const std::uint8_t> data,
    std::span<std::uint8_t, 64> sig) {
    using uc::security::Status;
    auto key = importP256(blob, true);
    if (!key) return Status::BadKey;
    Owned<EVP_MD_CTX, EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    std::array<unsigned char, 80> der{};
    std::size_t length = der.size();
    if (!ctx || EVP_DigestSignInit(ctx.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1 ||
        EVP_DigestSign(ctx.get(), der.data(), &length, data.data(), data.size()) != 1) return Status::CryptoError;
    const unsigned char* cursor = der.data();
    Owned<ECDSA_SIG, ECDSA_SIG_free> decoded(d2i_ECDSA_SIG(nullptr, &cursor, static_cast<long>(length)), ECDSA_SIG_free);
    if (!decoded || cursor != der.data() + length ||
        BN_bn2binpad(ECDSA_SIG_get0_r(decoded.get()), sig.data(), 32) != 32 ||
        BN_bn2binpad(ECDSA_SIG_get0_s(decoded.get()), sig.data() + 32, 32) != 32) return Status::CryptoError;
    return Status::Ok;
}

inline uc::security::Status verifyP256(std::span<const std::uint8_t> blob, std::span<const std::uint8_t> data,
    std::span<const std::uint8_t> sig) {
    using uc::security::Status;
    if (sig.size() != 64) return Status::BadSignatureFormat;
    auto key = importP256(blob, false);
    if (!key) return Status::BadKey;
    Owned<BIGNUM, BN_free> r(BN_bin2bn(sig.data(), 32, nullptr), BN_free);
    Owned<BIGNUM, BN_free> s(BN_bin2bn(sig.data() + 32, 32, nullptr), BN_free);
    Owned<ECDSA_SIG, ECDSA_SIG_free> encoded(ECDSA_SIG_new(), ECDSA_SIG_free);
    if (!r || !s || !encoded || ECDSA_SIG_set0(encoded.get(), r.get(), s.get()) != 1) return Status::CryptoError;
    r.release();
    s.release();
    std::array<unsigned char, 80> der{};
    auto* cursor = der.data();
    const auto length = i2d_ECDSA_SIG(encoded.get(), &cursor);
    Owned<EVP_MD_CTX, EVP_MD_CTX_free> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (length <= 0 || !ctx || EVP_DigestVerifyInit(ctx.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1)
        return Status::CryptoError;
    return EVP_DigestVerify(ctx.get(), der.data(), static_cast<std::size_t>(length), data.data(), data.size()) == 1 ?
        Status::Ok : Status::BadSignature;
}
}
