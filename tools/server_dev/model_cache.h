#pragma once
#include "model_selection.h"
#include <functional>

namespace unity::devlink {
struct CacheResult {
    std::size_t downloads{}, hits{};
    bool catalogDownloaded{};
};
using Exchange = std::function<std::size_t(Bytes, std::array<std::uint8_t, pipeBuffer>&)>;

// Called only for a paired model response after the signed session proof verified digest.
CacheResult syncModels(const fs::path& root, const Trust& pins, const Digest& digest,
    std::string_view message, const Exchange& exchange);
}
