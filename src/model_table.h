#pragma once
#include <array>
#include <cstdint>
#include <span>

// Every live entity that has one of the replaced base models and is wanted, rebuilt once per game tick.
// A lookup is revalidated against the live pool, so a stream-out can only cause a stock draw.
namespace unity::models {
inline constexpr unsigned vehicleKind = 0, heldWeaponKind = 1, objectKind = 2, kindCount = 3;
struct PoolReader {
    // Pool slot flags (bit 7 free, low bits the slot generation). False: pool unavailable.
    bool (*slots)(void* user, unsigned kind, std::span<unsigned char> flags, int& size) noexcept;
    void* (*entity)(void* user, unsigned kind, std::uint32_t handle) noexcept;      // full re-validation, used by match()
    void* (*scan)(void* user, unsigned kind, std::uint32_t handle) noexcept;        // slot already validated by slots() in this refresh
    int (*model)(void* user, unsigned kind, void* entity) noexcept;
    void* (*clump)(void* user, unsigned kind, void* entity) noexcept;
    void* user;
    bool (*wanted)(void* user, unsigned kind, void* entity) noexcept; // asked by refresh() for entities with a replaced model
};
// Resting height of each wheel node; belongs to one entity and survives refreshes.
struct WheelRest { std::array<float, 8> z{}; std::array<bool, 8> known{}; unsigned still{}; bool captured{}; };
struct ModelEntry { std::uint32_t handle{}; void* entity{}; void* clump{}; int base_model{}; WheelRest rest{}; };

class ModelTable {
public:
    static constexpr std::size_t capacity = 256;
    explicit ModelTable(PoolReader pools) noexcept : pools_(pools) {}
    void refresh(unsigned kind, std::span<const int> base_models) noexcept;
    // Live entity that owns this clump, or null. base_model is set only on success.
    void* match(unsigned kind, void* clump, int& base_model) const noexcept;
    bool holds(unsigned kind, const void* entity, const void* clump, int base_model) const noexcept;
    template <class F> void each(unsigned kind, F&& f) noexcept {
        for (auto& e : std::span(entries_[kind]).first(count_[kind])) f(e);
    }
    std::size_t count(unsigned kind) const noexcept { return count_[kind]; }
private:
    using Entries = std::array<ModelEntry, capacity>;
    PoolReader pools_;
    std::array<Entries, kindCount> entries_{};
    std::array<std::size_t, kindCount> count_{};
    Entries next_{};
    std::array<unsigned char, 4096> flags_{};
};
}
