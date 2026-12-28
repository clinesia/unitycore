#pragma once
#include <cstdint>
#include <span>

namespace unity::models {
struct ClumpShape {
    float min[3]{}, max[3]{};
    bool four_wheels{}; // exactly the lf, rf, lb, rb wheel dummies
    unsigned visible_atomics{}, wheel_atomics{}; // atomics that are drawn; those in a frame named wheel
    float body_frame[12]{};                      // world matrix (right, up, at, position) of the last visible atomic
};
// Rest-pose bounds of every visible atomic, vertices moved by their frame hierarchy.
// Damaged, low-LOD, extra* and gunflash atomics are ignored, as they are at runtime.
// Null on success. Bounded, defensive parse of untrusted bytes.
const char* clump_shape(std::span<const std::uint8_t> dff, ClumpShape& out) noexcept;
}
