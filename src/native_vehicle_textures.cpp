#include "native_vehicle_textures.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace unity {
namespace {
using Bytes = std::span<const std::uint8_t>;
constexpr std::size_t max_bytes = 32 * 1024 * 1024;
constexpr std::uint32_t rw_struct = 1, rw_string = 2, rw_extension = 3, rw_texture = 6, rw_material = 7,
    rw_material_list = 8, rw_frame_list = 14, rw_geometry = 15, rw_clump = 16, rw_native_texture = 21,
    rw_dictionary = 22, rw_geometry_list = 26, rw_matfx = 0x120, rw_car_specular = 0x253F2F6;

struct Malformed {};
void require(bool condition) { if (!condition) throw Malformed{}; }
std::uint32_t u32(Bytes b, std::size_t at) {
    require(at <= b.size() && b.size() - at >= 4);
    std::uint32_t v{};
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
std::uint16_t u16(Bytes b, std::size_t at) {
    require(at <= b.size() && b.size() - at >= 2);
    std::uint16_t v{};
    std::memcpy(&v, b.data() + at, 2);
    return v;
}
// One RenderWare chunk: whole bytes (header included) and its payload.
struct Chunk { std::uint32_t type; Bytes whole, data; };
Chunk take(Bytes& input) {
    require(input.size() >= 12); // complete header first (see detail::chunk_fits)
    const auto type = u32(input, 0), size = u32(input, 4);
    require(detail::chunk_fits(input.size(), size));
    Chunk c{type, input.first(12 + size), input.subspan(12, size)};
    input = input.subspan(12 + size);
    return c;
}
Chunk take(Bytes& input, std::uint32_t type) {
    auto c = take(input);
    require(c.type == type);
    return c;
}
std::string lower(Bytes bytes) {
    std::string s(bytes.begin(), std::find(bytes.begin(), bytes.end(), 0));
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
std::string native_name(const Chunk& texture) {
    auto parts = texture.data;
    const auto info = take(parts, rw_struct).data;
    require(info.size() >= 40);
    return lower(info.subspan(8, 32));
}
void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    out.insert(out.end(), p, p + 4);
}
std::vector<std::string> referenced(Bytes clump) {
    std::vector<std::string> names;
    const auto add = [&](const std::string& name) {
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    };
    const auto add_texture = [&](Bytes texture) {
        take(texture, rw_struct);
        add(lower(take(texture, rw_string).data));
    };
    auto children = take(clump, rw_clump).data;
    take(children, rw_struct);
    take(children, rw_frame_list);
    auto geometries = take(children, rw_geometry_list).data;
    const auto count = u32(take(geometries, rw_struct).data, 0);
    require(count <= 65535);
    for (std::uint32_t g = 0; g < count; ++g) {
        auto geometry = take(geometries, rw_geometry).data;
        take(geometry, rw_struct);
        auto list = take(geometry, rw_material_list).data;
        take(list, rw_struct);
        while (!list.empty()) {
            auto material = take(list, rw_material).data;
            take(material, rw_struct);
            while (!material.empty()) {
                const auto child = take(material);
                if (child.type == rw_texture) add_texture(child.data);
                if (child.type != rw_extension) continue;
                // Reflection plugins, in the only form that validation keeps (see shine_plugin).
                auto plugins = child.data;
                while (!plugins.empty()) {
                    const auto plugin = take(plugins);
                    require((plugin.type != rw_matfx || plugin.data.size() >= 20) && (plugin.type != rw_car_specular || plugin.data.size() >= 4));
                    if (plugin.type == rw_matfx) {
                        auto map = plugin.data.subspan(20);
                        add_texture(take(map, rw_texture).data);
                    } else if (plugin.type == rw_car_specular) add(lower(plugin.data.subspan(4)));
                }
            }
        }
    }
    return names;
}
}

const char* merge_generic_textures(NativeAssetData& data, std::span<const std::uint8_t> generic,
    std::uint32_t* added) noexcept {
    if (added) *added = 0;
    if (!data.validated_) return "asset_not_prepared";
    try {
        if (generic.size() > max_bytes) return "file_size_invalid";
        auto missing = referenced(data.dff_);
        Bytes own = data.txd_;
        const auto root = take(own, rw_dictionary);
        require(own.empty());
        auto parts = root.data;
        const auto info = take(parts, rw_struct);
        require(info.data.size() == 4);
        const auto own_count = u16(info.data, 0);
        std::vector<std::uint8_t> textures;
        for (unsigned i = 0; i < own_count; ++i) {
            const auto texture = take(parts, rw_native_texture);
            const auto name = native_name(texture);
            missing.erase(std::remove(missing.begin(), missing.end(), name), missing.end());
            textures.insert(textures.end(), texture.whole.begin(), texture.whole.end());
        }
        const auto tail = take(parts, rw_extension);
        require(parts.empty());

        Bytes source = generic;
        auto sources = take(source, rw_dictionary).data;
        require(source.empty());
        const auto source_info = take(sources, rw_struct).data;
        require(source_info.size() == 4 && u16(source_info, 2) == 2);
        const auto source_count = u16(source_info, 0);
        std::uint32_t copied = 0;
        for (unsigned i = 0; i < source_count && !missing.empty(); ++i) {
            const auto texture = take(sources, rw_native_texture);
            const auto wanted = std::find(missing.begin(), missing.end(), native_name(texture));
            if (wanted == missing.end()) continue;
            textures.insert(textures.end(), texture.whole.begin(), texture.whole.end());
            missing.erase(wanted);
            ++copied;
        }
        if (!copied) return nullptr;
        const auto total = static_cast<std::uint32_t>(own_count) + copied;
        require(total <= 4096);
        // Dictionary chunk: struct(count u16, device u16) + textures + extension, same version stamps.
        std::vector<std::uint8_t> payload;
        payload.insert(payload.end(), info.whole.begin(), info.whole.begin() + 12);
        put_u32(payload, (u32(info.data, 0) & 0xFFFF0000u) | total);
        payload.insert(payload.end(), textures.begin(), textures.end());
        payload.insert(payload.end(), tail.whole.begin(), tail.whole.end());
        std::vector<std::uint8_t> merged;
        put_u32(merged, rw_dictionary);
        put_u32(merged, static_cast<std::uint32_t>(payload.size()));
        put_u32(merged, u32(root.whole, 8));
        merged.insert(merged.end(), payload.begin(), payload.end());
        // Full revalidation by the existing validator before the data is replaced.
        NativeAssetData candidate(data.dff_, std::move(merged));
        candidate.car_shine_ = data.car_shine_;
        if (const auto reason = validate_native_asset(candidate)) return reason;
        data = std::move(candidate);
        if (added) *added = copied;
        return nullptr;
    } catch (...) { return "malformed_renderware_data"; }
}
}
