// UnityCoreModels.asi: model-wide custom vehicles and weapons from the signed catalog that
// the launcher installed. Recognised game and SA-MP code only; visual only; no hotkeys, no script VM,
// no spawning. Any fault switches everything off for the session (stock look).
#include "geometry_swap.h"
#include "model_catalog.h"
#include "model_hosts.h"
#include "model_parts.h"
#include "model_status.h"
#include "native_vehicle_textures.h"
#include "native_visuals.hpp"
#include "native_weapon_assets.h"
#include <windows.h>
#include <psapi.h>
#include <shlobj.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>

namespace unity::models {
namespace {
using namespace gta_profile;
using namespace prototype;

template <class T> T fn(std::uint32_t address) noexcept { return reinterpret_cast<T>(static_cast<std::uintptr_t>(address)); }
bool read(const void* p, void* out, std::size_t size) noexcept {
    SIZE_T count{};
    return p && ReadProcessMemory(GetCurrentProcess(), p, out, size, &count) && count == size;
}
bool write(void* p, const void* in, std::size_t size) noexcept {
    SIZE_T count{};
    return p && WriteProcessMemory(GetCurrentProcess(), p, in, size, &count) && count == size;
}
template <class T> bool read_at(std::uintptr_t at, T& out) noexcept { return read(reinterpret_cast<void*>(at), &out, sizeof(out)); }
template <class T> bool field(const void* base, std::size_t offset, T& out) noexcept {
    return base && read_at(reinterpret_cast<std::uintptr_t>(base) + offset, out);
}

// --- Everything below is written by the worker before the tick is installed, then read only ---
constexpr std::uint32_t object_pool_pointer = 0xB7449C, get_object = 0x550050;
struct CodeSpan { std::uint32_t address{}; std::array<unsigned char, 16> disk{}; };
const HostPair* pair{};
std::uint32_t samp_base{}, chained{};
CodeSpan draw_site; // CALL RpClumpRender in CEntity::Render; a mod may chain into it, see entity_draw_callers
std::vector<CodeSpan> code, shine_code; // shine_code is optional: if an addon changed it, custom cars stay matte
std::filesystem::path catalog_root, status_file;
std::uint32_t revision{};
std::vector<CatalogModel> catalog;
AssetBytes generic_textures; // the game's own models\generic\vehicle.txd; may be empty
std::array<float, 612> wheel_scales{};

void report(std::string_view state, std::string_view reason, unsigned vehicles = 0, unsigned weapons = 0) noexcept {
    write_status(status_file, {state, reason, revision, vehicles, weapons, GetCurrentProcessId()});
}

// How far custom cars get, for .unity/cars.txt: "ready" alone does not show that one was drawn. Game thread only.
struct CarTrace {
    int pool{};                    // vehicle pool size, 0 unreadable
    std::array<unsigned, 4> marks{}; // cars with a replaced model in the last tick, by CarMark
    // Since the last report:
    unsigned other_caller{}, matched{}, too_fast{}, refused{}, drawn{};
    std::uintptr_t caller{};       // last call site that drew a custom car but is not accepted
    unsigned wheels{}, wheel_frames{}, expected{}; // of the last refused car
} trace;

// --- Pools (SDK CPool prefix, CEntity and CPed fields; identical in both images) ---
struct Pool { std::uint32_t pointer, getter; };
constexpr Pool pools[kindCount]{{vehiclePoolPointer, getVehicle}, {pedPoolPointer, getPed}, {object_pool_pointer, get_object}};
struct PoolPrefix { void* objects; unsigned char* flags; int size; };
bool pool_slots(void*, unsigned kind, std::span<unsigned char> flags, int& size) noexcept {
    void* pool{};
    PoolPrefix p{};
    const bool found = read_at(pools[kind].pointer, pool) && read(pool, &p, sizeof(p));
    if (kind == vehicleKind) trace.pool = found ? p.size : 0;
    if (!found || !p.objects || !p.flags || p.size <= 0 ||
        static_cast<std::size_t>(p.size) > flags.size() || !read(p.flags, flags.data(), static_cast<std::size_t>(p.size))) return false;
    size = p.size;
    return true;
}
void* pool_entity(void*, unsigned kind, std::uint32_t handle) noexcept {
    void* pool{};
    PoolPrefix p{};
    unsigned char flag{};
    if (!read_at(pools[kind].pointer, pool) || !read(pool, &p, sizeof(p)) || !p.objects || !p.flags || p.size <= 0 ||
        (handle >> 8) >= static_cast<unsigned>(p.size) || !read(p.flags + (handle >> 8), &flag, 1) || (flag & 0x80) || flag != (handle & 0xFF)) return nullptr;
    return fn<void* (__cdecl*)(int)>(pools[kind].getter)(static_cast<int>(handle));
}
// refresh() calls this only for slots that pool_slots() has just validated, so the prefix and flags are not read again.
void* pool_scan(void*, unsigned kind, std::uint32_t handle) noexcept {
    return fn<void* (__cdecl*)(int)>(pools[kind].getter)(static_cast<int>(handle));
}
int entity_model(void*, unsigned kind, void* entity) noexcept {
    std::int32_t weapon{};
    std::uint16_t model{};
    if (kind == heldWeaponKind) return field(entity, pedWeaponModel, weapon) ? weapon : -1;
    return field(entity, 0x22, model) ? model : -1;
}
void* entity_clump(void*, unsigned kind, void* entity) noexcept {
    void* clump{};
    return field(entity, kind == heldWeaponKind ? pedWeaponObject : 0x18u, clump) ? clump : nullptr;
}

// Keep unmarked weapons in the table so live geometry can be restored on a variant change.
PistolMarks pistol_marks;
bool entity_wanted(void*, unsigned kind, void* entity) noexcept {
    if (kind != vehicleKind) return true;
    const auto mark = car_mark(samp_base, entity, read);
    ++trace.marks[static_cast<std::size_t>(mark)];
    return mark == CarMark::Marked;
}


// --- Weapon geometry ---
void* geometry_of(void* atomic) noexcept { void* g{}; return field(atomic, atomicGeometry, g) ? g : nullptr; }
void* body_atomic(void* clump) noexcept {
    const auto head = reinterpret_cast<std::uintptr_t>(clump) + clumpAtomicList;
    std::uintptr_t link{};
    void* best{};
    std::int32_t most = 0;
    if (!clump || !read_at(head, link)) return nullptr;
    for (unsigned n = 0; link && link != head && n < maxCloneAtomics; ++n) {
        auto* atomic = reinterpret_cast<void*>(link - atomicClumpLink);
        std::int32_t triangles{};
        if (field(geometry_of(atomic), 0x10, triangles) && triangles > most) { most = triangles; best = atomic; }
        if (!read_at(link, link)) break;
    }
    return best;
}
GeometryOps geometry_ops() noexcept {
    return {body_atomic, geometry_of,
        [](void* atomic, void* g) noexcept { fn<void* (__cdecl*)(void*, void*, int)>(pair->set_geometry)(atomic, g, 0); },
        [](void* g) noexcept { fn<void (__cdecl*)(void*)>(pair->geometry_add_ref)(g); },
        [](void* g) noexcept { fn<void (__cdecl*)(void*)>(pair->geometry_release)(g); }};
}

// --- RenderWare and asset preparation ---
void* clump_frame(void* clump) noexcept {
    struct Object { unsigned char type, subtype, flags, private_flags; void* parent; } object{};
    return read(clump, &object, sizeof(object)) && object.type == 2 ? object.parent : nullptr;
}
NativeOps native_ops(const HostProfile& h) noexcept {
    return {{fn<decltype(RenderWareApi::open)>(h.streamOpen), fn<decltype(RenderWareApi::close)>(h.streamClose),
        fn<decltype(RenderWareApi::find)>(h.streamFind), fn<decltype(RenderWareApi::read_dictionary)>(h.readDictionary),
        fn<decltype(RenderWareApi::current_dictionary)>(h.currentDictionary), fn<decltype(RenderWareApi::set_dictionary)>(h.setDictionary),
        fn<decltype(RenderWareApi::destroy_dictionary)>(h.destroyDictionary), fn<decltype(RenderWareApi::read_clump)>(h.readClump),
        fn<decltype(RenderWareApi::destroy_clump)>(h.destroyClump)}, fn<decltype(NativeOps::cloneClump)>(h.cloneClump),
        clump_frame, fn<decltype(NativeOps::ltm)>(h.frameLtm), fn<decltype(NativeOps::transform)>(h.frameTransform),
        fn<decltype(NativeOps::update)>(h.frameUpdate)};
}
const char* prepare_vehicle(const std::filesystem::path& root, const VehicleAsset& asset, NativeAssetData& data) noexcept {
    if (const auto* reason = prepare_car_asset(root, asset, data)) return reason;
    if (const auto* reason = prepare_vehicle_visual(data, wheel_scales[static_cast<std::size_t>(asset.base_model)])) return reason;
    // Missing shared textures only degrade the look: a failed merge keeps the data unchanged.
    if (!generic_textures.empty()) merge_generic_textures(data, generic_textures);
    return nullptr;
}
const char* prepare_weapon(const std::filesystem::path& root, const VehicleAsset& asset, NativeAssetData& data) noexcept {
    return prepare_weapon_asset(root, asset, data);
}

// --- Game-thread state: created on the first tick, never destroyed ---
struct OwnGun { int held{}; unsigned custom{}; PistolMarks::Own slot{}; bool operator==(const OwnGun&) const = default; };
struct Runtime final : ModelMatch {
    struct Car { int base{}; void* clone{}; unsigned wheels{}; CarParts parts; CloneParts atomics; void* plate_back{}; };
    DWORD thread = GetCurrentThreadId();
    AssetRegistry registry;
    ResidentBackend cars, guns;
    LocalResolver resolver; // the router needs these two; model matching bypasses them
    VisualSystem visuals;
    FixedCloneSet car_clones, gun_clones;
    DrawRouter router;
    ModelTable table{PoolReader{pool_slots, pool_entity, pool_scan, entity_model, entity_clump, nullptr, entity_wanted}};
    GeometrySwap swap{geometry_ops()};
    std::vector<int> car_models, gun_models;
    std::vector<Car> car_info;
    std::vector<std::pair<int, void*>> gun_geometry;
    ColourTable colours;
    StockUpgrades upgrades; // of the car being drawn: set by present_clone, used by draw_upgrades
    unsigned ticks{}, unknown_draw_ticks{};
    std::array<unsigned char, 16> seen_draw_site{};
    unsigned trace_ticks{}, trace_stages{};
    bool cars_missing{};
    OwnGun own_gun{};
    unsigned own_gun_lines{};
    std::size_t loaded{};
    bool ready{};
    std::string skipped;

