#include "protocol_v2_fixture.h"
#include "uc_signing.h"
#include "native_assignment_plan.h"
#include <map>
#include <sddl.h>
#include <optional>

using namespace fixture;
using namespace unity::offline;
using unity::offline::protocol::Status;
namespace fs = std::filesystem;
namespace release = uc::release;
namespace security = uc::security;
namespace signing = uc::signing;

namespace {
void secureDirectory(const fs::path& path) {
    HANDLE token{};
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE, "open fixture token");
    DWORD size{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    Buffer info(size);
    const auto ok = GetTokenInformation(token, TokenUser, info.data(), size, &size);
    CloseHandle(token);
    require(ok != FALSE, "fixture identity");
    LPWSTR sid{};
    require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid, &sid) != FALSE, "fixture SID");
    std::wstring sddl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;";
    sddl += sid; LocalFree(sid); sddl += L")";
    PSECURITY_DESCRIPTOR descriptor{};
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE,
        "fixture ACL");
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    const auto created = CreateDirectoryW(path.c_str(), &attributes);
    LocalFree(descriptor);
    require(created != FALSE, "create state directory");
}
struct Package {
    fs::path root, package, state;
    release::TrustedPolicy policy;
    Buffer serverPrivate;
    ServerTrust trust;
    explicit Package(fs::path fixtureRoot, std::uint32_t revision = 1) : root(std::move(fixtureRoot)) {
        require(fs::create_directory(root), "unique fixture root");
        try {
            state = root / L"state";
            package = root / L"package";
            secureDirectory(state);
            require(fs::create_directory(package), "package directory");
            Buffer catalogPrivate, catalogPublic, serverPublic;
            require(signing::GenerateKeyPair(catalogPrivate,catalogPublic) == security::Status::Ok, "catalog test key");
            require(signing::GenerateKeyPair(serverPrivate,serverPublic) == security::Status::Ok, "server test key");
            std::copy(catalogPublic.begin(),catalogPublic.end(),policy.publicKey.begin());
            std::copy(serverPublic.begin(),serverPublic.end(),trust.key.begin());
            policy.catalog = trust.catalog = id(500);
            std::string draft = R"({"vehicles":[{"asset_id":"synthetic_asset","base_model":560,"dff":"a.dff","txd":"a.txd"},{"asset_id":"other","base_model":560,"dff":"b.dff","txd":"b.txd"}]})";
            require(signing::WriteAll(package / L"manifest.json",draft.data(),draft.size()), "write draft");
            for (const auto name : {L"a.dff",L"a.txd",L"b.dff",L"b.txd"})
                require(signing::WriteAll(package / name,"SYNTH",5), "write synthetic data");
            require(signing::SignAssetRoot(package,catalogPrivate,revision) == security::Status::Ok, "sign package");
            security::Manifest verified;
            require(security::VerifyManifestFileWithDigest(package.wstring(),policy.publicKey,{},verified,
                policy.authority.manifestDigest) == security::Status::Ok, "verify fixture catalog");
            policy.authority.revision = revision;
            require(store().initialize(package).status == release::RevisionStatus::Recorded, "enroll fixture catalog");
        } catch (...) {
            std::error_code ec;
            fs::remove_all(root,ec);
            throw;
        }
    }
    ~Package() { std::error_code ec; fs::remove_all(root,ec); }
    release::ManifestRevisionStore store() const { return {state,policy}; }
};
struct Consumer : IMockAssignmentConsumer {
    bool reject{};
    SessionSnapshot snapshot{};
    bool publish(const SessionSnapshot& s) noexcept override {
        if (reject) return false;
        snapshot = s;
        return true;
    }
};
void appendCatalog(Buffer& bytes, Catalog catalog) {
    append(bytes,catalog.id); put(bytes,catalog.revision,4); append(bytes,catalog.digest);
}
template<class Mock> struct BasicScenario {
    Package& pkg;
    Mock mock;
    AssetProtocolAdapter adapter{mock};
    AssetSession session;
    Id wireSession{}, clientNonce{}, serverNonce{};
    std::uint64_t cseq{}, sseq{};
    std::uint64_t caps{known};
    Catalog remote{};
    explicit BasicScenario(Package& p, Client kind = Client::EnhancedPC, std::optional<ServerTrust> trust = std::nullopt)
        : pkg(p), session(adapter,kind,trust.value_or(p.trust)) {
        require(adapter.initialize(pkg.store(),pkg.package), "inspect verified checkpoint");
        remote = adapter.catalog();
    }
    void link(unsigned attempt, std::uint64_t grant = known) {
        caps = grant;
        wireSession = id(1000+attempt);
        clientNonce = id(2000+attempt);
        serverNonce = id(3000+attempt);
        cseq = sseq = 1;
        require(session.beginLink(known,grant), "begin link");
        require(session.linkFrame(client,frame(2,1,1,{},greeting(known))) == Status::Ok, "link hello");
        require(session.linkFrame(server,frame(2,2,1,id(4000+attempt),greeting(grant))) == Status::Ok, "link ack");
    }
    Diagnostic send(Kind kind, Bytes body = {}, Direction direction = server) {
        auto& seq = direction == client ? cseq : sseq;
        return session.assetMessage(direction,message(kind,seq++,kind == Kind::Hello ? Id{} : wireSession,body));
    }
    void expect(Kind k, Bytes body = {}, Error e = Error::None, Direction d = server) {
        const auto result = send(k,body,d);
        if (result.error != e) {
            std::cerr << "kind " << static_cast<int>(k) << " expected " << static_cast<int>(e)
                << " got " << static_cast<int>(result.error) << '\n';
            throw std::runtime_error("unexpected diagnostic");
        }
    }
    void hello() {
        Buffer b{1,1}; put(b,caps,8); append(b,clientNonce); appendCatalog(b,adapter.catalog());
        expect(Kind::Hello,b,Error::None,client);
    }
    void ack() {
        Buffer b{1}; put(b,caps,8); append(b,wireSession); append(b,serverNonce); appendCatalog(b,remote);
        expect(Kind::Ack,b);
    }
    Buffer proof() const {
        const std::string domain = "UNCP-ASSET-AUTH-1";
        Buffer transcript(domain.begin(),domain.end());
        append(transcript,clientNonce); append(transcript,serverNonce); append(transcript,wireSession);
        appendCatalog(transcript,remote); put(transcript,caps,8);
        release::Digest key{};
        std::array<std::uint8_t,security::kSignatureSize> signature{};
        require(security::Sha256(pkg.trust.key,key) == security::Status::Ok, "server key ID");
        require(signing::Sign(pkg.serverPrivate,transcript,signature) == security::Status::Ok, "sign synthetic proof");
        Buffer b; append(b,key); append(b,signature); return b;
    }
    void authenticate(unsigned attempt = 1) {
        link(attempt); hello(); ack(); expect(Kind::Proof,proof());
        require(session.state() == State::CatalogCheck, "authenticated");
    }
    void ready(unsigned attempt = 1) {
        authenticate(attempt);
        expect(Kind::CatalogStatus,Buffer{0},Error::None,client);
        expect(Kind::Ready);
        require(session.state() == State::Ready, "manager ready");
    }
    void snapshot(unsigned n) {
        expect(Kind::Begin,countBody(n));
        for (unsigned i = 1; i <= n; ++i) {
            expect(Kind::Assign,eventBody(i,1,1));
            require(!session.visible({i,1}), "stock before snapshot end");
        }
        expect(Kind::End,countBody(n));
        for (unsigned i = 1; i <= n; ++i) require(session.visible({i,1}), "visible after snapshot");
    }
};
using Scenario = BasicScenario<Consumer>;
void authentication(Package& p) {
    // Every mutation is made to the synthetic signed transcript, independently
    // of the decoder's construction of the verification input.
    for (unsigned field = 0; field < 7; ++field) {
        Scenario s(p); s.link(1);
        const auto proof = s.proof();
        switch (field) {
        case 0: s.clientNonce = id(2100); break;
        case 1: s.serverNonce = id(3100); break;
        case 2: s.wireSession = id(1100); break;
        case 3: s.remote.revision = 2; break;
        case 4: s.remote.digest[0] ^= 1; break;
        case 5: s.caps &= ~statusReport; break;
        case 6: s.remote.id = id(501); break;
        }
        s.hello(); s.ack(); s.expect(Kind::Proof,proof,Error::AuthFailed);
        require(s.session.state() == State::Closed && !s.session.visible({1,1}), "bad proof closes");
    }
    {
        Scenario s(p); s.link(1); s.hello(); s.ack();
        auto bad = s.proof(); bad[0] ^= 1;
        s.expect(Kind::Proof,bad,Error::AuthFailed);
    }
    {
        Scenario s(p); s.link(1); s.hello(); s.ack();
        auto bad = s.proof(); bad.back() ^= 1;
        s.expect(Kind::Proof,bad,Error::AuthFailed);
    }
    {
        Scenario s(p); s.link(1); s.hello(); s.ack();
        const auto old = s.proof();
        s.expect(Kind::Proof,old); s.session.carrierLost();
        s.link(2); s.hello(); s.ack(); s.expect(Kind::Proof,old,Error::AuthFailed);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0); s.session.carrierLost();
        s.link(2); s.wireSession = id(1001); s.hello();
        Buffer b{1}; put(b,s.caps,8); append(b,s.wireSession); append(b,s.serverNonce); appendCatalog(b,s.remote);
        s.expect(Kind::Ack,b,Error::AuthFailed);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0); s.session.carrierLost();
        s.link(2); s.clientNonce = id(2001);
        Buffer b{1,1}; put(b,s.caps,8); append(b,s.clientNonce); appendCatalog(b,s.adapter.catalog());
        s.expect(Kind::Hello,b,Error::AuthFailed,client);
    }
}
void catalogAndLifecycle(Package& p) {
    for (unsigned status : {1u,3u,4u}) {
        Scenario s(p);
        if (status == 1) s.remote.revision = 2;
        if (status == 3) s.remote.digest[0] ^= 1;
        if (status == 4) s.remote.id = id(501);
        s.link(1); s.hello(); s.ack();
        if (status == 4) {
            s.expect(Kind::Proof,s.proof(),Error::AuthFailed);
            continue;
        }
        s.expect(Kind::Proof,s.proof());
        s.expect(Kind::CatalogStatus,Buffer{static_cast<std::uint8_t>(status)},Error::CatalogMismatch,client);
        require(s.session.state() == State::Degraded, "catalog mismatch degraded");
        s.expect(Kind::Ready,{},Error::Malformed);
    }
    {
        auto otherTrust = p.trust;
        otherTrust.catalog = id(501);
        Scenario s(p,Client::EnhancedPC,otherTrust);
        s.remote.id = otherTrust.catalog;
        s.authenticate();
        s.expect(Kind::CatalogStatus,Buffer{4},Error::CatalogMismatch,client);
        require(s.session.state() == State::Degraded, "authorized remote stream still mismatches the local catalog");
    }
    for (unsigned stage = 0; stage < 4; ++stage) {
        Scenario s(p); s.link(1); s.hello();
        if (stage >= 1) s.ack();
        if (stage >= 2) s.expect(Kind::Proof,s.proof());
        if (stage >= 3) s.expect(Kind::CatalogStatus,Buffer{0},Error::None,client);
        require(s.session.timeout().error == Error::Timeout && s.session.state() == State::Closed, "synthetic state timeout");
    }
    for (auto kind : {Client::StandardPC,Client::Android}) {
        Scenario s(p,kind); s.link(1,liveness);
        require(s.send(Kind::Hello,{},client).error == Error::CapabilityNotGranted, "standard client no asset authority");
    }
    Scenario s(p); s.ready(); s.snapshot(1);
    require(s.session.catalogChanged().error == Error::CatalogChanged && !s.session.visible({1,1}), "catalog change closes");
    require(s.mock.snapshot.count == 0 && !s.mock.snapshot.open, "cleanup on catalog change");
    require(!s.adapter.verified() && !s.adapter.initialize(p.store(),p.package), "catalog change requires new adapter");
}
void assignmentsAndReconnect(Package& p) {
    Scenario s(p); s.ready(); s.snapshot(2);
    auto entity = eventBody(1,1,2);
    s.expect(Kind::Assign,entity,Error::DuplicateAssignment);
    require(s.session.visible({1,1}) && s.session.visible({2,1}), "duplicate keeps assignments");
    s.expect(Kind::Remove,Bytes(entity).first(24));
    require(!s.session.visible({1,1}) && s.session.visible({2,1}), "independent removal");
    s.expect(Kind::Assign,entity,Error::StaleRevision);
    s.expect(Kind::Assign,eventBody(1,1,3,1,"other"));
    s.expect(Kind::Assign,eventBody(1,1,2),Error::StaleRevision);
    s.expect(Kind::Retire,Bytes(entity).first(16));
    s.expect(Kind::Assign,eventBody(1,1,4),Error::StaleGeneration);
    s.expect(Kind::Assign,eventBody(1,2,1));
    require(s.session.visible({1,2}) && !s.session.visible({1,1}), "new generation");
    s.expect(Kind::Assign,eventBody(1,1,9),Error::StaleGeneration);
    s.expect(Kind::Assign,eventBody(1,1,9,2),Error::WrongVersion);
    require(s.session.visible({1,2}), "invalid older generation does not suppress newer generation");
    s.expect(Kind::Assign,eventBody(1,2,2,2),Error::WrongVersion);
    require(!s.session.visible({1,2}) && s.session.visible({2,1}), "wrong revision stock for entity");
    s.expect(Kind::Assign,eventBody(3,1,1,1,"unknown"),Error::UnknownAsset);
    s.mock.reject = true;
    s.expect(Kind::Assign,eventBody(3,1,1),Error::ConsumerRejected);
    require(s.mock.snapshot.count == 2 && !s.session.visible({3,1}), "consumer failure rollback");
    s.mock.reject = false;
    s.expect(Kind::Assign,eventBody(3,1,1));
    require(s.session.visible({3,1}), "new event recovers");
    s.expect(Kind::Remove,Bytes(eventBody(10,1,5)).first(24));
    s.expect(Kind::Assign,eventBody(10,1,5),Error::StaleRevision);
    s.expect(Kind::Retire,Bytes(eventBody(11,1,1)).first(16));
    s.expect(Kind::Assign,eventBody(11,1,1),Error::StaleGeneration);
    s.mock.reject = true;
    s.expect(Kind::Retire,Bytes(eventBody(3,1,1)).first(16),Error::ConsumerRejected);
    require(s.mock.snapshot.count == 3 && !s.session.visible({3,1}) && s.session.visible({2,1}),
        "failed retirement preserves mock state and gates only affected entity");
    s.mock.reject = false;
    s.expect(Kind::Retire,Bytes(eventBody(3,1,1)).first(16));
    const auto old = s.wireSession;
    s.mock.reject = true;
    require(s.session.carrierLost().cleanupPending, "cleanup failure explicitly reported");
    require(s.session.state() == State::Closing && !s.session.visible({2,1}) && !s.session.beginLink(known,known), "close failure remains stock");
    s.mock.reject = false;
    require(s.session.retryClose().error == Error::None && !s.mock.snapshot.open, "retry cleanup");
    s.ready(2);
    require(s.session.assetMessage(server,message(Kind::Assign,99,old,eventBody(99,1,1))).error == Error::StaleSession,
        "previous session discarded before sequence");
    s.snapshot(1);
    require(s.session.visible({1,1}) && !s.session.visible({2,1}), "new snapshot no previous history");
    const auto repeated = message(Kind::Assign,s.sseq,s.wireSession,eventBody(4,1,1));
    require(s.session.assetMessage(server,repeated).error == Error::None, "new sequence");
    require(s.session.assetMessage(server,repeated).error == Error::SequenceViolation && !s.session.visible({1,1}), "transport duplicate closes");
}
void snapshotsAndLimits(Package& p) {
    {
        Scenario s(p); s.ready(); s.snapshot(64);
        const auto limit = s.send(Kind::Assign,eventBody(65,1,1));
        require(limit.error == Error::Capacity && limit.capacity == CapacityLimit::ActiveAssignments, "active cap");
        s.expect(Kind::Remove,Bytes(eventBody(64,1,1)).first(24));
        s.expect(Kind::Assign,eventBody(65,1,1));
        require(s.session.visible({65,1}), "active capacity recovery");
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0);
        for (unsigned i=1; i<=256; ++i) {
            s.session.newFixtureWindow();
            s.expect(Kind::Retire,Bytes(eventBody(i,1,1)).first(16));
        }
        const auto limit = s.send(Kind::Assign,eventBody(257,1,1));
        require(limit.error == Error::Capacity && limit.capacity == CapacityLimit::EntityHistory, "history cap");
        s.expect(Kind::Assign,eventBody(1,2,1));
        require(s.session.visible({1,2}), "reuse tracked ID at capacity");
    }
    for (unsigned mode=0; mode<4; ++mode) {
        Scenario s(p); s.ready();
        if (mode == 0) s.expect(Kind::Begin,countBody(65),Error::SnapshotMismatch);
        else if (mode == 1) { s.expect(Kind::Begin,countBody(1)); s.expect(Kind::End,countBody(1),Error::SnapshotMismatch); }
        else if (mode == 2) { s.expect(Kind::Begin,countBody(1)); s.expect(Kind::Remove,Bytes(eventBody(1,1,1)).first(24),Error::SnapshotMismatch); }
        else s.expect(Kind::Assign,eventBody(1,1,1),Error::SnapshotMismatch);
        require(s.session.state() == State::Closed && !s.session.visible({1,1}), "bad snapshot closes");
    }
    {
        Scenario s(p); s.authenticate();
        s.expect(Kind::Assign,eventBody(1,1,1),Error::Malformed);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0); s.session.newFixtureWindow();
        for (unsigned i=1; i<=256; ++i) s.expect(Kind::Retire,Bytes(eventBody(i,1,1)).first(16));
        s.expect(Kind::Retire,Bytes(eventBody(1,1,1)).first(16),Error::RateLimit);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0);
        const auto reserved = encodeError(s.wireSession,s.sseq,static_cast<Error>(22),0,false);
        require(s.session.assetMessage(server,reserved).fatal && s.session.state() == State::Closed, "reserved error fatal");
    }
    {
        Scenario s(p); s.ready(); s.expect(Kind::Begin,countBody(2));
        s.expect(Kind::Assign,eventBody(1,1,1));
        s.expect(Kind::Assign,eventBody(1,2,1),Error::SnapshotMismatch);
        require(!s.session.visible({1,1}) && !s.mock.snapshot.open, "snapshot subjects must be distinct");
    }
}
void additionalContracts(Package& p) {
    {
        Scenario s(p); s.link(1); s.caps &= ~statusReport;
        s.hello(); s.ack(); s.expect(Kind::Proof,s.proof());
        s.expect(Kind::CatalogStatus,Buffer{0},Error::None,client); s.expect(Kind::Ready); s.snapshot(0);
        Buffer status;
        put(status,1,8); put(status,1,8); put(status,1,8); put(status,0,1); put(status,0,2);
        s.expect(Kind::ApplyStatus,status,Error::CapabilityNotGranted,client);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0);
        s.expect(Kind::Assign,eventBody(1,1,1),Error::Malformed,client);
    }
    {
        Scenario s(p); s.link(1);
        Buffer b{1,1}; put(b,s.caps,8); append(b,s.clientNonce); appendCatalog(b,s.adapter.catalog());
        require(s.session.linkFrame(client,frame(2,5,2,id(4001),message(Kind::Hello,1,{},b))) == Status::Ok &&
            s.session.state() == State::Hello, "channel maps exact synthetic message");
        require(s.session.linkFrame(server,frame(2,6,2,id(4001),countBody(0))) == Status::Ok &&
            s.session.state() == State::Closed, "close notice ends asset session");
    }
    {
        Scenario s(p); s.ready(); s.snapshot(0);
        s.expect(Kind::SessionEnd,countBody(0));
        require(!s.mock.snapshot.open && s.session.state() == State::Closed, "normal session end");
    }
    {
        Scenario s(p); s.link(1);
        Buffer b{2,2}; put(b,s.caps,8); append(b,s.clientNonce); appendCatalog(b,s.adapter.catalog());
        s.expect(Kind::Hello,b,Error::UnsupportedKind,client);
    }
    {
        Scenario s(p); s.ready(); s.snapshot(1);
        Buffer status; put(status,1,8); put(status,1,8); put(status,1,8); put(status,2,1); put(status,19,2);
        s.expect(Kind::ApplyStatus,status,Error::None,client);
        require(s.session.visible({1,1}), "diagnostics confer no authority");
    }
    {
        Consumer mock;
        AssetProtocolAdapter unverified(mock);
        AssetSession session(unverified,Client::EnhancedPC,p.trust);
        require(!unverified.initialize(p.store(),p.root / L"missing"), "invalid package inspection fails");
        require(session.beginLink(known,known) &&
            session.linkFrame(client,frame(2,1,1,{},greeting(known))) == Status::Ok &&
            session.linkFrame(server,frame(2,2,1,id(1),greeting(known & ~(assignments|statusReport)))) == Status::Ok,
            "unverified catalog only standard capability");
        require(session.assetMessage(client,{}).error == Error::CapabilityNotGranted, "unverified catalog cannot send hello");
    }
}
}
// Development server integration: authenticated v2 session -> verified catalog ->
// accepted coordinator snapshot -> native binding plan, gated by session visibility.
struct SessionGate : unity::integration::VisibilityGate {
    const AssetSession& session;
    explicit SessionGate(const AssetSession& s) : session(s) {}
    bool visible(EntityIdentity e) const noexcept override { return session.visible(e); }
};
struct DevResolver : unity::integration::SubjectResolver {
    std::map<std::uint64_t, unity::integration::LocalSubject> subjects;
    std::optional<unity::integration::LocalSubject> resolve(EntityIdentity e) const noexcept override {
        const auto it = subjects.find(e.id);
        return it == subjects.end() ? std::nullopt : std::optional<unity::integration::LocalSubject>(it->second);
    }
};
void nativeBridge(Package& p) {
    using unity::integration::Outcome;
    using unity::integration::AssetKind;
    BasicScenario<unity::integration::NativeAssignmentBridge> s(p);
    const auto inspected = p.store().inspect(p.package);
    require(inspected.manifest.has_value(), "verified manifest for the native catalog");
    const auto catalog = unity::integration::vehicleCatalog(*inspected.manifest, s.adapter.catalog().revision);
    require(catalog.size() == 2 && s.mock.setCatalog(catalog), "native catalog from the verified package");
    SessionGate gate(s.session);
    DevResolver resolver;
    for (std::uint64_t e = 1; e <= 3; ++e) resolver.subjects[e] = {static_cast<std::uint32_t>(0x1000 + e), AssetKind::Vehicle, 560};
    auto outcome = [&](const unity::integration::NativePlan& plan, std::uint64_t e) {
        for (std::size_t i = 0; i < plan.count; ++i) if (plan.entries[i].entity.id == e) return plan.entries[i].outcome;
        throw std::runtime_error("entity missing from plan");
    };
    require(s.mock.plan(gate,resolver).custom(AssetKind::Vehicle) == 0, "stock before any session");
    s.ready();
    s.expect(Kind::Begin,countBody(4));
    s.expect(Kind::Assign,eventBody(1,1,1));
    s.expect(Kind::Assign,eventBody(2,1,1,1,"other"));
    s.expect(Kind::Assign,eventBody(3,1,1,1,"other"));
    s.expect(Kind::Assign,eventBody(4,1,1));                                    // no local entity bound
    {
        const auto plan = s.mock.plan(gate,resolver);
        require(plan.count == 4 && plan.custom(AssetKind::Vehicle) == 0 && outcome(plan,1) == Outcome::NotVisible,
            "stock while reconciling");
    }
    s.expect(Kind::End,countBody(4));
    {
        const auto plan = s.mock.plan(gate,resolver);
        require(outcome(plan,1) == Outcome::Custom && outcome(plan,2) == Outcome::Custom &&
            outcome(plan,3) == Outcome::Capacity && outcome(plan,4) == Outcome::Unresolved, "plan after reconciliation");
        require(plan.slots[0][0].handle == 0x1001 && std::string_view(s.mock.assetId(plan.slots[0][0].asset)) == "synthetic_asset" &&
            plan.slots[0][1].handle == 0x1002 && std::string_view(s.mock.assetId(plan.slots[0][1].asset)) == "other", "slot bindings");
    }
    const auto before = s.mock.revision();
    s.expect(Kind::Remove,Bytes(eventBody(1,1,2)).first(24));                  // server removes entity 1
    require(s.mock.revision() == before + 1, "removal republished");
    {
        const auto plan = s.mock.plan(gate,resolver);
        require(plan.count == 3 && outcome(plan,2) == Outcome::Custom && outcome(plan,3) == Outcome::Custom &&
            plan.slots[0][0].handle == 0x1002 && plan.slots[0][1].handle == 0x1003, "freed slot reused");
    }
    s.expect(Kind::Assign,eventBody(5,1,1,1,"unknown_asset"),Error::UnknownAsset); // rejected by the coordinator, never planned
    require(s.mock.plan(gate,resolver).count == 3, "rejected assignment not published");
    s.session.carrierLost();                                                    // link lost: immediate stock
    require(s.mock.plan(gate,resolver).custom(AssetKind::Vehicle) == 0, "stock after carrier loss");
}
int main() {
    const auto root = fs::temp_directory_path() / (L"uc-v2-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64()));
    try {
        {
            Package p(root);
            authentication(p); catalogAndLifecycle(p); assignmentsAndReconnect(p); snapshotsAndLimits(p); additionalContracts(p);
            nativeBridge(p);
            const auto persisted = p.store().read();
            require(persisted.record && persisted.record->checkpoint == p.policy.authority, "inspection leaves trusted checkpoint unchanged");
        }
        require(!fs::exists(root), "temporary fixture cleanup");
        const auto newer = fs::path(root.wstring() + L"-newer");
        {
            Package p(newer,2);
            Scenario s(p);
            s.remote.revision = 1;
            s.authenticate();
            s.expect(Kind::CatalogStatus,Buffer{2},Error::CatalogMismatch,client);
            require(s.session.state() == State::Degraded, "older server catalog rejected");
        }
        require(!fs::exists(newer), "newer fixture cleanup");
        std::cout << "PASS synthetic v2 authentication, catalog, lifecycle, assignments, snapshots, capacity and cleanup\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
