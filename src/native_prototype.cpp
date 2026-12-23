#include "native_visuals.hpp"
#include "gta_native_profile.h"
#include <atomic>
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
    if (!readAt(0xB74494, pool) || !read(pool, &p, sizeof(p)) || !p.objects ||
        !p.flags || p.size <= 0 || p.size > 65536 || (handle >> 8) >= static_cast<unsigned>(p.size)) return nullptr;
    unsigned char flags{};
    if (!read(p.flags + (handle >> 8), &flags, 1) || (flags & 0x80) || flags != (handle & 0xFF)) return nullptr;
    return fn<void* (__cdecl*)(int)>(0x54FFF0)(static_cast<int>(handle));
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
void registerRef(void* e, void** p) noexcept { fn<void (__thiscall*)(void*, void**)>(0x571B70)(e,p); }
void unregisterRef(void* e, void** p) noexcept { fn<void (__thiscall*)(void*, void**)>(0x571A00)(e,p); }
void* frame(void* clump) noexcept {
    RwObjectPrefix object{};
    // RpClumpGetFrame uses the RwObject parent field.
    return read(clump, &object, sizeof(object)) && object.type == 2 ? object.parent : nullptr;
}
NativeOps nativeOps() noexcept {
    return {{fn<decltype(RenderWareApi::open)>(0x7ECEF0), fn<decltype(RenderWareApi::close)>(0x7ECE20),
        fn<decltype(RenderWareApi::find)>(0x7ED2D0), fn<decltype(RenderWareApi::read_dictionary)>(0x804C30),
        fn<decltype(RenderWareApi::current_dictionary)>(0x7F3A90), fn<decltype(RenderWareApi::set_dictionary)>(0x7F3A70),
        fn<decltype(RenderWareApi::destroy_dictionary)>(0x7F36A0), fn<decltype(RenderWareApi::read_clump)>(0x74B420),
        fn<decltype(RenderWareApi::destroy_clump)>(0x74A310)}, fn<decltype(NativeOps::cloneClump)>(0x749F70),
        frame, fn<decltype(NativeOps::ltm)>(0x7F0990), fn<decltype(NativeOps::transform)>(0x7F0F70),
        fn<decltype(NativeOps::update)>(0x7F0910)};
}
bool compatible() {
    if (gta_hash != UNITYCORE_GTA_HASH || reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != image_base) return false;
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path) || _wcsicmp(std::filesystem::path(path).filename().c_str(), L"gta_sa.exe")) return false;
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(64 * 1024 * 1024)) return false;
    AssetBytes bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return false;
    std::array<std::uint8_t, uc::security::kSha256Size> digest{};
    if (uc::security::Sha256(bytes, digest) != uc::security::Status::Ok) return false;
    auto hex = uc::security::ToHex(digest);
    for (auto& c : hex) if (c >= 'a' && c <= 'f') c -= 'a' - 'A';
    if (hex != gta_hash) return false;
    // Compare live native entry spans to the exact approved on-disk PE code.
    IMAGE_DOS_HEADER dos{};
    if (bytes.size() < sizeof(dos)) return false;
    std::memcpy(&dos, bytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<std::size_t>(dos.e_lfanew) > bytes.size() - sizeof(IMAGE_NT_HEADERS32)) return false;
    IMAGE_NT_HEADERS32 nt{};
    std::memcpy(&nt, bytes.data() + dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.OptionalHeader.ImageBase != image_base || nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32)) return false;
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
    for (auto address : {0x7ECEF0u,0x7ECE20u,0x7ED2D0u,0x804C30u,0x7F3A90u,0x7F3A70u,
        0x7F36A0u,0x74B420u,0x74A310u,0x749F70u,0x7F0990u,0x7F0F70u,0x7F0910u,
        0x54FFF0u,0x571B70u,0x571A00u,0x749B20u,0x53439Cu})
        if (!check(address)) return false;
    void* engine{};
    return readAt(0xC97B24, engine) && engine;
}

