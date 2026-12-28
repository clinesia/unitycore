#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

// The launcher reads this file to show whether custom models are active.
namespace unity::models {
struct ModelStatus {
    std::string_view state; // ready, host_unsupported, catalog_missing, catalog_invalid, faulted
    std::string_view reason;
    std::uint32_t revision{};
    unsigned vehicles{}, weapons{};
    std::uint32_t pid{};
};
std::string status_json(const ModelStatus& status);
// Replaces the file atomically and creates its folder. False on failure; never throws.
bool write_status(const std::filesystem::path& file, const ModelStatus& status) noexcept;
}
