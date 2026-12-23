#include "native_visuals.hpp"
#include "native_host_profiles.h"
#include "native_vehicle_textures.h"
#include "native_script.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <fstream>
#include <intrin.h>
#include <memory>
#include <cstring>
#include <span>

namespace unity::prototype {
namespace {
using namespace gta_profile;
template<class T> T fn(std::uintptr_t address) noexcept { return reinterpret_cast<T>(address); }

bool read(const void* p, void* out, std::size_t size) noexcept {
    SIZE_T count{};
    return p && ReadProcessMemory(GetCurrentProcess(), p, out, size, &count) && count == size;
}
template<class T> bool readAt(std::uintptr_t at, T& out) noexcept {
    return read(reinterpret_cast<void*>(at), &out, sizeof(out));
}
template<class T> bool field(void* base, std::size_t offset, T& value) noexcept {
    return base && readAt(reinterpret_cast<std::uintptr_t>(base) + offset, value);
}
// SDK CPool prefix, CEntity fields, and CReference node are x86 layouts.
struct PoolPrefix { void* objects; unsigned char* flags; int size; };
struct ReferenceNode { void* next; void** target; };
struct RwObjectPrefix { unsigned char type, subtype, flags, privateFlags; void* parent; };
static_assert(sizeof(PoolPrefix) == 12 && sizeof(ReferenceNode) == 8 && sizeof(RwObjectPrefix) == 8);
void* lookup(std::uint32_t handle) noexcept {
    void* pool{};
    PoolPrefix p{};
    if (!readAt(vehiclePoolPointer, pool) || !read(pool, &p, sizeof(p)) || !p.objects ||
        !p.flags || p.size <= 0 || p.size > 65536 || (handle >> 8) >= static_cast<unsigned>(p.size)) return nullptr;
    unsigned char flags{};
    if (!read(p.flags + (handle >> 8), &flags, 1) || (flags & 0x80) || flags != (handle & 0xFF)) return nullptr;
    return fn<void* (__cdecl*)(int)>(getVehicle)(static_cast<int>(handle));
}
int model(void* entity) noexcept {
    std::uint16_t result{};
    return field(entity, 0x22, result) ? result : -1;
}
void* stock(void* entity) noexcept {
    void* result{};
    return field(entity, 0x18, result) ? result : nullptr;
}
int hasReference(void* entity, void** address) noexcept {
    void* node{};
    if (!field(entity, 0x24, node)) return -1;
    for (unsigned i = 0; node && i < 4096; ++i) {
        ReferenceNode value{};
        if (!read(node, &value, sizeof(value))) return -1;
        if (value.target == address) return 1;
        node = value.next;
    }
    return node ? -1 : 0;
}
void registerRef(void* e, void** p) noexcept { fn<void (__thiscall*)(void*, void**)>(registerReference)(e,p); }
void unregisterRef(void* e, void** p) noexcept { fn<void (__thiscall*)(void*, void**)>(cleanupReference)(e,p); }
void* frame(void* clump) noexcept {
    RwObjectPrefix object{};
    // RpClumpGetFrame uses the RwObject parent field.
    return read(clump, &object, sizeof(object)) && object.type == 2 ? object.parent : nullptr;
}
NativeOps nativeOps(const HostProfile& h) noexcept {
    return {{fn<decltype(RenderWareApi::open)>(h.streamOpen), fn<decltype(RenderWareApi::close)>(h.streamClose),
        fn<decltype(RenderWareApi::find)>(h.streamFind), fn<decltype(RenderWareApi::read_dictionary)>(h.readDictionary),
        fn<decltype(RenderWareApi::current_dictionary)>(h.currentDictionary), fn<decltype(RenderWareApi::set_dictionary)>(h.setDictionary),
        fn<decltype(RenderWareApi::destroy_dictionary)>(h.destroyDictionary), fn<decltype(RenderWareApi::read_clump)>(h.readClump),
        fn<decltype(RenderWareApi::destroy_clump)>(h.destroyClump)}, fn<decltype(NativeOps::cloneClump)>(h.cloneClump),
        frame, fn<decltype(NativeOps::ltm)>(h.frameLtm), fn<decltype(NativeOps::transform)>(h.frameTransform),
        fn<decltype(NativeOps::update)>(h.frameUpdate)};
}
#ifndef UNITYCORE_PROTOTYPE_HOST_HASH
#define UNITYCORE_PROTOTYPE_HOST_HASH ""
#endif
// A compiled profile is usable only when its exact hash was also approved by the
// build configuration: the existing UNITYCORE_GTA_SHA256 or the development-only
// UNITYCORE_PROTOTYPE_HOST_SHA256. Returns the profile of the running executable
// only after the exact file hash and every bound live entry span match.
const HostProfile* compatible() {
    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != image_base) return nullptr;
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path) || _wcsicmp(std::filesystem::path(path).filename().c_str(), L"gta_sa.exe")) return nullptr;
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(64 * 1024 * 1024)) return nullptr;
    AssetBytes bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return nullptr;
    std::array<std::uint8_t, uc::security::kSha256Size> digest{};
    if (uc::security::Sha256(bytes, digest) != uc::security::Status::Ok) return nullptr;
    auto hex = uc::security::ToHex(digest);
    for (auto& c : hex) if (c >= 'a' && c <= 'f') c -= 'a' - 'A';
    const HostProfile* profile{};
    for (const auto* candidate : hostProfiles)
        if (candidate->sha256 == hex && (candidate->sha256 == UNITYCORE_GTA_HASH ||
            candidate->sha256 == UNITYCORE_PROTOTYPE_HOST_HASH)) profile = candidate;
    if (!profile) return nullptr;
    // Compare live native entry spans to the exact approved on-disk PE code.
    IMAGE_DOS_HEADER dos{};
    if (bytes.size() < sizeof(dos)) return nullptr;
    std::memcpy(&dos, bytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<std::size_t>(dos.e_lfanew) > bytes.size() - sizeof(IMAGE_NT_HEADERS32)) return nullptr;
    IMAGE_NT_HEADERS32 nt{};
    std::memcpy(&nt, bytes.data() + dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.OptionalHeader.ImageBase != image_base || nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32)) return nullptr;
    const auto sections = static_cast<std::size_t>(dos.e_lfanew) + sizeof(nt);
    const auto check = [&](std::uintptr_t address) {
        const auto rva = address - image_base;
        for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
            const auto off = sections + i * sizeof(IMAGE_SECTION_HEADER);
            if (off > bytes.size() - sizeof(IMAGE_SECTION_HEADER)) return false;
            IMAGE_SECTION_HEADER section{};
            std::memcpy(&section, bytes.data() + off, sizeof(section));
            if (rva < section.VirtualAddress || !(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
            const auto delta = rva - section.VirtualAddress;
            if (delta > section.SizeOfRawData || section.SizeOfRawData - delta < 16) continue;
            const auto raw = static_cast<std::uint64_t>(section.PointerToRawData) + delta;
            if (raw + 16 > bytes.size()) return false;
            MEMORY_BASIC_INFORMATION info{};
            std::array<unsigned char,16> live{};
            return VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) &&
                info.AllocationBase == reinterpret_cast<void*>(image_base) && info.Type == MEM_IMAGE &&
                info.State == MEM_COMMIT && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) &&
                readAt(address, live) && !std::memcmp(live.data(), bytes.data()+raw, live.size());
        }
        return false;
    };
    for (auto address : functions(*profile)) if (!check(address)) return nullptr;
    for (auto address : {getVehicle, registerReference, cleanupReference, entityDrawCall, scriptProcessOneCommand})
        if (!check(address)) return nullptr;
    void* engine{};
    return readAt(engineInstance, engine) && engine ? profile : nullptr;
}

