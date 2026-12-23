#pragma once
#include "asset_protocol_adapter.h"

namespace unity::offline::v2 {
enum class Client { StandardPC, Android, EnhancedPC };
enum class State { Idle, Hello, Authenticating, CatalogCheck, AwaitReady, Degraded, Ready, Closing, Closed };
enum class Reprobe { None, NewLauncherObserved, BackoffElapsed };
struct ServerTrust {
    Id catalog{};
    std::array<std::uint8_t, uc::security::kPublicKeyBlobSize> key{};
};
// Fixed fixture history; never discard an identity to fit a new one.
template<std::size_t N> class FreshIds {
public:
    bool insert(Id id) noexcept {
        if (zero(id) || count_ == N || std::find(ids_.begin(), ids_.begin()+count_, id) != ids_.begin()+count_) return false;
        ids_[count_++] = id;
        return true;
    }
private:
    std::array<Id,N> ids_{};
    std::size_t count_{};
};
// Transcript-only local negotiation. Supports the frozen v1 reference in place.
class Link {
public:
    Link() = default;
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;
    bool begin(std::uint64_t supported, std::uint64_t policy, Reprobe evidence = Reprobe::None) noexcept;
    protocol::Status accept(Direction direction, Bytes bytes) noexcept;
    bool legacyPeerClosedBeforeReply() noexcept;
    void close() noexcept;
    bool active() const noexcept;
    unsigned version() const noexcept { return version_; }
    std::uint64_t capabilities() const noexcept { return active() && version_ == 2 ? granted_ : 0; }
private:
    enum class Stage { Closed, Hello, Ack, Active };
    protocol::Status fail(protocol::Status status) noexcept;
    Stage stage_{Stage::Closed};
    unsigned version_{};
    std::uint64_t supported_{}, policy_{}, offered_{}, granted_{};
    std::array<std::uint64_t,2> expected_{1,1};
    Id session_{};
    FreshIds<256> sessions_;
    protocol::Connection legacy_;
    bool heartbeat_{}, fallbackUsed_{}, mustUseV1_{}, downgraded_{};
};

// Single serialized fixture owner. All bytes are synthetic and the owner
// asserts their direction; no transport, timer, credentials store or game API.
class AssetSession {
public:
    AssetSession(AssetProtocolAdapter& adapter, Client client, ServerTrust trust)
        : adapter_(adapter), client_(client), trust_(trust) {}
    // The owner explicitly closes and retries before destruction. A final
    // best-effort cleanup also gates stock if the mock still rejects closure.
    ~AssetSession() { adapter_.close(); }
    AssetSession(const AssetSession&) = delete;
    AssetSession& operator=(const AssetSession&) = delete;
    bool beginLink(std::uint64_t supported, std::uint64_t policy, Reprobe evidence = Reprobe::None) noexcept;
    protocol::Status linkFrame(Direction direction, Bytes bytes);
    bool legacyPeerClosedBeforeReply() noexcept;
    Diagnostic assetMessage(Direction direction, Bytes bytes);
    Diagnostic timeout() noexcept;
    Diagnostic carrierLost() noexcept;
    Diagnostic catalogChanged() noexcept;
    Diagnostic retryClose() noexcept;
    // Explicit fixture window boundary; no wall-clock rate policy (D7 pending).
    void newFixtureWindow() noexcept { frames_ = {}; messages_ = {}; }
    State state() const noexcept { return state_; }
    const Link& link() const noexcept { return link_; }
    Diagnostic lastDiagnostic() const noexcept { return last_; }
    bool visible(EntityIdentity entity) const noexcept { return state_ == State::Ready && adapter_.visible(entity); }
private:
    Diagnostic finish(Error error, std::uint64_t reply = 0) noexcept;
    Diagnostic process(Direction direction, const Message& message);
    Diagnostic record(Diagnostic result) noexcept { return last_ = result; }
    AssetProtocolAdapter& adapter_;
    Client client_;
    const ServerTrust trust_;
    Link link_;
    State state_{State::Idle};
    Id session_{}, clientNonce_{}, serverNonce_{};
    FreshIds<256> sessions_, nonces_;
    Catalog remote_{};
    std::uint64_t offer_{}, grant_{};
    std::array<std::uint64_t,2> expected_{1,1};
    std::array<unsigned,2> frames_{}, messages_{};
    bool snapshotStarted_{}, snapshotCompleted_{};
    std::size_t snapshotExpected_{}, snapshotReceived_{};
    Diagnostic last_{};
};
}