    Runtime() : cars(native_ops(*pair->profile), thread, catalog_root, prepare_vehicle), guns(native_ops(*pair->profile), thread, catalog_root, prepare_weapon),
        resolver({}, thread), visuals(resolver, cars, registry), router(resolver, cars, visuals, thread) {
        router.configure({drawCaller, drawCaller}, &car_clones);
        router.matchModels(this);
    }
    void* match(void* stock, std::uint16_t& id) noexcept override {
        int base{};
        auto* entity = table.match(vehicleKind, stock, base);
        id = static_cast<std::uint16_t>(base);
        if (entity) ++trace.matched;
        return entity;
    }
};
Runtime* runtime{};
SessionDispatch dispatch;
std::atomic<DWORD> owner_thread{};
std::atomic<Render> gateway{};
std::atomic<unsigned> active_draws{};
std::array<unsigned char, 8> patched{};
bool patch_uncertain{}, faulted{}, restored{};

void* __cdecl hooked(void* clump) {
    const auto original = gateway.load();
    if (!original) return clump;
    if (owner_thread.load() != GetCurrentThreadId()) return original(clump);
    ++active_draws;
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    int base{};
    if (runtime && runtime->ready && !runtime->router.drawing() && !runtime->router.accepts(caller) && runtime->table.match(vehicleKind, clump, base)) {
        ++trace.other_caller;
        trace.caller = caller;
    }
    auto* result = dispatch.draw(clump, caller, original);
    --active_draws;
    return result;
}

// --- Per-draw paint and wheels of a shared clone; every write is undone right after the draw ---
bool capture_rest(WheelRest& rest, void* entity) noexcept {
    for (const int node : {carWheelRF, carWheelRB, carWheelLF, carWheelLB}) {
        void* frame{};
        Matrix m{};
        rest.known[node] = field(entity, automobileCarNodes + 4u * node, frame) && field(frame, frameModelling, m) && std::isfinite(m.pos[2]);
        rest.z[node] = m.pos[2];
        if (!rest.known[node]) return false;
    }
    return true;
}
bool speeds_below(void* entity, float move_limit, float turn_limit) noexcept {
    float move[3]{}, turn[3]{};
    if (!field(entity, physicalMoveSpeed, move) || !field(entity, physicalTurnSpeed, turn)) return false;
    for (int i = 0; i < 3; ++i)
        if (!(std::fabs(move[i]) <= move_limit) || !(std::fabs(turn[i]) <= turn_limit)) return false; // NaN fails too
    return true;
}
bool stationary(void* entity) noexcept { return speeds_below(entity, 0.001f, 0.001f); }
bool __cdecl eligible(void* entity, void*) noexcept {
    const bool ok = speeds_below(entity, 5.f, 1.f);
    if (!ok) ++trace.too_fast;
    return ok;
}

struct PresentContext {
    void* entity;
    PresentationState* state;
    WheelRest rest;
    float scale;
    bool coloured;
    std::uint8_t paint[2][4];
    std::array<bool, 8> mirrored;
    const Runtime::Car* car;
    void* remap; // paint job texture, or null
    void* plate; // number plate texture, or null
};
// Paint job and number plate of this car.
bool remap_material(PresentContext& c, std::uint8_t* material) noexcept {
    auto& state = *c.state;
    void* texture{};
    char name[32]{};
    if (state.textureCount >= state.textures.size() || !field(material, materialTexture, texture) || !field(texture, textureName, name)) return true;
    const auto kind = car_texture(name);
    void* const wanted = kind == CarTexture::PaintJob ? c.remap : kind == CarTexture::PlateText ? c.plate :
        kind == CarTexture::PlateBack ? c.car->plate_back : nullptr;
    if (!wanted || wanted == texture) return true;
    state.textures[state.textureCount++] = {material, texture};
    if (write(material + materialTexture, &wanted, sizeof(wanted))) return true;
    --state.textureCount;
    return false;
}
// Hides a clone part that a tuning component replaced, that fell off or that is in the other damage state.
bool hide_part(PresentContext& c, std::uintptr_t atomic, float lateral, const void* dummy) noexcept {
    auto& state = *c.state;
    if (state.hiddenCount >= state.hidden.size()) return true;
    void* frame{};
    Matrix rest{};
    unsigned node = 0;
    if (lateral != 0.f) node = field(dummy, frameModelling, rest) ? static_cast<unsigned>(wheelNode(rest)) : 0;
    else if (read_at(atomic + 0x04, frame)) node = part_of(c.car->parts, frame, read);
    std::uint8_t flags{};
    const auto& stock = runtime->upgrades;
    if (!node || !(stock.replaced[node] || part_hidden(c.car->atomics, reinterpret_cast<const void*>(atomic), stock.state)) || !read_at(atomic + 0x02, flags) || !(flags & atomicVisible)) return true;
    auto* object = reinterpret_cast<std::uint8_t*>(atomic);
    const auto hidden = static_cast<std::uint8_t>(flags & ~atomicVisible);
    state.hidden[state.hiddenCount++] = {object, flags};
    if (write(object + 0x02, &hidden, 1)) return true;
    --state.hiddenCount;
    return false;
}
// Opens the doors, bonnet and boot of the clone as far as those of the stock car.
bool pose_hinged(PresentContext& c, const std::array<void*, carNodeCount>& nodes) noexcept {
    auto& state = *c.state;
    for (const auto node : hingedNodes) {
        auto* frame = c.car->parts.frame[node];
        Matrix stock{}, rest{}, pose{};
        if (!frame || state.frameCount >= state.frames.size() || !field(nodes[node], frameModelling, stock) ||
            !field(frame, frameModelling, rest) || !hinged_pose(stock, rest, pose)) continue;
        auto& entry = state.frames[state.frameCount++];
        entry.frame = frame;
        entry.saved = rest;
        if (!runtime->cars.ops().transform(frame, &pose, 0)) return false;
    }
    return true;
}
bool paint_atomic(PresentContext& c, std::uintptr_t atomic) noexcept {
    auto& state = *c.state;
    void* geometry{};
    void** materials{};
    std::int32_t count{};
    if (!read_at(atomic + atomicGeometry, geometry) || !field(geometry, geometryMaterials, materials) ||
        !field(geometry, geometryMaterials + 4, count) || !materials || count <= 0 || count > 64) return true;
    for (std::int32_t i = 0; i < count; ++i) {
        std::uint8_t* material{};
        std::uint8_t colour[4]{};
        if (!read(materials + i, &material, sizeof(material)) || !field(material, materialColour, colour)) continue;
        if (!remap_material(c, material)) return false;
        if (!c.coloured) continue;
        const int slot = paintSlot(colour);
        if (!slot || state.colourCount >= state.colours.size()) continue;
        auto& entry = state.colours[state.colourCount]; // a painted material no longer has a placeholder colour, so never twice
        entry.material = material;
        std::memcpy(entry.saved, colour, 4);
        const std::uint8_t value[4]{c.paint[slot - 1][0], c.paint[slot - 1][1], c.paint[slot - 1][2], colour[3]};
        ++state.colourCount;
        if (!write(material + materialColour, value, 4)) { --state.colourCount; return false; }
    }
    return true;
}
bool __cdecl present_atomic(void* opaque, std::uintptr_t atomic, float lateral, void* dummy) noexcept {
    auto& c = *static_cast<PresentContext*>(opaque);
    auto& state = *c.state;
    if (!paint_atomic(c, atomic) || !hide_part(c, atomic, lateral, dummy)) return false;
    // Mirror the stock wheel onto the clone dummy above this wheel frame. A wheel that cannot
    // be mirrored is simply not counted in state.wheels.
    Matrix rest{}, stock_wheel{}, pose{};
    void* stock_frame{};
    if (lateral == 0.f || state.frameCount >= state.frames.size() || !field(dummy, frameModelling, rest)) return true;
    const int node = wheelNode(rest);
    if (!node || c.mirrored[node] || !field(c.entity, automobileCarNodes + 4u * node, stock_frame) || !field(stock_frame, frameModelling, stock_wheel)) return true;
    const float travel = c.rest.captured && c.rest.known[node] ? stock_wheel.pos[2] - c.rest.z[node] : 0.f;
    if (!mirroredWheel(stock_wheel, rest, lateral, c.scale, travel, pose)) return true;
    auto& entry = state.frames[state.frameCount++];
    entry.frame = dummy;
    entry.saved = rest;
    if (!runtime->cars.ops().transform(dummy, &pose, 0)) return false;
    c.mirrored[node] = true;
    ++state.wheels;
    return true;
}
bool __cdecl present_clone(void* entity, void* clone, PresentationState& state) noexcept {
    const auto info = std::find_if(runtime->car_info.begin(), runtime->car_info.end(), [&](const auto& i) { return i.clone == clone; });
    if (info == runtime->car_info.end()) return false;
    PresentContext c{entity, &state, {}, wheel_scales[static_cast<std::size_t>(info->base)], false, {}, {}, &*info, nullptr, nullptr};
    void* stock{};
    std::array<void*, carNodeCount> nodes{};
    std::uint32_t id_offset{};
    runtime->upgrades = {};
    if (field(entity, 0x18, stock) && field(entity, automobileCarNodes, nodes) && read_at(atomicIdOffset, id_offset))
        runtime->upgrades = scan_upgrades(stock, nodes, id_offset, read);
    else nodes = {};
    if (!field(entity, vehicleRemapTexture, c.remap)) c.remap = nullptr;
    void* model{};
    void* plate_material{};
    if (!read_at(modelInfos + 4u * static_cast<unsigned>(info->base), model) || !field(model, modelPlateMaterial, plate_material) ||
        !field(plate_material, materialTexture, c.plate)) c.plate = nullptr;
    std::uint8_t index[2]{};
    const auto& table = runtime->colours;
    c.coloured = field(entity, vehiclePrimaryColour, index) && index[0] < table.count && index[1] < table.count &&
        read_at(table.address + 4u * index[0], c.paint[0]) && read_at(table.address + 4u * index[1], c.paint[1]);
    runtime->table.each(vehicleKind, [&](const ModelEntry& e) { if (e.entity == entity) c.rest = e.rest; });
    state.expectedWheels = info->wheels;
    const auto scan = scanClone(clone, c.scale, read, present_atomic, &c);
    if (scan.aborted || !scan.walked || !pose_hinged(c, nodes)) return false;
    state.wheelFrames = scan.found;
    state.discoveryIncomplete = !scan.framesReadable;
    return presentationComplete(stationary(entity), {state.expectedWheels, state.wheelFrames, state.wheels, state.discoveryIncomplete});
}
bool __cdecl traced_present(void* entity, void* clone, PresentationState& state) noexcept {
    const bool ok = present_clone(entity, clone, state);
    ++(ok ? trace.drawn : trace.refused);
    if (!ok) { trace.wheels = state.wheels; trace.wheel_frames = state.wheelFrames; trace.expected = state.expectedWheels; }
    return ok;
}
bool __cdecl restore_clone(const PresentationState& state) noexcept {
    bool ok = true;
    for (unsigned i = state.frameCount; i-- > 0;) ok = runtime->cars.ops().transform(state.frames[i].frame, &state.frames[i].saved, 0) && ok;
    for (unsigned i = state.colourCount; i-- > 0;)
        ok = write(static_cast<std::uint8_t*>(state.colours[i].material) + materialColour, state.colours[i].saved, 4) && ok;
    for (unsigned i = state.textureCount; i-- > 0;)
        ok = write(static_cast<std::uint8_t*>(state.textures[i].material) + materialTexture, &state.textures[i].saved, sizeof(void*)) && ok;
    for (unsigned i = state.hiddenCount; i-- > 0;)
        ok = write(static_cast<std::uint8_t*>(state.hidden[i].atomic) + 0x02, &state.hidden[i].flags, 1) && ok;
    return ok;
}
// Draws only the tuning components of the stock car: its other visible atomics are hidden for this one call.
bool __cdecl draw_upgrades(void*, void* stock, Render original) noexcept {
    const auto& upgrades = runtime->upgrades;
    if (!upgrades.any || upgrades.clump != stock) return true;
    std::array<std::uint8_t, StockUpgrades::capacity> saved{};
    std::size_t hidden = 0;
    bool ok = true;
    for (; hidden < upgrades.bodyCount; ++hidden) {
        auto* flags = static_cast<std::uint8_t*>(upgrades.body[hidden]) + 0x02;
        if (!read(flags, &saved[hidden], 1)) { ok = false; break; }
        const auto value = static_cast<std::uint8_t>(saved[hidden] & ~atomicVisible);
        if (!write(flags, &value, 1)) { ok = false; break; }
    }
    if (ok) original(stock);
    while (hidden-- > 0) ok = write(static_cast<std::uint8_t*>(upgrades.body[hidden]) + 0x02, &saved[hidden], 1) && ok;
    return ok;
}

// --- Shared RpClumpRender gateway ---
std::uint32_t entry_address() noexcept { return pair->profile->clumpRender; }
bool exchange_word(std::uint32_t address, const std::array<unsigned char, 8>& expected, const std::array<unsigned char, 8>& desired, bool& exchanged) noexcept {
    LONG64 from{}, to{};
    std::memcpy(&from, expected.data(), 8);
    std::memcpy(&to, desired.data(), 8);
    auto* word = fn<void*>(address);
    DWORD old{}, ignored{};
    exchanged = false;
    if (!VirtualProtect(word, 8, PAGE_EXECUTE_READWRITE, &old)) return true; // nothing changed
    exchanged = InterlockedCompareExchange64(static_cast<volatile LONG64*>(word), to, from) == from;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), word, 8) != FALSE;
    return VirtualProtect(word, 8, old, &ignored) && flushed;
}
// Address of the first used function another mod changed in memory; 0 when all are original.
std::uint32_t changed_code(const std::vector<CodeSpan>& spans = code) noexcept {
    std::array<unsigned char, 16> live{};
    for (const auto& s : spans) if (!read_at(s.address, live) || live != s.disk) return s.address;
    return 0;
}
bool code_original(const std::vector<CodeSpan>& spans = code) noexcept { return !changed_code(spans); }
std::string at_address(const char* reason, std::uint32_t address) {
    char text[80];
    std::snprintf(text, sizeof(text), "%s_0x%X", reason, address);
    return text;
}
// File name of the module that holds address, optionally with the offset in it; empty outside every module.
std::string module_at(std::uint32_t address, bool offset = false) {
    HMODULE module{};
    wchar_t path[MAX_PATH]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, fn<LPCWSTR>(address), &module)) return {};
    const auto length = GetModuleFileNameW(module, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return {};
    const auto* slash = wcsrchr(path, L'\\');
    std::string text;
    for (const auto* c = slash ? slash + 1 : path; *c; ++c) text += *c > 0x20 && *c < 0x7F ? static_cast<char>(*c) : '_';
    if (offset) {
        char rva[16];
        std::snprintf(rva, sizeof(rva), "+0x%X", static_cast<unsigned>(address - reinterpret_cast<std::uintptr_t>(module)));
        text += rva;
    }
    return text;
}
// at_address plus the file name of the module the changed code jumps to, so a player can find the mod.
std::string changed_by(const char* reason, std::uint32_t address) {
    auto text = at_address(reason, address);
    std::array<unsigned char, 5> live{};
    if (!read_at(address, live) || (live[0] != 0xE9 && live[0] != 0xE8)) return text;
    std::uint32_t offset{};
    std::memcpy(&offset, live.data() + 1, 4);
    const auto module = module_at(address + 5 + offset);
    return module.empty() ? text : text + "_by_" + module;
}
bool install_entry(void*, bool& patched_now) noexcept {
    patched_now = false;
    std::array<unsigned char, 8> live{};
    if (!code_original() || !read_at(entry_address(), live) || live != originalEntry) return false;
    const auto target = reinterpret_cast<std::uintptr_t>(&hooked);
    const auto encoded = gatewayPatch(target, entry_address());
    if (gatewayTarget(encoded, entry_address()) != target) return false;
    // Trampoline: the 7 displaced bytes, then JMP entry+7. Kept until process exit.
    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!trampoline) return false;
    std::memcpy(trampoline, originalEntry.data(), 7);
    trampoline[7] = 0xE9;
    const auto delta = static_cast<std::uint32_t>(entry_address() + 7 - (reinterpret_cast<std::uintptr_t>(trampoline) + 12));
    std::memcpy(trampoline + 8, &delta, 4);
    DWORD old{};
    if (!VirtualProtect(trampoline, 16, PAGE_EXECUTE_READ, &old) || !FlushInstructionCache(GetCurrentProcess(), trampoline, 16)) return false;
    gateway.store(reinterpret_cast<Render>(trampoline));
    patched = encoded;
    if (!exchange_word(entry_address(), originalEntry, patched, patched_now)) patch_uncertain = true;
    return patched_now && !patch_uncertain;
}
bool entry_intact(void*) noexcept {
    std::array<unsigned char, 8> live{};
    return !patch_uncertain && gateway.load() && read_at(entry_address(), live) && live == patched;
}
SessionLifecycle lifecycle(dispatch, GatewayOps{nullptr, install_entry,
    [](void*) noexcept { return false; }, // the entry is never restored while the game runs
    entry_intact, [](void*) noexcept { return patch_uncertain; }});

