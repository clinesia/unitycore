#include "model_hosts.h"
#include "model_check.h"
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>
using namespace unity::models;
using namespace unity::gta_profile;
static std::unordered_map<std::uint32_t, unsigned char> memory;
static bool fake(const void* p, void* out, std::size_t n) noexcept {
    auto at = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
    auto dst = static_cast<unsigned char*>(out);
    while (n--) {
        const auto it = memory.find(at++);
        if (it == memory.end()) return false;
        *dst++ = it->second;
    }
    return true;
}
static void put(std::uint32_t at, const auto& bytes) { for (auto b : bytes) memory[at++] = static_cast<unsigned char>(b); }
static void put32(std::uint32_t at, std::uint32_t v) { std::array<unsigned char, 4> b{}; put_u32(b, 0, v); put(at, b); }
// Optional real file: a samp.dll with raw offset == RVA in .text.
static void check_samp(const char* path) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    CHECK(d.size() > 0x130000);
    if (d.size() <= 0x130000) return;
    const auto same = [&](std::size_t at, const auto& bytes) {
        for (auto b : bytes) if (static_cast<unsigned char>(d[at++]) != b) return false;
        return true;
    };
    CHECK(same(samp_process_rva, samp_entry_bytes(0x10000000)));
    CHECK(same(0xA24D0, samp_game_call) && same(0xA251C, samp_return));
    // Vehicle creation stores the game vehicle and the used flag; the plate setter copies 32 bytes to +0x93.
    CHECK(same(0x1EBEE, std::array<unsigned char, 10>{0x8B,0x51,0x4C,0x89,0x94,0x87,0xB4,0x4F,0x00,0x00}));
    CHECK(same(0x1BE12, std::array<unsigned char, 15>{0x8B,0x15,0x24,0xCA,0x2A,0x10,0x8B,0x82,0xDE,0x03,0x00,0x00,0x8B,0x40,0x0C}));
    CHECK(same(0xB7C80, std::array<unsigned char, 13>{0x8B,0x44,0x24,0x04,0x6A,0x20,0x50,0x81,0xC1,0x93,0x00,0x00,0x00}));
    // mov ebx, table; mov ecx, 100h: 256 colours at the RVA vehicle_colours accepts.
    CHECK(same(0xAA98B, std::array<unsigned char, 10>{0xBB,0x70,0x8E,0x2A,0x10,0xB9,0x00,0x01,0x00,0x00}));
}
static void marked_pistols() {
    constexpr unsigned samp = 0x3000000, pool = 0x5000000, ped = 0x6000000, data = ped + 0x74 + 5 * 52;
    memory.clear();
    put32(samp + 0x2ACA24, 100); put32(100 + 0x3DE, 200); put32(208, pool);
    put32(pool + 0x1E, 300); put32(300, ped);
    put32(ped + 0x4C + 20, 1); put32(ped + 0x2A4, 400); put32(data, 348);
    const auto mark = [](unsigned at, float v) {
        unsigned bits{}; std::memcpy(&bits, &v, sizeof(bits)); put32(at, bits);
    };
    mark(data + 32, .001f); mark(data + 36, .002f); mark(data + 40, .003f);
    PistolMarks m;
    m.refresh(samp, fake);
    CHECK(m.contains(reinterpret_cast<void*>(400), true) && !m.contains(reinterpret_cast<void*>(401), true));
    CHECK(m.own.ped == 400 && m.own.active == 1 && m.own.model == 348 && m.own.scale[2] == .003f);
    mark(data + 32, 1.f); m.refresh(samp, fake); CHECK(!m.count && m.own.active == 1 && m.own.scale[0] == 1.f); // ordinary pistol
    put32(ped + 0x4C + 20, 0); m.refresh(samp, fake); CHECK(m.own.ped == 400 && !m.own.active && !m.own.model);
    put32(ped + 0x4C + 20, 1);
    for (unsigned i = 0; i < 1004; ++i) { put32(pool + 0x26 + 4*i, 0); put32(pool + 0xFD6 + 4*i, 0); }
    put32(pool + 0x1E, 0); put32(pool + 0x26 + 4, 500); put32(pool + 0xFD6 + 4, 1);
    put32(508, 600); put32(604, ped); put32(ped + 0x27C + 20, 700); put32(700 + 0x40, 800);
    mark(data + 32, 1.001f); mark(data + 36, 1.002f); mark(data + 40, 1.003f);
    m.refresh(samp, fake);
    CHECK(!m.own.ped); // only another player has one
    CHECK(m.contains(reinterpret_cast<void*>(800), false) && !m.contains(reinterpret_cast<void*>(800), true));
    mark(data + 32, 1.f); m.refresh(samp, fake); CHECK(!m.count);
    mark(data + 32, 1.001f); put32(pool + 0xFD6 + 4, 0); m.refresh(samp, fake); CHECK(!m.count);
}
static void marked_vehicles() {
    constexpr std::uint32_t samp = 0x03C40000, net = 0x06000000, pools = 0x06100000, cars = 0x06200000, object = 0x06300000;
    const auto car = [](std::uint32_t v) { return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(v)); };
    const auto text = [](std::uint32_t at, const char* s) { put(at, std::string(s) + std::string(33 - std::strlen(s), 0)); };
    memory.clear();
    put32(samp + 0x2ACA24, net); put32(net + 0x3DE, pools); put32(pools + 0x0C, cars);
    for (std::uint32_t id = 0; id < 2000; ++id) put32(cars + 0x4FB4 + 4 * id, 0);
    const auto object_at = [=](std::uint32_t id) { return object + 0x1000 * (id % 16); };
    const auto add = [&](std::uint32_t id, std::uint32_t used, std::uint32_t game, const char* plate) {
        const auto o = object_at(id);
        put32(cars + 0x1134 + 4 * id, o); put32(cars + 0x3074 + 4 * id, used); put32(cars + 0x4FB4 + 4 * id, game);
        put32(o + 0x4C, game); text(o + 0x93, plate);
    };
    add(1, 1, 0x7000000, "{C0DE01}B 540 I"); add(2, 1, 0x7001000, "B 1 A"); add(3, 1, 0x7002000, ""); add(1999, 1, 0x7003000, "{C0DE01} ");
    CHECK(custom_vehicle(samp, car(0x7000000), fake) && custom_vehicle(samp, car(0x7003000), fake));
    CHECK(!custom_vehicle(samp, car(0x7001000), fake) && !custom_vehicle(samp, car(0x7002000), fake));
    CHECK(!custom_vehicle(samp, car(0x7004000), fake) && !custom_vehicle(samp, nullptr, fake) && !custom_vehicle(0, car(0x7000000), fake));
    // SAMPFix 1.0.0.299 keeps plate texts in its own table, 101 bytes per vehicle id. Bytes read from a running game.
    constexpr std::uint32_t handler = 0x07BB4330, table = 0x07F797B0;
    constexpr std::array<unsigned char, 65> hook{0x9C,0x60,0x83,0x3D,0xC4,0x54,0xFE,0x07,0x01,0x72,0x2B,0x81,0x3D,0xC4,0x54,0xFE,0x07,0xD0,0x07,0x00,0x00,
        0x73,0x1F,0x6B,0x05,0xC4,0x54,0xFE,0x07,0x65,0x05,0xB0,0x97,0xF7,0x07,0xA3,0xF8,0x5E,0xFD,0x07,0x61,0x9D,0x8B,0x15,0xF8,0x5E,0xFD,0x07,
        0xFF,0x25,0x68,0x18,0xC6,0x07,0x61,0x9D,0x8D,0x96,0x93,0x00,0x00,0x00,0xFF,0x25,0x68};
    const auto redirect = [&] {
        put(handler, hook); memory[samp + 0xB7CDE] = 0xE9; put32(samp + 0xB7CDF, handler - (samp + 0xB7CE3));
        for (const std::uint32_t id : {1u, 2u, 3u, 1999u}) text(table + 101 * id, "");
    };
    redirect();
    CHECK(car_mark(samp, car(0x7000000), fake) == CarMark::Unmarked); // the old field is not used any more
    text(table + 101 * 2, "{C0DE01} "); text(table + 101 * 3, "plain");
    CHECK(custom_vehicle(samp, car(0x7001000), fake) && !custom_vehicle(samp, car(0x7002000), fake));
    memory[handler + 0x17] ^= 1; // unknown hook: the field of SA-MP counts
    CHECK(custom_vehicle(samp, car(0x7000000), fake) && !custom_vehicle(samp, car(0x7001000), fake));
    put(samp + 0xB7CDE, std::array<unsigned char, 6>{0x8D,0x96,0x93,0x00,0x00,0x00}); // no hook
    CHECK(custom_vehicle(samp, car(0x7000000), fake) && !custom_vehicle(samp, car(0x7001000), fake));
    add(5, 1, 0x7000000, "plain"); put32(cars + 0x3074 + 4, 0); // game memory reused by another slot
    CHECK(!custom_vehicle(samp, car(0x7000000), fake));
    put32(object_at(1999) + 0x4C, 0x7009000); // the SA-MP vehicle belongs to another car
    CHECK(!custom_vehicle(samp, car(0x7003000), fake));
    CHECK(car_mark(samp, car(0x7001000), fake) == CarMark::Unmarked && car_mark(samp, car(0x7004000), fake) == CarMark::Unknown);
    put32(net + 0x3DE, 0); // disconnected
    CHECK(!custom_vehicle(samp, car(0x7003000), fake) && car_mark(samp, car(0x7003000), fake) == CarMark::NoPool);
    memory.clear();
}
using Bytes = std::vector<std::uint8_t>;
static Bytes file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), {});
}
static void unrecognised_files() {
    const auto reason = [](const Bytes& exe, const Bytes& samp) { const auto m = match_host(exe, samp); return m.pair ? std::string{} : std::string(m.reason); };
    CHECK(reason({}, {}) == "game_file_unreadable" && reason(Bytes(16, 'x'), {}) == "game_file_unreadable");
    // One section at 0x401000 whose code is not GTA 1.0; then broken headers.
    Bytes pe(0x600, 0);
    const auto word = [&](std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) pe[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); };
    word(0, 0x5A4D); word(0x3C, 0x80); word(0x80, 0x4550); pe[0x86] = 1; pe[0x94] = 0xE0; word(0x80 + 52, 0x400000);
    const std::size_t section = 0x80 + 24 + 0xE0;
    word(section + 12, 0x1000); word(section + 16, 0x200); word(section + 20, 0x400);
    pe[0x5FF] = 7;
    std::array<std::uint8_t, 2> out{};
    CHECK(image_bytes(pe, 0x4011FE, out) && out[1] == 7);
    CHECK(!image_bytes(pe, 0x4011FF, out) && !image_bytes(pe, 0x3FFFFF, out) && !image_bytes(pe, 0x500000, out));
    CHECK(reason(pe, {}) == "game_version");
    word(section + 20, 0xFFFFFFF0); CHECK(!image_bytes(pe, 0x401000, out));
    word(0x3C, 0xFFFFFFF0); CHECK(reason(pe, {}) == "game_file_unreadable");
}
// Optional real files: a GTA 1.0 executable and any 0.3.DL-R1 samp.dll.
static void check_game(const char* path, const Bytes& samp) {
    auto exe = file(path);
    const auto original = match_host(exe, samp);
    CHECK(original.pair);
    if (!original.pair) { std::printf("%s: %s 0x%X\n", path, original.reason, original.address); return; }
    std::printf("%s: %.*s\n", path, static_cast<int>(original.pair->name.size()), original.pair->name.data());
    const auto offset = [&](std::uint32_t address) { // .text of both files: address 0x401000 is at raw 0x400
        return static_cast<std::size_t>(address - 0x401000 + 0x400);
    };
    std::uint32_t pe{};
    std::memcpy(&pe, exe.data() + 0x3C, 4);
    exe[pe + 22] ^= 0x20; // large address aware
    exe[offset(0x748AA8)] ^= 1; // intro patch, not used by the module
    CHECK(match_host(exe, samp).pair == original.pair);
    exe[offset(0x54FFF0)] ^= 1;
    const auto patched = match_host(exe, samp);
    CHECK(!patched.pair && patched.reason == std::string("game_code_modified") && patched.address == 0x54FFF0);
    exe[offset(0x54FFF0)] ^= 1;
    auto other = samp;
    other[0x1000] ^= 1;
    CHECK(match_host(exe, other).reason == std::string("samp_version") && match_host(exe, {}).reason == std::string("samp_version"));
    other = samp; other.back() ^= 1; // outside the code
    CHECK(match_host(exe, other).pair == original.pair);
}
// CEntity::Render's CALL RpClumpRender, stock and behind SAMPFix 1.0.0.299 (samp.asi).
constexpr std::uint32_t us_render = 0x749B20;
constexpr std::array<unsigned char, 16> draw_site{0xE8,0x7F,0x57,0x21,0x00,0x8B,0x46,0x28,0x83,0xC4,0x04,0x50,0xE8,0x23,0x53,0xED};
static void jump_to(std::uint32_t handler) {
    put(unity::prototype::entityDrawCall, draw_site);
    memory[unity::prototype::entityDrawCall] = 0xE9;
    put32(unity::prototype::entityDrawCall + 1, handler - (unity::prototype::entityDrawCall + 5));
}
static void entity_draws() {
    constexpr std::uint32_t handler = 0x100D21D0, render_slot = 0x101613F4, back_slot = 0x10161F18;
    const auto callers = [] { return entity_draw_callers(draw_site, us_render, fake); };
    memory.clear();
    CHECK(!callers()[0]); // unreadable
    put(unity::prototype::entityDrawCall, draw_site);
    CHECK((callers() == DrawCallers{0x5343A1}));
    const auto hook = [&] {
        memory.clear();
        jump_to(handler);
        for (std::uint32_t i = 0; i < 0x100; ++i) memory[handler + i] = i < 0x40 ? 0x90 : 0xCC;
        put(handler + 0x10, std::array<unsigned char, 2>{0xFF, 0x15}); put32(handler + 0x12, render_slot);
        put(handler + 0x20, std::array<unsigned char, 2>{0xFF, 0x25}); put32(handler + 0x22, back_slot);
        put32(render_slot, us_render); put32(back_slot, 0x5343A1);
    };
    hook();
    CHECK((callers() == DrawCallers{handler + 0x16}));
    hook(); put(handler + 0x18, std::array<unsigned char, 2>{0xFF, 0x15}); put32(handler + 0x1A, render_slot);
    CHECK((callers() == DrawCallers{handler + 0x16, handler + 0x1E}));
    hook(); put32(render_slot, us_render + 0x50);          // calls something else
    CHECK(!callers()[0]);
    hook(); put32(back_slot, 0x5343A2);                    // does not come back
    CHECK(!callers()[0]);
    hook(); memory[unity::prototype::entityDrawCall + 5] ^= 1; // more than the CALL was changed
    CHECK(!callers()[0]);
    hook(); memory[handler + 0x0F] = 0xCC; memory[handler + 0x0E] = 0xCC; memory[handler + 0x0D] = 0xCC; // the function ended before the call
    CHECK(!callers()[0]);
    hook(); memory[unity::prototype::entityDrawCall] = 0xE8; // a call to a wrapper is not a recognised hook
    CHECK(!callers()[0]);
    hook(); for (std::uint32_t i = 0; i < 5; ++i) { put(handler + i * 6, std::array<unsigned char, 2>{0xFF, 0x15}); put32(handler + i * 6 + 2, render_slot); }
    CHECK(!callers()[0]); // more calls than the router can hold
    memory.clear();
}
// Optional real file: SAMPFix 1.0.0.299, laid out at its preferred base.
static void check_sampfix(const char* path) {
    const auto image = file(path);
    memory.clear();
    for (std::uint32_t at = 0x100D2000; at < 0x100D2600; ++at) { std::array<std::uint8_t, 1> b{}; CHECK(image_bytes(image, at, b)); memory[at] = b[0]; }
    for (std::uint32_t at = 0x10161000; at < 0x10162000; ++at) { std::array<std::uint8_t, 1> b{}; CHECK(image_bytes(image, at, b)); memory[at] = b[0]; }
    jump_to(0x100D21D0);
    CHECK((entity_draw_callers(draw_site, us_render, fake) == DrawCallers{0x100D2209, 0x100D2256, 0x100D2277}));
    CHECK(!entity_draw_callers(draw_site, 0x749B70, fake)[0]); // it calls the 1.0 US address only
    memory.clear();
    std::printf("%s: SAMPFix hook recognised\n", path);
}
int main(int argc, char** argv) {
    marked_pistols();
    marked_vehicles();
    unrecognised_files();
    entity_draws();
    static constexpr HostPair eu{"EU", &unity::prototype::eu10, samp_process_rva, 0x749D90, 0x74CD00, 0x74CD10};
    static constexpr HostPair us{"US", &unity::prototype::us10, samp_process_rva, 0x749D40, 0x74CCB0, 0x74CCC0};
    const HostPair *h1 = &eu, *h2 = &us, *h3 = &us, *h4 = &eu;
    constexpr std::uint32_t samp = 0x03C40000, audio = 0x05120000;
    const auto stock = [&] {
        memory.clear();
        put(preceding_address, preceding_bytes); put(following_address, following_bytes);
        put(call_word, call_bytes(samp + samp_process_rva));
        put(samp + samp_process_rva, samp_entry_bytes(samp));
        put(samp + 0xA24D0, samp_game_call); put(samp + 0xA251C, samp_return);
    };
    std::array<unsigned char, 8> snapshot{};
    stock();
    CHECK(tick_chain_approved(*h1, samp, 0, snapshot, fake) && calls(snapshot, samp + samp_process_rva));
    put(call_address, std::array<unsigned char, 5>{0xE8,1,2,3,4}); // someone else's hook
    CHECK(!tick_chain_approved(*h1, samp, 0, snapshot, fake));
    stock(); memory[samp + 0xA251C] ^= 1;
    CHECK(!tick_chain_approved(*h1, samp, 0, snapshot, fake));
    stock(); memory[samp + samp_process_rva + 31] ^= 1;
    CHECK(!tick_chain_approved(*h1, samp, 0, snapshot, fake));
    const auto addon = [&] {
        stock();
        put(preceding_address, audio_preceding(audio));
        put(following_address, audio_following(audio));
        put(audio + audio_before_rva, audio_before_entry(audio)); put(audio + audio_after_rva, audio_after_entry(audio));
        put32(audio + audio_before_slot, call_address); put32(audio + audio_after_slot, following_return);
    };
    for (auto host : {h1, h2, h3, h4}) {
        stock();
        CHECK(tick_chain_approved(*host, samp, 0, snapshot, fake));
        CHECK(tick_chain_approved(*host, samp, audio, snapshot, fake));
        addon();
        CHECK(tick_chain_approved(*host, samp, audio, snapshot, fake));
        CHECK(!tick_chain_approved(*host, samp, 0, snapshot, fake));
        CHECK(!tick_chain_approved(*host, samp, audio + 0x10000, snapshot, fake));
        for (auto at : {preceding_address, following_address, call_address, audio + audio_before_rva,
                        audio + audio_after_rva, audio + audio_before_slot, audio + audio_after_slot,
                        samp + samp_process_rva, samp + 0xA24D0u, samp + 0xA251Cu}) {
            memory[at] ^= 1;
            CHECK(!tick_chain_approved(*host, samp, audio, snapshot, fake));
            memory[at] ^= 1;
        }
    }

    put32(audio + audio_after_slot, following_return + 1);
    CHECK(!tick_chain_approved(*h2, samp, audio, snapshot, fake));
    const auto colours = [&](std::uint32_t table) { put32(0x4C8390, table); put32(0x4C8399, table + 1); put32(0x4C83A3, table + 2); };
    colours(0xB4E480); CHECK(vehicle_colours(samp, fake).address == 0xB4E480 && vehicle_colours(samp, fake).count == 128);
    colours(samp + 0x2A8E70); CHECK(vehicle_colours(samp, fake).address == samp + 0x2A8E70 && vehicle_colours(samp, fake).count == 256);
    put32(0x4C8399, 0xB4E481); CHECK(vehicle_colours(samp, fake).count == 0);
    colours(0x12345678); CHECK(vehicle_colours(samp, fake).count == 0);
    CHECK(!geometry_functions_original(*h1, fake));
    put(0x749D90, std::array<unsigned char, 14>{0x56,0x8B,0x74,0x24,0x08,0x57,0x8B,0x7C,0x24,0x10,0x3B,0x7E,0x18,0x74});
    put(0x74CD00, std::array<unsigned char, 9>{0x8B,0x44,0x24,0x04,0x66,0xFF,0x40,0x0E,0xC3});
    put(0x74CD10, std::array<unsigned char, 13>{0x56,0x8B,0x74,0x24,0x08,0x66,0x8B,0x46,0x0E,0x0F,0xBF,0xC8,0x49});
    CHECK(geometry_functions_original(*h1, fake) && !geometry_functions_original(*h2, fake));
    memory[0x74CD10] = 0xE9; CHECK(!geometry_functions_original(*h1, fake));
    Bytes samp_file;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]).ends_with(".asi")) { check_sampfix(argv[i]); continue; }
        const auto data = file(argv[i]);
        if (data.size() > 4 * 1024 * 1024) check_game(argv[i], samp_file);
        else { check_samp(argv[i]); samp_file = data; }
    }
    return finish("model hosts");
}
