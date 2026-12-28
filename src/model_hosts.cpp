#include "model_hosts.h"
#include <algorithm>
#include <cstring>

namespace unity::models {
namespace {
using namespace gta_profile;
// The EU RpClump block is the US block moved by +0x50; confirmed by comparing the bytes of
// all three functions in both approved executables (see docs/weapon-runtime.md).
constexpr HostPair us{"1.0 US", &prototype::us10, samp_process_rva, 0x749D40, 0x74CCB0, 0x74CCC0};
constexpr HostPair eu{"1.0 EU", &prototype::eu10, samp_process_rva, 0x749D90, 0x74CD00, 0x74CD10};

// FNV-1a 64 of the 32 file bytes at every function and call site the module uses, taken from the two
// executables it was tested with (SHA-256 F01A00CE... for US, 403EB9EC... for EU).
struct Print { std::uint32_t address; std::uint64_t hash; };
constexpr std::array<Print, 25> us_code{{
    {0x54FFF0, 0x7A414D85D171402C}, {0x54FF90, 0x970E590B4BD46D50}, {0x550050, 0x81FD92C319693424},
    {0x53439C, 0x84921FB118DBA6E2}, {0x5D5B40, 0x2E00D951B00A692A}, {0x5DA610, 0x6ADF375CAD267515},
    {0x5DA560, 0xB5516AAB88BD63C3}, {0x5DA230, 0x1893304C6DC035D6}, {0x7ECEF0, 0x85A93C7CC8CEDCAD},
    {0x7ECE20, 0x2CFE235012C5207C}, {0x7ED2D0, 0x88409E61A0FC72C4}, {0x804C30, 0x056E9D117ABAC3A9},
    {0x7F3A90, 0xB1B30BB0A1AD1513}, {0x7F3A70, 0xC3E12EBECA12E97E}, {0x7F36A0, 0x66A94BC40840DEFE},
    {0x74B420, 0x6DC1CB04A77278C5}, {0x74A310, 0xF5A66B56DB1C7955}, {0x749F70, 0x58CCFBBE6946FEBC},
    {0x7F0990, 0xAF7BA0AEFCA7002F}, {0x7F0F70, 0x728240865E8162A4}, {0x7F0910, 0xA1278EA0750F7149},
    {0x749B20, 0x2D72FFDE694C4B37}, {0x749D40, 0xE91542D0DA9F83DC}, {0x74CCB0, 0xCC7571DAA65F43E2},
    {0x74CCC0, 0x89EE598B5F7EF54B}}};
constexpr std::array<Print, 25> eu_code{{
    {0x54FFF0, 0x7A414D85D171402C}, {0x54FF90, 0x970E590B4BD46D50}, {0x550050, 0x81FD92C319693424},
    {0x53439C, 0x5B8F907859B2F812}, {0x5D5B40, 0x49C90C80FF513FDA}, {0x5DA610, 0x783E0F7E0BD58367},
    {0x5DA560, 0xD241E359960D89D6}, {0x5DA230, 0x1893304C6DC035D6}, {0x7ECF30, 0x85A93C7CC8CEDCAD},
    {0x7ECE60, 0x0502B520A6D5E7EB}, {0x7ED310, 0x88409E61A0FC72C4}, {0x804C70, 0x056E9D117ABAC3A9},
    {0x7F3AD0, 0xB1B30BB0A1AD1513}, {0x7F3AB0, 0xC3E12EBECA12E97E}, {0x7F36E0, 0x66A94BC40840DEFE},
    {0x74B470, 0x86A21D471E786AB5}, {0x74A360, 0xE5E24498F2A76CE5}, {0x749FC0, 0x58CCFBBE6946FEBC},
    {0x7F09D0, 0xAF7BA0AEFCA7002F}, {0x7F0FB0, 0x728240865E8162A4}, {0x7F0950, 0xA1278EA0750F7149},
    {0x749B70, 0x2D72FFDE694C4B37}, {0x749D90, 0xE91542D0DA9F83DC}, {0x74CD00, 0xCC7571DAA65F43E2},
    {0x74CD10, 0x8A24D98B5FAD5E3B}}};
// The table must name the same functions the profiles call.
constexpr bool covers(const std::array<Print, 25>& code, const HostPair& host) noexcept {
    const auto has = [&](std::uint32_t at) { return std::any_of(code.begin(), code.end(), [&](const Print& p) { return p.address == at; }); };
    const auto used = prototype::functions(*host.profile);
    return std::all_of(used.begin(), used.end(), has) && has(prototype::getVehicle) && has(prototype::getPed) &&
        has(prototype::entityDrawCall) && has(host.set_geometry) && has(host.geometry_add_ref) && has(host.geometry_release) &&
        std::all_of(prototype::carShineCode.begin(), prototype::carShineCode.end(), has);
}
static_assert(covers(us_code, us) && covers(eu_code, eu));
// All SA-MP offsets below come from this code. Both known 0.3.DL-R1 files share it and differ only in .rdata.
constexpr std::uint32_t samp_text_rva = 0x1000, samp_text_size = 0x116000;
constexpr std::uint64_t samp_text = 0x1CB31CEF6568A252;

constexpr std::uint64_t fnv(FileBytes bytes) noexcept {
    std::uint64_t h = 0xCBF29CE484222325;
    for (const auto b : bytes) { h ^= b; h *= 0x100000001B3; }
    return h;
}
template <class T> bool take(FileBytes from, std::size_t at, T& out) noexcept {
    if (at > from.size() || from.size() - at < sizeof(T)) return false;
    std::memcpy(&out, from.data() + at, sizeof(T));
    return true;
}
// The file range behind rva, at least size bytes long; empty when the file has no such range.
FileBytes section_bytes(FileBytes image, std::uint32_t rva, std::uint32_t size) noexcept {
    std::uint16_t magic{}, count{}, optional{};
    std::uint32_t pe{}, signature{};
    if (!take(image, 0, magic) || magic != 0x5A4D || !take(image, 0x3C, pe) || pe > image.size() ||
        !take(image, pe, signature) || signature != 0x4550 || !take(image, pe + 6, count) || !take(image, pe + 20, optional)) return {};
    for (std::size_t i = 0; i < count; ++i) {
        struct { std::uint32_t address, raw_size, raw; } s{};
        if (!take(image, pe + 24 + optional + i * 40 + 12, s)) return {};
        if (rva < s.address || rva - s.address > s.raw_size || s.raw_size - (rva - s.address) < size) continue;
        const auto raw = std::uint64_t{s.raw} + (rva - s.address);
        return raw + size <= image.size() ? image.subspan(static_cast<std::size_t>(raw), size) : FileBytes{};
    }
    return {};
}
struct Count { std::size_t matches{}; std::uint32_t first_bad{}; };
Count compare(FileBytes exe, const std::array<Print, 25>& code) noexcept {
    Count n;
    for (const auto& p : code) {
        const auto bytes = section_bytes(exe, p.address - image_base, 32);
        if (!bytes.empty() && fnv(bytes) == p.hash) ++n.matches;
        else if (!n.first_bad) n.first_bad = p.address;
    }
    return n;
}
constexpr std::uint32_t samp_colour_table_rva = 0x2A8E70; // both approved samp.dll files copy 0x100 colours there

// SA-MP objects (disassembly; the code of both approved samp.dll files is identical). Vehicle creation
// 0x1EB9E stores the SA-MP vehicle, its game vehicle and the used flag; 0xB7C80 copies the plate text.
constexpr std::uint32_t samp_net_game_rva = 0x2ACA24, net_game_pools = 0x3DE, pools_vehicles = 0x0C,
    vehicles_objects = 0x1134, vehicles_used = 0x3074, vehicles_game = 0x4FB4, samp_vehicle_game = 0x4C, samp_vehicle_plate = 0x93;
constexpr std::size_t samp_vehicle_count = 2000;

template <class T> bool get(ReadMemory read, std::uint32_t at, T& out) noexcept {
    return read(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(at)), &out, sizeof(out));
}
template <std::size_t N> bool same(ReadMemory read, std::uint32_t at, const std::array<unsigned char, N>& expected) noexcept {
    std::array<unsigned char, N> live{};
    return get(read, at, live) && live == expected;
}
bool neighbours_approved(const std::array<unsigned char, 20>& bytes, std::uint32_t audio, ReadMemory read) noexcept {
    const auto around = [&](const auto& before, const auto& after) {
        return std::equal(before.begin(), before.end(), bytes.begin()) && std::equal(after.begin(), after.end(), bytes.end() - after.size());
    };
    if (around(preceding_bytes, following_bytes)) return true;
    std::uint32_t first{}, second{};
    return audio && audio <= UINT32_MAX - audio_last_rva && around(audio_preceding(audio), audio_following(audio)) &&
        same(read, audio + audio_before_rva, audio_before_entry(audio)) && same(read, audio + audio_after_rva, audio_after_entry(audio)) &&
        get(read, audio + audio_before_slot, first) && first == call_address &&
        get(read, audio + audio_after_slot, second) && second == following_return;
}
}
namespace {
// SAMPFix 1.0.0.299 (samp.asi) keeps longer plate texts in a table of its own and leaves the SA-MP field empty. Its
// JMP over the LEA at 0xB7CDE, where SA-MP draws a plate, computes the text address with IMUL EAX,[id],size and
// ADD EAX,table. Returns the text address of this vehicle, or the SA-MP field when there is no such code.
std::uint32_t plate_text(std::uint32_t samp, std::uint32_t object, std::uint32_t id, ReadMemory read) noexcept {
    constexpr std::uint32_t draw_rva = 0xB7CDE;
    const auto field = object + samp_vehicle_plate;
    std::array<unsigned char, 5> jump{};
    if (!id || !get(read, samp + draw_rva, jump) || jump[0] != 0xE9) return field; // SAMPFix leaves id 0 alone
    std::uint32_t offset{};
    std::memcpy(&offset, jump.data() + 1, 4);
    std::array<unsigned char, 56> body{};
    if (!get(read, samp + draw_rva + 5 + offset, body)) return field;
    for (std::size_t i = 0; i + 12 <= body.size(); ++i) {
        // 6B 05 [id] size: a text of at least 32 characters; then 05 table
        if (body[i] != 0x6B || body[i + 1] != 0x05 || body[i + 6] < 33 || body[i + 6] > 127 || body[i + 7] != 0x05) continue;
        std::uint32_t table{};
        std::memcpy(&table, body.data() + i + 8, 4);
        return table + body[i + 6] * id;
    }
    return field;
}
}
bool image_bytes(FileBytes image, std::uint32_t address, std::span<std::uint8_t> out) noexcept {
    std::uint32_t pe{}, base{};
    if (!take(image, 0x3C, pe) || pe > image.size() || !take(image, pe + 52, base) || address < base) return false;
    const auto bytes = section_bytes(image, address - base, static_cast<std::uint32_t>(out.size()));
    if (bytes.empty()) return false;
    std::copy(bytes.begin(), bytes.end(), out.begin());
    return true;
}
HostMatch match_host(FileBytes exe, FileBytes samp) noexcept {
    std::uint32_t pe{}, base{};
    if (!take(exe, 0x3C, pe) || pe > exe.size() || !take(exe, pe + 52, base)) return {nullptr, "game_file_unreadable"};
    if (base != image_base) return {nullptr, "game_version"};
    const auto as_us = compare(exe, us_code), as_eu = compare(exe, eu_code);
    const bool american = as_us.matches >= as_eu.matches;
    const auto& best = american ? as_us : as_eu;
    // A right layout with a few patched functions is a modified 1.0; anything less is another version.
    if (best.matches * 2 < us_code.size()) return {nullptr, "game_version"};
    if (best.matches != us_code.size()) return {nullptr, "game_code_modified", best.first_bad};
    const auto text = section_bytes(samp, samp_text_rva, samp_text_size);
    if (text.empty() || fnv(text) != samp_text) return {nullptr, "samp_version"};
    return {american ? &us : &eu};
}
bool tick_chain_approved(const HostPair& host, std::uint32_t samp, std::uint32_t audio,
    std::array<unsigned char, 8>& snapshot, ReadMemory read) noexcept {
    std::array<unsigned char, 20> bytes{};
    if (!samp || !get(read, preceding_address, bytes)) return false;
    std::copy_n(bytes.begin() + (call_word - preceding_address), snapshot.size(), snapshot.begin());
    const auto wrapper = samp + host.process_wrapper_rva;
    return neighbours_approved(bytes, audio, read) && calls(snapshot, wrapper) &&
        same(read, wrapper, samp_entry_bytes(samp)) && same(read, samp + 0xA24D0, samp_game_call) && same(read, samp + 0xA251C, samp_return);
}
DrawCallers entity_draw_callers(const std::array<unsigned char, 16>& disk, std::uint32_t clump_render, ReadMemory read) noexcept {
    using prototype::entityDrawCall, prototype::entityDrawReturn;
    std::array<unsigned char, 16> live{};
    if (!get(read, entityDrawCall, live)) return {};
    if (live == disk) return {entityDrawReturn};
    std::uint32_t offset{};
    std::memcpy(&offset, live.data() + 1, 4);
    const auto handler = entityDrawReturn + offset;
    std::array<unsigned char, 256> body{};
    if (live[0] != 0xE9 || !std::equal(live.begin() + 5, live.end(), disk.begin() + 5) || !get(read, handler, body)) return {};
    const auto through = [&](std::size_t at, std::uint32_t wanted) { // CALL or JMP dword ptr [slot]
        std::uint32_t slot{}, target{};
        std::memcpy(&slot, body.data() + at + 2, 4);
        return get(read, slot, target) && target == wanted;
    };
    DrawCallers found{};
    std::size_t count = 0;
    bool returns = false;
    for (std::size_t i = 0; i + 6 <= body.size(); ++i) {
        if (body[i] == 0xCC && body[i + 1] == 0xCC && body[i + 2] == 0xCC) break; // padding: end of the handler
        if (body[i] != 0xFF) continue;
        if (body[i + 1] == 0x25 && through(i, entityDrawReturn)) returns = true;
        if (body[i + 1] != 0x15 || !through(i, clump_render)) continue;
        if (count == found.size()) return {};
        found[count++] = handler + i + 6;
    }
    return returns ? found : DrawCallers{};
}
bool geometry_functions_original(const HostPair& host, ReadMemory read) noexcept {
    return same(read, host.set_geometry, std::array<unsigned char, 14>{0x56,0x8B,0x74,0x24,0x08,0x57,0x8B,0x7C,0x24,0x10,0x3B,0x7E,0x18,0x74}) &&
        same(read, host.geometry_add_ref, std::array<unsigned char, 9>{0x8B,0x44,0x24,0x04,0x66,0xFF,0x40,0x0E,0xC3}) &&
        same(read, host.geometry_release, std::array<unsigned char, 13>{0x56,0x8B,0x74,0x24,0x08,0x66,0x8B,0x46,0x0E,0x0F,0xBF,0xC8,0x49});
}
// DL-R1 player pool accessors 0x1170, 0x1A80, 0x10F0. The attachment
// setter at 0xB0710 copies 52 bytes per slot into the SA-MP ped wrapper.
void PistolMarks::refresh(std::uint32_t samp, ReadMemory read) noexcept {
    count = 0;
    own = {};
    std::uint32_t net{}, pools{}, players{}, local{}, ped{};
    if (!samp || !get(read, samp + samp_net_game_rva, net) || !net ||
        !get(read, net + net_game_pools, pools) || !pools || !get(read, pools + 8, players) || !players) return;
    const auto collect = [&](std::uint32_t wrapper) {
        constexpr unsigned slot = 5;
        const auto data = wrapper + 0x74 + slot * 52;
        std::uint32_t active{}, model{}, game{}, object{}, attached{};
        std::array<float, 3> scale{};
        if (!wrapper || !get(read, wrapper + 0x4C + 4 * slot, active) || active != 1 ||
            !get(read, data, model) || model != 348 || !get(read, data + 32, scale) ||
            !get(read, wrapper + 0x2A4, game) || !game) return;
        const bool drawn = scale == std::array{0.001f, 0.002f, 0.003f};
        if (!drawn && scale != std::array{1.001f, 1.002f, 1.003f}) return;
        if (!drawn && get(read, wrapper + 0x27C + 4 * slot, object) && object)
            get(read, object + 0x40, attached);
        entries[count++] = {game, attached};
    };
    if (get(read, players + 0x1E, local) && local && get(read, local, ped) && ped) {
        collect(ped);
        const auto data = ped + 0x74 + 5 * 52;
        if (!get(read, ped + 0x2A4, own.ped) || !get(read, ped + 0x4C + 4 * 5, own.active) ||
            (own.active && (!get(read, data, own.model) || !get(read, data + 32, own.scale)))) own = {};
    }
    std::array<std::uint32_t, 1004> info{}, used{};
    if (!get(read, players + 0x26, info) || !get(read, players + 0xFD6, used)) return;
    for (std::size_t i = 0; i < used.size(); ++i) {
        std::uint32_t remote{};
        if (used[i] && info[i] && get(read, info[i] + 8, remote) && remote && get(read, remote + 4, ped)) collect(ped);
    }
}
bool PistolMarks::contains(const void* entity, bool held) const noexcept {
    const auto address = reinterpret_cast<std::uintptr_t>(entity);
    for (std::size_t i = 0; address && i < count; ++i)
        if ((held ? entries[i].ped : entries[i].object) == address) return true;
    return false;
}
bool custom_vehicle(std::uint32_t samp, const void* vehicle, ReadMemory read) noexcept { return car_mark(samp, vehicle, read) == CarMark::Marked; }
CarMark car_mark(std::uint32_t samp, const void* vehicle, ReadMemory read) noexcept {
    const auto wanted = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(vehicle));
    std::uint32_t net_game{}, pools{}, vehicles{};
    std::array<std::uint32_t, samp_vehicle_count> game{};
    if (!samp || !wanted || !get(read, samp + samp_net_game_rva, net_game) || !net_game || !get(read, net_game + net_game_pools, pools) || !pools ||
        !get(read, pools + pools_vehicles, vehicles) || !vehicles || !get(read, vehicles + vehicles_game, game)) return CarMark::NoPool;
    for (std::uint32_t id = 0; id < game.size(); ++id) {
        if (game[id] != wanted) continue;
        std::uint32_t used{}, object{}, owner{};
        std::array<char, customPlateMark.size()> plate{};
        // A freed slot can keep an old pointer, so look further unless the slot is in use.
        if (!get(read, vehicles + vehicles_used + 4 * id, used) || !used || !get(read, vehicles + vehicles_objects + 4 * id, object) || !object ||
            !get(read, object + samp_vehicle_game, owner) || owner != wanted || !get(read, plate_text(samp, object, id, read), plate)) continue;
        return std::string_view(plate.data(), plate.size()) == customPlateMark ? CarMark::Marked : CarMark::Unmarked;
    }
    return CarMark::Unknown;
}
ColourTable vehicle_colours(std::uint32_t samp, ReadMemory read) noexcept {
    // The three table operands of CVehicleModelInfo::SetVehicleColour (red, green, blue).
    std::uint32_t red{}, green{}, blue{};
    if (!get(read, 0x4C8390, red) || !get(read, 0x4C8399, green) || !get(read, 0x4C83A3, blue) ||
        green != red + 1 || blue != red + 2) return {};
    if (red == prototype::vehicleColourTable) return {red, prototype::vehicleColourCount};
    if (samp && red == samp + samp_colour_table_rva) return {red, 256};
    return {};
}
}
