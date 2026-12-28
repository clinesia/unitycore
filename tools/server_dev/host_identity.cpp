#include "host_identity.h"
#include "native_host_profiles.h"
#include "native_visuals.hpp"
#include "../dev_link_trust.h"
#include <algorithm>
#include <cstring>

namespace unity::devlink {
namespace {
using namespace unity::prototype;
constexpr std::string_view stockDllHash = "bccdb297464bd382625635be25585df07a8fa6668bc0015650708e3eb4ffcd4b";
constexpr DWORD stockEntryRva = 0x0FDB60;

template<class T>
bool read(Bytes file, std::size_t offset, T& out) noexcept {
    if (offset > file.size() || file.size() - offset < sizeof(out)) return false;
    std::memcpy(&out, file.data() + offset, sizeof(out));
    return true;
}

bool matchesImage(Bytes file, std::string_view hash, bool dll, HMODULE loaded,
    IMAGE_NT_HEADERS32& nt, std::size_t& sections) {
    Digest digest{};
    if (security::Sha256(file, digest) != security::Status::Ok) return false;
    const auto hex = security::ToHex(digest);
    if (_stricmp(hex.c_str(), hash.data()) != 0) return false;
    IMAGE_DOS_HEADER dos{};
    if (!read(file, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        !read(file, static_cast<std::size_t>(dos.e_lfanew), nt)) return false;
    sections = static_cast<std::size_t>(dos.e_lfanew) + sizeof(nt);
    if (loaded) {
        IMAGE_NT_HEADERS32 live{};
        const auto base = reinterpret_cast<std::uintptr_t>(loaded);
        if (base > UINTPTR_MAX - sections ||
            !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(base + dos.e_lfanew),
                &live, sizeof(live), nullptr) || std::memcmp(&live, &nt, sizeof(nt)) != 0) return false;
    }
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_I386 &&
        nt.FileHeader.SizeOfOptionalHeader == sizeof(IMAGE_OPTIONAL_HEADER32) &&
        nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC &&
        ((nt.FileHeader.Characteristics & IMAGE_FILE_DLL) != 0) == dll &&
        (dll ? nt.OptionalHeader.AddressOfEntryPoint == stockEntryRva :
            nt.OptionalHeader.ImageBase == gta_profile::image_base);
}

// Only read spans contained in executable, file-backed sections of the verified image.
Bytes codeAt(Bytes file, std::size_t sections, unsigned count, std::uint32_t address, std::size_t length) {
    const auto rva = address - gta_profile::image_base;
    for (unsigned i = 0; i < count; ++i) {
        IMAGE_SECTION_HEADER section{};
        if (!read(file, sections + i * sizeof(section), section)) return {};
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE) || rva < section.VirtualAddress) continue;
        const auto delta = rva - section.VirtualAddress;
        if (delta > section.SizeOfRawData || length > section.SizeOfRawData - delta) continue;
        const auto offset = static_cast<std::uint64_t>(section.PointerToRawData) + delta;
        if (offset + length > file.size()) return {};
        return file.subspan(static_cast<std::size_t>(offset), length);
    }
    return {};
}

bool matchesPair(const fs::path& directory, HMODULE loadedSamp) {
    const auto gta = readBounded(directory / L"gta_sa.exe", security::kHardMaxFileBytes);
    IMAGE_NT_HEADERS32 nt{};
    std::size_t sections{};
    const auto loadedGta = loadedSamp ? GetModuleHandleW(nullptr) : nullptr;
    if (loadedSamp && !loadedGta) return false;
    if (!matchesImage(gta, us10.sha256, false, loadedGta, nt, sections)) return false;
    const auto span = [&](std::uint32_t address, std::size_t length) -> Bytes {
        const auto disk = codeAt(gta, sections, nt.FileHeader.NumberOfSections, address, length);
        if (disk.size() != length || !loadedGta) return disk;
        std::array<std::uint8_t, 16> live{};
        if (length > live.size() || !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                live.data(), length, nullptr) || !std::equal(disk.begin(), disk.end(), live.begin())) return {};
        return disk;
    };
    const auto render = span(us10.clumpRender, originalEntry.size());
    if (!std::ranges::equal(render, originalEntry)) return false;
    for (const auto site : {entityDrawCall, weaponDrawCall, weaponLeftDrawCall}) {
        const auto call = span(site, 5);
        std::uint32_t displacement{};
        if (call.size() != 5 || call[0] != 0xE8 || !read(call, 1, displacement) ||
            site + 5 + displacement != us10.clumpRender) return false;
    }
    const auto samp = readBounded(directory / L"samp.dll", security::kHardMaxFileBytes);
    return matchesImage(samp, stockDllHash, true, loadedSamp, nt, sections);
}

fs::path modulePath(HMODULE module) {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) return {};
    path.resize(size);
    return path;
}
}

bool matchesHostFiles(const fs::path& directory) noexcept {
    try { return matchesPair(directory, nullptr); }
    catch (...) { return false; }
}

bool matchesLoadedHost() noexcept {
    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != gta_profile::image_base) return false;
    HMODULE samp{};
    if (!GetModuleHandleExW(0, L"samp.dll", &samp)) return false;
    bool match = false;
    try {
        const auto gta = modulePath(nullptr);
        const auto dll = modulePath(samp);
        match = !gta.empty() && !dll.empty() && _wcsicmp(gta.filename().c_str(), L"gta_sa.exe") == 0 &&
            fs::equivalent(dll, gta.parent_path() / L"samp.dll") && matchesPair(gta.parent_path(), samp);
    } catch (...) {}
    FreeLibrary(samp);
    return match;
}
}
