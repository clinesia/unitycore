#pragma once
#include <filesystem>

namespace unity::devlink {
// Identity evidence only. Neither check grants permission to bind or draw.
bool matchesHostFiles(const std::filesystem::path& directory) noexcept;
bool matchesLoadedHost() noexcept;
}
