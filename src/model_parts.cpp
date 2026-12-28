#include "model_parts.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace unity::models {
namespace {
// RenderWare 3.6 layouts, confirmed by disassembly of both approved executables.
constexpr std::uintptr_t objectParent = 0x04, frameChild = 0x98, frameNext = 0x9C,
    clumpList = 0x08, atomicLink = 0x40;
constexpr unsigned maxFrames = 512, maxDepth = 32;
constexpr std::array<std::string_view, carNodeCount> names{"", "", "", "", "", "", "", "",
    "door_rf_dummy", "door_rr_dummy", "door_lf_dummy", "door_lr_dummy", "bump_front_dummy", "bump_rear_dummy",
    "wing_rf_dummy", "wing_lf_dummy", "bonnet_dummy", "boot_dummy", "windscreen_dummy", "exhaust_ok"};

template <class T> bool get(ReadMemory read, const void* base, std::uintptr_t offset, T& out) noexcept {
    return base && read(static_cast<const std::uint8_t*>(base) + offset, &out, sizeof(out));
}
char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool equals(const char* text, std::string_view name) noexcept {
    for (const char c : name) if (lower(*text++) != c) return false;
    return !*text;
}
bool ends_with(const char* text, std::string_view suffix) noexcept {
    const auto length = std::strlen(text);
    return length >= suffix.size() && equals(text + length - suffix.size(), suffix);
}
bool finite(const Matrix& m) noexcept {
    for (const auto* v : {m.right, m.up, m.at, m.pos})
        for (int i = 0; i < 3; ++i) if (!std::isfinite(v[i])) return false;
    return true;
}
}

CarParts find_parts(const void* clump, std::uint32_t nameOffset, ReadMemory read) noexcept {
    CarParts parts;
    void* root{};
    if (!read || nameOffset < 0xA4 || nameOffset > 0x200 || !get(read, clump, objectParent, root) || !root) return parts; // plugins start behind RwFrame
    std::array<void*, maxFrames> stack{};
    std::size_t depth = 0;
    stack[depth++] = root;
    for (unsigned visited = 0; depth && visited < maxFrames; ++visited) {
        auto* frame = stack[--depth];
        std::array<char, 25> text{}; // always terminated
        if (read(static_cast<const std::uint8_t*>(frame) + nameOffset, text.data(), 24))
            for (unsigned node = 1; node < carNodeCount; ++node)
                if (!names[node].empty() && !parts.frame[node] && equals(text.data(), names[node])) parts.frame[node] = frame;
        void* child{};
        void* next{};
        if (frame != root && get(read, frame, frameNext, next) && next && depth < stack.size()) stack[depth++] = next;
        if (get(read, frame, frameChild, child) && child && depth < stack.size()) stack[depth++] = child;
    }
    return parts;
}

unsigned part_of(const CarParts& parts, const void* frame, ReadMemory read) noexcept {
    for (unsigned depth = 0; frame && depth < maxDepth; ++depth) {
        for (unsigned node = 1; node < carNodeCount; ++node) if (parts.frame[node] == frame) return node;
        void* parent{};
        if (!get(read, frame, objectParent, parent)) return 0;
        frame = parent;
    }
    return 0;
}

CloneParts clone_parts(const void* clump, const CarParts& parts, std::uint32_t nameOffset, ReadMemory read) noexcept {
    CloneParts result;
    std::uintptr_t link{};
    if (!read || nameOffset < 0xA4 || nameOffset > 0x200 || !get(read, clump, clumpList, link)) return result;
    const auto head = reinterpret_cast<std::uintptr_t>(clump) + clumpList;
    for (std::size_t visited = 0; link != head; ++visited) {
        if (!link || visited == result.items.size()) return result;
        auto* atomic = reinterpret_cast<void*>(link - atomicLink);
        void* frame{};
        if (!get(read, atomic, objectParent, frame) || !read(reinterpret_cast<const void*>(link), &link, sizeof(link))) return result;
        const auto node = part_of(parts, frame, read);
        if (!node) continue;
        ClonePart part{atomic, static_cast<std::uint8_t>(node)};
        for (; frame && frame != parts.frame[node]; ) {
            std::array<char, 25> text{};
            if (!get(read, frame, nameOffset, *reinterpret_cast<char(*)[24]>(text.data()))) return result;
            part.intact = part.intact || ends_with(text.data(), "_ok");
            part.damaged = part.damaged || ends_with(text.data(), "_dam");
            if (!get(read, frame, objectParent, frame)) return result;
        }
        result.hasDamaged[node] = result.hasDamaged[node] || part.damaged;
        result.items[result.count++] = part;
    }
    result.complete = true;
    return result;
}

