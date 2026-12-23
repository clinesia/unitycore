#pragma once
#include "manifest_revision_store.h"
#include <nlohmann/json.hpp>

namespace uc::release {

enum class PackageOperation { Inspect, List, Compare, Record, Initialize, Recover };

struct PackageResult {
    int exitCode{};
    nlohmann::json diagnostic;
};

// All roots are explicitly specified and separate. Policy is a protected,
// development-only external input, never a file inside a candidate package.
PackageResult administerPackage(PackageOperation operation, const std::filesystem::path& policyRoot,
    const std::filesystem::path& stateRoot, std::span<const std::filesystem::path> packages);

}
