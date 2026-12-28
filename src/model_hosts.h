#pragma once
#include "gta_native_profile.h"
#include "native_host_profiles.h"
#include <span>

// GTA 1.0 US and EU layouts with SA-MP 0.3.DL-R1. A file is recognised by the code this module relies on,
// not by its whole-file hash: header flags (large address aware), icons, no-CD and intro patches do not matter.
namespace unity::models {
using ReadMemory = bool (*)(const void* address, void* out, std::size_t size) noexcept;
struct HostPair {
    std::string_view name;
    const prototype::HostProfile* profile;
    std::uint32_t process_wrapper_rva;
    std::uint32_t set_geometry, geometry_add_ref, geometry_release; // RpAtomicSetGeometry and RpGeometry reference helpers
};
using FileBytes = std::span<const std::uint8_t>;
// File bytes behind a virtual address of a 32-bit image; false when the file holds none.
bool image_bytes(FileBytes image, std::uint32_t address, std::span<std::uint8_t> out) noexcept;
struct HostMatch {
    const HostPair* pair{};  // null: not approved, see reason
    const char* reason{};    // game_file_unreadable, game_version, game_code_modified, samp_version
    std::uint32_t address{}; // game_code_modified: the first function that differs
};
HostMatch match_host(FileBytes exe, FileBytes samp) noexcept;
// Highest referenced RVA in the known Addon layout (CALL in audio_after_entry).
inline constexpr std::uint32_t audio_last_rva = gta_profile::audio_after_rva + 18 + 0x7BD2C7;
// The CGame::Process call site is exactly SA-MP's own wrapper between approved neighbours.
// snapshot receives the live 8-byte word that holds the CALL.
bool tick_chain_approved(const HostPair& host, std::uint32_t samp_base, std::uint32_t audio_base,
    std::array<unsigned char, 8>& snapshot, ReadMemory read) noexcept;
// Return addresses of the RpClumpRender calls that draw one CEntity: the stock call, or the calls inside a mod's
// handler that replaced it. SAMPFix 1.0.0.299 (samp.asi) writes a JMP over the CALL, calls RpClumpRender through a
// pointer and jumps back behind the CALL. All of that is checked in live memory. All zero: not recognised.
using DrawCallers = std::array<std::uintptr_t, 4>;
DrawCallers entity_draw_callers(const std::array<unsigned char, 16>& disk, std::uint32_t clump_render, ReadMemory read) noexcept;
bool geometry_functions_original(const HostPair& host, ReadMemory read) noexcept;
// The vehicle colour table the game code currently uses: SA-MP's 256 colours, the stock
// 128, or {0, 0} when the code operands are neither.
struct ColourTable { std::uint32_t address{}, count{}; };
ColourTable vehicle_colours(std::uint32_t samp_base, ReadMemory read) noexcept;
// The server marks a custom car by starting its number plate text with this colour code. SA-MP
// removes colour codes before it draws a plate. Must equal CUSTOM_MODEL_PLATE_MARK of the gamemode.
inline constexpr std::string_view customPlateMark = "{C0DE01}";
// True when SA-MP holds a marked plate text for this live game vehicle. Anything unreadable: false, the car stays stock.
// Slot 5 belongs to the pistol in weaponbody.pwn. Rebuild on each weapon tick.
struct PistolMarks {
    struct Mark { std::uint32_t ped, object; };
    std::array<Mark, 1005> entries{};
    std::size_t count{};
    // Slot 5 of the player on this computer, marked or not. Diagnostics only.
    struct Own { std::uint32_t ped{}, active{}, model{}; std::array<float, 3> scale{}; bool operator==(const Own&) const = default; } own{};
    void refresh(std::uint32_t samp, ReadMemory read) noexcept;
    bool contains(const void* entity, bool held) const noexcept;
};
// Why a vehicle is or is not custom. NoPool: SA-MP data unreadable. Unknown: no used SA-MP slot owns it.
enum class CarMark : std::uint8_t { NoPool, Unknown, Unmarked, Marked };
CarMark car_mark(std::uint32_t samp_base, const void* vehicle, ReadMemory read) noexcept;
bool custom_vehicle(std::uint32_t samp_base, const void* vehicle, ReadMemory read) noexcept;
}
