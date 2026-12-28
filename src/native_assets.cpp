#include "native_assets.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <span>
#include <stdexcept>

namespace unity {
namespace {
using Bytes = std::span<const std::uint8_t>;
constexpr std::size_t max_file_size = 32 * 1024 * 1024;
constexpr std::uint32_t rw_struct = 1, rw_string = 2, rw_extension = 3, rw_texture = 6,
    rw_material = 7, rw_material_list = 8, rw_frame_list = 14, rw_geometry = 15,
    rw_clump = 16, rw_atomic = 20, rw_native_texture = 21, rw_dictionary = 22,
    rw_geometry_list = 26, rw_bin_mesh = 0x50E, rw_frame_name = 0x253F2FE,
    rw_matfx = 0x120, rw_car_reflection = 0x253F2FC, rw_car_specular = 0x253F2F6;

struct Invalid {};
struct Unsupported {};
void require(bool condition) { if (!condition) throw Invalid{}; }
std::uint32_t u32(Bytes bytes, size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 4);
    std::uint32_t value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
std::uint16_t u16(Bytes bytes, size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 2);
    std::uint16_t value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
void append_u32(AssetBytes& out, std::uint32_t value) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + sizeof(value));
}

struct Chunk {
    std::uint32_t type, version;
    Bytes data;
};
Chunk take(Bytes& input) {
    const auto type = u32(input, 0), size = u32(input, 4), version = u32(input, 8);
    require(size <= input.size() - 12);
    // This verified GTA SA profile supports the PC RenderWare 3.6.0.3 stream version.
    if ((version & 0xFFFF0000u) != 0x18030000u) throw Unsupported{};
    const Chunk result{type, version, input.subspan(12, size)};
    input = input.subspan(12 + size);
    return result;
}
Chunk take(Bytes& input, std::uint32_t expected) {
    auto result = take(input);
    require(result.type == expected);
    return result;
}
void append(AssetBytes& out, const Chunk& chunk, Bytes data) {
    append_u32(out, chunk.type);
    append_u32(out, static_cast<std::uint32_t>(data.size()));
    append_u32(out, chunk.version);
    if (!data.empty()) out.insert(out.end(), data.begin(), data.end());
}
void append(AssetBytes& out, const Chunk& chunk) { append(out, chunk, chunk.data); }

void finite_floats(Bytes bytes) {
    require(bytes.size() % 4 == 0);
    for (size_t i = 0; i < bytes.size(); i += 4) {
        float value{};
        std::memcpy(&value, bytes.data() + i, 4);
        require(std::isfinite(value));
    }
}

void texture_name(Bytes bytes) {
    const auto end = std::find(bytes.begin(), bytes.end(), 0);
    require(end != bytes.end());
    for (auto it = bytes.begin(); it != end; ++it) {
        require(*it >= 32 && *it < 127 && std::string_view("/\\:<>\"|?*").find(static_cast<char>(*it)) == std::string_view::npos);
    }
}

// Omit plugin-specific data for this isolated visual-resource probe. In particular,
// the GTA collision plugin can update a CModelInfo during clump streaming.
// Retain only bounded frame names and validated bin meshes.
void extension(Bytes& input, AssetBytes& out, std::uint32_t keep = 0,
    std::uint32_t vertices = 0, std::uint32_t materials = 0) {
    const auto chunk = take(input, rw_extension);
    auto children = chunk.data;
    AssetBytes payload;
    bool retained = false;
    while (!children.empty()) {
        const auto plugin = take(children);
        if (!keep || plugin.type != keep) continue;
        require(!retained);
        retained = true;
        if (keep == rw_frame_name) {
            require(plugin.data.size() <= 23);
        } else {
            const auto flags = u32(plugin.data, 0), meshes = u32(plugin.data, 4), total = u32(plugin.data, 8);
            require(flags <= 1 && meshes <= 65535 && total <= 4000000);
            auto remaining = plugin.data.subspan(12);
            std::uint64_t indices = 0;
            for (std::uint32_t i = 0; i < meshes; ++i) {
                const auto count = u32(remaining, 0), material = u32(remaining, 4);
                require(material < materials && count <= (remaining.size() - 8) / 4);
                remaining = remaining.subspan(8);
                for (std::uint32_t j = 0; j < count; ++j) require(u32(remaining, j * 4u) < vertices);
                remaining = remaining.subspan(count * 4u);
                indices += count;
            }
            require(remaining.empty() && indices == total);
        }
        append(payload, plugin);
    }
    append(out, chunk, payload);
}

