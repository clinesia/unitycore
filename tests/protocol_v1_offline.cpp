#include "protocol_v1_offline.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace unity::offline::protocol;
namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr Session first{1, 2, 3, 4};
constexpr Session second{9, 8, 7, 6};
constexpr auto host = Direction::HostToLauncher;
constexpr auto launcher = Direction::LauncherToHost;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void expect(Status actual, Status expected, const char* message) {
    if (actual != expected) {
        std::cerr << "Expected " << statusName(expected) << ", got " << statusName(actual) << '\n';
        throw std::runtime_error(message);
    }
}

// Hand-encoded synthetic fixtures, independent of the decoder under test.
Bytes wire(Type type, std::uint64_t id, Session session, std::string_view payload = {}) {
    Bytes bytes(headerSize, 0);
    bytes[0] = 'U'; bytes[1] = 'N'; bytes[2] = 'C'; bytes[3] = 'P';
    bytes[4] = 1;
    bytes[5] = static_cast<std::uint8_t>(type);
    bytes[6] = static_cast<std::uint8_t>(payload.size() & 0xff);
    bytes[7] = static_cast<std::uint8_t>(payload.size() >> 8);
    for (unsigned i = 0; i < 8; ++i) bytes[8 + i] = static_cast<std::uint8_t>(id >> (8 * i));
    std::ranges::copy(session, bytes.begin() + 16);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}

void framing() {
    const auto hello = wire(Type::Hello, 1, {}, "0.1-Alpha");
    const auto ack = wire(Type::HelloAck, 1, first, std::string(maxPayload, 'a'));
    const auto heartbeat = wire(Type::Heartbeat, 2, first);
    const auto heartbeatAck = wire(Type::HeartbeatAck, 2, first);
    for (const auto& bytes : {hello, ack, heartbeat, heartbeatAck}) {
        const auto decoded = decode(bytes);
        expect(decoded.status, Status::Ok, "valid frame");
        require(decoded.consumed == bytes.size() && decoded.frame.payloadSize == bytes.size() - headerSize, "exact size");
        for (std::size_t split = 0; split < bytes.size(); ++split) {
            const auto prefix = std::span(bytes).first(split);
            const auto partial = decode(prefix, false);
            expect(partial.status, Status::NeedMore, "fragmented input");
            require(partial.consumed == 0, "partial frame consumes no bytes");
            expect(decode(prefix).status, Status::Truncated, "truncated final input");
            // Assemble fragments into fixed-capacity local storage.
            std::array<std::uint8_t, maxFrameSize> buffer{};
            std::ranges::copy(prefix, buffer.begin());
            std::ranges::copy(std::span(bytes).subspan(split), buffer.begin() + split);
            expect(decode(std::span(buffer).first(bytes.size())).status, Status::Ok, "assembled frame");
        }
    }
    require(decode(ack).frame.session == first, "opaque session copied unchanged");
    require(decode(ack).frame.payloadSize == maxPayload, "exact maximum payload");
    const auto maxId = std::numeric_limits<std::uint64_t>::max();
    const auto maxFrame = decode(wire(Type::Heartbeat, maxId, first));
    require(maxFrame.status == Status::Ok && maxFrame.frame.messageId == maxId, "maximum unsigned ID");
    const auto distinct = decode(wire(Type::Heartbeat, 0x0102030405060708ull, first));
    require(distinct.frame.messageId == 0x0102030405060708ull, "little endian ID");
    Bytes coalesced = hello;
    coalesced.insert(coalesced.end(), ack.begin(), ack.end());
    const auto initial = decode(coalesced);
    require(initial.status == Status::Ok && initial.consumed == hello.size(), "first prefix in coalesced frames");
    expect(decode(std::span(coalesced).subspan(initial.consumed)).status, Status::Ok, "next coalesced frame");
}