bool part_hidden(const CloneParts& parts, const void* atomic, const std::array<PartState, carNodeCount>& states) noexcept {
    for (std::size_t i = 0; i < parts.count; ++i) {
        const auto& part = parts.items[i];
        if (part.atomic != atomic) continue;
        const auto state = states[part.node];
        if (state == PartState::Missing) return true;
        const bool damaged = state == PartState::Damaged && parts.hasDamaged[part.node];
        return damaged ? part.intact && !part.damaged : part.damaged;
    }
    return false;
}

bool hinged_pose(const Matrix& stock, const Matrix& rest, Matrix& out) noexcept {
    if (!finite(stock) || !finite(rest)) return false;
    for (const auto* v : {stock.right, stock.up, stock.at}) {
        const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (!(length > 0.5f && length < 2.f)) return false;
    }
    const float open = std::max({std::fabs(stock.right[0] - 1.f), std::fabs(stock.up[1] - 1.f), std::fabs(stock.at[2] - 1.f),
        std::fabs(stock.right[1]), std::fabs(stock.right[2]), std::fabs(stock.up[0]), std::fabs(stock.up[2]),
        std::fabs(stock.at[0]), std::fabs(stock.at[1])});
    if (open < 1e-3f) return false;
    out = stock;
    std::copy_n(rest.pos, 3, out.pos);
    out.flags = 0; // general matrix: no orthonormal or identity claim
    return true;
}

StockUpgrades scan_upgrades(const void* clump, const std::array<void*, carNodeCount>& nodes,
    std::uint32_t idOffset, ReadMemory read) noexcept {
    StockUpgrades result;
    std::uintptr_t link{};
    CarParts own;
    own.frame = nodes;
    std::array<bool, carNodeCount> flagged{}, shown{};
    // The plugin offset lies behind the RpAtomic structure; anything else is not initialised yet.
    if (!read || idOffset < 0x60 || idOffset > 0x200 || !get(read, clump, clumpList, link)) return {};
    const auto head = reinterpret_cast<std::uintptr_t>(clump) + clumpList;
    for (std::size_t visited = 0; link != head; ++visited) {
        if (!link || visited == StockUpgrades::capacity) return {};
        auto* atomic = reinterpret_cast<void*>(link - atomicLink);
        std::uint8_t flags{};
        std::uint16_t id{}, looks{};
        void* frame{};
        if (!get(read, atomic, 0x02, flags) || !get(read, atomic, idOffset, id) || !get(read, atomic, idOffset + 2, looks) || !get(read, atomic, objectParent, frame) ||
            !read(reinterpret_cast<const void*>(link), &link, sizeof(link))) return {};
        // 0x6D2690 shows the intact or the damaged atomics of a part, or neither.
        if (const auto node = looks & (atomicIntact | atomicDamaged) ? part_of(own, frame, read) : 0u) {
            flagged[node] = true;
            if (flags & atomicVisible) {
                shown[node] = true;
                if (looks & atomicDamaged) result.state[node] = PartState::Damaged;
            }
        }
        if (!(flags & atomicVisible)) continue;
        if (id < firstUpgradeModel || id > lastUpgradeModel) { result.body[result.bodyCount++] = atomic; continue; }
        result.any = true;
        // A replacement sits directly on the part's own frame; an add-on has a frame of its own.
        for (unsigned node = 1; node < carNodeCount; ++node)
            if (frame && nodes[node] == frame && replaceableNode(node)) result.replaced[node] = true;
    }
    for (unsigned node = 1; node < carNodeCount; ++node)
        if (flagged[node] && !shown[node]) result.state[node] = PartState::Missing;
    result.clump = clump;
    return result;
}

CarTexture car_texture(const char (&name)[32]) noexcept {
    char text[33]{}; // always terminated
    std::memcpy(text, name, sizeof(name));
    if (equals(text, "carplate")) return CarTexture::PlateText;
    if (equals(text, "carpback")) return CarTexture::PlateBack;
    if (text[0] == '#') return CarTexture::PaintJob;
    text[5] = 0;
    return equals(text, "remap") ? CarTexture::PaintJob : CarTexture::Other;
}
}