void texture(Bytes& input, AssetBytes& out) {
    const auto chunk = take(input, rw_texture);
    auto children = chunk.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    require(info.data.size() == 4);
    append(payload, info);
    for (int i = 0; i < 2; ++i) {
        const auto name = take(children, rw_string);
        require(!name.data.empty() && name.data.size() <= 32);
        texture_name(name.data);
        append(payload, name);
    }
    extension(children, payload);
    require(children.empty());
    append(out, chunk, payload);
}

float real(Bytes bytes, std::size_t offset) {
    const auto bits = u32(bytes, offset);
    float value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}
// Copies one reflection plugin of a car material to out. Throws unless it has exactly the
// form that the game's own cars use.
void shine_plugin(const Chunk& plugin, AssetBytes& out) {
    const auto data = plugin.data;
    if (plugin.type == rw_matfx) {
        // Environment map: material type, effect type, strength, frame buffer alpha, has texture, texture, no second effect.
        require(u32(data, 0) == 2 && u32(data, 4) == 2 && std::isfinite(real(data, 8)) && u32(data, 12) <= 1 && u32(data, 16) == 1);
        out.insert(out.end(), data.begin(), data.begin() + 20);
        auto rest = data.subspan(20);
        texture(rest, out);
        require(rest.size() == 4 && u32(rest, 0) == 0);
        append_u32(out, 0);
    } else if (plugin.type == rw_car_reflection) {
        // Scale x/y, movement x/y, strength, and a texture pointer that the game loads as is: it must be null.
        require(data.size() == 24 && u32(data, 20) == 0);
        for (std::size_t i = 0; i < 16; i += 4) require(std::fabs(real(data, i)) < 16.f); // stored in signed eighths
        require(real(data, 16) >= 0.f && real(data, 16) <= 1.f);
        out.assign(data.begin(), data.end());
    } else {
        // Specular strength and texture name.
        require(data.size() == 28 && real(data, 0) >= 0.f && real(data, 0) <= 1.f);
        texture_name(data.subspan(4));
        out.assign(data.begin(), data.end());
    }
}
void material_extension(Bytes& input, AssetBytes& out, bool car_shine) {
    if (!car_shine) return extension(input, out);
    const auto chunk = take(input, rw_extension);
    auto children = chunk.data;
    AssetBytes payload;
    std::vector<std::uint32_t> kept;
    while (!children.empty()) {
        const auto plugin = take(children);
        if ((plugin.type != rw_matfx && plugin.type != rw_car_reflection && plugin.type != rw_car_specular) ||
            std::find(kept.begin(), kept.end(), plugin.type) != kept.end()) continue;
        AssetBytes data;
        try { shine_plugin(plugin, data); }
        catch (const Invalid&) { continue; }
        catch (const Unsupported&) { continue; }
        kept.push_back(plugin.type);
        append(payload, plugin, data);
    }
    append(out, chunk, payload);
}

std::uint32_t material_list(Bytes& input, AssetBytes& out, bool car_shine) {
    const auto chunk = take(input, rw_material_list);
    auto children = chunk.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    const auto count = u32(info.data, 0);
    require(count > 0 && count <= 65535 && info.data.size() == 4ull + 4ull * count);
    append(payload, info);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto reference = u32(info.data, 4 + i * 4u);
        if (reference != UINT32_MAX) {
            require(reference < i);
            continue;
        }
        const auto material = take(children, rw_material);
        auto parts = material.data;
        AssetBytes material_data;
        const auto properties = take(parts, rw_struct);
        require(properties.data.size() == 28 && u32(properties.data, 12) <= 1);
        finite_floats(properties.data.subspan(16));
        append(material_data, properties);
        if (u32(properties.data, 12)) texture(parts, material_data);
        material_extension(parts, material_data, car_shine);
        require(parts.empty());
        append(payload, material, material_data);
    }
    require(children.empty());
    append(out, chunk, payload);
    return count;
}

