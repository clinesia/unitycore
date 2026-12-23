#include "protocol_v2_offline.h"
#include "asset_id.h"

namespace unity::offline::v2 {
using protocol::Status;

std::uint64_t number(Bytes bytes) noexcept {
    std::uint64_t result{};
    for (std::size_t i = 0; i < bytes.size() && i < sizeof(result); ++i)
        result |= std::uint64_t{bytes[i]} << (8 * i);
    return result;
}
bool zero(Bytes bytes) noexcept {
    return std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 0; });
}
Status advance(std::uint64_t& expected, std::uint64_t received) noexcept {
    if (!expected || received != expected) return Status::WrongSequence;
    if (expected == std::numeric_limits<std::uint64_t>::max()) {
        expected = 0;
        return Status::SequenceExhausted;
    }
    ++expected;
    return Status::Ok;
}
bool fatalDefault(Error error) noexcept {
    return error != Error::None && error != Error::StaleSession &&
        !(error >= Error::UnknownAsset && error <= Error::Capacity) && error != Error::ConsumerRejected;
}

FrameResult decodeFrame(Bytes bytes, bool finalInput) noexcept {
    const auto shortInput = finalInput ? Status::Truncated : Status::NeedMore;
    if (bytes.size() < protocol::headerSize) return {shortInput};
    if (bytes[0] != 'U' || bytes[1] != 'N' || bytes[2] != 'C' || bytes[3] != 'P') return {Status::BadMagic};
    if (bytes[4] != 2) return {Status::UnsupportedVersion};
    if (bytes[5] < 1 || bytes[5] > 6) return {Status::UnsupportedType};
    const auto type = static_cast<Type>(bytes[5]);
    const auto length = static_cast<std::size_t>(number(bytes.subspan(6, 2)));
    if (length > maxPayload) return {Status::PayloadLimit};
    if ((type <= Type::Ack && (length < 12 || length > 75)) ||
        ((type == Type::Heartbeat || type == Type::HeartbeatAck) && length != 0) ||
        (type == Type::Channel && length < envelopeSize) ||
        (type == Type::Close && length != 2)) return {Status::InvalidLength};
    const auto seq = number(bytes.subspan(8, 8));
    if (!seq) return {Status::InvalidMessageId};
    const auto id = fixed<16>(bytes.subspan(16, 16));
    if (zero(id) != (type == Type::Hello)) return {Status::InvalidSession};
    if (bytes.size() < protocol::headerSize + length) return {shortInput};
    const auto body = bytes.subspan(protocol::headerSize, length);
    if (type <= Type::Ack) {
        if (body[0] < 2 || body[1] < body[0] || body[10] != length - 11 ||
            (type == Type::Ack && body[0] != body[1])) return {Status::InvalidPayload};
        for (auto ch : body.subspan(11)) {
            if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '.' || ch == '-')) return {Status::InvalidPayload};
        }
    }
    return {Status::Ok, protocol::headerSize + length, {type, seq, id, body}};
}

MessageResult decodeMessage(Bytes bytes) noexcept {
    if (bytes.size() < envelopeSize || bytes.size() > maxPayload) return {};
    if (bytes[0] < 1 || bytes[0] > 13) return {Error::UnsupportedKind};
    const auto kind = static_cast<Kind>(bytes[0]);
    const auto seq = number(bytes.subspan(2, 8));
    const auto id = fixed<16>(bytes.subspan(10, 16));
    if (bytes[1] || !seq || zero(id) != (kind == Kind::Hello)) return {};
    const auto b = bytes.subspan(envelopeSize);
    const auto n = b.size();
    bool valid{};
    switch (kind) {
    case Kind::Hello: valid = n == 78 && b[0] && b[1] >= b[0] &&
        !zero(b.subspan(10,16)) && !zero(b.subspan(26,16)) && number(b.subspan(42,4)); break;
    case Kind::Ack: valid = n == 93 && b[0] && fixed<16>(b.subspan(9,16)) == id &&
        !zero(b.subspan(25,16)) && !zero(b.subspan(41,16)) && number(b.subspan(57,4)); break;
    case Kind::Proof: valid = n == 96; break;
    case Kind::CatalogStatus: valid = n == 1 && b[0] <= 4; break;
    case Kind::Ready: valid = n == 0; break;
    case Kind::Begin: case Kind::End: valid = n == 2; break; // count limit is a snapshot error
    case Kind::Assign:
        valid = n >= 30 && n <= 93 && b[28] == n - 29 &&
            number(b.first(8)) && number(b.subspan(8,8)) && number(b.subspan(16,8)) &&
            number(b.subspan(24,4)) &&
            valid_asset_id({reinterpret_cast<const char*>(b.data()+29), n-29});
        break;
    case Kind::Remove: valid = n == 24 && number(b.first(8)) && number(b.subspan(8,8)) && number(b.subspan(16,8)); break;
    case Kind::Retire: valid = n == 16 && number(b.first(8)) && number(b.subspan(8,8)); break;
    case Kind::ApplyStatus: valid = n == 27 && number(b.first(8)) && number(b.subspan(8,8)) &&
        number(b.subspan(16,8)) && b[24] <= 2 && number(b.subspan(25,2)) <= 21; break;
    case Kind::Error: valid = n == 11 && b[10] <= 1 && (number(b.first(2)) || !b[10]); break;
    case Kind::SessionEnd: valid = n == 2; break;
    }
    if (!valid) return {};
    return {Error::None, {kind, seq, id, b}};
}
std::array<std::uint8_t, 37> encodeError(Id session, std::uint64_t seq, Error code,
    std::uint64_t reply, bool fatal) noexcept {
    std::array<std::uint8_t, 37> bytes{};
    bytes[0] = static_cast<std::uint8_t>(Kind::Error);
    auto write = [&](std::size_t offset, std::size_t width, std::uint64_t value) {
        for (std::size_t i = 0; i < width; ++i) bytes[offset+i] = static_cast<std::uint8_t>(value >> (8*i));
    };
    write(2, 8, seq);
    std::copy(session.begin(), session.end(), bytes.begin()+10);
    write(26, 2, static_cast<std::uint16_t>(code));
    write(28, 8, reply);
    bytes[36] = fatal ? 1 : 0;
    return bytes;
}
}