void invalidFrames() {
    auto bad = wire(Type::Hello, 1, {}, "x");
    bad[0] = 'X'; expect(decode(bad).status, Status::BadMagic, "bad magic");
    bad[0] = 'U'; bad[4] = 0; expect(decode(bad).status, Status::UnsupportedVersion, "zero version");
    bad[4] = 2; expect(decode(bad).status, Status::UnsupportedVersion, "future version rejected");
    bad[4] = 1; bad[5] = 5; expect(decode(bad).status, Status::UnsupportedType, "reserved message rejected");
    bad[5] = 0; expect(decode(bad).status, Status::UnsupportedType, "zero type rejected");
    bad[5] = 1; bad[6] = 65;
    expect(decode(std::span(bad).first(headerSize), false).status, Status::PayloadLimit, "oversize header rejected before body");
    bad[6] = 0; bad[7] = 1;
    expect(decode(bad).status, Status::PayloadLimit, "two-byte length bound");
    expect(decode(wire(Type::Hello, 1, {})).status, Status::InvalidLength, "empty version string rejected");
    expect(decode(wire(Type::HelloAck, 1, first)).status, Status::InvalidLength, "empty ACK version rejected");
    expect(decode(wire(Type::Heartbeat, 2, first, "x")).status, Status::InvalidLength, "heartbeat has empty body");
    expect(decode(wire(Type::HeartbeatAck, 2, first, "x")).status, Status::InvalidLength, "heartbeat ACK has empty body");
    expect(decode(wire(Type::Hello, 2, {}, "x")).status, Status::InvalidMessageId, "hello ID fixed");
    expect(decode(wire(Type::HelloAck, 0, first, "x")).status, Status::InvalidMessageId, "hello ACK ID fixed");
    expect(decode(wire(Type::Heartbeat, 1, first)).status, Status::InvalidMessageId, "heartbeat minimum ID");
    expect(decode(wire(Type::HeartbeatAck, 0, first)).status, Status::InvalidMessageId, "zero ID");
    expect(decode(wire(Type::Hello, 1, first, "x")).status, Status::InvalidSession, "hello zero session");
    expect(decode(wire(Type::HelloAck, 1, {}, "x")).status, Status::InvalidSession, "ACK nonzero session");
    expect(decode(wire(Type::Heartbeat, 2, {})).status, Status::InvalidSession, "heartbeat nonzero session");
    for (std::string_view text : std::array<std::string_view, 6>{"bad text", "bad_underscore", "bad\n", "bad/", "\xff", std::string_view("a\0b", 3)}) {
        expect(decode(wire(Type::Hello, 1, {}, text)).status, Status::InvalidPayload, "invalid ASCII version string");
        expect(decode(wire(Type::HelloAck, 1, first, text)).status, Status::InvalidPayload, "invalid ACK version string");
    }
    const auto valid = wire(Type::Hello, 1, {}, std::string(maxPayload + 1, 'A'));
    expect(decode(valid).status, Status::PayloadLimit, "overlong payload");
}

void connect(Connection& connection, Session session = first) {
    require(connection.begin(), "begin connection");
    require(!connection.begin(), "cannot restart open transcript");
    expect(connection.accept(host, wire(Type::Hello, 1, {}, "0.1")), Status::Ok, "hello accepted");
    expect(connection.accept(launcher, wire(Type::HelloAck, 1, session, "0.1")), Status::Ok, "hello ACK accepted");
    require(connection.active() && connection.session() == session, "active session");
}

void lifecycle() {
    Connection connection;
    expect(connection.accept(host, wire(Type::Hello, 1, {}, "v")), Status::Closed, "cannot process closed transcript");
    connect(connection);
    for (std::uint64_t id = 2; id <= 50; ++id) {
        expect(connection.accept(host, wire(Type::Heartbeat, id, first)), Status::Ok, "next heartbeat");
        expect(connection.accept(launcher, wire(Type::HeartbeatAck, id, first)), Status::Ok, "matching acknowledgment");
    }
    expect(connection.transportClosed(), Status::TransportClosed, "normal transport closure");
    require(connection.closed() && connection.session() == Session{}, "session invalidated");
    require(connection.begin(), "reconnect");
    expect(connection.accept(host, wire(Type::Hello, 1, {}, "v")), Status::Ok, "reconnect hello");
    expect(connection.accept(launcher, wire(Type::HelloAck, 1, first, "v")), Status::StaleSession, "old session cannot reconnect");
    connect(connection, second);
    expect(connection.accept(host, wire(Type::Heartbeat, 2, first)), Status::StaleSession, "old event cannot affect new session");
    require(connection.closed(), "stale event closes transcript");
    Connection timed;
    connect(timed);
    expect(timed.timeout(), Status::Timeout, "timeout distinct from malformed frame");
    require(timed.closed(), "timeout closes transcript");
    expect(timed.timeout(), Status::Closed, "closed transcript stays closed");
}