void geometry(Bytes& input, AssetBytes& out, bool car_shine) {
    const auto chunk = take(input, rw_geometry);
    auto children = chunk.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    const auto flags = u32(info.data, 0), triangles = u32(info.data, 4),
        vertices = u32(info.data, 8), morphs = u32(info.data, 12);
    if ((flags & ~0x00FF00FFu) || morphs != 1) throw Unsupported{};
    require(vertices > 0 && vertices <= 65535 && triangles <= 1000000);
    auto uv = (flags >> 16) & 0xffu;
    if (!uv) uv = flags & 0x80u ? 2u : (flags & 4u ? 1u : 0u);
    if (uv > 2) throw Unsupported{};
    const size_t triangle_offset = 16ull + ((flags & 8) ? 4ull * vertices : 0) + 8ull * uv * vertices;
    const size_t morph_offset = triangle_offset + 8ull * triangles;
    const auto has_vertices = u32(info.data, morph_offset + 16), has_normals = u32(info.data, morph_offset + 20);
    require(has_vertices == 1 && has_normals == ((flags & 0x10u) ? 1u : 0u) &&
        info.data.size() == morph_offset + 24ull + 12ull * vertices * (1 + has_normals));
    const size_t uv_offset = 16ull + ((flags & 8) ? 4ull * vertices : 0);
    finite_floats(info.data.subspan(uv_offset, 8ull * uv * vertices));
    finite_floats(info.data.subspan(morph_offset, 16));
    finite_floats(info.data.subspan(morph_offset + 24));
    append(payload, info);
    const auto materials = material_list(children, payload, car_shine);
    for (std::uint32_t i = 0; i < triangles; ++i) {
        const size_t j = triangle_offset + 8ull * i;
        require(u16(info.data, j) < vertices && u16(info.data, j + 2) < vertices &&
            u16(info.data, j + 4) < materials && u16(info.data, j + 6) < vertices);
    }
    extension(children, payload, rw_bin_mesh, vertices, materials);
    require(children.empty());
    append(out, chunk, payload);
}

AssetBytes validate_clump(Bytes input, bool car_shine) {
    const auto root = take(input, rw_clump);
    auto children = root.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    const auto atomics = u32(info.data, 0);
    require(info.data.size() == 12 && atomics > 0 && atomics <= 4096);
    if (u32(info.data, 4) || u32(info.data, 8)) throw Unsupported{};
    append(payload, info);
    const auto frames = take(children, rw_frame_list);
    auto frame_parts = frames.data;
    AssetBytes frame_data;
    const auto frame_info = take(frame_parts, rw_struct);
    const auto frame_count = u32(frame_info.data, 0);
    require(frame_count > 0 && frame_count <= 4096 && frame_info.data.size() == 4ull + 56ull * frame_count);
    append(frame_data, frame_info);
    for (std::uint32_t i = 0; i < frame_count; ++i) {
        const auto parent = u32(frame_info.data, 4 + 56u * i + 48);
        require(i == 0 ? parent == UINT32_MAX : parent < i);
        finite_floats(frame_info.data.subspan(4 + 56u * i, 48));
        extension(frame_parts, frame_data, rw_frame_name);
    }
    require(frame_parts.empty());
    append(payload, frames, frame_data);
    const auto geometries = take(children, rw_geometry_list);
    auto geometry_parts = geometries.data;
    AssetBytes geometry_data;
    const auto geometry_info = take(geometry_parts, rw_struct);
    const auto geometry_count = u32(geometry_info.data, 0);
    require(geometry_info.data.size() == 4 && geometry_count > 0 && geometry_count <= 4096);
    append(geometry_data, geometry_info);
    for (std::uint32_t i = 0; i < geometry_count; ++i) geometry(geometry_parts, geometry_data, car_shine);
    require(geometry_parts.empty());
    append(payload, geometries, geometry_data);
    for (std::uint32_t i = 0; i < atomics; ++i) {
        const auto atomic = take(children, rw_atomic);
        auto parts = atomic.data;
        AssetBytes atomic_data;
        const auto atomic_info = take(parts, rw_struct);
        require(atomic_info.data.size() == 16 && u32(atomic_info.data, 0) < frame_count &&
            u32(atomic_info.data, 4) < geometry_count);
        append(atomic_data, atomic_info);
        extension(parts, atomic_data);
        require(parts.empty());
        append(payload, atomic, atomic_data);
    }
    extension(children, payload);
    require(children.empty());
    AssetBytes result;
    append(result, root, payload);
    return result;
}

