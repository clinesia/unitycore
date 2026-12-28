#ifdef UNITYCORE_LINUX_DEV
#include "remote_tls.h"
#else
#include "pairing_pipe.h"
#endif
#include "model_selection.h"
#include <cstdlib>
#include <sdk.hpp>
#include <Server/Components/Pawn/pawn.hpp>
#include <map>

namespace {
using namespace unity::devlink;
namespace assignments = unity::offline;
using unity::integration::AssetKind;

constexpr std::size_t peerLimit = assignments::AssetAssignments::maxSessions;

struct PlayerLifetime {
    std::uint64_t generation;
    std::uint64_t weaponGeneration;
    unsigned weapon;
    bool dialog{};
};

struct Peer {
    enum class State { Listening, Handshake, Authenticating, Pending, Paired };
#ifdef UNITYCORE_LINUX_DEV
    RemoteChannel channel;
#else
    Handle pipe;
#endif
    State state{State::Listening};
    std::uint64_t deadline{};
    std::uint64_t pairingExpiry{};
    SessionId code{};
    int player{-1};
    std::uint64_t playerGeneration{};
    assignments::SessionSnapshot snapshot{};
};

class PairingComponent final : public IComponent, public CoreEventHandler, public PawnEventHandler,
    public PlayerConnectEventHandler, public PlayerDamageEventHandler, public PoolEventHandler<IPlayer>,
    public PoolEventHandler<IVehicle>, private assignments::IMockAssignmentConsumer {
public:
    static PairingComponent* instance;
    PROVIDE_UID(0xb5f5bb96c3cce242);
    StringView componentName() const override { return "UnityCore Server Development"; }
    SemanticVersion componentVersion() const override { return {1, 0, 0, 0}; }

    void onLoad(ICore* core) override {
        core_ = core;
        instance = this;
        core->getEventDispatcher().addEventHandler(this);
        core->getPlayers().getPoolEventDispatcher().addEventHandler(this, EventPriority_Highest);
        core->getPlayers().getPlayerConnectDispatcher().addEventHandler(this, EventPriority_Highest);
        core->getPlayers().getPlayerDamageDispatcher().addEventHandler(this, EventPriority_Highest);
    }

    void onInit(IComponentList* components) override {
        pawn_ = components->queryComponent<IPawnComponent>();
        vehicles_ = components->queryComponent<IVehiclesComponent>();
        if (pawn_) pawn_->getEventDispatcher().addEventHandler(this);
        if (vehicles_) vehicles_->getPoolEventDispatcher().addEventHandler(this, EventPriority_Highest);
    }

    void onReady() override {
        try {
            require(pawn_ && vehicles_, "Pawn and Vehicles components required");
            auto& config = core_->getConfig();
            const auto bind = config.getString("network.bind");
            const auto* port = config.getInt("network.port");
#ifdef UNITYCORE_LINUX_DEV
            const auto gameBind = setting("UNITYCORE_DEV_GAME_BIND");
            const auto gamePort = checkedPort(setting("UNITYCORE_DEV_GAME_PORT"));
            require(bind.data() && std::string_view(bind.data(), bind.size()) == gameBind &&
                port && *port == gamePort, "pairing requires the explicitly configured development game listener");
#else
            require(bind.data() && bind == "127.0.0.1" && port && *port == 17777,
                "pairing requires the development game listener");
#endif
            const auto root = environment("UNITYCORE_DEV_CATALOG");
            const auto keyPath = environment("UNITYCORE_DEV_SESSION_KEY");
            trust_ = loadTrust(root);
            require(trust_.catalog.manifest_version <= UINT32_MAX, "catalog revision outside assignment limits");
            revision_ = static_cast<std::uint32_t>(trust_.catalog.manifest_version);
            const auto* sultan = std::getenv("UNITYCORE_DEV_SULTAN_ASSET");
            const auto* ak47 = std::getenv("UNITYCORE_DEV_AK47_ASSET");
            models_ = {sultan ? sultan : "-", ak47 ? ak47 : "-"};
            // Keep the verified bytes immutable for the lifetime of the server. No file I/O on ticks.
            const auto stage = [&](const unity::integration::CatalogEntry* asset, std::size_t slot) {
                if (!asset) return;
                const auto limits = unity::integration::CatalogLimits::development().file;
                require(security::LoadVerifiedFile(root.wstring(), asset->dff, limits, files_[slot]) == security::Status::Ok &&
                    security::LoadVerifiedFile(root.wstring(), asset->txd, limits, files_[slot + 1]) == security::Status::Ok,
                    "selected model failed server file verification");
            };
            stage(selectedAsset(trust_.catalog, models_.sultan, AssetKind::Vehicle, sultanModel), 0);
            stage(selectedAsset(trust_.catalog, models_.ak47, AssetKind::Weapon, ak47Model), 2);
            key_ = readBounded(keyPath, 104);
#ifdef UNITYCORE_LINUX_DEV
            Nonce probe{};
            Signature signature{};
            random(probe);
            require(signP256(key_, probe, signature) == security::Status::Ok &&
                security::VerifySignature(trust_.sessionPublic, probe, signature) == security::Status::Ok,
                "development session key mismatch");
#else
            std::vector<std::uint8_t> derivedPublic;
            require(uc::signing::PublicFromPrivate(key_, derivedPublic) == security::Status::Ok &&
                derivedPublic == trust_.sessionPublic, "development session key mismatch");
#endif
            std::vector<assignments::AssetDefinition> definitions;
            for (const auto& asset : trust_.catalog.entries) definitions.push_back({asset.asset_id, revision_});
            require(coordinator_.initialize(definitions) == assignments::Result::Ok, "catalog assignment enrollment failed");
#ifdef UNITYCORE_LINUX_DEV
            startRemote();
#else
            PipeAccess access;
            for (std::size_t i = 0; i < peers_.size(); ++i) {
                peers_[i].pipe.reset(access.create(i == 0));
                require(static_cast<bool>(peers_[i].pipe), "cannot reserve the protected pairing pipe");
            }
#endif
            enabled_ = true;
            core_->logLn(LogLevel::Message, "unitycore_pairing ready schema=2");
        } catch (const std::exception& e) {
            disable(e.what());
        }
    }

    void onTick(Microseconds, TimePoint) override {
        if (!enabled_) return;
        try {
            // Observe held weapon changes before publishing the next snapshot.
            for (const auto& [id, state] : players_) {
                if (auto* player = core_->getPlayers().get(id)) refreshWeapon(*player);
            }
            const auto now = nowMillis();
            for (auto& peer : peers_) poll(peer, now);
        } catch (const std::exception& e) {
            disable(e.what());
        }
    }

    void onPoolEntryCreated(IPlayer& player) override {
        const auto generation = nextGeneration();
        players_.insert_or_assign(player.getID(), PlayerLifetime{generation, generation, 0});
    }

    void onPoolEntryDestroyed(IPlayer& player) override { removePlayer(player.getID()); }
    void onPlayerDisconnect(IPlayer& player, PeerDisconnectReason) override { removePlayer(player.getID()); }
    void onPlayerDeath(IPlayer& player, IPlayer*, int) override { setWeapon(player.getID(), 0); }

    void onPoolEntryCreated(IVehicle& vehicle) override {
        // The pool entry is the logical vehicle. Respawn does not replace it.
        vehicleGenerations_.insert_or_assign(vehicle.getID(), nextGeneration());
    }

    void onPoolEntryDestroyed(IVehicle& vehicle) override {
        const auto id = vehicle.getID();
        const auto generation = vehicleGenerations_.find(id);
        if (generation == vehicleGenerations_.end()) return;
        retire({vehicleEntity(id), generation->second});
        vehicleGenerations_.erase(generation);
    }

    void onAmxLoad(IPawnScript& script) override {
        const AMX_NATIVE_INFO natives[] = {
            {"UC_BeginPair", beginPair}, {"UC_FinishPair", finishPair}, {"UC_IsPaired", isPaired},
            {"UC_AssignVehicle", assignVehicle}, {"UC_RemoveVehicle", removeVehicle},
            {"UC_AssignHeldWeapon", assignWeapon}, {"UC_RemoveHeldWeapon", removeWeapon}
        };
        script.Register(natives, static_cast<int>(std::size(natives)));
    }
    void onAmxUnload(IPawnScript&) override {}

    void reset() override {
        for (auto& peer : peers_) if (peer.state != Peer::State::Listening) disconnect(peer);
        for (auto& [id, state] : players_) state.dialog = false;
    }

    void onFree(IComponent* component) override {
        if (component == pawn_) {
            pawn_->getEventDispatcher().removeEventHandler(this);
            pawn_ = nullptr;
        }
        if (component == vehicles_) {
            vehicles_->getPoolEventDispatcher().removeEventHandler(this);
            vehicles_ = nullptr;
        }
        if (!pawn_ || !vehicles_) disable(nullptr);
    }

    void free() override {
        disable(nullptr);
        if (pawn_) pawn_->getEventDispatcher().removeEventHandler(this);
        if (vehicles_) vehicles_->getPoolEventDispatcher().removeEventHandler(this);
        core_->getPlayers().getPoolEventDispatcher().removeEventHandler(this);
        core_->getPlayers().getPlayerConnectDispatcher().removeEventHandler(this);
        core_->getPlayers().getPlayerDamageDispatcher().removeEventHandler(this);
        core_->getEventDispatcher().removeEventHandler(this);
        instance = nullptr;
        delete this;
    }

private:
    static std::uint64_t nowMillis() {
#ifdef UNITYCORE_LINUX_DEV
        return monotonicMillis();
#else
        return GetTickCount64();
#endif
    }

#ifdef UNITYCORE_LINUX_DEV
    static std::string_view setting(const char* name) {
        const auto* value = std::getenv(name);
        require(value && *value, "missing development environment");
        return value;
    }

    void startRemote() {
        const auto bind = setting("UNITYCORE_DEV_REMOTE_BIND");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(checkedPort(setting("UNITYCORE_DEV_REMOTE_PORT")));
        require(inet_pton(AF_INET, bind.data(), &address.sin_addr) == 1 &&
            address.sin_addr.s_addr != htonl(INADDR_ANY), "set an explicit development TLS IPv4 bind address");
        tls_ = tlsContext(true, environment("UNITYCORE_DEV_TLS_CLIENT_CA"),
            environment("UNITYCORE_DEV_TLS_CERT"), environment("UNITYCORE_DEV_TLS_KEY"));
        listener_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP);
        int reuse = 1;
        require(listener_ >= 0 &&
            setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == 0 &&
            ::bind(listener_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
            listen(listener_, static_cast<int>(peerLimit)) == 0, "cannot reserve the development TLS listener");
        core_->logLn(LogLevel::Message, "unitycore_pairing TLS listener %s:%d", bind.data(), ntohs(address.sin_port));
    }
#endif

    static fs::path environment(const char* name) {
#ifdef UNITYCORE_LINUX_DEV
        fs::path value{setting(name)};
#else
        std::array<wchar_t, 32768> path{};
        const auto wide = std::wstring(name, name + std::strlen(name));
        const auto size = GetEnvironmentVariableW(wide.c_str(), path.data(), static_cast<DWORD>(path.size()));
        require(size > 0 && size < path.size(), "missing development trust environment");
        fs::path value(std::wstring_view(path.data(), size));
#endif
        require(value.is_absolute(), "development trust paths must be absolute");
        return value;
    }

    std::uint64_t nextGeneration() { return ++generation_; }

    static std::uint64_t vehicleEntity(int id) { return static_cast<std::uint64_t>(id) + 1; }
    static std::uint64_t weaponEntity(int id) { return static_cast<std::uint64_t>(id) + weaponOffset + 1; }

    Peer* paired(int player) {
        const auto state = players_.find(player);
        if (state == players_.end() || !enabled_) return nullptr;
        for (auto& peer : peers_)
            if (peer.state == Peer::State::Paired && peer.player == player &&
                peer.playerGeneration == state->second.generation) return &peer;
        return nullptr;
    }

    void removePlayer(int player) {
        const auto found = players_.find(player);
        if (found == players_.end()) return;
        if (auto* peer = paired(player)) disconnect(*peer);
        retire({weaponEntity(player), found->second.weaponGeneration});
        players_.erase(found);
    }

    void setWeapon(int player, unsigned weapon) {
        const auto found = players_.find(player);
        if (found == players_.end() || found->second.weapon == weapon) return;
        retire({weaponEntity(player), found->second.weaponGeneration});
        found->second.weapon = weapon;
        found->second.weaponGeneration = nextGeneration();
    }

    void refreshWeapon(IPlayer& player) {
        const auto state = player.getState();
        setWeapon(player.getID(), state == PlayerState_Wasted || state == PlayerState_None ||
            state == PlayerState_Spectating ? 0 : player.getArmedWeapon());
    }

    void retire(assignments::EntityIdentity entity) {
        for (auto& peer : peers_) {
            if (peer.state != Peer::State::Paired || !coordinator_.assignment(peer.snapshot.id, entity)) continue;
            const auto result = coordinator_.process(assignments::RetireEvent{peer.snapshot.id, entity});
            if (result.status != assignments::EventStatus::Accepted) disconnect(peer);
        }
    }

    bool publish(const assignments::SessionSnapshot& snapshot) noexcept override {
        auto* peer = publishingTo_;
        if (!peer) {
            for (auto& candidate : peers_) {
                if (candidate.snapshot.id == snapshot.id) { peer = &candidate; break; }
            }
        }
        if (!peer) return false;
        peer->snapshot = snapshot;
        return true;
    }

    void disconnect(Peer& peer) {
        if (peer.snapshot.open) coordinator_.process(assignments::CloseSessionEvent{peer.snapshot.id});
        peer.snapshot = {};
        peer.player = -1;
        peer.playerGeneration = 0;
        peer.code = {};
        peer.state = Peer::State::Listening;
#ifdef UNITYCORE_LINUX_DEV
        peer.channel.reset();
#else
        if (peer.pipe) DisconnectNamedPipe(peer.pipe.get());
#endif
    }

    void disable(const char* error) {
        for (auto& peer : peers_) {
            disconnect(peer);
#ifndef UNITYCORE_LINUX_DEV
            peer.pipe.reset();
#endif
        }
#ifdef UNITYCORE_LINUX_DEV
        if (listener_ >= 0) close(std::exchange(listener_, -1));
        tls_.reset();
        if (!key_.empty()) OPENSSL_cleanse(key_.data(), key_.size());
#else
        if (!key_.empty()) SecureZeroMemory(key_.data(), key_.size());
#endif
        key_.clear();
        for (auto& file : files_) file.clear();
        enabled_ = false;
        if (error) core_->logLn(LogLevel::Warning, "unitycore_pairing disabled (%s)", error);
    }

    static bool write(Peer& peer, Bytes message) {
#ifdef UNITYCORE_LINUX_DEV
        return peer.channel.write(message);
#else
        return writeMessage(peer.pipe.get(), message);
#endif
    }

    bool sendProof(Peer& peer, const Nonce& nonce, std::uint64_t now) {
        PairingProof proof{};
        random(proof.session);
        do {
            random(proof.challenge);
        } while (std::any_of(peers_.begin(), peers_.end(), [&](const Peer& other) {
            return other.state == Peer::State::Pending && other.code == proof.challenge;
        }));
#ifdef UNITYCORE_LINUX_DEV
        const auto input = proofInput(nonce, proof.session, trust_.digest, remotePairingDomain, proof.challenge);
        const auto signedProof = signP256(key_, input, proof.signature);
#else
        const auto input = proofInput(nonce, proof.session, trust_.digest, pairingDomain, proof.challenge);
        const auto signedProof = uc::signing::Sign(key_, input, proof.signature);
#endif
        if (signedProof != security::Status::Ok || !write(peer, proof.bytes())) return false;
        peer.code = proof.challenge;
        peer.state = Peer::State::Pending;
        peer.pairingExpiry = now + pairingTimeout;
        return true;
    }

    bool sendSnapshot(Peer& peer, bool models) {
        if (peer.state == Peer::State::Pending) return write(peer, textBytes("pending\n"));
        if (models) return write(peer, textBytes(modelSnapshot(trust_.catalog, peer.snapshot.id, models_)));
        std::string message = "snapshot " + std::to_string(peer.snapshot.id) + " " +
            std::to_string(peer.snapshot.count) + "\n";
        for (std::size_t i = 0; i < peer.snapshot.count; ++i) {
            const auto& item = peer.snapshot.assignments[i];
            const bool weapon = item.entity.id > weaponOffset;
            const auto id = item.entity.id - 1 - (weapon ? weaponOffset : 0);
            message += std::string(weapon ? "weapon " : "vehicle ") + std::to_string(id) + " " +
                std::to_string(item.entity.generation) + " " + std::to_string(item.revision) + " " +
                std::to_string(item.version) + " " + item.assetId.data() + "\n";
        }
        return write(peer, textBytes(message));
    }

    bool reply(Peer& peer, Bytes request) {
        if (request.size() == 1) {
            if (request[0] == 'D') return write(peer, trust_.digest);
            if (request[0] == '?' || request[0] == modelRequest.front())
                return sendSnapshot(peer, request[0] == modelRequest.front());
        }
        if (peer.state != Peer::State::Paired || request.size() != 6 || request[0] != 'F' ||
            request[1] > files_.size()) return false;
        const Bytes file = request[1] ? files_[request[1] - 1] : trust_.signedCatalog;
        std::uint32_t offset = 0;
        for (unsigned i = 0; i < 4; ++i) offset |= static_cast<std::uint32_t>(request[i + 2]) << (8 * i);
        if (offset >= file.size()) return false;
        const auto remaining = file.subspan(offset);
        const auto count = std::min(chunkSize, remaining.size());
        std::array<std::uint8_t, chunkSize + 1> chunk;
        chunk[0] = remaining.size() > count ? 1 : 0;
        std::copy_n(remaining.begin(), count, chunk.begin() + 1);
        return write(peer, Bytes(chunk).first(count + 1));
    }

    void poll(Peer& peer, std::uint64_t now) {
        if (peer.state == Peer::State::Listening) {
#ifdef UNITYCORE_LINUX_DEV
            const auto socket = accept4(listener_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (socket < 0) return;
            if (!peer.channel.attach(socket, tls_.get(), true)) {
                disconnect(peer);
                return;
            }
            peer.state = Peer::State::Handshake;
#else
            if (!ConnectNamedPipe(peer.pipe.get(), nullptr)) {
                const auto error = GetLastError();
                if (error == ERROR_NO_DATA) disconnect(peer);
                if (error != ERROR_PIPE_CONNECTED) return;
            }
            peer.state = Peer::State::Authenticating;
#endif
            peer.deadline = now + loginTimeout;
        }
        if (now >= peer.deadline || (peer.state == Peer::State::Pending && now >= peer.pairingExpiry)) {
            disconnect(peer);
            return;
        }
        Nonce data{};
#ifdef UNITYCORE_LINUX_DEV
        if (peer.state == Peer::State::Handshake) {
            const auto status = peer.channel.handshake();
            if (status == ReadStatus::Failed) disconnect(peer);
            if (status != ReadStatus::Ready) return;
            peer.state = Peer::State::Authenticating;
            peer.deadline = now + loginTimeout;
        }
        std::size_t size = 0;
        const auto status = peer.channel.read(data, size);
#else
        DWORD size = 0;
        const auto status = readMessage(peer.pipe.get(), data, size);
#endif
        if (status == ReadStatus::Pending) return;
        const bool valid = status == ReadStatus::Ready && (peer.state == Peer::State::Authenticating ?
            size == data.size() && sendProof(peer, data, now) :
            reply(peer, Bytes(data).first(size)));
        if (valid) peer.deadline = now + loginTimeout;
        else disconnect(peer);
    }

    bool bind(int player, std::string_view code) {
        if (!enabled_) return false;
        const auto found = players_.find(player);
        if (found == players_.end() || !std::exchange(found->second.dialog, false)) return false;
        if (code.size() != 32) return false;
        const auto now = nowMillis();
        for (auto& peer : peers_) {
            if (peer.state != Peer::State::Pending || now >= peer.pairingExpiry || now >= peer.deadline ||
                security::ToHex(peer.code) != code) continue;
#ifdef UNITYCORE_LINUX_DEV
            if (!peer.channel.alive()) {
#else
            if (!PeekNamedPipe(peer.pipe.get(), nullptr, 0, nullptr, nullptr, nullptr)) {
#endif
                disconnect(peer);
                return false;
            }
            if (auto* previous = paired(player)) disconnect(*previous);
            publishingTo_ = &peer;
            const auto opened = coordinator_.process(assignments::OpenSessionEvent{++requests_});
            publishingTo_ = nullptr;
            if (opened.status != assignments::EventStatus::Accepted) {
                disconnect(peer);
                return false;
            }
            peer.code = {};
            peer.player = player;
            peer.playerGeneration = found->second.generation;
            peer.state = Peer::State::Paired;
            return true;
        }
        return false;
    }

    bool change(int viewer, int subject, bool weapon, bool assign, std::string_view asset) {
        auto* peer = paired(viewer);
        if (!peer) return false;
        assignments::EntityIdentity identity{};
        unsigned model = 0;
        if (weapon) {
            auto* player = core_->getPlayers().get(subject);
            if (!player) return false;
            refreshWeapon(*player);
            const auto found = players_.find(subject);
            if (found == players_.end()) return false;
            identity = {weaponEntity(subject), found->second.weaponGeneration};
            // The accepted held-weapon runtime and development catalog cover AK-47.
            if (found->second.weapon == 30) model = 355;
        } else {
            auto* vehicle = vehicles_->get(subject);
            const auto found = vehicleGenerations_.find(subject);
            if (!vehicle || found == vehicleGenerations_.end()) return false;
            identity = {vehicleEntity(subject), found->second};
            model = vehicle->getModel();
        }

        if (!assign) {
            if (!coordinator_.assignment(peer->snapshot.id, identity)) return false;
            return coordinator_.process(assignments::RemoveEvent{peer->snapshot.id, identity, ++changes_}).status ==
                assignments::EventStatus::Accepted;
        }
        if (!model || !unity::valid_asset_id(asset)) return false;
        const auto kind = weapon ? AssetKind::Weapon : AssetKind::Vehicle;
        const auto& entries = trust_.catalog.entries;
        if (std::none_of(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.asset_id == asset && entry.kind == kind && entry.base_model == model;
        })) return false;
        return coordinator_.process(assignments::AssignEvent{peer->snapshot.id, identity, asset, revision_, ++changes_}).status ==
            assignments::EventStatus::Accepted;
    }

    static bool count(const cell* args, int size) { return args[0] == size * static_cast<int>(sizeof(cell)); }

    static std::string_view stringArg(AMX* amx, cell argument, std::span<char> text) {
        if (!instance->pawn_) return {};
        auto* script = instance->pawn_->getScript(amx);
        cell* source = nullptr;
        int length = 0;
        if (!script || script->GetAddr(argument, &source) != AMX_ERR_NONE ||
            script->StrLen(source, &length) != AMX_ERR_NONE || length <= 0 ||
            static_cast<std::size_t>(length) >= text.size() ||
            script->GetString(text.data(), source, false, text.size()) != AMX_ERR_NONE) return {};
        return {text.data(), static_cast<std::size_t>(length)};
    }

    static cell AMX_NATIVE_CALL beginPair(AMX*, const cell* args) {
        if (!count(args, 1) || !instance->enabled_) return 0;
        const auto found = instance->players_.find(args[1]);
        if (found == instance->players_.end()) return 0;
        found->second.dialog = true;
        return 1;
    }
    static cell AMX_NATIVE_CALL finishPair(AMX* amx, const cell* args) {
        if (!count(args, 3)) return 0;
        try {
            std::array<char, 33> code{};
            return instance->bind(args[1], args[2] ? stringArg(amx, args[3], code) : std::string_view{});
        } catch (const std::exception& e) {
            instance->disable(e.what());
            return 0;
        }
    }
    static cell AMX_NATIVE_CALL isPaired(AMX*, const cell* args) {
        return count(args, 1) && instance->paired(args[1]);
    }
    template<bool Weapon, bool Assign>
    static cell AMX_NATIVE_CALL changeNative(AMX* amx, const cell* args) {
        if (!count(args, Assign ? 3 : 2) || args[1] < 0 || args[2] < 0) return 0;
        std::array<char, unity::max_asset_id_length + 1> asset{};
        return instance->change(args[1], args[2], Weapon, Assign,
            Assign ? stringArg(amx, args[3], asset) : std::string_view{});
    }
    static constexpr auto assignVehicle = changeNative<false, true>;
    static constexpr auto removeVehicle = changeNative<false, false>;
    static constexpr auto assignWeapon = changeNative<true, true>;
    static constexpr auto removeWeapon = changeNative<true, false>;

    ICore* core_{};
    IPawnComponent* pawn_{};
    IVehiclesComponent* vehicles_{};
#ifdef UNITYCORE_LINUX_DEV
    TlsContext tls_{nullptr, SSL_CTX_free};
    int listener_{-1};
#endif
    Trust trust_;
    ModelSelection models_;
    std::array<std::vector<std::uint8_t>, 4> files_;
    std::vector<std::uint8_t> key_;
    std::array<Peer, peerLimit> peers_;
    assignments::AssignmentEventCoordinator coordinator_{*this};
    Peer* publishingTo_{};
    std::map<int, PlayerLifetime> players_;
    std::map<int, std::uint64_t> vehicleGenerations_;
    std::uint64_t generation_{}, requests_{}, changes_{};
    std::uint32_t revision_{};
    bool enabled_{};
};
PairingComponent* PairingComponent::instance{};
}

COMPONENT_ENTRY_POINT() { return new PairingComponent; }
