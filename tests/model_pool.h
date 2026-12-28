#pragma once
#include "model_table.h"
#include <vector>
// Fake game pools shared by the table and swap tests.
struct FakeEntity { int model{}; void* clump{}; unsigned char flags{0x80}; bool wanted{true}; };
inline std::vector<FakeEntity> pools[3];
inline int full_lookups, scan_lookups; // entity() re-validates the pool; scan() only fetches a slot that refresh already validated
inline unity::models::PoolReader fake_pools() {
    using namespace unity::models;
    return {[](void*, unsigned kind, std::span<unsigned char> flags, int& size) noexcept {
                if (pools[kind].size() > flags.size()) return false;
                for (std::size_t i = 0; i < pools[kind].size(); ++i) flags[i] = pools[kind][i].flags;
                size = static_cast<int>(pools[kind].size());
                return true;
            },
        [](void*, unsigned kind, std::uint32_t h) noexcept -> void* {
            auto& p = pools[kind];
            ++full_lookups;
            return (h >> 8) < p.size() && p[h >> 8].flags == (h & 0xFF) ? &p[h >> 8] : nullptr;
        },
        [](void*, unsigned kind, std::uint32_t h) noexcept -> void* {
            auto& p = pools[kind];
            ++scan_lookups;
            return (h >> 8) < p.size() && p[h >> 8].flags == (h & 0xFF) ? &p[h >> 8] : nullptr;
        },
        [](void*, unsigned, void* e) noexcept { return static_cast<FakeEntity*>(e)->model; },
        [](void*, unsigned, void* e) noexcept { return static_cast<FakeEntity*>(e)->clump; }, nullptr,
        [](void*, unsigned, void* e) noexcept { return static_cast<FakeEntity*>(e)->wanted; }};
}