void native_texture(Bytes& input, AssetBytes& out) {
    const auto chunk = take(input, rw_native_texture);
    auto children = chunk.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    const auto data = info.data;
    require(data.size() >= 88);
    const auto format = u32(data, 76), raster = u32(data, 72);
    const auto width = u16(data, 80), height = u16(data, 82);
    const auto depth = data[84], mips = data[85], flags = data[87];
    if (u32(data, 0) != 9 || (raster & 0x6000u) || (flags & ~9u) || data[86] != 4) throw Unsupported{};
    require(width && height && width <= 4096 && height <= 4096 && mips > 0 && mips <= 13);
    texture_name(data.subspan(8, 32));
    texture_name(data.subspan(40, 32));
    unsigned block = 0, pixel = 0;
    switch (format) {
    case 0x31545844: block = 8; break; // DXT1
    case 0x33545844: case 0x35545844: block = 16; break; // DXT3/5
    case 21: case 22: pixel = 4; break;
    case 23: case 25: case 26: pixel = 2; break;
    default: throw Unsupported{};
    }
    // Compressed rasters record either the block bit depth or, as in the stock SA
    // vehicle TXDs (e.g. DXT1 raster 565 / DXT3 raster 4444, depth 16), the depth
    // of the RenderWare raster pixel format. Mip sizes are still validated per block.
    const auto raster_format = raster & 0x0F00u;
    const bool raster_depth = (raster_format == 0x100 || raster_format == 0x200 || raster_format == 0x300)
        ? depth == 16 : raster_format == 0x500 && depth == 32;
    require(block ? (flags & 8) && (depth == (block == 8 ? 4 : 8) || raster_depth) : !(flags & 8) && depth == pixel * 8);
    auto remaining = data.subspan(88);
    unsigned w = width, h = height;
    for (unsigned i = 0; i < mips; ++i) {
        const auto size = u32(remaining, 0);
        const auto expected = block ? ((w + 3) / 4) * ((h + 3) / 4) * block : w * h * pixel;
        require(size == expected && size <= remaining.size() - 4);
        remaining = remaining.subspan(4 + size);
        if (w == 1 && h == 1) require(i + 1 == mips);
        w = std::max(1u, w / 2); h = std::max(1u, h / 2);
    }
    require(remaining.empty());
    append(payload, info);
    extension(children, payload);
    require(children.empty());
    append(out, chunk, payload);
}

AssetBytes validate_dictionary(Bytes input) {
    const auto root = take(input, rw_dictionary);
    auto children = root.data;
    AssetBytes payload;
    const auto info = take(children, rw_struct);
    require(info.data.size() == 4);
    const auto count = u16(info.data, 0);
    if (u16(info.data, 2) != 2) throw Unsupported{};
    require(count > 0 && count <= 4096);
    append(payload, info);
    for (unsigned i = 0; i < count; ++i) native_texture(children, payload);
    extension(children, payload);
    require(children.empty());
    AssetBytes result;
    append(result, root, payload);
    return result;
}

struct File {
    HANDLE handle;
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
std::wstring final_path(HANDLE file) {
    std::wstring path(32768, L'\0');
    const auto size = GetFinalPathNameByHandleW(file, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
    if (!size || size >= path.size()) throw Invalid{};
    path.resize(size);
    return path;
}
const char* read_asset(const std::wstring& root, const std::filesystem::path& path, AssetBytes& bytes) {
    const File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) return "file_unavailable";
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.handle, &info) || GetFileType(file.handle) != FILE_TYPE_DISK ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !final_path(file.handle).starts_with(root)) return "path_invalid";
    if (info.nFileSizeHigh || info.nFileSizeLow > max_file_size || info.nFileSizeLow < 12) return "file_size_invalid";
    bytes.resize(info.nFileSizeLow);
    DWORD read{};
    if (!ReadFile(file.handle, bytes.data(), info.nFileSizeLow, &read, nullptr) || read != info.nFileSizeLow)
        return "file_read_failed";
    return nullptr;
}

