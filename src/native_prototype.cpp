#include "native_visuals.hpp"
#include "native_host_profiles.h"
#include "native_vehicle_textures.h"
#include "native_weapon_assets.h"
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
void* lookupIn(std::uint32_t poolPointer, std::uint32_t getter, std::uint32_t handle) noexcept {
    void* pool{};
    PoolPrefix p{};
    if (!readAt(poolPointer, pool) || !read(pool, &p, sizeof(p)) || !p.objects ||
        !p.flags || p.size <= 0 || p.size > 65536 || (handle >> 8) >= static_cast<unsigned>(p.size)) return nullptr;
    unsigned char flags{};
    if (!read(p.flags + (handle >> 8), &flags, 1) || (flags & 0x80) || flags != (handle & 0xFF)) return nullptr;
    return fn<void* (__cdecl*)(int)>(getter)(static_cast<int>(handle));
}
void* lookup(std::uint32_t handle) noexcept { return lookupIn(vehiclePoolPointer, getVehicle, handle); }
// Weapon prototype entity ops: the entity is the ped, its "model" is the model of
// the weapon it currently holds, and its stock clump is its weapon object.
void* lookupPed(std::uint32_t handle) noexcept { return lookupIn(pedPoolPointer, getPed, handle); }
int weaponModel(void* ped) noexcept {
    std::int32_t result{};
    return field(ped, pedWeaponModel, result) ? result : -1;
}
void* weaponObject(void* ped) noexcept {
    void* result{};
    return field(ped, pedWeaponObject, result) ? result : nullptr;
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
void* __cdecl hooked(void* clump);
bool gatewayOwned() noexcept;          // this module's gateway patch is installed and its state is certain
bool gatewayPrepareAllowed() noexcept; // fail-closed gate for a session Prepare (SessionLifecycle::prepareAllowed)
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
            std::array<unsigned char,16> live{}, disk{};
            std::memcpy(disk.data(), bytes.data()+raw, disk.size());
            // A second combined session validates the host while the first session's
            // gateway is installed: only that exact own patch at the RpClumpRender entry
            // is accepted (see entrySpanApproved); every other span must equal the disk.
            const auto hook = address == profile->clumpRender && gatewayOwned() ? reinterpret_cast<std::uintptr_t>(&hooked) : 0;
            return VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) &&
                info.AllocationBase == reinterpret_cast<void*>(image_base) && info.Type == MEM_IMAGE &&
                info.State == MEM_COMMIT && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) &&
                readAt(address, live) && entrySpanApproved(live, disk, address, hook);
        }
        return false;
    };
    for (auto address : functions(*profile)) if (!check(address)) return nullptr;
    for (auto address : {getVehicle, getPed, registerReference, cleanupReference, entityDrawCall, scriptProcessOneCommand})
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
// Weapon prototype: the stock base weapon (AK-47, plugin-sdk MODEL_AK47 / WEAPONTYPE_AK47,
// data\default.ide 355) whose appearance the two custom variants replace per ped.
inline constexpr int baseWeaponModel = 355, baseWeaponType = 30;
std::uint32_t gunflashRemoved{}; // gunflash atomics removed by the most recent weapon Prepare (owner thread)
const char* prepareWeapon(const std::filesystem::path& root, const VehicleAsset& asset, NativeAssetData& data) noexcept {
    std::uint32_t removed{};
    if (const auto reason = prepare_weapon_asset(root, asset, data, &removed)) return reason;
    gunflashRemoved += removed;
    return nullptr;
}

// One context per cosmetic session (vehicle, weapon). Each owns its registry, backend,
// resolver, clones and router; the sessions share only the gateway and the host profile.
struct Context {
    DWORD thread = GetCurrentThreadId();
    Session kind;
    AssetRegistry registry;
    ResidentBackend backend;
    LocalResolver resolver;
    VisualSystem visuals;
    FixedCloneSet weapons; // Session::Weapon clone source
    DrawRouter router;
    bool prepared{};
    Context(const std::filesystem::path& root, const HostProfile& profile, Session k)
        : kind(k),
          backend(nativeOps(profile), thread, root / L"UnityAssets", k == Session::Weapon ? prepareWeapon : prepareVehicle),
          resolver(k == Session::Weapon ? EntityOps{lookupPed,weaponModel,weaponObject,registerRef,hasReference,unregisterRef}
                                        : EntityOps{lookup,model,stock,registerRef,hasReference,unregisterRef},
              thread, k == Session::Weapon ? baseWeaponModel : 560),
          visuals(resolver,backend,registry), router(resolver,backend,visuals,thread) {
        if (k == Session::Weapon) router.configure({weaponDrawCaller, weaponLeftDrawCaller}, &weapons);
    }
};
std::array<Context*, sessionCount> sessions{}; // Stable heap ownership; never destroyed under loader lock.
Context*& session(Session s) noexcept { return sessions[static_cast<std::size_t>(s)]; }
SessionDispatch dispatch; // routes each draw to at most one session by call site
std::atomic<DWORD> ownerThread{};
std::atomic<Render> gateway{};

