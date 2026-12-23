#pragma once
#include "asset_session_offline.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace fixture {
using namespace unity::offline::v2;
using Buffer = std::vector<std::uint8_t>;
inline constexpr auto client = Direction::HostToLauncher;
inline constexpr auto server = Direction::LauncherToHost;
inline void require(bool condition, const char* label) {
    if (!condition) throw std::runtime_error(label);
}
inline Id id(unsigned n) {
    Id result{};
    result[0] = static_cast<std::uint8_t>(n);
    result[1] = static_cast<std::uint8_t>(n >> 8);
    return result;
}
inline void append(Buffer& dest, Bytes source) { dest.insert(dest.end(), source.begin(), source.end()); }
inline void put(Buffer& dest, std::uint64_t number, unsigned width) {
    for (unsigned i = 0; i < width; ++i) dest.push_back(static_cast<std::uint8_t>(number >> (8*i)));
}
inline Buffer frame(unsigned version, unsigned type, std::uint64_t seq, Id session, Bytes body = {}) {
    Buffer bytes{'U','N','C','P',static_cast<std::uint8_t>(version),static_cast<std::uint8_t>(type)};
    put(bytes, body.size(), 2); put(bytes, seq, 8); append(bytes, session); append(bytes, body);
    return bytes;
}
inline Buffer greeting(std::uint64_t caps, unsigned min = 2, unsigned max = 2) {
    Buffer result{static_cast<std::uint8_t>(min), static_cast<std::uint8_t>(max)};
    put(result,caps,8); result.push_back(3); append(result, Buffer{'1','.','0'});
    return result;
}
inline Buffer message(Kind kind, std::uint64_t seq, Id session, Bytes body = {}) {
    Buffer bytes{static_cast<std::uint8_t>(kind),0};
    put(bytes,seq,8); append(bytes,session); append(bytes,body); return bytes;
}
inline Buffer eventBody(std::uint64_t entity, std::uint64_t gen, std::uint64_t rev,
    std::uint32_t catalog = 1, std::string_view asset = "synthetic_asset") {
    Buffer bytes; put(bytes,entity,8); put(bytes,gen,8); put(bytes,rev,8);
    put(bytes,catalog,4); put(bytes,asset.size(),1); bytes.insert(bytes.end(),asset.begin(),asset.end());
    return bytes;
}
inline Buffer countBody(unsigned count) { Buffer bytes; put(bytes,count,2); return bytes; }
}