struct MemoryStream {
    std::uint8_t* start;
    std::uint32_t length;
};
static_assert(sizeof(MemoryStream) == 8);
struct Stream {
    const RenderWareApi& api;
    bool& close_ok;
    void* handle{};
    ~Stream() { if (handle && !api.close(handle, nullptr)) close_ok = false; }
};
struct Resources {
    const RenderWareApi& api;
    void* previous;
    void* dictionary{};
    void* clump{};
    bool restored{};
    ~Resources() { release(); }
    bool release() noexcept {
        bool ok = true;
        if (clump) ok = api.destroy_clump(std::exchange(clump, nullptr)) != 0;
        if (!restored) {
            api.set_dictionary(previous);
            restored = api.current_dictionary() == previous;
        }
        if (!restored) return false; // Never destroy a dictionary still selected by the engine.
        if (dictionary) ok = (api.destroy_dictionary(std::exchange(dictionary, nullptr)) != 0) && ok;
        return ok;
    }
};
}

const char* validate_native_asset(NativeAssetData& data) noexcept {
    data.validated_ = false;
    try {
        if (data.dff_.size() > max_file_size || data.txd_.size() > max_file_size) return "file_size_invalid";
        auto dff = validate_clump(data.dff_, data.car_shine_);
        auto txd = validate_dictionary(data.txd_);
        data.dff_ = std::move(dff);
        data.txd_ = std::move(txd);
        data.validated_ = true;
        return nullptr;
    } catch (const Unsupported&) { return "unsupported_renderware_format"; }
    catch (...) { return "malformed_renderware_data"; }
}

namespace {
std::string lower_name(Bytes extension_data) {
    auto children = extension_data;
    while (!children.empty()) {
        const auto plugin = take(children);
        if (plugin.type != rw_frame_name) continue;
        std::string name(plugin.data.begin(), std::find(plugin.data.begin(), plugin.data.end(), 0));
        for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return name;
    }
    return {};
}
bool ends_with(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
}
void append_real(AssetBytes& out, float value) {
    std::uint32_t bits{};
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32(out, bits);
}
// SA vehicle DFFs mark paintable and light materials with reserved placeholder
// colours that CVehicleModelInfo replaces only for the stock render path. The
// private clone never takes that path, so map them to fixed neutral colours.
void remap_vehicle_colours(AssetBytes& clump) {
    struct Map { std::uint8_t from[3], to[3]; };
    static constexpr Map maps[] = {
        {{60, 255, 0}, {170, 172, 178}},   // primary paint
        {{255, 0, 175}, {70, 72, 78}},     // secondary paint
        {{0, 255, 255}, {120, 120, 120}},  // tertiary paint
        {{255, 0, 255}, {120, 120, 120}},  // quaternary paint
        {{255, 175, 0}, {210, 210, 210}},  // front-left light
        {{0, 255, 200}, {210, 210, 210}},  // front-right light
        {{185, 255, 0}, {150, 30, 30}},    // rear-left light
        {{255, 60, 0}, {150, 30, 30}}};    // rear-right light
    const Bytes all(clump);
    Bytes input = all;
    auto children = take(input, rw_clump).data;
    take(children, rw_struct);
    take(children, rw_frame_list);
    auto geometries = take(children, rw_geometry_list).data;
    const auto count = u32(take(geometries, rw_struct).data, 0);
    for (std::uint32_t g = 0; g < count; ++g) {
        auto geometry = take(geometries, rw_geometry).data;
        take(geometry, rw_struct);
        auto list = take(geometry, rw_material_list).data;
        take(list, rw_struct);
        while (!list.empty()) {
            auto material = take(list, rw_material).data;
            const auto properties = take(material, rw_struct).data;
            const auto offset = static_cast<std::size_t>(properties.data() - all.data()) + 4;
            for (const auto& map : maps)
                if (std::equal(std::begin(map.from), std::end(map.from), clump.begin() + static_cast<std::ptrdiff_t>(offset)))
                    std::copy(std::begin(map.to), std::end(map.to), clump.begin() + static_cast<std::ptrdiff_t>(offset));
        }
    }
}
}

