#pragma once
#include <cstddef>
#include <string_view>

namespace unity {

inline constexpr std::size_t max_asset_id_length = 64;

constexpr bool valid_asset_id(std::string_view id) noexcept {
    const auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };
    if (id.empty() || id.size() > max_asset_id_length || !(alnum(id.front()) || id.front() == '_'))
        return false;
    for (char c : id) {
        if (!(alnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

}
