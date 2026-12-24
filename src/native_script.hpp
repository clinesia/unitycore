#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>

// Development-only encoder for single GTA SA script commands, following the
// documented plugin-sdk CallCommandById mechanism (shared/extensions/ScriptCommands.h):
// 2-byte little-endian opcode, then typed arguments. Integer 0x01 + 4 bytes,
// float 0x06 + 4 bytes, output local variable 0x03 + 2-byte index (from 0).
// Pure data: no engine access. Executed by the prototype through
// CRunningScript::ProcessOneCommand on the game thread.
namespace unity::prototype::script {
enum Command : std::uint16_t {
    // The GTA3-era GET_PLAYER_COORDINATES (0x0054) and GET_PLAYER_HEADING (0x0170)
    // dispatch to the default (unimplemented) case in both supported SA images.
    CreateChar = 0x009A,
    GetCharCoordinates = 0x00A0,
    CreateCar = 0x00A5,
    GetCharHeading = 0x0172,
    SetCharHeading = 0x0173,
    SetCarHeading = 0x0175,
    GiveWeaponToChar = 0x01B2,
    SetCurrentCharWeapon = 0x01B9,
    MarkCharAsNoLongerNeeded = 0x01C2,
    MarkCarAsNoLongerNeeded = 0x01C3,
    GetPlayerChar = 0x01F5,
    RequestModel = 0x0247,
    HasModelLoaded = 0x0248,
    MarkModelAsNoLongerNeeded = 0x0249,
    IsPlayerPlaying = 0x0256,
    LoadAllModelsNow = 0x038B,
};

// plugin-sdk CRunningScript layout (VALIDATE_SIZE 0xE0, VALIDATE_OFFSET values).
inline constexpr std::size_t runningScriptSize = 0xE0;
inline constexpr std::size_t nameOffset = 0x08, baseIpOffset = 0x10, currentIpOffset = 0x14,
    localVarsOffset = 0x3C, condResultOffset = 0xC5, useMissionCleanupOffset = 0xC6,
    notFlagOffset = 0xD2, isMissionOffset = 0xDC;
inline constexpr std::size_t maxLocals = 31; // SCRIPT_COMMANDS_LVAR_MAX_INDEX for GTASA

class Code {
public:
    explicit Code(Command command) noexcept { put(&command, 2); }
    Code& integer(std::int32_t value) noexcept { byte(0x01); put(&value, 4); return *this; }
    Code& real(float value) noexcept { byte(0x06); put(&value, 4); return *this; }
    Code& output() noexcept {
        if (outputs_ >= maxLocals) { ok_ = false; return *this; }
        byte(0x03);
        const auto index = static_cast<std::uint16_t>(outputs_++);
        put(&index, 2);
        return *this;
    }
    bool ok() const noexcept { return ok_; }
    std::size_t size() const noexcept { return size_; }
    const std::uint8_t* data() const noexcept { return bytes_.data(); }
    std::uint8_t* data() noexcept { return bytes_.data(); }
private:
    void byte(std::uint8_t value) noexcept { put(&value, 1); }
    void put(const void* value, std::size_t count) noexcept {
        if (size_ + count > bytes_.size()) { ok_ = false; return; }
        std::memcpy(bytes_.data() + size_, value, count);
        size_ += count;
    }
    std::array<std::uint8_t, 64> bytes_{};
    std::size_t size_{};
    std::size_t outputs_{};
    bool ok_{true};
};

// Script-created entities the prototype owns. A handle is forgotten only when it
// was released successfully or its removal is confirmed (the pool slot is free or
// holds another entity). A failed release or an entity whose state cannot be read
// keeps the handle (ownership stays tracked) and marks cleanup as pending, so the
// release can be retried and new creation can be refused until it resolves.
enum class EntityState { Present, Removed, Unknown };
struct ReleaseResult {
    std::size_t released{}, gone{}, failed{}, uncertain{};
    bool clean() const noexcept { return failed == 0 && uncertain == 0; }
};
template <std::size_t N>
class OwnedHandles {
public:
    static constexpr std::size_t size() noexcept { return N; }
    std::uint32_t operator[](std::size_t i) const noexcept { return handles_[i]; }
    void set(std::size_t i, std::uint32_t handle) noexcept { handles_[i] = handle; }
    bool empty() const noexcept {
        for (auto h : handles_) if (h) return false;
        return true;
    }
    bool cleanupPending() const noexcept { return pending_; }
    // Forgets handles whose removal is confirmed; keeps present and unknown ones.
    // Returns the number of handles whose state could not be established.
    template <class Probe>
    std::size_t prune(Probe&& probe) noexcept {
        std::size_t uncertain = 0;
        for (auto& h : handles_) {
            if (!h) continue;
            const auto state = stateOf(probe, h);
            if (state == EntityState::Removed) h = 0;
            else if (state == EntityState::Unknown) ++uncertain;
        }
        if (empty()) pending_ = false;
        return uncertain;
    }
    // Releases every present handle; `release` returns false when the release failed.
    template <class Probe, class Release>
    ReleaseResult release(Probe&& probe, Release&& release) noexcept {
        ReleaseResult result;
        for (auto& h : handles_) {
            if (!h) continue;
            const auto state = stateOf(probe, h);
            if (state == EntityState::Removed) { h = 0; ++result.gone; continue; }
            if (state == EntityState::Unknown) { ++result.uncertain; continue; } // never released blind
            if (release(h)) { h = 0; ++result.released; }
            else ++result.failed;
        }
        pending_ = !result.clean();
        return result;
    }
private:
    // A boolean probe can only report present or confirmed removal.
    template <class Probe>
    static EntityState stateOf(Probe& probe, std::uint32_t h) noexcept {
        if constexpr (std::is_same_v<decltype(probe(h)), bool>) return probe(h) ? EntityState::Present : EntityState::Removed;
        else return probe(h);
    }
    std::array<std::uint32_t, N> handles_{};
    bool pending_{};
};

struct Placement { float x, y, heading; };
// Three cars side by side, `distance` metres in front of the player, `spacing`
// metres apart along the player's right vector, facing back towards the player.
// GTA heading: degrees, 0 = +Y (north), counter-clockwise; forward = (-sin, cos).
inline std::array<Placement, 3> sideBySide(float x, float y, float heading,
    float distance = 8.f, float spacing = 4.f) noexcept {
    constexpr float degrees = 3.14159265358979f / 180.f;
    const float h = heading * degrees;
    const float fx = -std::sin(h), fy = std::cos(h), rx = std::cos(h), ry = std::sin(h);
    const float facing = std::fmod(heading + 180.f, 360.f);
    std::array<Placement, 3> result{};
    for (int i = 0; i < 3; ++i) {
        const float offset = static_cast<float>(i - 1) * spacing; // left, middle, right
        result[i] = {x + fx * distance + rx * offset, y + fy * distance + ry * offset, facing};
    }
    return result;
}
}
