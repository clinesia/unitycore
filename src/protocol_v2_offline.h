#pragma once
#include "protocol_v1_offline.h"
#include <algorithm>
#include <limits>

namespace unity::offline::v2 {
using Bytes = std::span<const std::uint8_t>;
using Id = protocol::Session;
using Direction = protocol::Direction;
inline constexpr std::size_t maxPayload = 256;
inline constexpr std::size_t envelopeSize = 26;
inline constexpr std::uint64_t liveness = 1, assignments = 2, statusReport = 4, shutdown = 8, known = 15;
enum class Type : std::uint8_t { Hello = 1, Ack, Heartbeat, HeartbeatAck, Channel, Close };
enum class Kind : std::uint8_t { Hello = 1, Ack, Proof, CatalogStatus, Ready, Begin, Assign, Remove, Retire, End, ApplyStatus, Error, SessionEnd };
enum class Error : std::uint16_t {
    None, Malformed, UnsupportedKind, CapabilityNotGranted, SequenceViolation, StaleSession,
    AuthFailed, CatalogMismatch, CatalogChanged, UnknownAsset, WrongVersion, DuplicateAssignment,
    StaleRevision, StaleGeneration, NotAssigned, Capacity, SnapshotMismatch, RateLimit, Timeout,
    ConsumerRejected, Shutdown, InternalError
};
struct Frame {
    Type type{};
    std::uint64_t sequence{};
    Id session{};
    Bytes body{};
};
struct FrameResult {
    protocol::Status status{protocol::Status::NeedMore};
    std::size_t consumed{};
    Frame frame{};
};
struct Message {
    Kind kind{};
    std::uint64_t sequence{};
    Id session{};
    Bytes body{};
};
struct MessageResult { Error error{Error::Malformed}; Message message{}; };

// Views borrow the caller's immutable buffer; only use them during its lifetime.
FrameResult decodeFrame(Bytes bytes, bool finalInput = true) noexcept;
MessageResult decodeMessage(Bytes bytes) noexcept;
// The owner supplies correctly sized spans. Helpers are used after decoding.
std::uint64_t number(Bytes bytes) noexcept;
template<std::size_t N> std::array<std::uint8_t, N> fixed(Bytes bytes) noexcept {
    std::array<std::uint8_t, N> result{};
    std::copy_n(bytes.begin(), N, result.begin());
    return result;
}
bool zero(Bytes bytes) noexcept;
bool fatalDefault(Error error) noexcept;
// Exact per-direction order; reaching the maximum is terminal, never wraps.
protocol::Status advance(std::uint64_t& expected, std::uint64_t received) noexcept;
std::array<std::uint8_t, 37> encodeError(Id session, std::uint64_t seq, Error code,
    std::uint64_t reply, bool fatal) noexcept;
}