const HostProfile* host{}; // Selected by Prepare on the owner thread; never changes while a gateway exists.
std::uintptr_t liveEntry() noexcept { return host ? host->clumpRender : 0; }
float wheelScale{}; // Set by the runtime driver before Prepare. Zero keeps the unmodified validated clump.
// The game's models\generic\vehicle.txd, read by the driver worker (never on the
// game thread) before the tick is installed; empty when unavailable. Textures are
// copied from it only after native validation, by merge_generic_textures.
AssetBytes genericTextures;
std::uint32_t genericAdded{}; // textures merged by the most recent Prepare (owner thread)
const char* prepareVehicle(const std::filesystem::path& root, const VehicleAsset& asset, NativeAssetData& data) noexcept {
    if (const auto reason = prepare_native_asset(root, asset, data)) return reason;
    if (wheelScale > 0)
        if (const auto reason = prepare_vehicle_visual(data, wheelScale)) return reason;
    // Missing shared textures only degrade presentation: a failed merge keeps the data unchanged.
    std::uint32_t added{};
    if (!genericTextures.empty() && !merge_generic_textures(data, genericTextures, &added)) genericAdded += added;
    return nullptr;
}

struct Context {
    DWORD thread = GetCurrentThreadId();
    AssetRegistry registry;
    ResidentBackend backend;
    LocalResolver resolver;
    VisualSystem visuals;
    DrawRouter router;
    bool prepared{};
    Context(const std::filesystem::path& root, const HostProfile& profile)
        : backend(nativeOps(profile), thread, root / L"UnityAssets", prepareVehicle),
          resolver({lookup,model,stock,registerRef,hasReference,unregisterRef}, thread),
          visuals(resolver,backend,registry), router(resolver,backend,visuals,thread) {}
};
Context* context{}; // Stable heap ownership; never destroyed under loader lock.
std::atomic<DWORD> ownerThread{};
std::atomic<Render> gateway{};
std::atomic<bool> routing{};
bool installed{};
bool patchUncertain{};
std::array<unsigned char,8> patched{};
std::atomic<unsigned> activeDraws{};

void* __cdecl hooked(void* clump) {
    const auto original = gateway.load();
    if (!original) return clump;
    ++activeDraws;
    auto* result = clump;
    if (routing.load() && ownerThread.load() == GetCurrentThreadId() && context)
        result = context->router.draw(clump, reinterpret_cast<std::uintptr_t>(_ReturnAddress()), original);
    else result = original(clump);
    --activeDraws;
    return result;
}
bool cas(const std::array<unsigned char,8>& expected, const std::array<unsigned char,8>& desired) noexcept {
    LONG64 from{}, to{};
    std::memcpy(&from, expected.data(), 8);
    std::memcpy(&to, desired.data(), 8);
    DWORD old{};
    if (!VirtualProtect(reinterpret_cast<void*>(liveEntry()), 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    const bool exchanged = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(liveEntry()),to,from) == from;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(liveEntry()), 8) != FALSE;
    DWORD ignored{};
    const bool restored = VirtualProtect(reinterpret_cast<void*>(liveEntry()), 8, old, &ignored) != FALSE;
    if (!flushed || !restored) patchUncertain = true;
    return exchanged;
}
bool owner() noexcept { return context && ownerThread.load() == GetCurrentThreadId() && !activeDraws.load(); }

