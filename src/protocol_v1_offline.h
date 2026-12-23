#pragma once
#include <array>
#include <cstdint>
#include <span>

namespace unity::offline::protocol {

inline constexpr std::size_t headerSize = 32;
inline constexpr std::size_t maxPayload = 64;
inline constexpr std::size_t maxFrameSize = headerSize + maxPayload;
using Session = std::array<std::uint8_t, 16>;

enum class Type : std::uint8_t { Hello = 1, HelloAck, Heartbeat, HeartbeatAck };
enum class Direction { HostToLauncher, LauncherToHost };
enum class Status {
    Ok, NeedMore, Truncated, TrailingBytes, BadMagic, UnsupportedVersion, UnsupportedType,
    PayloadLimit, InvalidLength, InvalidMessageId, InvalidSession, InvalidPayload,
    WrongDirection, UnexpectedType, WrongSequence, StaleSession, SequenceExhausted,
    Closed, Timeout, TransportClosed
};

struct Frame {
    Type type{};
    std::uint64_t messageId{};
    Session session{};
    std::size_t payloadSize{};
    std::array<std::uint8_t, maxPayload> payload{};
};
struct DecodeResult {
    Status status{Status::NeedMore};
    std::size_t consumed{};
    Frame frame{};
};

// Decode one frame prefix. No allocations or reads beyond the bounded frame.
// NeedMore permits a fragmented stream; final input reports Truncated instead.
DecodeResult decode(std::span<const std::uint8_t> bytes, bool finalInput = true) noexcept;
const char* statusName(Status status) noexcept;

// Synthetic bidirectional transcript validator. No endpoint, transport or clock.
// Owner supplies complete frames and explicit timeout/transport-close events.
// Reconnection refuses reuse of the last observed session; randomness and
// freshness beyond this transcript require separate evidence.
class Connection {
public:
    bool begin() noexcept;
    Status accept(Direction direction, std::span<const std::uint8_t> exactFrame) noexcept;
    Status timeout() noexcept;
    Status transportClosed() noexcept;
    bool active() const noexcept;
    bool closed() const noexcept;
    Session session() const noexcept { return session_; }
private:
    enum class State { Closed, AwaitHello, AwaitHelloAck, AwaitHeartbeat, AwaitHeartbeatAck, Exhausted };
    Status fail(Status status) noexcept;
    State state_{State::Closed};
    Session session_{};
    Session previous_{};
    std::uint64_t sequence_{2};
};

}
