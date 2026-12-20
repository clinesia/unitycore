#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace unity::gta_profile {
inline constexpr std::string_view gta_hash = "F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC";
inline constexpr std::string_view samp_hash = "10D12316C2977AB6F9041B615003B6D2F2ADEED0A414045493B9F2B8D3B12880";
inline constexpr std::uint32_t image_base = 0x400000;
inline constexpr std::uint32_t call_word = 0x53E980;
inline constexpr std::uint32_t process_game = 0x53BEE0;
inline constexpr std::uint32_t samp_process_rva = 0xA23D0;
inline constexpr std::array<unsigned char, 8> original_bytes{0x00,0xE8,0x5A,0xD5,0xFF,0xFF,0xB9,0x90};
inline constexpr std::uint32_t call_address = call_word + 1;
inline constexpr std::uint32_t preceding_address = 0x53E977;
inline constexpr std::uint32_t following_address = 0x53E986;
inline constexpr std::uint32_t following_return = 0x53E98B;
inline constexpr std::array<unsigned char, 10> preceding_bytes{0xC7,0x05,0xD0,0xF0,0xC3,0,0,0,0,0};
inline constexpr std::array<unsigned char, 5> following_bytes{0xB9,0x90,0xBC,0xB6,0};

// The CALL occupies only offsets 1..5 of the atomic word. Its two neighbours
// are independent instructions and must retain their live bytes.
constexpr auto call_bytes(std::array<unsigned char, 8> bytes, std::uint32_t target) noexcept {
    bytes[1] = 0xE8;
    const auto displacement = target - following_address;
    for (unsigned i = 0; i < 4; ++i) bytes[2 + i] = static_cast<unsigned char>(displacement >> (8 * i));
    return bytes;
}
constexpr auto call_bytes(std::uint32_t target) noexcept { return call_bytes(original_bytes, target); }
constexpr bool calls(std::array<unsigned char, 8> bytes, std::uint32_t target) noexcept {
    return bytes == call_bytes(bytes, target);
}
static_assert(call_bytes(process_game) == original_bytes);

// Live read-only inspection identified these audio.asi trampolines. They replay
// the adjacent GTA instructions and return to 0x53E981 / 0x53E98B, respectively.
// No audio instruction is replaced by UnityCore.
inline constexpr std::uint32_t audio_before_rva = 0x89B10, audio_after_rva = 0x89B30;
inline constexpr std::uint32_t audio_before_slot = 0x121608, audio_after_slot = 0x12160C;
template<std::size_t N> constexpr void put_u32(std::array<unsigned char, N>& bytes, std::size_t offset, std::uint32_t value) noexcept {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = static_cast<unsigned char>(value >> (8 * i));
}
constexpr auto audio_preceding(std::uint32_t base) noexcept {
    std::array<unsigned char, 10> bytes{0xE9,0,0,0,0,0x90,0x90,0x90,0x90,0x90};
    put_u32(bytes, 1, base + audio_before_rva - (preceding_address + 5));
    return bytes;
}
constexpr auto audio_following(std::uint32_t base) noexcept {
    std::array<unsigned char, 5> bytes{0xE9,0,0,0,0};
    put_u32(bytes, 1, base + audio_after_rva - following_return);
    return bytes;
}
constexpr auto audio_before_entry(std::uint32_t base) noexcept {
    std::array<unsigned char, 30> bytes{0x9C,0x60,0xC7,0x05,0xD0,0xF0,0xC3,0,0,0,0,0,
        0xC7,0x05,0,0,0,0,1,0,0,0,0x61,0x9D,0xFF,0x25,0,0,0,0};
    put_u32(bytes, 14, base + 0x77ECB0);
    put_u32(bytes, 26, base + audio_before_slot);
    return bytes;
}
constexpr auto audio_after_entry(std::uint32_t base) noexcept {
    std::array<unsigned char, 36> bytes{0x9C,0x60,0xC7,0x05,0,0,0,0,0,0,0,0,0x51,
        0xE8,0xC7,0xD2,0x7B,0,0xA3,0,0,0,0,0x61,0x9D,0xB9,0x90,0xBC,0xB6,0,0xFF,0x25,0,0,0,0};
    put_u32(bytes, 4, base + 0x77ECB0);
    put_u32(bytes, 19, base + 0x77ECB8);
    put_u32(bytes, 32, base + audio_after_slot);
    return bytes;
}

// The approved samp.dll writes CALL 0x53E981 -> samp+0xA23D0 at RVAs
// 0xA5F19 and 0xA5F1C. The cdecl wrapper calls CGame::Process at RVA 0xA24DC.
// Its SEH prologue contains two normal image-base relocations, checked exactly.
constexpr auto samp_entry_bytes(std::uint32_t base) noexcept {
    std::array<unsigned char, 32> bytes{0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0,
        0x68,0,0,0,0,0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25,0,0,0,0,0x83,0xEC,0x0C};
    for (unsigned i = 0; i < 4; ++i) {
        bytes[6 + i] = static_cast<unsigned char>((base + 0x11EB88) >> (8 * i));
        bytes[11 + i] = static_cast<unsigned char>((base + 0x0F93A4) >> (8 * i));
    }
    return bytes;
}
inline constexpr std::array<unsigned char, 14> samp_game_call{0xC7,0x45,0xFC,0x02,0,0,0,
    0xBA,0xE0,0xBE,0x53,0,0xFF,0xD2};
inline constexpr std::array<unsigned char, 17> samp_return{0x8B,0x4D,0xF0,0x64,0x89,0x0D,0,0,0,0,
    0x5F,0x5E,0x5B,0x8B,0xE5,0x5D,0xC3};
}