namespace {
// Draw order of an atomic by the material colours of its geometry: 0 opaque, 1 partly
// translucent, 2 fully translucent. Glass writes depth, so whatever is drawn after it disappears behind it.
std::vector<unsigned> translucency(Bytes geometries) {
    std::vector<unsigned> result(u32(take(geometries, rw_struct).data, 0));
    for (auto& order : result) {
        auto geometry = take(geometries, rw_geometry).data;
        take(geometry, rw_struct);
        auto list = take(geometry, rw_material_list).data;
        take(list, rw_struct);
        bool opaque = false, translucent = false;
        while (!list.empty()) {
            auto material = take(list, rw_material).data;
            const auto properties = take(material, rw_struct).data;
            require(properties.size() >= 8);
            (properties[7] == 255 ? opaque : translucent) = true;
        }
        order = !translucent ? 0u : opaque ? 1u : 2u;
    }
    return result;
}
}

const char* vehicle_visual_subset(std::span<const std::uint8_t> clump, float wheel_scale, AssetBytes& out, bool keep_damaged) noexcept {
    out.clear();
    try {
        if (!(wheel_scale >= 0.1f && wheel_scale <= 4.0f)) return "wheel_scale_invalid";
        Bytes input = clump;
        const auto root = take(input, rw_clump);
        require(input.empty());
        auto children = root.data;
        const auto info = take(children, rw_struct);
        require(info.data.size() == 12);
        const auto frames = take(children, rw_frame_list);
        const auto geometries = take(children, rw_geometry_list);
        std::vector<Chunk> atomics(u32(info.data, 0), Chunk{});
        for (auto& atomic : atomics) atomic = take(children, rw_atomic);
        const auto tail = take(children, rw_extension);
        require(children.empty());

        auto frame_parts = frames.data;
        const auto frame_info = take(frame_parts, rw_struct);
        const auto frame_count = u32(frame_info.data, 0);
        require(frame_count > 0 && frame_info.data.size() == 4ull + 56ull * frame_count);
        std::vector<Chunk> frame_extensions;
        std::vector<std::string> names;
        for (std::uint32_t i = 0; i < frame_count; ++i) {
            frame_extensions.push_back(take(frame_parts, rw_extension));
            names.push_back(lower_name(frame_extensions.back().data));
        }
        require(frame_parts.empty());

        struct Wheel { std::uint32_t dummy; bool left; };
        std::vector<Wheel> dummies;
        for (std::uint32_t i = 0; i < frame_count; ++i)
            for (const char* side : {"l", "r"}) for (const char* axle : {"f", "m", "b"})
                if (names[i] == std::string("wheel_") + side + axle + "_dummy") dummies.push_back({i, *side == 'l'});
        std::optional<std::size_t> wheel;
        for (std::size_t i = 0; i < atomics.size(); ++i) {
            const auto frame = u32(atomics[i].data, 12);
            require(frame < frame_count);
            if (names[frame] == "wheel") {
                if (wheel) return "vehicle_wheel_ambiguous";
                wheel = i;
            }
        }
        const bool attach_wheels = wheel && !dummies.empty();

        const auto dropped = [&](std::size_t i) {
            const auto& name = names[u32(atomics[i].data, 12)];
            return (!keep_damaged && ends_with(name, "_dam")) || ends_with(name, "_vlo") || name.starts_with("extra") ||
                (attach_wheels && i == *wheel);
        };
        auto total_atomics = attach_wheels ? dummies.size() : 0;
        for (std::size_t i = 0; i < atomics.size(); ++i) total_atomics += !dropped(i);
        if (total_atomics > 64) keep_damaged = false; // maxCloneAtomics

        const auto order = translucency(geometries.data);
        std::array<AssetBytes, 3> payloads;
        const auto payload_of = [&](std::size_t i) -> AssetBytes& {
            const auto geometry = u32(atomics[i].data, 16);
            require(geometry < order.size());
            return payloads[order[geometry]];
        };
        std::uint32_t kept = 0;
        for (std::size_t i = 0; i < atomics.size(); ++i) {
            if (dropped(i)) continue;
            append(payload_of(i), atomics[i]);
            ++kept;
        }
        AssetBytes frame_struct(frame_info.data.begin(), frame_info.data.end());
        AssetBytes frame_tail;
        for (const auto& extension : frame_extensions) append(frame_tail, extension);
        if (attach_wheels) {
            // Atomic chunk layout after validation: struct (frame, geometry, flags, unused) + extension.
            auto wheel_parts = atomics[*wheel].data;
            const auto wheel_info = take(wheel_parts, rw_struct);
            const auto wheel_extension = take(wheel_parts, rw_extension);
            for (const auto& entry : dummies) {
                const auto frame = frame_count + static_cast<std::uint32_t>(&entry - dummies.data());
                const float s = wheel_scale, r = entry.left ? -s : s;
                for (float v : {r, 0.f, 0.f, 0.f, r, 0.f, 0.f, 0.f, s, 0.f, 0.f, 0.f}) append_real(frame_struct, v);
                append_u32(frame_struct, entry.dummy);
                append_u32(frame_struct, 0);
                append(frame_tail, Chunk{rw_extension, root.version, {}}, {});
                AssetBytes atomic_struct;
                append_u32(atomic_struct, frame);
                append_u32(atomic_struct, u32(wheel_info.data, 4));
                append_u32(atomic_struct, u32(wheel_info.data, 8));
                append_u32(atomic_struct, u32(wheel_info.data, 12));
                AssetBytes atomic_data;
                append(atomic_data, wheel_info, atomic_struct);
                append(atomic_data, wheel_extension);
                append(payload_of(*wheel), atomics[*wheel], atomic_data);
                ++kept;
            }
            const auto total = frame_count + static_cast<std::uint32_t>(dummies.size());
            std::memcpy(frame_struct.data(), &total, sizeof(total));
        }
        if (!kept) return "vehicle_visual_empty";
        AssetBytes frame_payload;
        append(frame_payload, frame_info, frame_struct);
        frame_payload.insert(frame_payload.end(), frame_tail.begin(), frame_tail.end());
        AssetBytes clump_info(info.data.begin(), info.data.end());
        std::memcpy(clump_info.data(), &kept, sizeof(kept));
        AssetBytes payload;
        append(payload, info, clump_info);
        append(payload, frames, frame_payload);
        append(payload, geometries);
        for (const auto& atomics_of_order : payloads) payload.insert(payload.end(), atomics_of_order.begin(), atomics_of_order.end());
        append(payload, tail);
        AssetBytes result;
        append(result, root, payload);
        out = validate_clump(result, true);
        remap_vehicle_colours(out);
        return nullptr;
    } catch (const Unsupported&) { out.clear(); return "unsupported_renderware_format"; }
    catch (...) { out.clear(); return "malformed_renderware_data"; }
}