// --- Per-draw clone presentation (render owner thread, inside the routed draw) ---
// Reads stock state only; writes only the private clone's own frames and
// materials, and undoes every write right after the clone draw.
bool write(void* p, const void* in, std::size_t size) noexcept {
    SIZE_T count{};
    return p && WriteProcessMemory(GetCurrentProcess(), p, in, size, &count) && count == size;
}
template<class T> bool at(const void* base, std::uintptr_t offset, T& value) noexcept {
    return base && readAt(reinterpret_cast<std::uintptr_t>(base) + offset, value);
}
struct WheelRest { void* entity{}; std::array<float, 8> z{}; std::array<bool, 8> known{}; };
std::array<WheelRest, 2> wheelRest{}; // stock wheel dummy rest heights captured by Prepare
void captureWheelRest(WheelRest& rest, void* entity) noexcept {
    rest = {};
    rest.entity = entity;
    for (int node : {carWheelRF, carWheelRB, carWheelLF, carWheelLB}) {
        void* stockFrame{};
        Matrix m{};
        if (at(entity, automobileCarNodes + 4u * node, stockFrame) && stockFrame &&
            read(reinterpret_cast<std::uint8_t*>(stockFrame) + frameModelling, &m, sizeof(m)) && std::isfinite(m.pos[2])) {
            rest.z[node] = m.pos[2];
            rest.known[node] = true;
        }
    }
}
bool stationary(void* entity) noexcept {
    float move[3]{}, turn[3]{};
    if (!at(entity, physicalMoveSpeed, move) || !at(entity, physicalTurnSpeed, turn)) return false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(move[i]) || !std::isfinite(turn[i]) || std::fabs(move[i]) > 0.001f || std::fabs(turn[i]) > 0.001f)
            return false;
    return true;
}
bool rememberColour(PresentationState& state, void* material, const std::uint8_t (&saved)[4]) noexcept {
    for (unsigned i = 0; i < state.colourCount; ++i) if (state.colours[i].material == material) return false;
    if (state.colourCount >= state.colours.size()) return false;
    auto& entry = state.colours[state.colourCount++];
    entry.material = material;
    std::memcpy(entry.saved, saved, 4);
    return true;
}
// Baseline wheel frame count per custom clone, captured by UnityPrototypeEnable
// at the owner-thread safe point (outside rendering) from a complete scan.
struct ExpectedWheels { void* clone{}; unsigned count{}; };
std::array<ExpectedWheels, 2> expectedWheels{};
struct PresentContext {
    void* entity;
    PresentationState* state;
    const WheelRest* rest;
    bool coloured;
    std::uint8_t paint[2][4];
    std::array<bool, 8> mirrored;
};
bool __cdecl presentAtomic(void* opaque, std::uintptr_t atomic, float lateral, void* dummy) noexcept {
    auto& c = *static_cast<PresentContext*>(opaque);
    auto& state = *c.state;
    // Vehicle paint from the stock colour table, as SetEditableMaterials does.
    void* geometry{};
    void** materials{};
    std::int32_t count{};
    if (c.coloured && readAt(atomic + atomicGeometry, geometry) && geometry && at(geometry, geometryMaterials, materials) &&
        at(geometry, geometryMaterials + 4, count) && materials && count > 0 && count <= 64) {
        for (std::int32_t i = 0; i < count; ++i) {
            void* material{};
            std::uint8_t colour[4]{};
            if (!read(materials + i, &material, sizeof(material)) || !material ||
                !read(reinterpret_cast<std::uint8_t*>(material) + materialColour, colour, 4)) continue;
            const int slot = paintSlot(colour);
            if (!slot || !rememberColour(state, material, colour)) continue;
            const std::uint8_t value[4]{c.paint[slot - 1][0], c.paint[slot - 1][1], c.paint[slot - 1][2], colour[3]};
            if (!write(reinterpret_cast<std::uint8_t*>(material) + materialColour, value, 4)) { --state.colourCount; return false; }
        }
    }
    // Wheels: mirror the stock wheel onto the clone dummy above this wheel child frame.
    // A wheel that cannot be mirrored is simply not counted in state.wheels.
    Matrix dummyRest{}, stockWheel{};
    if (lateral == 0.f || !dummy || state.frameCount >= state.frames.size() ||
        !read(reinterpret_cast<std::uint8_t*>(dummy) + frameModelling, &dummyRest, sizeof(dummyRest))) return true;
    const int node = wheelNode(dummyRest);
    void* stockFrame{};
    if (!node || c.mirrored[node] || !at(c.entity, automobileCarNodes + 4u * node, stockFrame) || !stockFrame ||
        !read(reinterpret_cast<std::uint8_t*>(stockFrame) + frameModelling, &stockWheel, sizeof(stockWheel))) return true;
    const float travel = c.rest && c.rest->known[node] ? stockWheel.pos[2] - c.rest->z[node] : 0.f;
    Matrix pose{};
    if (!mirroredWheel(stockWheel, dummyRest, lateral, wheelScale, travel, pose)) return true;
    auto& entry = state.frames[state.frameCount++];
    entry.frame = dummy;
    entry.saved = dummyRest;
    if (!fn<void* (__cdecl*)(void*, const Matrix*, int)>(host->frameTransform)(dummy, &pose, 0)) return false;
    c.mirrored[node] = true;
    ++state.wheels;
    return true;
}
bool __cdecl presentClone(void* entity, void* clone, PresentationState& state) noexcept {
    PresentContext c{entity, &state, nullptr, false, {}, {}};
    std::uint8_t index[2]{};
    c.coloured = at(entity, vehiclePrimaryColour, index[0]) && at(entity, vehicleSecondaryColour, index[1]) &&
        index[0] < vehicleColourCount && index[1] < vehicleColourCount &&
        readAt(vehicleColourTable + 4u * index[0], c.paint[0]) && readAt(vehicleColourTable + 4u * index[1], c.paint[1]);
    for (const auto& r : wheelRest) if (r.entity && r.entity == entity) c.rest = &r;
    for (const auto& e : expectedWheels) if (e.clone && e.clone == clone) state.expectedWheels = e.count;
    const auto scan = scanClone(clone, wheelScale, read, presentAtomic, &c);
    // An unwalkable atomic list or a failed write never draws the clone, moving or not.
    if (scan.aborted || !scan.walked) return false;
    state.wheelFrames = scan.found;
    state.discoveryIncomplete = !scan.framesReadable;
    return presentationComplete(stationary(entity),
        {state.expectedWheels, state.wheelFrames, state.wheels, state.discoveryIncomplete});
}
bool __cdecl restoreClone(const PresentationState& state) noexcept {
    bool ok = true;
    for (unsigned i = state.frameCount; i-- > 0;)
        ok = fn<void* (__cdecl*)(void*, const Matrix*, int)>(host->frameTransform)(state.frames[i].frame, &state.frames[i].saved, 0) && ok;
    for (unsigned i = state.colourCount; i-- > 0;)
        ok = write(reinterpret_cast<std::uint8_t*>(state.colours[i].material) + materialColour, state.colours[i].saved, 4) && ok;
    return ok;
}
}

