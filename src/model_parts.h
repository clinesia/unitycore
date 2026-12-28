#pragma once
#include "native_visuals.hpp"
#include <array>
#include <cstdint>

// Doors, bonnet, boot and tuning parts of a custom car. Pure reads and math through an
// injected reader; model_runtime.cpp does every write.
namespace unity::models {
using prototype::Matrix;
using prototype::ReadMemory;

// Part numbers of a car (index into CAutomobile::m_aCarNodes). Read from the component
// table at 0x8A6444 of both approved executables.
inline constexpr unsigned carNodeCount = 20;
inline constexpr std::array<unsigned, 6> hingedNodes{8, 9, 10, 11, 16, 17}; // doors RF RR LF LR, bonnet, boot
// Parts that a tuning component can replace: wheels, bumpers, wings and the exhaust.
constexpr bool replaceableNode(unsigned node) noexcept {
    return node == 2 || node == 4 || node == 5 || node == 7 || (node >= 12 && node <= 15) || node == 19;
}

// Clone frames by part number, found by their DFF names. Null: the model has no such part.
struct CarParts { std::array<void*, carNodeCount> frame{}; };
// nameOffset: the frame name plugin offset.
CarParts find_parts(const void* clump, std::uint32_t nameOffset, ReadMemory read) noexcept;
// Part number of the frame or its nearest named ancestor, 0 if none.
unsigned part_of(const CarParts& parts, const void* frame, ReadMemory read) noexcept;

// What a car shows for one part. Missing: the part fell off.
enum class PartState : std::uint8_t { Intact, Damaged, Missing };
// The atomics of a clone that belong to a part, read once after loading. An atomic is in the
// damaged look when its frame, or a frame between it and the part, is named *_dam.
struct ClonePart { const void* atomic{}; std::uint8_t node{}; bool intact{}, damaged{}; };
struct CloneParts {
    std::array<ClonePart, prototype::maxCloneAtomics> items{};
    std::size_t count{};
    std::array<bool, carNodeCount> hasDamaged{};
    bool complete{}; // every atomic was read
};
CloneParts clone_parts(const void* clump, const CarParts& parts, std::uint32_t nameOffset, ReadMemory read) noexcept;
// True when this clone atomic must not be drawn. A part without a damaged look stays intact until it falls off.
bool part_hidden(const CloneParts& parts, const void* atomic, const std::array<PartState, carNodeCount>& states) noexcept;

// Clone pose of a hinged part: the stock rotation at the clone's own hinge position.
// False while the stock part is closed (the clone keeps its rest pose) or on invalid input.
bool hinged_pose(const Matrix& stock, const Matrix& rest, Matrix& out) noexcept;

// RwObject flag rpATOMICRENDER (byte 2) and the model ids of tuning components.
inline constexpr std::uint8_t atomicVisible = 0x04;
// Visibility plugin flags behind the model id: the atomic is the intact or the damaged look of its part.
inline constexpr std::uint16_t atomicIntact = 1, atomicDamaged = 2;
inline constexpr std::uint16_t firstUpgradeModel = 1000, lastUpgradeModel = 1193;

// Tuning components and visible damage of a stock car. Their atomics carry a component
// model id; the car's own atomics do not.
struct StockUpgrades {
    static constexpr std::size_t capacity = 128;
    const void* clump{};
    std::array<void*, capacity> body{}; // visible atomics that are not tuning components
    std::size_t bodyCount{};
    bool any{};                               // at least one visible component
    std::array<bool, carNodeCount> replaced{}; // the component took the place of this part
    std::array<PartState, carNodeCount> state{}; // what the stock car shows now
};
// nodes: the car's own m_aCarNodes; idOffset: CVisibilityPlugins atomic plugin offset.
// An unreadable or oversized clump gives an empty result: nothing extra is drawn and all parts are intact.
StockUpgrades scan_upgrades(const void* clump, const std::array<void*, carNodeCount>& nodes,
    std::uint32_t idOffset, ReadMemory read) noexcept;

// Material texture names that the game replaces for each car: the paint job, the plate text and the plate background.
enum class CarTexture { Other, PaintJob, PlateText, PlateBack };
CarTexture car_texture(const char (&name)[32]) noexcept;
}
