#pragma once
#include "model_table.h"
#include <utility>

// Shows a custom weapon by replacing the geometry of the stock weapon's own body atomic.
// Runs on the game tick only, never while drawing.
namespace unity::models {
struct GeometryOps {
    void* (*body)(void* clump) noexcept;      // atomic with the most triangles, or null
    void* (*geometry)(void* atomic) noexcept; // current geometry, or null
    void (*set)(void* atomic, void* geometry) noexcept; // takes and releases its own references
    void (*add_ref)(void* geometry) noexcept;
    void (*release)(void* geometry) noexcept;
};
class GeometrySwap {
public:
    struct Counters { unsigned swapped{}, restored{}, dropped{}, active{}; };
    explicit GeometrySwap(GeometryOps ops) noexcept : ops_(ops) {}
    // Held weapons and objects of the table. wanted=false restores every live original.
    using Filter = bool (*)(unsigned, const void*, int) noexcept;
    void sync(ModelTable& table, std::span<const std::pair<int, void*>> base_to_custom, bool wanted, Filter filter = nullptr) noexcept;
    Counters counters() const noexcept { return counters_; }
private:
    // One extra reference keeps `original` alive while the atomic holds `custom`.
    struct Record { unsigned kind{}; void* entity{}; void* clump{}; int base_model{}; void* atomic{}; void* original{}; void* custom{}; };
    GeometryOps ops_;
    std::array<Record, 2 * ModelTable::capacity> records_{};
    Counters counters_{};
};
}