// --- Game tick ---
void fail(std::string_view reason) noexcept {
    if (faulted) return;
    faulted = true;
    dispatch.routeNone();
    report("faulted", reason);
}
void load_next(Runtime& r) {
    const auto& model = catalog[r.loaded++];
    const int base = model.asset.base_model;
    const auto id = static_cast<std::uint16_t>(base);
    const char* reason{};
    if (model.kind == integration::AssetKind::Vehicle) {
        reason = r.car_clones.load(r.cars, id, model.asset);
        if (!reason) {
            auto* clone = r.cars.clump(*r.car_clones.drawSelection(id));
            const auto scan = scanClone(clone, wheel_scales[static_cast<std::size_t>(base)], read);
            if (scan.walked && scan.framesReadable) {
                // Before the first draw, which fixes the vertex data to the pipeline.
                if (code_original(shine_code)) fn<void* (__cdecl*)(void*)>(carShineSetup)(clone);
                std::uint32_t name_offset{};
                read_at(frameNameOffset, name_offset);
                Runtime::Car car{base, clone, scan.found, find_parts(clone, name_offset, read)};
                car.atomics = clone_parts(clone, car.parts, name_offset, read);
                std::int16_t town{};
                read_at(plateTown, town);
                read_at(plateBacks + 4u * (town == 1 ? 2u : town == 3 || town == 4 ? 1u : 0u), car.plate_back);
                if (car.atomics.complete) { // otherwise intact and damaged parts would be drawn together
                    r.car_info.push_back(car);
                    r.car_models.push_back(base);
                } else reason = "part_scan_failed";
            } else reason = "wheel_scan_failed";
        }
    } else {
        reason = r.gun_clones.load(r.guns, id, model.asset);
        if (!reason) {
            auto* geometry = geometry_of(body_atomic(r.guns.clump(*r.gun_clones.drawSelection(id))));
            if (geometry) {
                r.gun_geometry.emplace_back(base, geometry);
                r.gun_models.push_back(base);
            } else reason = "weapon_geometry_missing";
        }
    }
    // One unusable model stays stock; the others still work.
    if (reason) r.skipped += (r.skipped.empty() ? "skipped " : ", ") + model.asset.asset_id + ": " + reason;
    if (!r.cars.healthy() || !r.guns.healthy()) fail("native_cleanup_failed");
}
void start(Runtime& r) noexcept {
    if (r.car_models.empty() && r.gun_models.empty()) return fail("no_usable_models");
    if (!r.car_models.empty()) {
        if (!dispatch.attach(Session::Vehicle, r.router) || lifecycle.acquire() == GatewayAcquire::Failed) {
            const auto changed = changed_code();
            return fail(changed ? changed_by("game_code_changed", changed) : "draw_gateway_failed");
        }
        r.router.enable(eligible, traced_present, restore_clone, draw_upgrades);
        if (!lifecycle.enable(Session::Vehicle)) return fail("draw_routing_failed");
    }
    r.ready = true;
    report("ready", r.skipped, static_cast<unsigned>(r.car_models.size()), static_cast<unsigned>(r.gun_models.size()));
}
// Every 300 ticks; writes only when a stage starts or stops being reached.
void report_cars(Runtime& r) {
    if (++r.trace_ticks < 300) return;
    r.trace_ticks = 0;
    const auto& t = trace;
    unsigned stages = t.pool > 0 ? 1 : 0, bit = 2;
    // Guns of a replaced model: in a hand, as an object, marked by the server, and shown as the custom model now.
    const auto held = static_cast<unsigned>(r.table.count(heldWeaponKind)), objects = static_cast<unsigned>(r.table.count(objectKind));
    const auto gun_marks = static_cast<unsigned>(pistol_marks.count), guns = r.swap.counters().active;
    for (const auto n : {t.marks[0], t.marks[1], t.marks[2], t.marks[3], t.other_caller, t.matched, t.too_fast, t.refused, t.drawn, held, objects, gun_marks, guns}) { if (n) stages |= bit; bit <<= 1; }
    if (stages != r.trace_stages) {
        r.trace_stages = stages;
        std::ofstream out(status_file.parent_path() / L"cars.txt", std::ios::trunc);
        out << "pool=" << t.pool << " no_samp_pool=" << t.marks[0] << " unknown=" << t.marks[1] << " unmarked=" << t.marks[2] << " marked=" << t.marks[3]
            << " matched=" << t.matched << " drawn=" << t.drawn << " too_fast=" << t.too_fast << " refused=" << t.refused
            << " wheels=" << t.wheels << "/" << t.wheel_frames << "/" << t.expected << " other_caller=" << t.other_caller;
        if (t.other_caller) out << " at " << module_at(static_cast<std::uint32_t>(t.caller), true);
        out << "\nguns: held=" << held << " objects=" << objects << " marked=" << gun_marks << " custom=" << guns << "\n";
        const bool missing = t.marks[3] && !t.drawn && (t.other_caller || t.refused);
        if (missing != r.cars_missing) {
            r.cars_missing = missing;
            report("ready", missing ? std::string_view("cars_not_drawn") : std::string_view(r.skipped), static_cast<unsigned>(r.car_models.size()), static_cast<unsigned>(r.gun_models.size()));
        }
    }
    trace = {};
}
// Every change of the player's own pistol: what the server attached to slot 5 and what is shown. At most 200 lines.
void trace_own_gun(Runtime& r) {
    const auto& own = pistol_marks.own;
    int held{};
    if (own.ped) field(reinterpret_cast<void*>(static_cast<std::uintptr_t>(own.ped)), pedWeaponModel, held);
    const OwnGun now{held, r.swap.counters().active, own};
    if (r.own_gun_lines >= 200 || (r.own_gun_lines && now == r.own_gun)) return;
    r.own_gun = now;
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char line[200]{};
    std::snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u held=%d slot5=%u model=%u scale=%.4f/%.4f/%.4f custom=%u\n", t.wHour, t.wMinute, t.wSecond,
        t.wMilliseconds, held, own.active, own.model, own.scale[0], own.scale[1], own.scale[2], now.custom);
    std::ofstream(status_file.parent_path() / L"guns.txt", r.own_gun_lines++ ? std::ios::app : std::ios::trunc) << line;
}
void sync_weapons(Runtime& r, bool wanted) noexcept {
    r.table.refresh(heldWeaponKind, r.gun_models);
    r.table.refresh(objectKind, r.gun_models);
    if (wanted && (r.table.count(heldWeaponKind) || r.table.count(objectKind))) pistol_marks.refresh(samp_base, read);
    else pistol_marks.own = {};
    r.swap.sync(r.table, r.gun_geometry, wanted, [](unsigned kind, const void* entity, int model) noexcept {
        return model != 348 || pistol_marks.contains(entity, kind == heldWeaponKind);
    });
}
// Mods may hook the entity draw at any time, also after this module started. While the hook is not recognised no
// custom car is drawn; it must stay that way for 300 ticks to count, because a mod writes its patch in steps.
bool follow_draw_site(Runtime& r) {
    std::array<unsigned char, 16> live{};
    if (!read_at(draw_site.address, live)) return false;
    if (live != r.seen_draw_site || r.unknown_draw_ticks) {
        const auto callers = entity_draw_callers(draw_site.disk, entry_address(), read);
        r.router.configure(callers, &r.car_clones);
        r.seen_draw_site = live;
        r.unknown_draw_ticks = callers[0] ? 0 : r.unknown_draw_ticks + 1;
    }
    if (r.unknown_draw_ticks >= 300) fail(changed_by("game_code_changed", draw_site.address));
    return !r.unknown_draw_ticks;
}
void tick() {
    if (!runtime) {
        runtime = new Runtime;
        owner_thread.store(runtime->thread);
        if (const auto changed = changed_code()) return fail(changed_by("game_code_changed", changed));
    }
    auto& r = *runtime;
    if (GetCurrentThreadId() != r.thread || active_draws.load()) return;
    const bool draws_known = follow_draw_site(r);
    if (faulted) return;
    if (!r.ready) {
        if (++r.ticks < 300) return; // let the game settle; then one model per tick
        if (r.loaded < catalog.size()) load_next(r);
        else if (draws_known) start(r);
        return;
    }
    if (lifecycle.installed() && !entry_intact(nullptr)) return fail(changed_by("draw_gateway_overwritten", entry_address()));
    if (r.router.faults() || dispatch.sharedFault()) return fail("draw_undo_failed");
    if (!r.gun_models.empty() && !geometry_functions_original(*pair, read)) return fail("geometry_code_changed");
    r.colours = vehicle_colours(samp_base, read);
    trace.marks = {};
    r.table.refresh(vehicleKind, r.car_models);
    report_cars(r);
    r.table.each(vehicleKind, [](ModelEntry& e) {
        // Suspension reference: captured once the car has rested for about a second.
        if (e.rest.captured) return;
        e.rest.still = stationary(e.entity) ? e.rest.still + 1 : 0;
        if (e.rest.still >= 60) e.rest.captured = capture_rest(e.rest, e.entity);
    });
    sync_weapons(r, true);
    trace_own_gun(r);
}
void __cdecl game_tick() noexcept {
    fn<void (__cdecl*)()>(chained)();
    if (faulted) {
        if (restored) return;
        restored = true; // one attempt to give stock weapons back
        __try {
            if (runtime && runtime->ready && geometry_functions_original(*pair, read)) sync_weapons(*runtime, false);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        return;
    }
    __try { tick(); } __except (EXCEPTION_EXECUTE_HANDLER) { fail("tick_exception"); }
}

// --- Worker: files, hashes and host approval; never touches engine objects ---
AssetBytes file_bytes(const std::filesystem::path& path, std::streamoff limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file ? static_cast<std::streamoff>(file.tellg()) : std::streamoff{-1};
    if (size <= 0 || size > limit) return {};
    AssetBytes bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) return {};
    return bytes;
}
constexpr std::streamoff module_limit = 64 * 1024 * 1024;
std::filesystem::path module_path(HMODULE module) {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    return length && length < path.size() ? std::filesystem::path(path.substr(0, length)) : std::filesystem::path{};
}
// On-disk bytes of every function and call site that is used; live code must stay equal.
bool capture_code(const AssetBytes& exe) {
    std::vector<std::uint32_t> addresses{getVehicle, getPed, get_object, pair->set_geometry, pair->geometry_add_ref, pair->geometry_release};
    for (const auto address : functions(*pair->profile)) addresses.push_back(address);
    const auto required = addresses.size();
    addresses.insert(addresses.end(), carShineCode.begin(), carShineCode.end());
    draw_site.address = entityDrawCall;
    if (!image_bytes(exe, entityDrawCall, draw_site.disk)) return false;
    code.clear();
    shine_code.clear();
    for (const auto address : addresses) {
        CodeSpan span{address, {}};
        if (!image_bytes(exe, address, span.disk)) return false;
        (code.size() < required ? code : shine_code).push_back(span);
    }
    return true;
}
// Wheel scale per car from the game's own vehicles.ide (field 13 of a cars line).
void read_wheel_scales(const std::filesystem::path& ide) {
    std::ifstream in(ide);
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> f(1);
        for (const char c : line) {
            if (c == '#') break;
            if (c == ',') f.emplace_back(); else if (c != ' ' && c != '\t' && c != '\r') f.back() += c;
        }
        if (f.size() < 14) continue;
        try {
            const auto id = std::stoul(f[0]);
            if (id >= 400 && id < wheel_scales.size()) wheel_scales[id] = std::stof(f[12]);
        } catch (...) {}
    }
}
bool public_key(std::array<std::uint8_t, uc::security::kPublicKeyBlobSize>& key) noexcept {
    constexpr std::string_view hex = UNITYCORE_CATALOG_PUBLIC_KEY;
    static_assert(hex.size() == 2 * std::tuple_size_v<std::remove_reference_t<decltype(key)>>);
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (std::size_t i = 0; i < key.size(); ++i) {
        const int high = digit(hex[2 * i]), low = digit(hex[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        key[i] = static_cast<std::uint8_t>(high << 4 | low);
    }
    return true;
}
bool install_tick(const std::array<unsigned char, 8>& snapshot) noexcept {
    bool exchanged = false;
    const auto desired = call_bytes(snapshot, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&game_tick)));
    return exchange_word(call_word, snapshot, desired, exchanged) && exchanged;
}
void run() {
    // Only the launcher-started open.mp process and its children inherit this value.
    wchar_t launchDirectory[MAX_PATH]{};
    const auto size = GetEnvironmentVariableW(L"UNITY_MODELS_GAME_DIR", launchDirectory, MAX_PATH);
    if (!size || size >= MAX_PATH) return;
    SetEnvironmentVariableW(L"UNITY_MODELS_GAME_DIR", nullptr);
    const auto exe_path = module_path(nullptr);
    // Compares the folders themselves: junctions, short names and other spellings are the same place.
    std::error_code compared;
    if (!std::filesystem::equivalent(launchDirectory, exe_path.parent_path(), compared) || compared) return;
    const auto folder = exe_path.parent_path() / L".unity";
    status_file = folder / L"status.json";
    catalog_root = folder / L"models";
    // Tells the launcher that GTA did load this module, before anything can go wrong.
    std::string waiting = "loading_catalog";
    report("starting", waiting);
    std::array<std::uint8_t, uc::security::kPublicKeyBlobSize> key{};
    if (!public_key(key)) return report("catalog_invalid", "public_key_invalid");
    if (const std::string_view reason = [&] { const auto* r = load_catalog(catalog_root, key, revision, catalog, folder); return r ? r : ""; }(); !reason.empty())
        return report(reason == "catalog_missing" ? "catalog_missing" : "catalog_invalid", reason);


    const auto exe = file_bytes(exe_path, module_limit);

    const auto game = exe_path.parent_path();
    read_wheel_scales(game / L"data" / L"vehicles.ide");
    generic_textures = file_bytes(game / L"models" / L"generic" / L"vehicle.txd", 8 * 1024 * 1024);

    HMODULE samp{};
    const auto wait_for = [&waiting](std::string reason) {
        if (reason == waiting) return;
        waiting = std::move(reason);
        report("starting", waiting);
    };
    wait_for("samp_not_loaded");
    for (int attempt = 0; attempt < 3000; ++attempt, Sleep(100)) { // five minutes
        if (!samp) {
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"samp.dll", &samp)) continue;
            const auto match = match_host(exe, file_bytes(module_path(samp), module_limit));
            if (!match.pair) return report("host_unsupported", match.address ? at_address(match.reason, match.address) : match.reason);
            if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != image_base) return report("host_unsupported", "game_relocated");
            pair = match.pair;
            if (!capture_code(exe)) return report("host_unsupported", "game_file_unreadable");
        }
        samp_base = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(samp));
        std::array<unsigned char, 8> snapshot{};
        void* engine{};
        if (const auto changed = changed_code()) { wait_for(changed_by("game_code_changed", changed)); continue; }
        if (!read_at(engineInstance, engine) || !engine) { wait_for("game_not_started"); continue; }
        // Most audio mods leave the call site alone. Only inspect the loaded Addon
        // when the original neighbours fail, and retain it only for a verified chain.
        if (!tick_chain_approved(*pair, samp_base, 0, snapshot, read)) {
            HMODULE audio{};
            if (!GetModuleHandleExW(0, L"audio.asi", &audio)) { wait_for("samp_hook_not_recognised"); continue; }
            MODULEINFO info{};
            const auto base = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(audio));
            // Include the internal CALL target in audio_after_entry in the image bounds.
            if (!K32GetModuleInformation(GetCurrentProcess(), audio, &info, sizeof(info)) ||
                info.SizeOfImage <= audio_last_rva || !tick_chain_approved(*pair, samp_base, base, snapshot, read)) {
                FreeLibrary(audio);
                wait_for("samp_or_audio_hook_not_recognised");
                continue;
            }
            // Hold this reference for the lifetime of the installed game callback.
        }
        HMODULE self{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&game_tick), &self))
            return report("host_unsupported", "module_pin_failed");
        chained = samp_base + pair->process_wrapper_rva;
        wait_for("loading_models");
        if (!install_tick(snapshot)) return report("host_unsupported", "tick_install_failed");
        return; // the game tick reports ready or faulted
    }
    report("host_unsupported", waiting);
}
DWORD WINAPI worker(void*) {
    try { run(); } catch (...) { report("host_unsupported", "unexpected_error"); }
    return 0;
}
}
}

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);
    wchar_t path[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    const wchar_t* name = length && length < MAX_PATH ? wcsrchr(path, L'\\') : nullptr;
    if (!name || _wcsicmp(name + 1, L"gta_sa.exe")) return TRUE;
    if (const auto thread = CreateThread(nullptr, 0, unity::models::worker, nullptr, 0, nullptr)) CloseHandle(thread);
    return TRUE;
}
