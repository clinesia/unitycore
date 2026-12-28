#include "model_parts.h"
#include "model_check.h"
#include <cmath>
#include <cstring>
#include <limits>
using namespace unity::models;

// Synthetic x86 RenderWare objects; only the fields the code reads.
struct alignas(16) Frame { std::uint8_t bytes[0xF0]{}; };
struct alignas(16) Atomic { std::uint8_t bytes[0x80]{}; };
struct alignas(16) Clump { std::uint8_t bytes[0x10]{}; };
static const void* unreadable;
static bool reader(const void* p, void* out, std::size_t n) noexcept {
    if (!p || p == unreadable) return false;
    std::memcpy(out, p, n);
    return true;
}
template <class T, class V> void put(T& object, std::size_t at, const V& value) { std::memcpy(object.bytes + at, &value, sizeof(value)); }
constexpr std::uint32_t id_at = 0x74;
constexpr int name_at = 0xA4 + 8;

static void link_frame(Frame& f, Frame* parent, Frame* child, Frame* next, const char* name) {
    f = {};
    put(f, 0x04, parent); put(f, 0x98, child); put(f, 0x9C, next);
    if (name) std::memcpy(f.bytes + name_at, name, std::strlen(name));
}
static void parts() {
    static Frame root, chassis, door, panel, boot, exhaust;
    link_frame(root, nullptr, &chassis, &panel /* a sibling of the root is not part of this clump */, nullptr);
    link_frame(chassis, &root, &door, nullptr, "chassis_dummy");
    link_frame(door, &chassis, &panel, &boot, "Door_LF_Dummy");
    link_frame(panel, &door, nullptr, nullptr, "door_lf_ok");
    link_frame(boot, &chassis, nullptr, &exhaust, "boot_dummy");
    link_frame(exhaust, &chassis, nullptr, nullptr, "exhaust_ok");
    Clump clump;
    put(clump, 0x04, static_cast<void*>(&root));
    const auto found = find_parts(&clump, name_at, reader);
    CHECK(found.frame[10] == &door && found.frame[17] == &boot && found.frame[19] == &exhaust);
    CHECK(!found.frame[8] && !found.frame[16] && !found.frame[0]);
    CHECK(part_of(found, &panel, reader) == 10 && part_of(found, &boot, reader) == 17 && part_of(found, &chassis, reader) == 0);
    CHECK(part_of(found, nullptr, reader) == 0);
    // A broken hierarchy that loops ends at the limit.
    put(chassis, 0x9C, static_cast<void*>(&chassis));
    CHECK(find_parts(&clump, name_at, reader).frame[10] == &door);
    CHECK(!find_parts(nullptr, name_at, reader).frame[10] && !find_parts(&clump, name_at, nullptr).frame[10] && !find_parts(&clump, 0xFFFFFFFF, reader).frame[10]);
}
static void damage() {
    static Frame root, dummy, ok, glass, dam, plain, body;
    static Atomic atomics[5];
    static Clump clump;
    link_frame(root, nullptr, &dummy, nullptr, nullptr);
    link_frame(dummy, &root, &ok, &body, "door_rr_dummy");
    link_frame(ok, &dummy, &glass, &dam, "Door_RR_OK");
    link_frame(glass, &ok, nullptr, nullptr, "door_rr_ok_glass");
    link_frame(dam, &dummy, nullptr, &plain, "door_rr_dam");
    link_frame(plain, &dummy, nullptr, nullptr, "door_trim");
    link_frame(body, &root, nullptr, nullptr, "chassis_dam"); // not a part
    Frame* frames[]{&ok, &glass, &dam, &plain, &body};
    const auto head = reinterpret_cast<std::uintptr_t>(&clump) + 8;
    put(clump, 0x04, static_cast<void*>(&root));
    put(clump, 0x08, reinterpret_cast<std::uintptr_t>(&atomics[0]) + 0x40);
    for (int i = 0; i < 5; ++i) {
        put(atomics[i], 0x04, static_cast<void*>(frames[i]));
        put(atomics[i], 0x40, i < 4 ? reinterpret_cast<std::uintptr_t>(&atomics[i + 1]) + 0x40 : head);
    }
    const auto names = find_parts(&clump, name_at, reader);
    auto parts = clone_parts(&clump, names, name_at, reader);
    CHECK(parts.complete && parts.count == 4 && parts.hasDamaged[9]);
    const auto drawn = [&](PartState state) { // one digit per atomic
        std::array<PartState, carNodeCount> states{};
        states[9] = state;
        int mask = 0;
        for (const auto& a : atomics) mask = mask * 10 + !part_hidden(parts, &a, states);
        return mask;
    };
    CHECK(drawn(PartState::Intact) == 11011 && drawn(PartState::Damaged) == 111 && drawn(PartState::Missing) == 1);
    parts.hasDamaged[9] = false; // no damaged look: stays intact until it falls off
    CHECK(drawn(PartState::Damaged) == 11011);
    unreadable = glass.bytes + name_at;
    CHECK(!clone_parts(&clump, names, name_at, reader).complete);
    unreadable = nullptr;
    CHECK(!clone_parts(&clump, names, 0, reader).complete && !clone_parts(nullptr, names, name_at, reader).complete);
}
static Matrix identity() { Matrix m{}; m.right[0] = m.up[1] = m.at[2] = 1; return m; }
static void hinges() {
    Matrix rest = identity(), stock = identity(), out{};
    rest.pos[0] = -0.9f; rest.pos[1] = 0.7f; stock.pos[0] = -1.f; stock.pos[1] = 0.6f;
    CHECK(!hinged_pose(stock, rest, out)); // closed
    const float a = 1.1f;
    stock.right[0] = stock.up[1] = std::cos(a); stock.right[1] = std::sin(a); stock.up[0] = -std::sin(a);
    stock.flags = 0x20003;
    CHECK(hinged_pose(stock, rest, out) && out.right[1] == stock.right[1] && out.up[0] == stock.up[0]);
    CHECK(out.pos[0] == rest.pos[0] && out.pos[1] == rest.pos[1] && out.flags == 0); // own hinge position
    stock.at[2] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!hinged_pose(stock, rest, out));
    CHECK(!hinged_pose(Matrix{}, rest, out)); // degenerate
}
struct Car {
    Clump clump;
    Atomic atomics[5];
    Frame frames[5];
    std::array<void*, carNodeCount> nodes{};
    Car() {
        const auto head = reinterpret_cast<std::uintptr_t>(&clump) + 8;
        put(clump, 8, reinterpret_cast<std::uintptr_t>(&atomics[0]) + 0x40);
        for (int i = 0; i < 5; ++i) {
            put(atomics[i], 0x02, std::uint8_t{4});
            put(atomics[i], 0x04, static_cast<void*>(&frames[i]));
            put(atomics[i], 0x40, i < 4 ? reinterpret_cast<std::uintptr_t>(&atomics[i + 1]) + 0x40 : head);
            put(atomics[i], id_at, std::uint16_t{0xFFFF});
            put(frames[i], 0x04, static_cast<void*>(nullptr));
        }
        nodes[12] = &frames[1]; nodes[16] = &frames[2]; nodes[5] = &frames[4];
    }
};
static void upgrades() {
    static Car car;
    auto scan = scan_upgrades(&car.clump, car.nodes, id_at, reader);
    CHECK(!scan.any && scan.bodyCount == 5 && scan.clump == &car.clump);
    put(car.atomics[1], id_at, std::uint16_t{1169}); // front bumper on the bumper frame: replaces it
    put(car.atomics[3], id_at, std::uint16_t{1138}); // spoiler on a frame of its own: added
    put(car.atomics[4], id_at, std::uint16_t{1073}); // wheel
    put(car.atomics[0], 0x02, std::uint8_t{0});      // a hidden damaged panel stays hidden
    scan = scan_upgrades(&car.clump, car.nodes, id_at, reader);
    CHECK(scan.any && scan.bodyCount == 1 && scan.body[0] == &car.atomics[2]);
    CHECK(scan.replaced[12] && scan.replaced[5] && !scan.replaced[16] && !scan.replaced[13]);
    put(car.atomics[2], id_at, std::uint16_t{1005}); // bonnet scoop never hides the bonnet
    CHECK(!scan_upgrades(&car.clump, car.nodes, id_at, reader).replaced[16]);
    // Anything unreadable, unterminated or uninitialised means nothing extra is drawn.
    unreadable = car.atomics[3].bytes + id_at;
    CHECK(!scan_upgrades(&car.clump, car.nodes, id_at, reader).any);
    unreadable = nullptr;
    CHECK(!scan_upgrades(&car.clump, car.nodes, 0xFFFFFFFF, reader).any && !scan_upgrades(nullptr, car.nodes, id_at, reader).any);
    put(car.atomics[4], 0x40, reinterpret_cast<std::uintptr_t>(&car.atomics[0]) + 0x40);
    CHECK(!scan_upgrades(&car.clump, car.nodes, id_at, reader).any);
}
static void stock_damage() {
    static Car car;
    static Frame child;
    car.nodes[9] = &car.frames[0];
    put(child, 0x04, static_cast<void*>(&car.frames[0]));
    put(car.atomics[1], 0x04, static_cast<void*>(&child)); // below the part
    put(car.atomics[0], id_at + 2, std::uint16_t{1});
    put(car.atomics[1], id_at + 2, std::uint16_t{2});
    const auto state = [&](bool ok, bool dam) {
        put(car.atomics[0], 0x02, static_cast<std::uint8_t>(ok ? 4 : 0));
        put(car.atomics[1], 0x02, static_cast<std::uint8_t>(dam ? 4 : 0));
        return scan_upgrades(&car.clump, car.nodes, id_at, reader).state;
    };
    CHECK(state(true, false)[9] == PartState::Intact && state(false, true)[9] == PartState::Damaged && state(false, false)[9] == PartState::Missing);
    CHECK(state(false, false)[16] == PartState::Intact && state(false, false)[8] == PartState::Intact); // unflagged or absent
    unreadable = car.atomics[4].bytes + id_at;
    CHECK(state(false, false)[9] == PartState::Intact);
    unreadable = nullptr;
}
int main() {
    parts();
    damage();
    stock_damage();
    hinges();
    upgrades();
    const auto kind = [](const char* text) { char name[32]{}; std::memcpy(name, text, std::strlen(text)); return car_texture(name); };
    const auto remap = [&](const char* text) { return kind(text) == CarTexture::PaintJob; };
    CHECK(kind("carplate") == CarTexture::PlateText && kind("CarPBack") == CarTexture::PlateBack && kind("carplate2") == CarTexture::Other && kind("light_plate") == CarTexture::Other);
    CHECK(remap("remapsultanbody256") && remap("#emapelegybody128") && remap("RemapX"));
    CHECK(!remap("vehiclegeneric256") && !remap("") && !remap("rema"));
    return finish("model_parts");
}