void ordering() {
    Connection c;
    require(c.begin(), "begin");
    expect(c.accept(launcher, wire(Type::Hello, 1, {}, "x")), Status::WrongDirection, "direction check");
    require(c.closed(), "wrong direction closes");
    require(c.begin(), "restart");
    expect(c.accept(host, wire(Type::Heartbeat, 2, first)), Status::UnexpectedType, "heartbeat cannot precede hello");
    require(c.begin(), "restart handshake");
    expect(c.accept(host, wire(Type::Hello, 1, {}, "x")), Status::Ok, "valid hello");
    expect(c.accept(host, wire(Type::Hello, 1, {}, "x")), Status::UnexpectedType, "duplicate hello");

    const auto rejectActive = [](Direction direction, const Bytes& event, Status expected) {
        Connection session;
        connect(session);
        expect(session.accept(direction, event), expected, "reject invalid active transcript event");
        require(session.closed() && session.session() == Session{}, "reject closes and clears session");
    };
    rejectActive(host, wire(Type::Heartbeat, 3, first), Status::WrongSequence);
    rejectActive(launcher, wire(Type::HeartbeatAck, 2, first), Status::UnexpectedType);
    rejectActive(launcher, wire(Type::HelloAck, 1, first, "v"), Status::UnexpectedType);
    rejectActive(host, wire(Type::Heartbeat, std::numeric_limits<std::uint64_t>::max(), first), Status::WrongSequence);
    auto trailing = wire(Type::Heartbeat, 2, first);
    trailing.push_back(0);
    rejectActive(host, trailing, Status::TrailingBytes);
    trailing.resize(31);
    rejectActive(host, trailing, Status::Truncated);
    for (bool duplicateHeartbeat : {true, false}) {
        Connection session;
        connect(session);
        expect(session.accept(host, wire(Type::Heartbeat, 2, first)), Status::Ok, "heartbeat before duplicate");
        if (duplicateHeartbeat) {
            expect(session.accept(host, wire(Type::Heartbeat, 2, first)), Status::UnexpectedType, "duplicate heartbeat before ACK");
        } else {
            expect(session.accept(launcher, wire(Type::HeartbeatAck, 2, first)), Status::Ok, "valid ACK");
            expect(session.accept(host, wire(Type::Heartbeat, 2, first)), Status::WrongSequence, "stale sequence after ACK");
        }
    }
    for (bool staleSession : {false, true}) {
        Connection session;
        connect(session);
        expect(session.accept(host, wire(Type::Heartbeat, 2, first)), Status::Ok, "valid heartbeat");
        expect(session.accept(launcher, wire(Type::HeartbeatAck, staleSession ? 2 : 3, staleSession ? second : first)),
            staleSession ? Status::StaleSession : Status::WrongSequence, "ACK must echo session and ID");
    }
    Connection duplicateAck;
    connect(duplicateAck);
    expect(duplicateAck.accept(host, wire(Type::Heartbeat, 2, first)), Status::Ok, "heartbeat before duplicate ACK");
    expect(duplicateAck.accept(launcher, wire(Type::HeartbeatAck, 2, first)), Status::Ok, "first ACK");
    expect(duplicateAck.accept(launcher, wire(Type::HeartbeatAck, 2, first)), Status::UnexpectedType, "duplicate heartbeat ACK closes");
    require(duplicateAck.closed(), "duplicate ACK invalidates session");
}

void inspectionSchema(const char* path) {
    std::ifstream file(path);
    require(static_cast<bool>(file), "schema available");
    const auto schema = nlohmann::json::parse(file);
    require(schema.at("additionalProperties") == false, "unknown decoded fields forbidden");
    for (const auto* field : {"protocolVersion", "type", "messageId", "session", "payload"}) {
        require(std::ranges::find(schema.at("required"), field) != schema.at("required").end(), "required schema fields");
    }
    const auto& properties = schema.at("properties");
    require(properties.at("protocolVersion").at("const") == 1 && properties.at("payload").at("maxLength") == 64,
        "schema protocol version and payload bound");
    require(properties.at("type").at("enum") == nlohmann::json::array({"CLIENT_HELLO", "CLIENT_HELLO_ACK", "CLIENT_HEARTBEAT", "CLIENT_HEARTBEAT_ACK"}), "schema contains only documented message types");
    const std::regex pattern(properties.at("messageId").at("pattern").get<std::string>());
    require(std::regex_match(std::string("1"), pattern) && std::regex_match(std::string("18446744073709551615"), pattern), "schema ID boundary accepted");
    for (const auto* invalid : {"0", "01", "18446744073709551616", "99999999999999999999", "100000000000000000000", "-1"})
        require(!std::regex_match(std::string(invalid), pattern), "schema ID overflow/invalid rejected");
    // Test the boundary pattern across decimal ranges without a new schema engine.
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    for (std::uint64_t n = 1; n < maximum / 10; n *= 10)
        require(std::regex_match(std::to_string(n), pattern), "schema accepts every decimal magnitude");
    for (unsigned offset = 0; offset < 100; ++offset)
        require(std::regex_match(std::to_string(maximum - offset), pattern), "near-maximum IDs accepted");
    require(schema.at("allOf").at(0).at("else").at("properties").at("messageId").at("not").at("const") == "1",
        "heartbeat IDs cannot equal hello ID");
    const auto& helloRules = schema.at("allOf").at(0).at("then").at("properties");
    require(helloRules.at("messageId").at("const") == "1", "hello ID constraint retained");
    const std::regex versionPattern(helloRules.at("payload").at("pattern").get<std::string>());
    require(std::regex_match(std::string("0.1-Release"), versionPattern) && !std::regex_match(std::string("bad version"), versionPattern),
        "inspection version-string constraint agrees with decoder");
}
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "inspection schema path required");
        framing(); invalidFrames(); lifecycle(); ordering(); inspectionSchema(argv[1]);
        std::cout << "Offline v1 protocol framing, schema boundaries and transcript tests passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
