#include "protocol_v1_offline.h"
#include <algorithm>
#include <limits>

namespace unity::offline::protocol {

DecodeResult decode(std::span<const std::uint8_t> bytes, bool finalInput) noexcept {
    const auto incomplete = finalInput ? Status::Truncated : Status::NeedMore;
    if (bytes.size() < headerSize) return {incomplete};
    constexpr std::array<std::uint8_t, 4> magic{'U', 'N', 'C', 'P'};
    if (!std::ranges::equal(bytes.first(4), magic)) return {Status::BadMagic};
    if (bytes[4] != 1) return {Status::UnsupportedVersion};
    if (bytes[5] < 1 || bytes[5] > 4) return {Status::UnsupportedType};
    const auto length = static_cast<std::size_t>(bytes[6]) | (static_cast<std::size_t>(bytes[7]) << 8);
    if (length > maxPayload) return {Status::PayloadLimit};
    Frame frame;
    frame.type = static_cast<Type>(bytes[5]);
    frame.payloadSize = length;
    for (unsigned i = 0; i < 8; ++i) frame.messageId |= static_cast<std::uint64_t>(bytes[8 + i]) << (8 * i);
    std::ranges::copy(bytes.subspan(16, 16), frame.session.begin());
    const bool hello = frame.type == Type::Hello || frame.type == Type::HelloAck;
    if (hello ? length == 0 : length != 0) return {Status::InvalidLength};
    if (hello ? frame.messageId != 1 : frame.messageId < 2) return {Status::InvalidMessageId};
    if ((frame.type == Type::Hello) != (frame.session == Session{})) return {Status::InvalidSession};
    const auto size = headerSize + length;
    if (bytes.size() < size) return {incomplete};
    const auto payload = bytes.subspan(headerSize, length);
    if (!std::ranges::all_of(payload, [](std::uint8_t c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
    })) return {Status::InvalidPayload};
    std::ranges::copy(payload, frame.payload.begin());
    return {Status::Ok, size, frame};
}

bool Connection::begin() noexcept {
    if (!closed()) return false;
    session_ = {};
    sequence_ = 2;
    state_ = State::AwaitHello;
    return true;
}

Status Connection::accept(Direction direction, std::span<const std::uint8_t> bytes) noexcept {
    if (closed()) return Status::Closed;
    if (state_ == State::Exhausted) return fail(Status::SequenceExhausted);
    const auto decoded = decode(bytes);
    if (decoded.status != Status::Ok) return fail(decoded.status);
    if (decoded.consumed != bytes.size()) return fail(Status::TrailingBytes);
    const auto& frame = decoded.frame;
    const bool fromHost = frame.type == Type::Hello || frame.type == Type::Heartbeat;
    if (direction != (fromHost ? Direction::HostToLauncher : Direction::LauncherToHost))
        return fail(Status::WrongDirection);
    switch (state_) {
    case State::AwaitHello:
        if (frame.type != Type::Hello) return fail(Status::UnexpectedType);
        state_ = State::AwaitHelloAck;
        break;
    case State::AwaitHelloAck:
        if (frame.type != Type::HelloAck) return fail(Status::UnexpectedType);
        if (frame.session == previous_) return fail(Status::StaleSession);
        session_ = previous_ = frame.session;
        state_ = State::AwaitHeartbeat;
        break;
    case State::AwaitHeartbeat:
    case State::AwaitHeartbeatAck: {
        const bool awaitingHeartbeat = state_ == State::AwaitHeartbeat;
        if (frame.type != (awaitingHeartbeat ? Type::Heartbeat : Type::HeartbeatAck))
            return fail(Status::UnexpectedType);
        if (frame.session != session_) return fail(Status::StaleSession);
        if (frame.messageId != sequence_) return fail(Status::WrongSequence);
        if (awaitingHeartbeat) state_ = State::AwaitHeartbeatAck;
        else if (sequence_ == std::numeric_limits<std::uint64_t>::max()) state_ = State::Exhausted;
        else { ++sequence_; state_ = State::AwaitHeartbeat; }
        break;
    }
    default: return fail(Status::Closed);
    }
    return Status::Ok;
}

Status Connection::fail(Status reason) noexcept {
    state_ = State::Closed;
    session_ = {};
    return reason;
}
Status Connection::timeout() noexcept { return closed() ? Status::Closed : fail(Status::Timeout); }
Status Connection::transportClosed() noexcept { return closed() ? Status::Closed : fail(Status::TransportClosed); }
bool Connection::closed() const noexcept { return state_ == State::Closed; }
bool Connection::active() const noexcept { return state_ == State::AwaitHeartbeat || state_ == State::AwaitHeartbeatAck; }

const char* statusName(Status status) noexcept {
    switch (status) {
    case Status::Ok: return "Ok";
    case Status::NeedMore: return "NeedMore";
    case Status::Truncated: return "Truncated";
    case Status::TrailingBytes: return "TrailingBytes";
    case Status::BadMagic: return "BadMagic";
    case Status::UnsupportedVersion: return "UnsupportedVersion";
    case Status::UnsupportedType: return "UnsupportedType";
    case Status::PayloadLimit: return "PayloadLimit";
    case Status::InvalidLength: return "InvalidLength";
    case Status::InvalidMessageId: return "InvalidMessageId";
    case Status::InvalidSession: return "InvalidSession";
    case Status::InvalidPayload: return "InvalidPayload";
    case Status::WrongDirection: return "WrongDirection";
    case Status::UnexpectedType: return "UnexpectedType";
    case Status::WrongSequence: return "WrongSequence";
    case Status::StaleSession: return "StaleSession";
    case Status::SequenceExhausted: return "SequenceExhausted";
    case Status::Closed: return "Closed";
    case Status::Timeout: return "Timeout";
    case Status::TransportClosed: return "TransportClosed";
    }
    return "Unknown";
}
}