struct Context {
    DWORD thread = GetCurrentThreadId();
    AssetRegistry registry;
    ResidentBackend backend;
    LocalResolver resolver;
    VisualSystem visuals;
    DrawRouter router;
    bool prepared{};
    explicit Context(const std::filesystem::path& root)
        : backend(nativeOps(), thread, root / L"UnityAssets"),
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
    if (!VirtualProtect(reinterpret_cast<void*>(drawEntry), 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    const bool exchanged = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(drawEntry),to,from) == from;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(drawEntry), 8) != FALSE;
    DWORD ignored{};
    const bool restored = VirtualProtect(reinterpret_cast<void*>(drawEntry), 8, old, &ignored) != FALSE;
    if (!flushed || !restored) patchUncertain = true;
    return exchanged;
}
bool owner() noexcept { return context && ownerThread.load() == GetCurrentThreadId() && !activeDraws.load(); }
}

// Development-only exports. A separately validated SDK test driver must call
// these on the game/render owner thread at proven quiescent boundaries.
// No entry is patched merely by loading the ASI.
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePrepare(const wchar_t* fixture,
    std::uint32_t a, std::uint32_t b, std::uint32_t c) noexcept {
    try {
        if (context || !fixture || a == b || a == c || b == c || !compatible()) return FALSE;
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
        auto fresh = std::make_unique<Context>(root);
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
        context->prepared = true;
        return TRUE;
    } catch (...) { return FALSE; }
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypePump() noexcept {
    if (!owner() || !context->prepared) return FALSE;
    void* engine{};
    std::array<unsigned char,8> live{};
    if (!readAt(0xC97B24,engine) || !engine || (installed && (!readAt(drawEntry, live) || live != patched))) {
        routing.store(false);
        return FALSE;
    }
    try { context->visuals.pump(); return context->backend.healthy(); }
    catch (...) { routing.store(false); return FALSE; }
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeInstallGateway() noexcept {
    // External driver must first prove thread ownership, entry quiescence and pre-shutdown cleanup.
    if (!owner() || !context->prepared || installed || patchUncertain || gateway.load()) return FALSE;
    try { if (!compatible()) return FALSE; } catch (...) { return FALSE; }
    std::array<unsigned char,8> live{};
    if (!readAt(drawEntry, live) || live != originalEntry) return FALSE;
    auto* trampoline = static_cast<unsigned char*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!trampoline) return FALSE;
    std::memcpy(trampoline, originalEntry.data(), 7);
    trampoline[7] = 0xE9;
    const auto delta = static_cast<std::uint32_t>(drawEntry+7 - (reinterpret_cast<std::uintptr_t>(trampoline)+12));
    std::memcpy(trampoline+8,&delta,4);
    DWORD old{};
    if (!VirtualProtect(trampoline,16,PAGE_EXECUTE_READ,&old) || !FlushInstructionCache(GetCurrentProcess(),trampoline,16)) {
        VirtualFree(trampoline,0,MEM_RELEASE); return FALSE;
    }
    gateway.store(reinterpret_cast<Render>(trampoline));
    patched = gatewayPatch(reinterpret_cast<std::uintptr_t>(&hooked));
    installed = cas(originalEntry,patched);
    // A published gateway/module is intentionally retained until process exit.
    return installed && !patchUncertain;
}
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeEnable(Eligible predicate) noexcept {
    if (!owner() || !context->prepared || !installed || patchUncertain || !predicate || !context->backend.healthy() ||
        context->visuals.state(1) != State::Active || context->visuals.state(2) != State::Active) return FALSE;
    std::array<unsigned char,8> live{};
    if (!readAt(drawEntry,live) || live != patched) return FALSE;
    context->router.enable(predicate);
    routing.store(true);
    return TRUE;
}
extern "C" __declspec(dllexport) void __cdecl UnityPrototypeDisable() noexcept { routing.store(false); }
extern "C" __declspec(dllexport) BOOL __cdecl UnityPrototypeStop() noexcept {
    routing.store(false);
    if (!owner()) return FALSE;
    context->router.disable();
    if (installed) {
        if (!cas(patched,originalEntry)) return FALSE;
        installed = false;
    }
    void* engine{};
    if (!readAt(0xC97B24,engine) || !engine) return FALSE;
    context->visuals.endSession();
    context->visuals.drain();
    if (!context->resolver.clear() || !context->backend.empty() || patchUncertain) return FALSE;
    delete context;
    context = nullptr;
    ownerThread.store(0);
    return TRUE;
}
}