const char* prepare_vehicle_visual(NativeAssetData& data, float wheel_scale) noexcept {
    if (!data.validated_) { data = {}; return "asset_not_prepared"; }
    AssetBytes subset;
    if (const auto reason = vehicle_visual_subset(data.dff_, wheel_scale, subset, data.car_shine_)) { data = {}; return reason; }
    data.dff_ = std::move(subset);
    return nullptr;
}

const char* prepare_asset(const std::filesystem::path& root, const VehicleAsset& asset,
    NativeAssetData& data, bool car_shine) noexcept {
    data = {};
    try {
        const File directory{CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
        BY_HANDLE_FILE_INFORMATION info{};
        if (directory.handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory.handle, &info) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return "path_invalid";
        const auto prefix = final_path(directory.handle) + L'\\';
        NativeAssetData loaded;
        loaded.car_shine_ = car_shine;
        if (asset.verified_files) {
            const auto& verified = *asset.verified_files;
            auto limits = verified.limits;
            limits.max_file_bytes = std::min<std::uint64_t>(limits.max_file_bytes, max_file_size);
            auto status = uc::security::LoadVerifiedFile(root.wstring(), verified.dff, limits, loaded.dff_);
            if (status != uc::security::Status::Ok) return uc::security::StatusName(status);
            status = uc::security::LoadVerifiedFile(root.wstring(), verified.txd, limits, loaded.txd_);
            if (status != uc::security::Status::Ok) return uc::security::StatusName(status);
        } else {
            if (const auto reason = read_asset(prefix, asset.dff, loaded.dff_)) return reason;
            if (const auto reason = read_asset(prefix, asset.txd, loaded.txd_)) return reason;
        }
        if (const auto reason = validate_native_asset(loaded)) return reason;
        data = std::move(loaded);
        return nullptr;
    } catch (...) { return "asset_read_failed"; }
}

const char* prepare_native_asset(const std::filesystem::path& root, const VehicleAsset& asset,
    NativeAssetData& data) noexcept { return prepare_asset(root, asset, data, false); }
const char* prepare_car_asset(const std::filesystem::path& root, const VehicleAsset& asset,
    NativeAssetData& data) noexcept { return prepare_asset(root, asset, data, true); }

const char* NativeAssetProbe::execute(const RenderWareApi& api, DWORD game_thread) noexcept {
    return execute_impl(api, game_thread, nullptr);
}

const char* NativeAssetProbe::make_resident(const RenderWareApi& api, DWORD game_thread, ResidentNativeAsset& out) noexcept {
    if (out.clump || out.dictionary) return "resident_output_occupied";
    return execute_impl(api, game_thread, &out);
}

const char* NativeAssetProbe::execute_impl(const RenderWareApi& api, DWORD game_thread, ResidentNativeAsset* out) noexcept {
    if (!game_thread || game_thread != GetCurrentThreadId()) return "wrong_game_thread";
    if (attempted_) return "duplicate_load";
    if (!data_.validated_ || data_.dff_.empty() || data_.txd_.empty()) return "asset_not_prepared";
    if (!api.open || !api.close || !api.find || !api.read_dictionary || !api.current_dictionary ||
        !api.set_dictionary || !api.destroy_dictionary || !api.read_clump || !api.destroy_clump)
        return "engine_api_unavailable";
    attempted_ = true;
    Resources owned{api, api.current_dictionary()};
    bool streams_closed = true;
    const auto load = [&]() -> const char* {
        {
            const MemoryStream memory{data_.txd_.data(), static_cast<std::uint32_t>(data_.txd_.size())};
            const Stream stream{api, streams_closed, api.open(3, 1, &memory)}; // rwSTREAMMEMORY / rwSTREAMREAD
            if (!stream.handle) return "txd_stream_open_failed";
            if (!api.find(stream.handle, rw_dictionary, nullptr, nullptr)) return "txd_chunk_missing";
            owned.dictionary = api.read_dictionary(stream.handle);
            if (!owned.dictionary) return "txd_load_failed";
        }
        if (!streams_closed) return "txd_stream_close_failed";
        api.set_dictionary(owned.dictionary);
        if (api.current_dictionary() != owned.dictionary) return "txd_select_failed";
        {
            const MemoryStream memory{data_.dff_.data(), static_cast<std::uint32_t>(data_.dff_.size())};
            const Stream stream{api, streams_closed, api.open(3, 1, &memory)};
            if (!stream.handle) return "dff_stream_open_failed";
            if (!api.find(stream.handle, rw_clump, nullptr, nullptr)) return "dff_chunk_missing";
            owned.clump = api.read_clump(stream.handle);
            if (!owned.clump) return "dff_load_failed";
        }
        return nullptr;
    };
    const auto reason = load();
    if (out && !reason && streams_closed) {
        api.set_dictionary(owned.previous);
        owned.restored = api.current_dictionary() == owned.previous;
        if (owned.restored) {
            out->clump = std::exchange(owned.clump, nullptr);
            out->dictionary = std::exchange(owned.dictionary, nullptr);
            return nullptr;
        }
        owned.release();
        return "native_cleanup_failed";
    }
    const bool released = owned.release();
    if (!released || !streams_closed) return "native_cleanup_failed";
    return reason;
}
}
