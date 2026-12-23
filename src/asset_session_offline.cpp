#include "asset_session_offline.h"

namespace unity::offline::v2 {
using protocol::Status;
namespace {
std::size_t side(Direction direction) noexcept { return direction == Direction::HostToLauncher ? 0 : 1; }
Catalog catalogAt(Bytes bytes) noexcept {
    return {fixed<16>(bytes), static_cast<std::uint32_t>(number(bytes.subspan(16,4))), fixed<32>(bytes.subspan(20,32))};
}
unsigned catalogStatus(Catalog local, Catalog remote) noexcept {
    if (local.id != remote.id) return 4;
    if (local.revision < remote.revision) return 1;
    if (local.revision > remote.revision) return 2;
    return local.digest == remote.digest ? 0 : 3;
}
}
bool Link::begin(std::uint64_t supported, std::uint64_t policy, Reprobe evidence) noexcept {
    if (stage_ != Stage::Closed) return false;
    supported_ = supported & known;
    policy_ = policy & known;
    expected_ = {1,1};
    session_ = {};
    offered_ = granted_ = 0;
    version_ = 0;
    if (evidence != Reprobe::None) downgraded_ = false;
    heartbeat_ = fallbackUsed_ = false;
    mustUseV1_ = downgraded_;
    stage_ = Stage::Hello;
    return true;
}
void Link::close() noexcept {
    if (version_ == 1) legacy_.transportClosed();
    stage_ = Stage::Closed;
    granted_ = 0;
}
Status Link::fail(Status status) noexcept { close(); return status; }
bool Link::active() const noexcept {
    return version_ == 1 ? stage_ == Stage::Active && legacy_.active() : stage_ == Stage::Active;
}
bool Link::legacyPeerClosedBeforeReply() noexcept {
    if (version_ != 2 || stage_ != Stage::Ack || fallbackUsed_) return false;
    stage_ = Stage::Hello;
    version_ = 0;
    expected_ = {1,1};
    fallbackUsed_ = mustUseV1_ = true;
    downgraded_ = true;
    granted_ = 0;
    return true;
}
Status Link::accept(Direction direction, Bytes bytes) noexcept {
    if (stage_ == Stage::Closed) return Status::Closed;
    if (stage_ == Stage::Hello && bytes.size() >= 5 && bytes[4] == 1) {
        version_ = 1;
        if (!legacy_.begin()) return fail(Status::Closed);
        stage_ = Stage::Active;
    }
    if (version_ == 1) {
        const auto result = legacy_.accept(direction, bytes);
        return result == Status::Ok ? result : fail(result);
    }
    if (mustUseV1_) return fail(Status::UnsupportedVersion);
    const auto decoded = decodeFrame(bytes);
    if (decoded.status != Status::Ok) return fail(decoded.status);
    if (decoded.consumed != bytes.size()) return fail(Status::TrailingBytes);
    const auto& f = decoded.frame;
    const auto seq = advance(expected_[side(direction)], f.sequence);
    if (seq != Status::Ok) return fail(seq);
    const bool host = direction == Direction::HostToLauncher;
    if (stage_ == Stage::Hello) {
        if (!host || f.type != Type::Hello) return fail(Status::UnexpectedType);
        if (f.body[0] != 2) return fail(Status::UnsupportedVersion);
        offered_ = number(f.body.subspan(2,8));
        if (!(offered_ & liveness)) return fail(Status::InvalidPayload);
        version_ = 2;
        stage_ = Stage::Ack;
        return Status::Ok;
    }
    if (stage_ == Stage::Ack) {
        if (host || f.type != Type::Ack) return fail(Status::UnexpectedType);
        granted_ = offered_ & supported_ & policy_ & known;
        if (f.body[0] != 2 || number(f.body.subspan(2,8)) != granted_ || !(granted_ & liveness))
            return fail(Status::InvalidPayload);
        if (!sessions_.insert(f.session)) return fail(Status::StaleSession);
        session_ = f.session;
        stage_ = Stage::Active;
        return Status::Ok;
    }
    if (f.session != session_) return fail(Status::StaleSession);
    switch (f.type) {
    case Type::Heartbeat:
        if (!host || heartbeat_) return fail(Status::UnexpectedType);
        heartbeat_ = true; break;
    case Type::HeartbeatAck:
        if (host || !heartbeat_) return fail(Status::UnexpectedType);
        heartbeat_ = false; break;
    case Type::Channel:
        if (!(granted_ & assignments)) return fail(Status::UnexpectedType);
        break;
    case Type::Close:
        if (!(granted_ & shutdown)) return fail(Status::UnexpectedType);
        close(); break;
    default: return fail(Status::UnexpectedType);
    }
    return Status::Ok;
}
bool AssetSession::beginLink(std::uint64_t supported, std::uint64_t policy, Reprobe evidence) noexcept {
    if (state_ == State::Closing && retryClose().error != Error::None) return false;
    if (state_ != State::Idle && state_ != State::Closed) return false;
    if (client_ != Client::EnhancedPC || !adapter_.verified()) policy &= ~(assignments | statusReport);
    if (!link_.begin(supported, policy, evidence)) return false;
    state_ = State::Idle;
    newFixtureWindow();
    return true;
}
bool AssetSession::legacyPeerClosedBeforeReply() noexcept { return link_.legacyPeerClosedBeforeReply(); }
Status AssetSession::linkFrame(Direction direction, Bytes bytes) {
    if (state_ == State::Closing) return Status::Closed;
    auto& count = frames_[side(direction)];
    if (count >= 256) {
        link_.close();
        finish(Error::RateLimit);
        return Status::Closed;
    }
    ++count;
    const auto previousCaps = link_.capabilities();
    const auto result = link_.accept(direction, bytes);
    if (result != Status::Ok || (link_.version() == 2 && bytes[5] == static_cast<unsigned>(Type::Close))) {
        Error reason = Error::Shutdown;
        if (result == Status::UnexpectedType && bytes.size() >= protocol::headerSize && bytes[4] == 2 &&
            ((bytes[5] == static_cast<unsigned>(Type::Channel) && !(previousCaps & assignments)) ||
             (bytes[5] == static_cast<unsigned>(Type::Close) && !(previousCaps & shutdown))))
            reason = Error::CapabilityNotGranted;
        finish(reason);
        return result;
    }
    if (link_.version() == 2 && bytes[5] == static_cast<unsigned>(Type::Channel)) {
        assetMessage(direction, bytes.subspan(protocol::headerSize));
    }
    return result;
}
Diagnostic AssetSession::finish(Error error, std::uint64_t reply) noexcept {
    link_.close();
    state_ = State::Closing;
    const auto cleanup = adapter_.close();
    if (cleanup.error == Error::None) state_ = State::Closed;
    return record({error, error != Error::None, cleanup.capacity, reply, state_ == State::Closing});
}
Diagnostic AssetSession::retryClose() noexcept {
    if (state_ != State::Closing) return record({Error::InternalError, true});
    auto result = adapter_.close();
    if (result.error == Error::None) state_ = State::Closed;
    result.cleanupPending = state_ == State::Closing;
    return record(result);
}
Diagnostic AssetSession::timeout() noexcept { link_.close(); return finish(Error::Timeout); }
Diagnostic AssetSession::carrierLost() noexcept { link_.close(); return finish(Error::Shutdown); }
Diagnostic AssetSession::catalogChanged() noexcept {
    adapter_.invalidate();
    return finish(Error::CatalogChanged);
}

Diagnostic AssetSession::assetMessage(Direction direction, Bytes bytes) {
    if (state_ == State::Closing) return record({Error::Shutdown, true, CapacityLimit::None, 0, true});
    if (client_ != Client::EnhancedPC || !(link_.capabilities() & assignments) || !adapter_.verified())
        return finish(Error::CapabilityNotGranted);
    auto& count = messages_[side(direction)];
    if (count >= 256) return finish(Error::RateLimit);
    ++count;
    const auto decoded = decodeMessage(bytes);
    if (decoded.error != Error::None) return finish(decoded.error);
    const auto& m = decoded.message;
    if (m.kind == Kind::Hello && state_ == State::Idle) {
        expected_ = {1,1};
        session_ = {};
        snapshotStarted_ = snapshotCompleted_ = false;
        snapshotExpected_ = snapshotReceived_ = 0;
    } else if (!(state_ == State::Hello && m.kind == Kind::Ack) && m.session != session_) {
        if (state_ == State::Ready) return record({Error::StaleSession, false, CapacityLimit::None, m.sequence});
        return finish(Error::StaleSession, m.sequence);
    }
    if (advance(expected_[side(direction)], m.sequence) != Status::Ok)
        return finish(Error::SequenceViolation, m.sequence);
    return process(direction, m);
}
Diagnostic AssetSession::process(Direction direction, const Message& m) {
    const bool client = direction == Direction::HostToLauncher;
    const auto b = m.body;
    const auto fail = [&](Error e) { return finish(e, m.sequence); };
    if (m.kind == Kind::SessionEnd) {
        const auto reason = static_cast<Error>(number(b));
        return finish(reason, m.sequence);
    }
    if (m.kind == Kind::Error) {
        const auto error = static_cast<Error>(number(b.first(2)));
        if (b[10] || fatalDefault(error)) return fail(error);
        if (state_ != State::Ready && state_ != State::Degraded) return fail(Error::Malformed);
        return record({error, false, CapacityLimit::None, number(b.subspan(2,8))});
    }
    if (m.kind == Kind::Hello && client && state_ == State::Idle) {
        if (b[0] != 1 || b[1] != 1) return fail(Error::UnsupportedKind);
        offer_ = number(b.subspan(2,8));
        clientNonce_ = fixed<16>(b.subspan(10,16));
        if (catalogAt(b.subspan(26)) != adapter_.catalog()) return fail(Error::CatalogMismatch);
        if (!nonces_.insert(clientNonce_)) return fail(Error::AuthFailed);
        if (!(offer_ & assignments) || (offer_ & known & ~link_.capabilities()))
            return fail(Error::CapabilityNotGranted);
        state_ = State::Hello;
        return record({});
    }
    if (m.kind == Kind::Ack && !client && state_ == State::Hello) {
        if (b[0] != 1) return fail(Error::UnsupportedKind);
        grant_ = number(b.subspan(1,8));
        if (!(grant_ & assignments) || (grant_ & ~(offer_ & link_.capabilities() & known)))
            return fail(Error::CapabilityNotGranted);
        session_ = m.session;
        serverNonce_ = fixed<16>(b.subspan(25,16));
        if (!sessions_.insert(session_) || !nonces_.insert(serverNonce_)) return fail(Error::AuthFailed);
        remote_ = catalogAt(b.subspan(41));
        state_ = State::Authenticating;
        return record({});
    }
    if (m.kind == Kind::Proof && !client && state_ == State::Authenticating) {
        uc::release::Digest keyId{};
        if (trust_.catalog != remote_.id ||
            uc::security::Sha256(trust_.key, keyId) != uc::security::Status::Ok ||
            keyId == adapter_.catalogKey() || keyId != fixed<32>(b)) return fail(Error::AuthFailed);
        constexpr std::string_view domain = "UNCP-ASSET-AUTH-1";
        std::array<std::uint8_t, domain.size() + 4 * Id{}.size() + 4 + uc::security::kSha256Size + 8> transcript{};
        std::size_t offset{};
        auto add = [&](auto part) {
            std::copy(part.begin(), part.end(), transcript.begin()+offset);
            offset += part.size();
        };
        auto integer = [&](std::uint64_t n, unsigned width) {
            for (unsigned i = 0; i < width; ++i) transcript[offset++] = static_cast<std::uint8_t>(n >> (8*i));
        };
        add(domain); add(clientNonce_); add(serverNonce_); add(session_); add(remote_.id);
        integer(remote_.revision, 4); add(remote_.digest); integer(grant_, 8);
        if (uc::security::VerifySignature(trust_.key, std::span(transcript).first(offset), b.subspan(32)) != uc::security::Status::Ok)
            return fail(Error::AuthFailed);
        state_ = State::CatalogCheck;
        return record({});
    }
    if (m.kind == Kind::CatalogStatus && client && state_ == State::CatalogCheck) {
        if (b[0] != catalogStatus(adapter_.catalog(), remote_)) return fail(Error::CatalogMismatch);
        state_ = b[0] == 0 ? State::AwaitReady : State::Degraded;
        return record({b[0] ? Error::CatalogMismatch : Error::None});
    }
    if (m.kind == Kind::Ready && !client && state_ == State::AwaitReady) {
        const auto result = adapter_.open();
        if (result.error != Error::None) return fail(result.error);
        state_ = State::Ready;
        return record({});
    }
    if (state_ != State::Ready) return fail(Error::Malformed);
    if (m.kind == Kind::ApplyStatus && client) {
        if (!(grant_ & statusReport)) return fail(Error::CapabilityNotGranted);
        if (!snapshotCompleted_) return fail(Error::SnapshotMismatch);
        return record({});
    }
    if (client) return fail(Error::Malformed);
    if (m.kind == Kind::Begin) {
        if (snapshotStarted_ || number(b) > AssetAssignments::maxAssignmentsPerSession)
            return fail(Error::SnapshotMismatch);
        snapshotStarted_ = true;
        snapshotExpected_ = static_cast<std::size_t>(number(b));
        return record({});
    }
    if (m.kind == Kind::End) {
        if (!snapshotStarted_ || snapshotCompleted_ || number(b) != snapshotExpected_ ||
            snapshotReceived_ != snapshotExpected_ || !adapter_.completeSnapshot(snapshotExpected_))
            return fail(Error::SnapshotMismatch);
        snapshotCompleted_ = true;
        return record({});
    }
    if (m.kind != Kind::Assign && m.kind != Kind::Remove && m.kind != Kind::Retire) return fail(Error::Malformed);
    if (!snapshotCompleted_ && (!snapshotStarted_ || m.kind != Kind::Assign || snapshotReceived_ >= snapshotExpected_))
        return fail(Error::SnapshotMismatch);
    const auto result = adapter_.apply(m);
    if (result.fatal) return fail(result.error);
    if (!snapshotCompleted_) {
        if (result.error != Error::None || adapter_.count() != ++snapshotReceived_) return fail(Error::SnapshotMismatch);
    }
    return record(result);
}
}
