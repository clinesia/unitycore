#pragma once
#include "../dev_link_trust.h"

namespace unity::devlink {
inline constexpr std::string_view pairingDomain = "UNITYCORE-DEV-PAIRING-1";
inline constexpr std::string_view remotePairingDomain = "UNITYCORE-DEV-REMOTE-TLS-1";
inline constexpr std::size_t pipeBuffer = 16384;
// The coordinator reserves zero. Vehicle IDs start at 1 and weapon IDs at 65537.
inline constexpr std::uint64_t weaponOffset = 65536;
inline constexpr std::uint64_t loginTimeout = 5000, pairingTimeout = 60000;

struct PairingProof {
    SessionId session;
    SessionId challenge;
    Signature signature;

    Bytes bytes() const { return {reinterpret_cast<const std::uint8_t*>(this), sizeof(*this)}; }
};
static_assert(sizeof(PairingProof) == 96);

inline Bytes textBytes(std::string_view message) {
    return {reinterpret_cast<const std::uint8_t*>(message.data()), message.size()};
}

enum class ReadStatus { Ready, Pending, Failed };
}