bool patchUncertain{};
std::array<unsigned char,8> patched{};
std::atomic<unsigned> activeDraws{};

void* __cdecl hooked(void* clump) {
    const auto original = gateway.load();
    if (!original) return clump;
    ++activeDraws;
    auto* result = clump;
    if (ownerThread.load() == GetCurrentThreadId())
        result = dispatch.draw(clump, reinterpret_cast<std::uintptr_t>(_ReturnAddress()), original);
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
bool ownerThreadQuiet() noexcept { return ownerThread.load() == GetCurrentThreadId() && !activeDraws.load(); }
bool owner(Session s) noexcept { return session(s) && ownerThreadQuiet(); }
// Both sessions must run on the same owner thread (the game thread).
bool ownerThreadFree() noexcept { const auto t = ownerThread.load(); return !t || t == GetCurrentThreadId(); }
// Publishes a prepared-to-be context; failed later steps keep it for Stop to clean up.
bool publish(Session s, std::unique_ptr<Context>& fresh) noexcept {
    auto* ctx = fresh.release();
    session(s) = ctx;
    ownerThread.store(ctx->thread);
    return dispatch.attach(s, ctx->router);
}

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
        if (session(Session::Vehicle) || !fixture || a == b || a == c || b == c || !ownerThreadFree()) return FALSE;
        if (!gatewayPrepareAllowed()) return FALSE; // uncertain gateway integrity: fail closed before any allocation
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
        auto fresh = std::make_unique<Context>(root, *host, Session::Vehicle);
        if (std::string_view(fresh->registry.load_verified(root,key,{})) != "assets_manifest_loaded") return FALSE;
        const auto* va = fresh->registry.find("variant_a");
        const auto* vb = fresh->registry.find("variant_b");
        if (!va || !vb || va->base_model != 560 || vb->base_model != 560) return FALSE;
        // Publish the stable storage before registration. Failed cleanup retains it.
        if (!publish(Session::Vehicle, fresh)) return FALSE;
        auto* context = session(Session::Vehicle);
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
namespace {
// Both weapon draw call sites must still be exactly "load CPed::m_pWeaponObject,
// push it, CALL the profile's RpClumpRender" (statically verified on the approved
// EU image), so the caller filter can only ever match a ped weapon draw.
bool weaponCallSitesOriginal() noexcept {
    struct Site { std::uint32_t at; std::uint8_t reg; std::uint32_t ret; };
    for (const Site& s : {Site{0x733080, 0x8B, weaponDrawCaller}, Site{0x733112, 0x93, weaponLeftDrawCaller}}) {
        std::array<std::uint8_t, 12> live{};
        const auto rel = static_cast<std::uint32_t>(host->clumpRender - s.ret);
        std::array<std::uint8_t, 12> expected{0x8B, s.reg, 0xF4, 0x04, 0x00, 0x00, static_cast<std::uint8_t>(s.reg == 0x8B ? 0x51 : 0x52), 0xE8,
            static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16), static_cast<std::uint8_t>(rel >> 24)};
        if (s.at + 12 != s.ret || s.at + 7 != (s.reg == 0x8B ? weaponDrawCall : weaponLeftDrawCall) ||
            !readAt(s.at, live) || live != expected) return false;
    }
    return true;
}
const char* weaponPrepareReason = "";
}
// Development weapon session: a = custom weapon A, b = custom weapon B, c = stock.
// Each handle is a ped (CPools::GetPedRef handle) currently holding the base weapon.
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePrepareWeapons(const wchar_t* fixture,
    std::uint32_t a, std::uint32_t b, std::uint32_t c) noexcept {
    weaponPrepareReason = "invalid_arguments";
    try {
        if (session(Session::Weapon) || !fixture || a == b || a == c || b == c || !ownerThreadFree()) return FALSE;
        weaponPrepareReason = "gateway_state_uncertain";
        if (!gatewayPrepareAllowed()) return FALSE; // uncertain gateway integrity: fail closed before any allocation
        weaponPrepareReason = "host_not_approved";
        const auto* profile = compatible();
        if (!profile || (host && host != profile)) return FALSE;
        host = profile;
        weaponPrepareReason = "samp_loaded";
        if (GetModuleHandleW(L"samp.dll")) return FALSE;
        weaponPrepareReason = "weapon_call_sites_not_original";
        if (!weaponCallSitesOriginal()) return FALSE;
        weaponPrepareReason = "peds_must_hold_base_weapon";
        auto* pa = lookupPed(a); auto* pb = lookupPed(b); auto* pc = lookupPed(c);
        if (weaponModel(pa) != baseWeaponModel || weaponModel(pb) != baseWeaponModel || weaponModel(pc) != baseWeaponModel) return FALSE;
        const auto wa = weaponObject(pa), wb = weaponObject(pb), wc = weaponObject(pc);
        if (!wa || !wb || !wc || wa == wb || wa == wc || wb == wc) return FALSE;
        weaponPrepareReason = "module_pin_failed";
        HMODULE pinned{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&UnityPrototypePrepareWeapons), &pinned)) return FALSE;
        weaponPrepareReason = "fixture_key_invalid";
        const std::filesystem::path root(fixture);
        std::array<std::uint8_t,uc::security::kPublicKeyBlobSize> key{};
        std::ifstream keyFile(root / L"fixture.public", std::ios::binary);
        if (!keyFile.read(reinterpret_cast<char*>(key.data()), key.size()) || keyFile.peek() != EOF) return FALSE;
        std::vector<VehicleAsset> assets;
        if (const auto reason = load_weapon_assets(root / L"UnityAssets", key, {}, assets)) { weaponPrepareReason = reason; return FALSE; }
        weaponPrepareReason = "weapon_variants_missing";
        const VehicleAsset* va{};
        const VehicleAsset* vb{};
        for (const auto& asset : assets) {
            if (asset.asset_id == "weapon_a") va = &asset;
            if (asset.asset_id == "weapon_b") vb = &asset;
        }
        if (!va || !vb || va->base_model != baseWeaponModel || vb->base_model != baseWeaponModel) return FALSE;
        gunflashRemoved = 0;
        auto fresh = std::make_unique<Context>(root, *host, Session::Weapon);
        // Publish the stable storage before registration. Failed cleanup retains it.
        weaponPrepareReason = "session_attach_failed";
        if (!publish(Session::Weapon, fresh)) return FALSE;
        auto* context = session(Session::Weapon);
        weaponPrepareReason = "bind_failed";
        if (!context->resolver.bind({1,1,1},a) || !context->resolver.bind({1,2,1},b) || !context->resolver.bind({1,3,1},c)) return FALSE;
        if (const auto reason = context->weapons.load(context->backend, 1, *va)) { weaponPrepareReason = reason; return FALSE; }
        if (const auto reason = context->weapons.load(context->backend, 2, *vb)) { weaponPrepareReason = reason; return FALSE; }
        weaponPrepareReason = "";
        context->prepared = true;
        return TRUE;
    } catch (...) { weaponPrepareReason = "exception"; return FALSE; }
}
// Session-scoped exports take `session` = 0 (vehicle) or 1 (weapon).
namespace {
// Engine-facing gateway operations used by the shared session lifecycle.
bool installEntry(void*, bool& patchedNow) noexcept {
    patchedNow = false;
    try { if (!host || compatible() != host) return false; } catch (...) { return false; }
    std::array<unsigned char,8> live{};
    if (!readAt(liveEntry(), live) || live != originalEntry) return false;
    // The JMP must be encoded relative to the live profile entry and land exactly on
    // hooked's first instruction (a US-relative encoding on 1.0 EU landed 0x50 bytes in).
    const auto hookTarget = reinterpret_cast<std::uintptr_t>(&hooked);
    const auto encoded = gatewayPatch(hookTarget, liveEntry());
    if (gatewayTarget(encoded, liveEntry()) != hookTarget) return false;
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
        if (!read(at, bytes.data(), bytes.size()) || bytes != expected(at)) return false;
    } else {
        auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!trampoline) return false;
        const auto bytes = expected(trampoline);
        std::memcpy(trampoline, bytes.data(), bytes.size());
        DWORD old{};
        if (!VirtualProtect(trampoline,16,PAGE_EXECUTE_READ,&old) || !FlushInstructionCache(GetCurrentProcess(),trampoline,16)) {
            VirtualFree(trampoline,0,MEM_RELEASE); return false;
        }
        gateway.store(reinterpret_cast<Render>(trampoline));
    }
    patched = encoded;
    patchedNow = cas(originalEntry,patched);
    // A published gateway/module is intentionally retained until process exit.
    return patchedNow && !patchUncertain;
}
bool restoreEntry(void*) noexcept { return cas(patched, originalEntry); }
bool entryIntact(void*) noexcept {
    std::array<unsigned char,8> live{};
    return !patchUncertain && gateway.load() && readAt(liveEntry(), live) && live == patched;
}
bool entryUncertain(void*) noexcept { return patchUncertain; }
SessionLifecycle lifecycle(dispatch, GatewayOps{nullptr, installEntry, restoreEntry, entryIntact, entryUncertain});
// Own patch accepted by host validation only while its state is certain.
bool gatewayOwned() noexcept { return lifecycle.installed() && !patchUncertain; }
bool gatewayPrepareAllowed() noexcept { return lifecycle.prepareAllowed(); }
}
bool sessionArg(int value, Session& out) noexcept {
    if (value != 0 && value != 1) return false;
    out = static_cast<Session>(value);
    return true;
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePump(int which) noexcept {
    Session s{};
    if (!sessionArg(which, s) || !owner(s) || !session(s)->prepared) return FALSE;
    auto* context = session(s);
    void* engine{};
    std::array<unsigned char,8> live{};
    if (!readAt(engineInstance, engine) || !engine || (lifecycle.installed() && (!readAt(liveEntry(), live) || live != patched))) {
        dispatch.routeNone(); // the shared entry is no longer ours: no session may route
        return FALSE;
    }
    try {
        if (s == Session::Vehicle) context->visuals.pump(); // weapon clones are made by Prepare
        return context->backend.healthy();
    }
    catch (...) { dispatch.route(s, false); return FALSE; }
}
// Shared gateway: installed once for the first enabling session and reused (after
// verification) by the other; the entry is restored only when no session remains.
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeInstallGateway() noexcept {
    // External driver must first prove thread ownership, entry quiescence and pre-shutdown cleanup.
    bool anyPrepared = false;
    for (auto* ctx : sessions) anyPrepared = anyPrepared || (ctx && ctx->prepared);
    if (!ownerThreadQuiet() || !anyPrepared || patchUncertain) return FALSE;
    return lifecycle.acquire() != GatewayAcquire::Failed ? TRUE : FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeEnable(int which, Eligible predicate) noexcept {
    Session s{};
    if (!sessionArg(which, s) || !owner(s)) return FALSE;
    auto* context = session(s);
    if (!context->prepared || !lifecycle.installed() || patchUncertain || !predicate || context->router.faults() ||
        !context->backend.healthy() || !dispatch.attached(s)) return FALSE;
    std::array<unsigned char,8> live{};
    if (!readAt(liveEntry(),live) || live != patched) return FALSE;
    if (s == Session::Weapon) {
        // Both custom clones must exist; weapon clones need no per-draw presentation.
        for (std::uint16_t id : {std::uint16_t{1}, std::uint16_t{2}}) {
            const auto cloneId = context->weapons.drawSelection(id);
            if (!cloneId || !context->backend.clump(*cloneId)) return FALSE;
        }
        context->router.enable(predicate);
        return lifecycle.enable(s) ? TRUE : FALSE;
    }
    if (context->visuals.state(1) != State::Active || context->visuals.state(2) != State::Active) return FALSE;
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
    return lifecycle.enable(s) ? TRUE : FALSE;
}
// Emergency switch: no session routes any draw (stock draws only).
extern "C" __declspec(dllexport) void __cdecl UnityPrototypeDisable() noexcept { dispatch.routeNone(); }
// Stops one session; the other session's routing, clones, bindings and presentation
// state are untouched. The shared entry is restored only by the last session.
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeStop(int which) noexcept {
    Session s{};
    if (!sessionArg(which, s)) return FALSE;
    dispatch.route(s, false);
    if (!owner(s)) return FALSE;
    auto* context = session(s);
    context->router.disable();
    if (s == Session::Vehicle) { wheelRest = {}; expectedWheels = {}; } // vehicle presentation state only
    const bool stopped = lifecycle.stop(s, [&]() noexcept {
        void* engine{};
        if (!readAt(engineInstance, engine) || !engine) return false;
        if (s == Session::Weapon) {
            // No draw is in flight (owner() checked activeDraws) and routing is off.
            if (!context->weapons.release(context->backend)) return false;
        } else {
            context->visuals.endSession();
            context->visuals.drain();
        }
        return context->resolver.clear() && context->backend.empty() && !patchUncertain;
    });
    if (!stopped) return FALSE;
    delete context;
    session(s) = nullptr;
    if (!dispatch.any() && !session(Session::Vehicle) && !session(Session::Weapon)) ownerThread.store(0);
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
    std::filesystem::path directory, fixture, weaponFixture;
    bool stationaryOnly{true};
    float wheelScale{};
};
Settings settings;
SRWLOCK logLock = SRWLOCK_INIT;
Stage stage{Stage::Idle};       // vehicle session
Stage weaponStage{Stage::Idle}; // weapon session
unsigned loadTicks{};
bool armHeld{}, stopHeld{}, weaponSpawnHeld{}, weaponArmHeld{};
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
// Weapon presentation: the router has already matched the bound ped, its current
// weapon model (the base weapon) and its live weapon object; nothing else to narrow.
bool __cdecl eligibleWeapon(void* ped, void* weapon) noexcept { return ped && weapon; }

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
script::OwnedHandles<3> spawned; // left = custom A, middle = custom B, right = stock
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
// State of a script-created entity handle. Removed only when readable pool data proves
// the slot is free or now holds another entity; unreadable pool or entity data is Unknown,
// so ownership is never dropped on a failed read.
script::EntityState probeIn(std::uint32_t poolPointer, std::uint32_t getter, std::uint32_t handle, void*& entity) noexcept {
    entity = nullptr;
    void* pool{};
    PoolPrefix p{};
    if (!readAt(poolPointer, pool) || !read(pool, &p, sizeof(p)) || !p.objects || !p.flags || p.size <= 0 || p.size > 65536)
        return script::EntityState::Unknown;
    if ((handle >> 8) >= static_cast<unsigned>(p.size)) return script::EntityState::Removed;
    unsigned char flags{};
    if (!read(p.flags + (handle >> 8), &flags, 1)) return script::EntityState::Unknown;
    if ((flags & 0x80) || flags != (handle & 0xFF)) return script::EntityState::Removed; // free or reused slot
    entity = fn<void* (__cdecl*)(int)>(getter)(static_cast<int>(handle));
    return entity ? script::EntityState::Present : script::EntityState::Unknown;
}
script::EntityState carState(std::uint32_t handle) noexcept {
    void* entity{};
    const auto state = probeIn(vehiclePoolPointer, getVehicle, handle, entity);
    if (state != script::EntityState::Present) return state;
    std::uint16_t id{};
    if (!field(entity, 0x22, id)) return script::EntityState::Unknown;
    return id == 560 ? script::EntityState::Present : script::EntityState::Removed; // slot holds another vehicle
}
bool spawnedAlive(std::size_t i) noexcept { return spawned[i] && carState(spawned[i]) == script::EntityState::Present; }
// Returns true when no test vehicle remains owned. A failed release or an unreadable
// vehicle keeps the handle so F8 can retry it; F6/F7 are refused while cleanup is pending.
bool releaseSpawned(const char* reason) noexcept {
    const auto result = spawned.release(carState, [](std::uint32_t handle) noexcept {
        script::Code release(script::MarkCarAsNoLongerNeeded);
        release.integer(static_cast<std::int32_t>(handle));
        return run(release, nullptr, 0, nullptr, "vehicle_release_interface_failure");
    });
    char detail[176]{};
    std::snprintf(detail, sizeof(detail), "reason=%s released=%u gone=%u failed=%u uncertain=%u", reason,
        static_cast<unsigned>(result.released), static_cast<unsigned>(result.gone), static_cast<unsigned>(result.failed),
        static_cast<unsigned>(result.uncertain));
    if (!result.clean()) note("test_vehicles_release_incomplete_retained", detail);
    else if (result.released || result.gone) note("test_vehicles_released", detail);
    return result.clean();
}
bool vehicleCleanupPending(const char* event) noexcept {
    if (spawned.prune(carState)) { note(event, "test_vehicle_ownership_unresolved_press_F8_to_retry_release"); return true; }
    if (!spawned.cleanupPending()) return false;
    note(event, "test_vehicle_cleanup_pending_press_F8_to_retry_release");
    return true;
}
void spawn() noexcept {
    if (vehicleCleanupPending("spawn_rejected")) return;
    if (!spawned.empty()) { note("spawn_rejected_already_spawned", "press_F8_to_release_first"); return; }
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
        spawned.set(i, static_cast<std::uint32_t>(handle));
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

// --- Development weapon test (F9 spawn, F10 arm) through the same script VM ---
// The player and two script peds hold the stock base weapon (AK-47). F10 binds
// player = custom weapon A, left ped = custom weapon B, right ped = stock.
script::OwnedHandles<2> armedPeds; // left = custom B, right = stock
inline constexpr std::int32_t testPedModel = 7, testPedType = 4, testAmmo = 120; // male01, PEDTYPE_CIVMALE
script::EntityState pedState(std::uint32_t handle) noexcept {
    void* entity{};
    return probeIn(pedPoolPointer, getPed, handle, entity);
}
bool pedAlive(std::size_t i) noexcept { return armedPeds[i] && pedState(armedPeds[i]) == script::EntityState::Present; }
// Returns true when no test ped remains owned. A failed release or an unreadable ped
// keeps the handle so F8 can retry it; F9/F10 are refused while cleanup is pending.
bool releasePeds(const char* reason) noexcept {
    const auto result = armedPeds.release(pedState, [](std::uint32_t handle) noexcept {
        script::Code release(script::MarkCharAsNoLongerNeeded);
        release.integer(static_cast<std::int32_t>(handle));
        return run(release, nullptr, 0, nullptr, "ped_release_interface_failure");
    });
    char detail[176]{};
    std::snprintf(detail, sizeof(detail), "reason=%s released=%u gone=%u failed=%u uncertain=%u", reason,
        static_cast<unsigned>(result.released), static_cast<unsigned>(result.gone), static_cast<unsigned>(result.failed),
        static_cast<unsigned>(result.uncertain));
    if (!result.clean()) note("test_peds_release_incomplete_retained", detail);
    else if (result.released || result.gone) note("test_peds_released", detail);
    return result.clean();
}
bool pedCleanupPending(const char* event) noexcept {
    if (armedPeds.prune(pedState)) { note(event, "test_ped_ownership_unresolved_press_F8_to_retry_release"); return true; }
    if (!armedPeds.cleanupPending()) return false;
    note(event, "test_ped_cleanup_pending_press_F8_to_retry_release");
    return true;
}
bool playerCharacter(std::int32_t& character, const char* event) noexcept {
    bool playing{};
    script::Code isPlaying(script::IsPlayerPlaying);
    isPlaying.integer(0);
    if (!run(isPlaying, nullptr, 0, &playing, event)) return false;
    if (!playing) { note("weapon_rejected_player_state", "player_not_playing"); return false; }
    character = -1;
    script::Code playerChar(script::GetPlayerChar);
    playerChar.integer(0).output();
    if (!run(playerChar, &character, 1, nullptr, event)) return false;
    if (character <= 0) { note("weapon_rejected_player_state", "player_char_unavailable"); return false; }
    return true;
}
bool giveBaseWeapon(std::int32_t character) noexcept {
    script::Code give(script::GiveWeaponToChar);
    give.integer(character).integer(baseWeaponType).integer(testAmmo);
    script::Code select(script::SetCurrentCharWeapon);
    select.integer(character).integer(baseWeaponType);
    return run(give, nullptr, 0, nullptr, "weapon_spawn_interface_failure") &&
        run(select, nullptr, 0, nullptr, "weapon_spawn_interface_failure");
}
void spawnArmed() noexcept {
    if (pedCleanupPending("weapon_spawn_rejected")) return;
    if (!armedPeds.empty()) { note("weapon_spawn_rejected_already_spawned", "press_F8_to_release_first"); return; }
    std::int32_t character{};
    if (!playerCharacter(character, "weapon_spawn_interface_failure")) return;
    std::int32_t position[3]{}, heading{};
    script::Code coordinates(script::GetCharCoordinates);
    coordinates.integer(character).output().output().output();
    script::Code facing(script::GetCharHeading);
    facing.integer(character).output();
    if (!run(coordinates, position, 3, nullptr, "weapon_spawn_interface_failure") ||
        !run(facing, &heading, 1, nullptr, "weapon_spawn_interface_failure")) return;
    float x{}, y{}, h{};
    std::memcpy(&x, &position[0], 4); std::memcpy(&y, &position[1], 4); std::memcpy(&h, &heading, 4);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(h) || std::fabs(x) > 4000.f || std::fabs(y) > 4000.f) {
        note("weapon_rejected_player_state", "player_position_out_of_range");
        return;
    }
    const std::int32_t models[2]{baseWeaponModel, testPedModel};
    auto unneeded = [&] {
        for (auto m : models) { script::Code c(script::MarkModelAsNoLongerNeeded); c.integer(m); run(c); }
    };
    for (auto m : models) {
        script::Code request(script::RequestModel);
        request.integer(m);
        if (!run(request, nullptr, 0, nullptr, "weapon_spawn_interface_failure")) { unneeded(); return; }
    }
    script::Code load(script::LoadAllModelsNow);
    if (!run(load, nullptr, 0, nullptr, "weapon_spawn_interface_failure")) { unneeded(); return; }
    for (auto m : models) {
        bool ready{};
        script::Code loaded(script::HasModelLoaded);
        loaded.integer(m);
        if (!run(loaded, nullptr, 0, &ready, "weapon_spawn_interface_failure") || !ready) {
            unneeded(); note("weapon_spawn_rejected_game_state", "models_not_loaded"); return;
        }
    }
    bool ok = giveBaseWeapon(character);
    // Two peds 4 m ahead, 2.5 m left and right of the player's line of sight, facing the player.
    const auto places = script::sideBySide(x, y, h, 4.f, 2.5f);
    for (std::size_t i = 0; i < armedPeds.size() && ok; ++i) {
        const auto& place = places[i ? 2 : 0];
        std::int32_t handle{};
        script::Code create(script::CreateChar);
        // z <= -100 lets the CREATE_CHAR handler place the ped on the ground.
        create.integer(testPedType).integer(testPedModel).real(place.x).real(place.y).real(-100.f).output();
        ok = run(create, &handle, 1, nullptr, "weapon_spawn_interface_failure") && handle > 0;
        if (!ok) break;
        armedPeds.set(i, static_cast<std::uint32_t>(handle));
        script::Code turn(script::SetCharHeading);
        turn.integer(handle).real(place.heading);
        ok = pedAlive(i) && run(turn, nullptr, 0, nullptr, "weapon_spawn_interface_failure") && giveBaseWeapon(handle);
    }
    unneeded(); // peds and weapon objects keep their own model references
    if (!ok) { note("weapon_spawn_failed", "releasing_partial_spawn"); releasePeds("weapon_spawn_failed"); return; }
    char detail[160]{};
    std::snprintf(detail, sizeof(detail), "player=0x%X left=0x%X right=0x%X weapon_model=%d", static_cast<unsigned>(character),
        armedPeds[0], armedPeds[1], baseWeaponModel);
    note("test_peds_spawned", detail);
}

// --- Combined sessions: vehicle (F6/F7) and weapon (F9/F10) run side by side ---
// Each session starts, stops and faults on its own and owns its own test entities
// (vehicles, peds). F7/F10 toggle one session (its entities stay for re-arming);
// F8 stops every session and releases all test entities.
Stage& stageOf(Session s) noexcept { return s == Session::Vehicle ? stage : weaponStage; }
const char* nameOf(Session s) noexcept { return s == Session::Vehicle ? "vehicle" : "weapon"; }
bool releaseOwned(Session s, const char* reason) noexcept {
    return s == Session::Vehicle ? releaseSpawned(reason) : releasePeds(reason);
}
// A failed stop keeps routing off and keeps every resource of that session (Faulted).
bool stopSession(Session s, const char* reason, bool release) noexcept {
    dispatch.route(s, false);
    char detail[128]{};
    std::snprintf(detail, sizeof(detail), "session=%s reason=%s", nameOf(s), reason);
    if (session(s) && !UnityPrototypeStop(static_cast<int>(s))) {
        stageOf(s) = Stage::Faulted;
        note("stop_failed_routing_disabled_resources_retained", detail);
        return false;
    }
    stageOf(s) = Stage::Idle;
    note("stopped", detail);
    if (release) releaseOwned(s, reason);
    return true;
}
void stop(Session s, const char* reason) noexcept { stopSession(s, reason, true); }
void stopAll() noexcept {
    for (const auto s : {Session::Vehicle, Session::Weapon}) {
        if (session(s) || stageOf(s) != Stage::Idle)
            stopSession(s, stageOf(s) == Stage::Faulted ? "retry_stop" : "user_stop", true);
        else releaseOwned(s, "user_release");
    }
}
bool gatewayReady() noexcept {
    const bool shared = lifecycle.installed();
    if (!UnityPrototypeInstallGateway()) return false;
    note(shared ? "gateway_shared_with_active_session" : "gateway_installed_passthrough", host ? host->name.data() : "");
    return true;
}
void arm() noexcept {
    if (dispatch.sharedFault()) { note("arm_rejected", "shared_render_state_fault_restart_game"); return; }
    if (vehicleCleanupPending("arm_rejected")) return;
    std::array<std::uint32_t, 3> handles{};
    char detail[160]{};
    const char* source = "pool_scan";
    if (spawnedAlive(0) && spawnedAlive(1) && spawnedAlive(2)) {
        handles = {spawned[0], spawned[1], spawned[2]}; // left = custom A, middle = custom B, right = stock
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
        if (session(Session::Vehicle)) stop(Session::Vehicle, "prepare_failed");
        return;
    }
    note("prepared", detail);
    stage = Stage::Loading;
    loadTicks = 0;
}
void armWeapons() noexcept {
    if (settings.weaponFixture.empty()) { note("arm_weapons_rejected", "weapon_fixture_not_configured"); return; }
    if (dispatch.sharedFault()) { note("arm_weapons_rejected", "shared_render_state_fault_restart_game"); return; }
    if (pedCleanupPending("arm_weapons_rejected")) return;
    if (!pedAlive(0) || !pedAlive(1)) { note("arm_weapons_rejected", "press_F9_to_spawn_armed_peds_first"); return; }
    std::int32_t character{};
    if (!playerCharacter(character, "weapon_arm_interface_failure")) return;
    char detail[192]{};
    std::snprintf(detail, sizeof(detail), "custom_a=player:0x%X custom_b=0x%X stock=0x%X", static_cast<unsigned>(character),
        armedPeds[0], armedPeds[1]);
    // Prepare verifies the weapon manifest and makes both clones synchronously here,
    // at the owner-thread safe point; the gateway and routing follow in the same tick.
    if (!UnityPrototypePrepareWeapons(settings.weaponFixture.c_str(), static_cast<std::uint32_t>(character),
        armedPeds[0], armedPeds[1])) {
        char reason[256]{};
        std::snprintf(reason, sizeof(reason), "reason=%s %s", weaponPrepareReason, detail);
        note("weapon_prepare_failed", reason);
        if (session(Session::Weapon)) stop(Session::Weapon, "weapon_prepare_failed");
        return;
    }
    note("weapons_prepared", detail);
    note("gunflash_atomics_removed", std::to_string(gunflashRemoved).c_str());
    if (!gatewayReady()) { stop(Session::Weapon, "gateway_install_failed"); return; }
    if (!UnityPrototypeEnable(static_cast<int>(Session::Weapon), eligibleWeapon)) { stop(Session::Weapon, "enable_failed"); return; }
    weaponStage = Stage::Active;
    note("weapon_routing_enabled", "player_custom_a_left_custom_b_right_stock");
}
// A draw could not undo its clone transform, texture dictionary or presentation:
// that session's router already refuses clones; end that session now.
bool faulted(Session s) noexcept {
    const auto faults = session(s) ? session(s)->router.faults() : 0u;
    if (!faults) return false;
    char detail[128]{};
    std::snprintf(detail, sizeof(detail), "session=%s faults=0x%X root=%d dictionary=%d presentation=%d", nameOf(s), faults,
        (faults & faultRoot) != 0, (faults & faultDictionary) != 0, (faults & faultPresentation) != 0);
    note("presentation_restore_failed", detail);
    stop(s, "presentation_restore_failed");
    return true;
}
// The engine's current texture dictionary (shared by both sessions) could not be
// restored after a clone draw: the dispatch has already switched every session's
// routing off and refuses new routing. Stop both sessions; a session whose resources
// cannot be released safely (for example its dictionary is still current) stays
// Faulted with everything retained.
bool sharedFaultHandled{};
void handleSharedFault() noexcept {
    if (!dispatch.sharedFault() || sharedFaultHandled) return;
    sharedFaultHandled = true;
    note("shared_render_state_fault", "all_routing_disabled_custom_rendering_refused_until_restart");
    for (const auto s : {Session::Vehicle, Session::Weapon})
        if (session(s) || stageOf(s) != Stage::Idle) stop(s, "shared_render_state_fault");
}
void tickVehicle(bool toggle) noexcept {
    switch (stage) {
    case Stage::Idle:
        if (toggle) arm();
        break;
    case Stage::Loading:
        if (toggle) { stopSession(Session::Vehicle, "user_toggle", false); break; }
        if (!UnityPrototypePump(static_cast<int>(Session::Vehicle))) { stop(Session::Vehicle, "pump_failed_during_load"); break; }
        if (session(Session::Vehicle)->visuals.state(1) == State::Active && session(Session::Vehicle)->visuals.state(2) == State::Active) {
            if (!gatewayReady()) { stop(Session::Vehicle, "gateway_install_failed"); break; }
            note("generic_textures_merged", std::to_string(genericAdded).c_str());
            if (!UnityPrototypeEnable(static_cast<int>(Session::Vehicle), settings.stationaryOnly ? eligibleStationary : eligibleDriving)) {
                stop(Session::Vehicle, "enable_failed"); break;
            }
            stage = Stage::Active;
            note("routing_enabled", settings.stationaryOnly ? "stationary_only_presented" : "driving_wheels_mirrored");
        } else if (++loadTicks > 600) stop(Session::Vehicle, "load_timeout");
        break;
    case Stage::Active:
        if (faulted(Session::Vehicle)) break;
        if (toggle) { stopSession(Session::Vehicle, "user_toggle", false); break; }
        if (!UnityPrototypePump(static_cast<int>(Session::Vehicle))) stop(Session::Vehicle, "pump_failed");
        break;
    case Stage::Faulted:
        if (toggle) stopSession(Session::Vehicle, "retry_stop", false);
        break;
    }
}
void tickWeapon(bool toggle) noexcept {
    switch (weaponStage) {
    case Stage::Idle:
        if (toggle) armWeapons();
        break;
    case Stage::Loading: // not used: weapon clones are made synchronously by Prepare
    case Stage::Active:
        if (faulted(Session::Weapon)) break;
        if (toggle) { stopSession(Session::Weapon, "user_toggle", false); break; }
        if (!UnityPrototypePump(static_cast<int>(Session::Weapon))) stop(Session::Weapon, "pump_failed");
        break;
    case Stage::Faulted:
        if (toggle) stopSession(Session::Weapon, "retry_stop", false);
        break;
    }
}
void tick() noexcept {
    // Every key edge is sampled each tick; at most one key action runs per tick.
    const bool spawnKey = pressed(VK_F6, spawnHeld), armKey = pressed(VK_F7, armHeld), stopKey = pressed(VK_F8, stopHeld);
    const bool weaponSpawnKey = pressed(VK_F9, weaponSpawnHeld), weaponArmKey = pressed(VK_F10, weaponArmHeld);
    handleSharedFault();
    if (stopKey) { stopAll(); return; }
    if (spawnKey) { if (stage == Stage::Idle) spawn(); }
    else if (weaponSpawnKey) { if (weaponStage == Stage::Idle) spawnArmed(); }
    const bool keyUsed = spawnKey || weaponSpawnKey;
    tickVehicle(!keyUsed && armKey);
    tickWeapon(!keyUsed && !armKey && weaponArmKey);
}
void __cdecl gameTick() noexcept {
    fn<void (__cdecl*)()>(gta_profile::process_game)();
    __try { tick(); } __except (EXCEPTION_EXECUTE_HANDLER) {
        UnityPrototypeDisable();
        if (session(Session::Vehicle)) stage = Stage::Faulted;
        if (session(Session::Weapon)) weaponStage = Stage::Faulted;
    }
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
        wchar_t fixture[4096]{}, weaponFixture[4096]{}, scale[64]{};
        GetPrivateProfileStringW(L"prototype", L"fixture", L"", fixture, static_cast<DWORD>(std::size(fixture)), ini.c_str());
        GetPrivateProfileStringW(L"prototype", L"wheel_scale", L"", scale, static_cast<DWORD>(std::size(scale)), ini.c_str());
        GetPrivateProfileStringW(L"prototype", L"weapon_fixture", L"", weaponFixture, static_cast<DWORD>(std::size(weaponFixture)), ini.c_str());
        settings.fixture = fixture;
        settings.weaponFixture = weaponFixture;
        settings.stationaryOnly = GetPrivateProfileIntW(L"prototype", L"stationary_only", 1, ini.c_str()) != 0;
        wchar_t exe[32768]{};
        const auto length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
        const auto game = length && length < std::size(exe) ? std::filesystem::path(exe).parent_path() : std::filesystem::path{};
        settings.wheelScale = scale[0] ? std::wcstof(scale, nullptr) : ideWheelScale(game);
        if ((settings.fixture.empty() && settings.weaponFixture.empty()) || !(settings.wheelScale >= 0.1f && settings.wheelScale <= 4.0f)) {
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
                if (!settings.weaponFixture.empty()) note("weapon_keys_F9_spawn_F10_arm_F8_stop", profile->name.data());
                note("combined_sessions_F7_toggle_vehicle_F10_toggle_weapon_F8_stop_all", profile->name.data());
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