// Development-only exports. A separately validated SDK test driver must call
// these on the game/render owner thread at proven quiescent boundaries.
// No entry is patched merely by loading the ASI.
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePrepare(const wchar_t* fixture,
    std::uint32_t a, std::uint32_t b, std::uint32_t c) noexcept {
    try {
        if (context || !fixture || a == b || a == c || b == c) return FALSE;
        const auto* profile = compatible();
        if (!profile || (host && host != profile)) return FALSE;
        host = profile;
        if (GetModuleHandleW(L"samp.dll")) return FALSE; // isolated single-player fixture only
        if (model(lookup(a)) != 560 || model(lookup(b)) != 560 || model(lookup(c)) != 560) return FALSE;
        const auto ac = stock(lookup(a)), bc = stock(lookup(b)), cc = stock(lookup(c));
        if (!ac || !bc || !cc || ac == bc || ac == cc || bc == cc) return FALSE;
        HMODULE pinned{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&UnityPrototypePrepare), &pinned)) return FALSE;
        const std::filesystem::path root(fixture);
        std::array<std::uint8_t,uc::security::kPublicKeyBlobSize> key{};
        std::ifstream keyFile(root / L"fixture.public", std::ios::binary);
        if (!keyFile.read(reinterpret_cast<char*>(key.data()), key.size()) || keyFile.peek() != EOF) return FALSE;
        auto fresh = std::make_unique<Context>(root, *host);
        if (std::string_view(fresh->registry.load_verified(root,key,{})) != "assets_manifest_loaded") return FALSE;
        const auto* va = fresh->registry.find("variant_a");
        const auto* vb = fresh->registry.find("variant_b");
        if (!va || !vb || va->base_model != 560 || vb->base_model != 560) return FALSE;
        // Publish the stable storage before registration. Failed cleanup retains it.
        context = fresh.release();
        ownerThread.store(context->thread);
        if (!context->visuals.beginSession(1) || !context->resolver.bind({1,1,1},a) ||
            !context->resolver.bind({1,2,1},b) || !context->resolver.bind({1,3,1},c) ||
            context->visuals.apply({{1,1,1},1,560,{"variant_a",va->asset_version}}) != ApplyResult::Accepted ||
            context->visuals.apply({{1,2,1},1,560,{"variant_b",vb->asset_version}}) != ApplyResult::Accepted) return FALSE;
        captureWheelRest(wheelRest[0], lookup(a));
        captureWheelRest(wheelRest[1], lookup(b));
        context->prepared = true;
        return TRUE;
    } catch (...) { return FALSE; }
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePump() noexcept {
    if (!owner() || !context->prepared) return FALSE;
    void* engine{};
    std::array<unsigned char,8> live{};
    if (!readAt(engineInstance, engine) || !engine || (installed && (!readAt(liveEntry(), live) || live != patched))) {
        routing.store(false);
        return FALSE;
    }
    try { context->visuals.pump(); return context->backend.healthy(); }
    catch (...) { routing.store(false); return FALSE; }
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeInstallGateway() noexcept {
    // External driver must first prove thread ownership, entry quiescence and pre-shutdown cleanup.
    if (!owner() || !context->prepared || installed || patchUncertain) return FALSE;
    try { if (!host || compatible() != host) return FALSE; } catch (...) { return FALSE; }
    std::array<unsigned char,8> live{};
    if (!readAt(liveEntry(), live) || live != originalEntry) return FALSE;
    // The JMP must be encoded relative to the live profile entry and land exactly on
    // hooked's first instruction (a US-relative encoding on 1.0 EU landed 0x50 bytes in).
    const auto hookTarget = reinterpret_cast<std::uintptr_t>(&hooked);
    const auto encoded = gatewayPatch(hookTarget, liveEntry());
    if (gatewayTarget(encoded, liveEntry()) != hookTarget) return FALSE;
    auto expected = [](const unsigned char* at) {
        std::array<unsigned char,12> bytes{};
        std::memcpy(bytes.data(), originalEntry.data(), 7);
        bytes[7] = 0xE9;
        const auto delta = static_cast<std::uint32_t>(liveEntry()+7 - (reinterpret_cast<std::uintptr_t>(at)+12));
        std::memcpy(bytes.data()+8,&delta,4);
        return bytes;
    };
    if (const auto retained = gateway.load()) {
        // Repeated activation: a stop restored the entry but, by design, kept the
        // published trampoline alive. Reuse it only if it is still the exact
        // trampoline for this live entry.
        std::array<unsigned char,12> bytes{};
        const auto* at = reinterpret_cast<const unsigned char*>(retained);
        if (!read(at, bytes.data(), bytes.size()) || bytes != expected(at)) return FALSE;
    } else {
        auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!trampoline) return FALSE;
        const auto bytes = expected(trampoline);
        std::memcpy(trampoline, bytes.data(), bytes.size());
        DWORD old{};
        if (!VirtualProtect(trampoline,16,PAGE_EXECUTE_READ,&old) || !FlushInstructionCache(GetCurrentProcess(),trampoline,16)) {
            VirtualFree(trampoline,0,MEM_RELEASE); return FALSE;
        }
        gateway.store(reinterpret_cast<Render>(trampoline));
    }
    patched = encoded;
    installed = cas(originalEntry,patched);
    // A published gateway/module is intentionally retained until process exit.
    return installed && !patchUncertain;
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeEnable(Eligible predicate) noexcept {
    if (!owner() || !context->prepared || !installed || patchUncertain || !predicate || context->router.faults() || !context->backend.healthy() ||
        context->visuals.state(1) != State::Active || context->visuals.state(2) != State::Active) return FALSE;
    std::array<unsigned char,8> live{};
    if (!readAt(liveEntry(),live) || live != patched) return FALSE;
    // Baseline wheel frame count of each custom clone from a complete, fully readable
    // scan; per-draw discovery must match it exactly before a moving clone is drawn.
    for (std::uint16_t id : {std::uint16_t{1}, std::uint16_t{2}}) {
        const auto cloneId = context->visuals.drawSelection(id);
        auto* clone = cloneId ? context->backend.clump(*cloneId) : nullptr;
        const auto scan = clone ? scanClone(clone, wheelScale, read) : WheelScan{};
        if (!scan.walked || !scan.framesReadable) { expectedWheels = {}; return FALSE; }
        expectedWheels[id - 1u] = {clone, scan.found};
    }
    context->router.enable(predicate, presentClone, restoreClone);
    routing.store(true);
    return TRUE;
}
extern "C" __declspec(dllexport) void __cdecl UnityPrototypeDisable() noexcept { routing.store(false); }
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeStop() noexcept {
    routing.store(false);
    if (!owner()) return FALSE;
    context->router.disable();
    wheelRest = {};
    expectedWheels = {};
    if (installed) {
        if (!cas(patched,originalEntry)) return FALSE;
        installed = false;
    }
    void* engine{};
    if (!readAt(engineInstance, engine) || !engine) return FALSE;
    context->visuals.endSession();
    context->visuals.drain();
    if (!context->resolver.clear() || !context->backend.empty() || patchUncertain) return FALSE;
    delete context;
    context = nullptr;
    ownerThread.store(0);
    return TRUE;
}

// ---------------------------------------------------------------------------
// Development-only owner-thread runtime driver.
//
// Dormant unless UnityPrototype.ini next to this ASI contains enabled=1. When
// enabled, a worker waits for the exact approved host profile (compatible()),
// then takes the same Phase 2B CGame::Process call site (0x53E981) by an aligned
// 8-byte compare/exchange that preserves both neighbouring instructions. Only the
// exact original GTA instruction context is accepted; any foreign hook fails
// closed. The hooked tick runs on the game thread after CGame::Process returns,
// outside rendering, which is the owner-thread safe point used for Prepare,
// Pump, gateway installation, enable, disable and stop. F7 arms, F8 stops.
// ---------------------------------------------------------------------------
namespace {
namespace driver {
enum class Stage { Idle, Loading, Active, Faulted };
struct Settings {
    std::filesystem::path directory, fixture;
    bool stationaryOnly{true};
    float wheelScale{};
};
Settings settings;
SRWLOCK logLock = SRWLOCK_INIT;
Stage stage{Stage::Idle};
unsigned loadTicks{};
bool armHeld{}, stopHeld{};
std::array<unsigned char, 8> callSnapshot{};

void note(const char* event, const char* detail = "") noexcept {
    try {
        AcquireSRWLockExclusive(&logLock);
        std::ofstream out(settings.directory / L"UnityPrototype.log", std::ios::app | std::ios::binary);
        out << GetTickCount64() << ' ' << event << ' ' << detail << "\r\n";
        ReleaseSRWLockExclusive(&logLock);
    } catch (...) { ReleaseSRWLockExclusive(&logLock); }
}
bool finiteSmall(const float* v, float limit) noexcept {
    for (int i = 0; i < 3; ++i) if (!std::isfinite(v[i]) || std::fabs(v[i]) > limit) return false;
    return true;
}
// Read-only, allocation-free narrowing predicates. The router has already
// revalidated identity, registration, model and stock clump before calling.
bool __cdecl eligibleStationary(void* entity, void*) noexcept {
    float move[3]{}, turn[3]{};
    return entity && field(entity, physicalMoveSpeed, move) && field(entity, physicalTurnSpeed, turn) &&
        finiteSmall(move, 0.001f) && finiteSmall(turn, 0.001f);
}
// Driving presentation: finite, physically plausible motion only. The presenter
// additionally refuses a moving clone unless its wheels follow the stock wheel
// frames, so a moving car never shows static custom wheels.
bool __cdecl eligibleDriving(void* entity, void*) noexcept {
    float move[3]{}, turn[3]{};
    return entity && field(entity, physicalMoveSpeed, move) && field(entity, physicalTurnSpeed, turn) &&
        finiteSmall(move, 5.f) && finiteSmall(turn, 1.f);
}

// Exactly three occupied model-560 pool entries, in slot order. Read-only.
int findSultans(std::array<std::uint32_t, 3>& handles) noexcept {
    void* pool{};
    PoolPrefix p{};
    if (!readAt(vehiclePoolPointer, pool) || !read(pool, &p, sizeof(p)) || !p.flags || p.size <= 0 || p.size > 65536) return -1;
    int count = 0;
    for (int slot = 0; slot < p.size; ++slot) {
        unsigned char flags{};
        if (!read(p.flags + slot, &flags, 1)) return -1;
        if (flags & 0x80) continue;
        const auto handle = (static_cast<std::uint32_t>(slot) << 8) | flags;
        auto* entity = lookup(handle);
        if (!entity || model(entity) != 560 || !stock(entity)) continue;
        if (count < 3) handles[count] = handle;
        ++count;
    }
    return count;
}
bool pressed(int key, bool& held) noexcept {
    const bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool edge = down && !held;
    held = down;
    return edge;
}
// --- Development test-vehicle spawning (F6) through the game's own script VM ---
// Mirrors the documented plugin-sdk CallCommandById flow: a zeroed CRunningScript
// (plugin-sdk memsets it; Init is not called because 0x4648E0 is a protection
// thunk in both supported images), non-mission, no mission cleanup, IP set to an
// encoded single command, executed by CRunningScript::ProcessOneCommand on the
// game thread, outputs read from the local variables. Stock script commands
// create, place and release the vehicles, so pools, streaming and world
// membership stay under the game's own management.
alignas(16) std::array<std::uint8_t, script::runningScriptSize> scriptState{};
std::array<std::uint32_t, 3> spawned{}; // left = custom A, middle = custom B, right = stock
bool spawnHeld{};

// Interface outcome of one script command, distinct from the game state it reports.
enum class ScriptResult { Ok, EncodingInvalid, SampLoaded, ArgumentsNotConsumed };
const char* toString(ScriptResult result) noexcept {
    switch (result) {
    case ScriptResult::Ok: return "ok";
    case ScriptResult::EncodingInvalid: return "encoding_invalid";
    case ScriptResult::SampLoaded: return "samp_loaded";
    case ScriptResult::ArgumentsNotConsumed: return "arguments_not_consumed_command_unsupported_or_mismatched";
    }
    return "unknown";
}
ScriptResult execute(script::Code& code, std::int32_t* outputs, std::size_t count, bool* condition,
    std::ptrdiff_t& consumed) noexcept {
    consumed = 0;
    if (!code.ok()) return ScriptResult::EncodingInvalid;
    if (GetModuleHandleW(L"samp.dll")) return ScriptResult::SampLoaded; // single-player only
    scriptState.fill(0);
    std::memcpy(scriptState.data() + script::nameOffset, "unitydv", 8);
    auto* ip = code.data();
    std::memcpy(scriptState.data() + script::baseIpOffset, &ip, sizeof(ip));
    std::memcpy(scriptState.data() + script::currentIpOffset, &ip, sizeof(ip));
    fn<void (__thiscall*)(void*)>(scriptProcessOneCommand)(scriptState.data());
    // The command must have consumed exactly the encoded arguments; an unimplemented
    // opcode (default dispatch case) consumes only the opcode itself.
    std::uint8_t* after{};
    std::memcpy(&after, scriptState.data() + script::currentIpOffset, sizeof(after));
    consumed = after - ip;
    if (consumed != static_cast<std::ptrdiff_t>(code.size())) return ScriptResult::ArgumentsNotConsumed;
    for (std::size_t i = 0; i < count; ++i)
        std::memcpy(&outputs[i], scriptState.data() + script::localVarsOffset + 4 * i, 4);
    if (condition) *condition = scriptState[script::condResultOffset] != 0;
    return ScriptResult::Ok;
}
// Runs one command; logs an interface failure with the opcode and consumed byte count.
bool run(script::Code& code, std::int32_t* outputs = nullptr, std::size_t count = 0, bool* condition = nullptr,
    const char* failureEvent = "script_interface_failure") noexcept {
    std::ptrdiff_t consumed{};
    const auto result = execute(code, outputs, count, condition, consumed);
    if (result == ScriptResult::Ok) return true;
    char detail[160]{};
    std::snprintf(detail, sizeof(detail), "command=0x%04X reason=%s consumed=%d expected=%u",
        static_cast<unsigned>(code.data()[0] | (code.data()[1] << 8)), toString(result),
        static_cast<int>(consumed), static_cast<unsigned>(code.size()));
    note(failureEvent, detail);
    return false;
}
bool spawnedAlive(std::size_t i) noexcept {
    auto* entity = spawned[i] ? lookup(spawned[i]) : nullptr;
    return entity && model(entity) == 560;
}
bool anySpawned() noexcept { return spawnedAlive(0) || spawnedAlive(1) || spawnedAlive(2); }
void releaseSpawned(const char* reason) noexcept {
    bool any = false;
    for (std::size_t i = 0; i < spawned.size(); ++i) {
        if (spawnedAlive(i)) {
            script::Code release(script::MarkCarAsNoLongerNeeded);
            release.integer(static_cast<std::int32_t>(spawned[i]));
            if (!run(release)) note("release_failed", reason);
            any = true;
        }
        spawned[i] = 0;
    }
    if (any) note("test_vehicles_released", reason);
}
void spawn() noexcept {
    if (anySpawned()) { note("spawn_rejected_already_spawned", "press_F8_to_release_first"); return; }
    spawned = {};
    // Player state (interface failures are logged separately by run()).
    bool playing{};
    script::Code isPlaying(script::IsPlayerPlaying);
    isPlaying.integer(0);
    if (!run(isPlaying, nullptr, 0, &playing, "spawn_interface_failure")) return;
    if (!playing) { note("spawn_rejected_player_state", "player_not_playing"); return; }
    std::int32_t character{-1};
    script::Code playerChar(script::GetPlayerChar);
    playerChar.integer(0).output();
    if (!run(playerChar, &character, 1, nullptr, "spawn_interface_failure")) return;
    if (character < 0) { note("spawn_rejected_player_state", "player_char_unavailable"); return; }
    std::int32_t position[3]{}, heading{};
    script::Code coordinates(script::GetCharCoordinates);
    coordinates.integer(character).output().output().output();
    script::Code facing(script::GetCharHeading);
    facing.integer(character).output();
    if (!run(coordinates, position, 3, nullptr, "spawn_interface_failure") ||
        !run(facing, &heading, 1, nullptr, "spawn_interface_failure")) return;
    float x{}, y{}, z{}, h{};
    std::memcpy(&x, &position[0], 4); std::memcpy(&y, &position[1], 4);
    std::memcpy(&z, &position[2], 4); std::memcpy(&h, &heading, 4);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(h) ||
        std::fabs(x) > 4000.f || std::fabs(y) > 4000.f) {
        note("spawn_rejected_player_state", "player_position_out_of_range");
        return;
    }
    script::Code request(script::RequestModel);
    request.integer(560);
    if (!run(request, nullptr, 0, nullptr, "spawn_interface_failure")) return;
    script::Code unneeded(script::MarkModelAsNoLongerNeeded);
    unneeded.integer(560);
    script::Code load(script::LoadAllModelsNow);
    script::Code loaded(script::HasModelLoaded);
    loaded.integer(560);
    bool ready{};
    if (!run(load, nullptr, 0, nullptr, "spawn_interface_failure") ||
        !run(loaded, nullptr, 0, &ready, "spawn_interface_failure")) { run(unneeded); return; }
    if (!ready) { run(unneeded); note("spawn_rejected_game_state", "model_560_not_loaded"); return; }
    const auto places = script::sideBySide(x, y, h);
    bool ok = true;
    for (std::size_t i = 0; i < places.size() && ok; ++i) {
        std::int32_t handle{};
        script::Code create(script::CreateCar);
        // z <= -100 lets the CREATE_CAR handler place the car on the ground.
        create.integer(560).real(places[i].x).real(places[i].y).real(-100.f).output();
        ok = run(create, &handle, 1, nullptr, "spawn_interface_failure") && handle > 0;
        if (!ok) break;
        spawned[i] = static_cast<std::uint32_t>(handle);
        script::Code turn(script::SetCarHeading);
        turn.integer(handle).real(places[i].heading);
        ok = spawnedAlive(i) && run(turn, nullptr, 0, nullptr, "spawn_interface_failure");
    }
    run(unneeded); // vehicles keep their own model references
    if (!ok) { note("spawn_failed", "releasing_partial_spawn"); releaseSpawned("spawn_failed"); return; }
    char detail[160]{};
    std::snprintf(detail, sizeof(detail), "left=0x%X middle=0x%X right=0x%X player=%.1f,%.1f,%.1f heading=%.1f",
        spawned[0], spawned[1], spawned[2], static_cast<double>(x), static_cast<double>(y),
        static_cast<double>(z), static_cast<double>(h));
    note("test_vehicles_spawned", detail);
}

void stop(const char* reason) noexcept {
    UnityPrototypeDisable();
    if (!context) { stage = Stage::Idle; note("stopped", reason); releaseSpawned(reason); return; }
    if (UnityPrototypeStop()) { stage = Stage::Idle; note("stopped", reason); releaseSpawned(reason); }
    // Uncertain ownership: keep routing off and keep the vehicles (and references) as they are.
    else { stage = Stage::Faulted; note("stop_failed_routing_disabled_resources_retained", reason); }
}
void arm() noexcept {
    std::array<std::uint32_t, 3> handles{};
    char detail[160]{};
    const char* source = "pool_scan";
    if (spawnedAlive(0) && spawnedAlive(1) && spawnedAlive(2)) {
        handles = spawned; // left = custom A, middle = custom B, right = stock
        source = "spawned";
    } else {
        const int count = findSultans(handles);
        std::snprintf(detail, sizeof(detail), "sultans=%d", count);
        if (count != 3) { note("arm_rejected_need_exactly_three_sultans", detail); return; }
    }
    wheelScale = settings.wheelScale;
    genericAdded = 0;
    std::snprintf(detail, sizeof(detail), "source=%s custom_a=0x%X custom_b=0x%X stock=0x%X wheel_scale=%.3f", source,
        handles[0], handles[1], handles[2], static_cast<double>(wheelScale));
    if (!UnityPrototypePrepare(settings.fixture.c_str(), handles[0], handles[1], handles[2])) {
        note("prepare_failed", detail);
        if (context) stop("prepare_failed");
        return;
    }
    note("prepared", detail);
    stage = Stage::Loading;
    loadTicks = 0;
}
void tick() noexcept {
    switch (stage) {
    case Stage::Idle:
        {
            const bool spawnKey = pressed(VK_F6, spawnHeld), armKey = pressed(VK_F7, armHeld), stopKey = pressed(VK_F8, stopHeld);
            if (spawnKey) spawn();
            else if (armKey) arm();
            else if (stopKey) releaseSpawned("user_release");
        }
        break;
    case Stage::Loading:
        if (pressed(VK_F8, stopHeld)) { stop("user_stop_during_load"); break; }
        if (!UnityPrototypePump()) { stop("pump_failed_during_load"); break; }
        if (context->visuals.state(1) == State::Active && context->visuals.state(2) == State::Active) {
            if (!UnityPrototypeInstallGateway()) { stop("gateway_install_failed"); break; }
            note("gateway_installed_passthrough", host ? host->name.data() : "");
            note("generic_textures_merged", std::to_string(genericAdded).c_str());
            if (!UnityPrototypeEnable(settings.stationaryOnly ? eligibleStationary : eligibleDriving)) {
                stop("enable_failed"); break;
            }
            stage = Stage::Active;
            note("routing_enabled", settings.stationaryOnly ? "stationary_only_presented" : "driving_wheels_mirrored");
        } else if (++loadTicks > 600) stop("load_timeout");
        break;
    case Stage::Active:
        if (const auto faults = context ? context->router.faults() : 0u) {
            // A draw could not undo its clone transform, texture dictionary or
            // presentation: routing already refuses clones; end the session now.
            char detail[96]{};
            std::snprintf(detail, sizeof(detail), "faults=0x%X root=%d dictionary=%d presentation=%d", faults,
                (faults & faultRoot) != 0, (faults & faultDictionary) != 0, (faults & faultPresentation) != 0);
            note("presentation_restore_failed", detail);
            stop("presentation_restore_failed");
            break;
        }
        if (pressed(VK_F8, stopHeld)) { stop("user_stop"); break; }
        if (!UnityPrototypePump()) stop("pump_failed");
        break;
    case Stage::Faulted:
        if (pressed(VK_F8, stopHeld)) stop("retry_stop");
        break;
    }
}
void __cdecl gameTick() noexcept {
    fn<void (__cdecl*)()>(gta_profile::process_game)();
    __try { tick(); } __except (EXCEPTION_EXECUTE_HANDLER) { UnityPrototypeDisable(); stage = Stage::Faulted; }
}

bool callSiteOriginal(std::array<unsigned char, 8>& snapshot) noexcept {
    std::array<unsigned char, 20> bytes{};
    if (!readAt(gta_profile::preceding_address, bytes)) return false;
    std::copy_n(bytes.begin() + (gta_profile::call_word - gta_profile::preceding_address), 8, snapshot.begin());
    return std::equal(gta_profile::preceding_bytes.begin(), gta_profile::preceding_bytes.end(), bytes.begin()) &&
        std::equal(gta_profile::following_bytes.begin(), gta_profile::following_bytes.end(), bytes.end() - 5) &&
        snapshot == gta_profile::original_bytes;
}
bool installTick() noexcept {
    std::array<unsigned char, 8> snapshot{};
    if (!callSiteOriginal(snapshot)) return false;
    const auto desired = gta_profile::call_bytes(snapshot, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&gameTick)));
    LONG64 from{}, to{};
    std::memcpy(&from, snapshot.data(), 8);
    std::memcpy(&to, desired.data(), 8);
    DWORD old{};
    auto* word = reinterpret_cast<void*>(gta_profile::call_word);
    if (!VirtualProtect(word, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    const bool exchanged = InterlockedCompareExchange64(static_cast<volatile LONG64*>(word), to, from) == from;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), word, 8) != FALSE;
    DWORD ignored{};
    const bool restored = VirtualProtect(word, 8, old, &ignored) != FALSE;
    callSnapshot = snapshot;
    return exchanged && flushed && restored;
}
std::filesystem::path moduleDirectory() {
    HMODULE self{};
    wchar_t path[32768]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&moduleDirectory), &self)) return {};
    const auto length = GetModuleFileNameW(self, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path)) return {};
    return std::filesystem::path(path).parent_path();
}
// Front wheel scale of model 560 from the game's own data\vehicles.ide (CARS
// section: id, model, txd, type, handling, name, anims, class, freq, flags,
// comprules, wheel id, wheel scale front, wheel scale rear, upgrade class).
float ideWheelScale(const std::filesystem::path& game) {
    std::ifstream ide(game / L"data" / L"vehicles.ide");
    std::string line;
    while (std::getline(ide, line)) {
        if (line.size() > 4096) return 0;
        std::vector<std::string> fields;
        std::string current;
        for (char c : line) {
            if (c == '#') break;
            if (c == ',') { fields.push_back(current); current.clear(); }
            else if (c != ' ' && c != '\t' && c != '\r') current.push_back(c);
        }
        fields.push_back(current);
        if (fields.size() >= 14 && fields[0] == "560") {
            try { return std::stof(fields[12]); } catch (...) { return 0; }
        }
    }
    return 0;
}
DWORD WINAPI worker(void*) {
    try {
        const auto ini = (settings.directory / L"UnityPrototype.ini").wstring();
        wchar_t fixture[4096]{}, scale[64]{};
        GetPrivateProfileStringW(L"prototype", L"fixture", L"", fixture, static_cast<DWORD>(std::size(fixture)), ini.c_str());
        GetPrivateProfileStringW(L"prototype", L"wheel_scale", L"", scale, static_cast<DWORD>(std::size(scale)), ini.c_str());
        settings.fixture = fixture;
        settings.stationaryOnly = GetPrivateProfileIntW(L"prototype", L"stationary_only", 1, ini.c_str()) != 0;
        wchar_t exe[32768]{};
        const auto length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
        const auto game = length && length < std::size(exe) ? std::filesystem::path(exe).parent_path() : std::filesystem::path{};
        settings.wheelScale = scale[0] ? std::wcstof(scale, nullptr) : ideWheelScale(game);
        if (settings.fixture.empty() || !(settings.wheelScale >= 0.1f && settings.wheelScale <= 4.0f)) {
            note("driver_disabled", "invalid_fixture_or_wheel_scale");
            return 0;
        }
        {   // Shared vehicle textures (parent dictionary of every stock vehicle TXD), read-only.
            std::ifstream generic(game / L"models" / L"generic" / L"vehicle.txd", std::ios::binary | std::ios::ate);
            const auto size = generic ? static_cast<std::streamoff>(generic.tellg()) : std::streamoff{-1};
            if (size > 12 && size <= 8 * 1024 * 1024) {
                AssetBytes bytes(static_cast<std::size_t>(size));
                generic.seekg(0);
                if (generic.read(reinterpret_cast<char*>(bytes.data()), size)) genericTextures = std::move(bytes);
            }
            note(genericTextures.empty() ? "generic_textures_unavailable" : "generic_textures_loaded",
                std::to_string(genericTextures.size()).c_str());
        }
        // Wait for the engine and the exact profile; never relax either check.
        for (int attempt = 0; attempt < 1200; ++attempt) {
            const HostProfile* profile{};
            try { profile = compatible(); } catch (...) {}
            if (profile) {
                std::array<unsigned char, 8> snapshot{};
                if (!callSiteOriginal(snapshot)) { note("driver_disabled", "game_process_call_site_not_original"); return 0; }
                HMODULE pinned{};
                if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                    reinterpret_cast<LPCWSTR>(&gameTick), &pinned)) { note("driver_disabled", "module_pin_failed"); return 0; }
                if (!installTick()) { note("driver_disabled", "game_process_hook_failed"); return 0; }
                note("driver_ready_F6_spawn_F7_arm_F8_stop", profile->name.data());
                return 0;
            }
            Sleep(100);
        }
        note("driver_disabled", "host_profile_not_approved_or_engine_not_ready");
    } catch (...) { note("driver_disabled", "worker_exception"); }
    return 0;
}
}
}

}

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    try {
        unity::prototype::driver::settings.directory = unity::prototype::driver::moduleDirectory();
        const auto ini = (unity::prototype::driver::settings.directory / L"UnityPrototype.ini").wstring();
        if (unity::prototype::driver::settings.directory.empty() ||
            GetPrivateProfileIntW(L"prototype", L"enabled", 0, ini.c_str()) != 1) return TRUE; // dormant
        if (const auto thread = CreateThread(nullptr, 0, unity::prototype::driver::worker, nullptr, 0, nullptr)) CloseHandle(thread);
    } catch (...) {}
    return TRUE;
}
