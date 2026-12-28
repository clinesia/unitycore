#include "dff_bounds.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace unity::models {
namespace {
using Bytes = std::span<const std::uint8_t>;
struct Malformed {};
void require(bool ok) { if (!ok) throw Malformed{}; }
template <class T> T get(Bytes b, std::size_t at) {
    require(at <= b.size() && b.size() - at >= sizeof(T));
    T v{};
    std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}
std::uint32_t u32(Bytes b, std::size_t at) { return get<std::uint32_t>(b, at); }
Bytes take(Bytes& in, std::uint32_t type) {
    require(u32(in, 0) == type);
    const auto size = u32(in, 4);
    require(size <= in.size() - 12);
    const auto data = in.subspan(12, size);
    in = in.subspan(12 + size);
    return data;
}
std::string frame_name(Bytes extension) {
    while (!extension.empty()) {
        const auto type = u32(extension, 0);
        const auto data = take(extension, type);
        if (type != 0x253F2FE) continue;
        std::string name(data.begin(), std::find(data.begin(), data.end(), 0));
        for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return name;
    }
    return {};
}
using Vec = std::array<float, 3>;
struct Frame { std::array<Vec, 4> m; std::string name; }; // right, up, at, position (row vectors)
Vec apply(const Frame& f, const Vec& v, bool point) {
    Vec r{};
    for (int i = 0; i < 3; ++i) r[i] = v[0]*f.m[0][i] + v[1]*f.m[1][i] + v[2]*f.m[2][i] + (point ? f.m[3][i] : 0.f);
    return r;
}
}
const char* clump_shape(Bytes dff, ClumpShape& out) noexcept {
    out = {};
    try {
        auto clump = take(dff, 16);
        const auto atomics = u32(take(clump, 1), 0);
        auto frame_list = take(clump, 14);
        const auto info = take(frame_list, 1);
        const auto count = u32(info, 0);
        require(count > 0 && count <= 4096 && info.size() == 4ull + 56ull * count);
        std::vector<Frame> frames(count);
        bool wheels[6]{};
        for (std::uint32_t i = 0; i < count; ++i) {
            auto& f = frames[i];
            for (int row = 0; row < 4; ++row) for (int k = 0; k < 3; ++k) f.m[row][k] = get<float>(info, 4 + 56ull*i + 4u*(row*3 + k));
            const auto parent = u32(info, 4 + 56ull*i + 48);
            require(i == 0 ? parent == UINT32_MAX : parent < i);
            if (i) for (int row = 0; row < 4; ++row) f.m[row] = apply(frames[parent], f.m[row], row == 3);
            f.name = frame_name(take(frame_list, 3));
            const char* names[6]{"wheel_lf_dummy","wheel_rf_dummy","wheel_lb_dummy","wheel_rb_dummy","wheel_lm_dummy","wheel_rm_dummy"};
            for (int w = 0; w < 6; ++w) wheels[w] = wheels[w] || f.name == names[w];
        }
        auto geometry_list = take(clump, 26);
        const auto geometries = u32(take(geometry_list, 1), 0);
        require(geometries <= 4096);
        std::vector<Bytes> geometry;
        for (std::uint32_t i = 0; i < geometries; ++i) {
            auto g = take(geometry_list, 15);
            geometry.push_back(take(g, 1));
        }
        ClumpShape shape;
        for (int k = 0; k < 3; ++k) { shape.min[k] = INFINITY; shape.max[k] = -INFINITY; }
        for (std::uint32_t i = 0; i < atomics; ++i) {
            auto atomic = take(clump, 20);
            const auto a = take(atomic, 1);
            const auto fi = u32(a, 0), gi = u32(a, 4);
            require(fi < count && gi < geometry.size());
            const auto& f = frames[fi];
            if (f.name.ends_with("_dam") || f.name.ends_with("_vlo") || f.name.starts_with("extra") || f.name == "gunflash") continue;
            ++shape.visible_atomics;
            if (f.name == "wheel") ++shape.wheel_atomics;
            for (int row = 0; row < 4; ++row) for (int k = 0; k < 3; ++k) shape.body_frame[row * 3 + k] = f.m[row][k];
            const auto g = geometry[gi];
            const auto flags = u32(g, 0), triangles = u32(g, 4), vertices = u32(g, 8);
            require(!(flags & 0x01000000u) && vertices <= 65535 && triangles <= 1000000);
            auto uv = (flags >> 16) & 0xffu;
            if (!uv) uv = flags & 0x80u ? 2u : (flags & 4u ? 1u : 0u);
            const auto at = 16ull + (flags & 8 ? 4ull*vertices : 0) + 8ull*uv*vertices + 8ull*triangles;
            require(u32(g, static_cast<std::size_t>(at + 16)) == 1);
            for (std::uint32_t v = 0; v < vertices; ++v) {
                Vec p{};
                for (int k = 0; k < 3; ++k) p[k] = get<float>(g, static_cast<std::size_t>(at + 24 + 12ull*v + 4u*k));
                p = apply(f, p, true);
                for (int k = 0; k < 3; ++k) {
                    require(std::isfinite(p[k]));
                    shape.min[k] = std::min(shape.min[k], p[k]);
                    shape.max[k] = std::max(shape.max[k], p[k]);
                }
            }
        }
        require(shape.min[0] <= shape.max[0]);
        shape.four_wheels = wheels[0] && wheels[1] && wheels[2] && wheels[3] && !wheels[4] && !wheels[5];
        out = shape;
        return nullptr;
    } catch (...) { return "malformed_renderware_data"; }
}
}
