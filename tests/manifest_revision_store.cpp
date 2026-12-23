#include "manifest_revision_store.h"
#include "uc_signing.h"
#include <sddl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
using namespace uc;
using namespace uc::release;

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void expect(const RevisionResult& result, RevisionStatus status, const char* message) {
    if (result.status != status) {
        std::cerr << "Expected " << static_cast<int>(status) << ", got " << static_cast<int>(result.status)
            << "; verification=" << security::StatusName(result.verification) << '\n';
        throw std::runtime_error(message);
    }
}

void secureDirectory(const fs::path& path, bool broad = false) {
    HANDLE token{};
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE, "open fixture token");
    DWORD size{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<std::uint8_t> info(size);
    const auto ok = GetTokenInformation(token, TokenUser, info.data(), size, &size);
    CloseHandle(token);
    require(ok != FALSE, "read fixture identity");
    LPWSTR sid{};
    require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid, &sid) != FALSE, "fixture SID");
    std::wstring sddl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;";
    sddl += sid;
    LocalFree(sid);
    sddl += L")";
    if (broad) sddl += L"(A;OICI;FW;;;WD)";
    PSECURITY_DESCRIPTOR descriptor{};
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE,
        "fixture ACL descriptor");
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    const auto created = CreateDirectoryW(path.c_str(), &attributes);
    LocalFree(descriptor);
    require(created != FALSE, "create isolated state directory");
}

std::vector<std::uint8_t> bytes(const fs::path& path) {
    std::vector<std::uint8_t> out;
    require(signing::ReadAll(path, out), "read fixture file");
    return out;
}

void put(const fs::path& path, std::span<const std::uint8_t> data) {
    require(signing::WriteAll(path, data.data(), data.size()), "write fixture bytes");
}

struct Fixture {
    fs::path root, state;
    std::vector<std::uint8_t> privateKey, publicKey;
    TrustedPolicy policy;

    Fixture() {
        static std::atomic<unsigned> sequence{};
        root = fs::temp_directory_path() / (L"uc-revision-" + std::to_wstring(GetCurrentProcessId()) +
            L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence));
        require(fs::create_directory(root), "unique fixture root");
        try {
            state = root / L"state";
            secureDirectory(state);
            require(signing::GenerateKeyPair(privateKey, publicKey) == security::Status::Ok, "ephemeral test key");
            std::ranges::copy(publicKey, policy.publicKey.begin());
            policy.catalog[0] = 1;
            package(L"first", 1);
            policy.authority = checkpoint(root / L"first");
        } catch (...) {
            std::error_code error;
            fs::remove_all(root, error);
            throw;
        }
    }
    ~Fixture() { std::error_code error; fs::remove_all(root, error); }

    fs::path package(const wchar_t* name, std::uint64_t revision, std::string_view id = "synthetic_asset") {
        const auto directory = root / name;
        require(fs::create_directory(directory), "create package fixture");
        std::string draft = "{\"vehicles\":[{\"asset_id\":\"" + std::string(id) +
            "\",\"base_model\":560,\"dff\":\"a.dff\",\"txd\":\"a.txd\"}]}";
        require(signing::WriteAll(directory / L"manifest.json", draft.data(), draft.size()), "write draft");
        require(signing::WriteAll(directory / L"a.dff", "DFF1", 4), "synthetic asset one");
        require(signing::WriteAll(directory / L"a.txd", "TXD1", 4), "synthetic asset two");
        require(signing::SignAssetRoot(directory, privateKey, revision) == security::Status::Ok, "sign fixture");
        return directory;
    }

    Checkpoint checkpoint(const fs::path& directory) const {
        security::Manifest manifest;
        Digest digest{};
        require(security::VerifyManifestFileWithDigest(directory.wstring(), policy.publicKey, {}, manifest, digest) ==
            security::Status::Ok, "verify checkpoint fixture");
        Digest exact{};
        require(security::Sha256(bytes(directory / L"manifest.json"), exact) == security::Status::Ok && exact == digest,
            "digest corresponds to exact verified bytes");
        return {static_cast<std::uint32_t>(manifest.manifest_version), digest};
    }

    ManifestRevisionStore store(CommitObserver observer = nullptr, void* context = nullptr) const {
        return ManifestRevisionStore(state, policy, observer, context);
    }
    RevisionRecord enroll() const {
        const auto result = store().initialize(root / L"first");
        expect(result, RevisionStatus::Recorded, "initial checkpoint recorded");
        require(result.record.has_value(), "initial record returned");
        return *result.record;
    }
    void current(std::uint32_t revision) const {
        const auto result = store().read();
        expect(result, RevisionStatus::Ok, "read persisted record");
        require(result.record && result.record->checkpoint.revision == revision, "expected revision persisted");
    }
};

void revisionPolicy() {
    Fixture f;
    const auto second = f.package(L"second", 2);
    const auto conflict = f.package(L"conflict", 2, "different_asset");
    const auto third = f.package(L"third", 3);
    const auto wrongSignature = f.package(L"wrong-signature", 4);
    const auto overflow = f.package(L"overflow", std::uint64_t{UINT32_MAX} + 1);
    const auto maximum = f.package(L"max", UINT32_MAX);
    const auto zero = f.package(L"zero", 0);
    expect(f.store().read(), RevisionStatus::StateMissing, "missing state fails closed");
    expect(f.store().record(f.root / L"first"), RevisionStatus::StateMissing, "record cannot initialize");
    expect(f.store().initialize(second), RevisionStatus::RecoveryDenied, "bootstrap must match trusted checkpoint");
    const auto initial = f.enroll();
    const auto statePath = f.state / L"revision.state";
    require(bytes(statePath).size() == kRevisionRecordSize, "exact record length");
    require(initial.catalog == f.policy.catalog && initial.checkpoint == f.policy.authority, "checkpoint identity");
    expect(f.store().initialize(f.root / L"first"), RevisionStatus::AlreadyInitialized, "no implicit reset");
    expect(f.store().record(second), RevisionStatus::Recorded, "advance revision");
    const auto prior = bytes(statePath);
    expect(f.store().record(second), RevisionStatus::AlreadyRecorded, "equal digest revalidation");
    require(bytes(statePath) == prior, "idempotent state exact bytes");
    require(signing::WriteAll(second / L"a.dff", "BAD!", 4), "change already-recorded fixture asset");
    const auto equalBad = f.store().record(second);
    expect(equalBad, RevisionStatus::VerificationFailed, "idempotent record requires full file revalidation");
    require(equalBad.verification == security::Status::HashMismatch, "equal revision tampering rejected");
    require(bytes(statePath) == prior, "equal revision failure cannot mutate state");
    require(signing::WriteAll(second / L"a.dff", "DFF1", 4), "restore recorded fixture");
    expect(f.store().record(conflict), RevisionStatus::RevisionConflict, "same revision different signed bytes");
    const auto stale = f.store().record(f.root / L"first");
    expect(stale, RevisionStatus::VerificationFailed, "rollback rejected");
    require(stale.verification == security::Status::Rollback && stale.effectiveFloor == 2, "existing verifier receives floor");
    require(f.store().record(zero).verification == security::Status::Rollback, "zero below floor");
    expect(f.store().record(overflow), RevisionStatus::InvalidRevision, "revision outside registry range");
    auto sig = bytes(wrongSignature / L"manifest.sig");
    sig[0] ^= 1;
    put(wrongSignature / L"manifest.sig", sig);
    const auto badSignature = f.store().record(wrongSignature);
    expect(badSignature, RevisionStatus::VerificationFailed, "invalid higher signature rejected");
    require(badSignature.verification == security::Status::BadSignature, "existing signature check preserved");
    require(signing::WriteAll(third / L"a.dff", "BAD!", 4), "synthetic tamper");
    const auto bad = f.store().record(third);
    expect(bad, RevisionStatus::VerificationFailed, "tampered high revision does not advance");
    require(bad.verification == security::Status::HashMismatch, "existing per-file hash verification");
    require(bytes(statePath) == prior, "rejections preserve state bytes");
    require(signing::WriteAll(third / L"a.dff", "DFF1", 4), "restore fixture bytes");
    auto stronger = f.policy;
    stronger.authority = f.checkpoint(third);
    ManifestRevisionStore raised(f.state, stronger);
    require(raised.record(second).verification == security::Status::Rollback, "authority floor supersedes local floor");
    const auto authorityConflict = f.package(L"authority-conflict", 3, "other_asset");
    expect(raised.record(authorityConflict), RevisionStatus::RevisionConflict, "authority checkpoint digest conflict");
    expect(raised.record(third), RevisionStatus::Recorded, "record authoritative checkpoint");
    f.current(3);
    expect(f.store().record(maximum), RevisionStatus::Recorded, "maximum supported revision");
    expect(f.store().record(maximum), RevisionStatus::AlreadyRecorded, "maximum idempotence");
    require(f.store().record(third).verification == security::Status::Rollback, "maximum cannot wrap");
    f.current(UINT32_MAX);
}

void stateAndRecovery() {
    Fixture f;
    const auto first = f.enroll();
    const auto second = f.package(L"second", 2);
    const auto statePath = f.state / L"revision.state";
    const auto firstBytes = bytes(statePath);
    auto wrong = f.policy;
    wrong.catalog[0] = 2;
    expect(ManifestRevisionStore(f.state, wrong).read(), RevisionStatus::StatePolicyMismatch, "stream binding");
    wrong = f.policy;
    std::vector<std::uint8_t> otherPrivate, otherPublic;
    require(signing::GenerateKeyPair(otherPrivate, otherPublic) == security::Status::Ok, "other key");
    std::ranges::copy(otherPublic, wrong.publicKey.begin());
    expect(ManifestRevisionStore(f.state, wrong).read(), RevisionStatus::StatePolicyMismatch, "pinned key binding");
    wrong = f.policy;
    ++wrong.limits.max_manifest_bytes;
    expect(ManifestRevisionStore(f.state, wrong).read(), RevisionStatus::InvalidPolicy, "cannot relax policy limits");
    auto callerFloor = f.policy;
    callerFloor.limits.min_manifest_version = 2;
    const auto belowFloor = ManifestRevisionStore(f.state, callerFloor).record(f.root / L"first");
    expect(belowFloor, RevisionStatus::VerificationFailed, "caller floor is preserved");
    require(belowFloor.verification == security::Status::Rollback && belowFloor.effectiveFloor == 2, "caller floor passed to verifier");
    wrong = f.policy;
    wrong.authority.manifestDigest[0] ^= 1;
    expect(ManifestRevisionStore(f.state, wrong).read(), RevisionStatus::StatePolicyMismatch, "trusted equal-revision conflict");

    auto verifyCorrupt = [&](const std::vector<std::uint8_t>& corrupt) {
        put(statePath, corrupt);
        expect(f.store().read(), RevisionStatus::StateCorrupt, "corrupt state rejected");
        expect(f.store().record(second), RevisionStatus::StateCorrupt, "corrupt state blocks advance");
        expect(f.store().initialize(f.root / L"first"), RevisionStatus::StateCorrupt, "no reset on corrupt state");
        require(bytes(statePath) == corrupt, "corrupt evidence retained");
    };
    auto corrupt = firstBytes;
    corrupt.pop_back();
    verifyCorrupt(corrupt);
    corrupt = firstBytes;
    corrupt.push_back(0);
    verifyCorrupt(corrupt);
    corrupt = firstBytes;
    corrupt[32] ^= 1;
    verifyCorrupt(corrupt);
    corrupt = firstBytes;
    corrupt[8] = 2;
    Digest checksum{};
    require(security::Sha256(std::span(corrupt).first(96), checksum) == security::Status::Ok, "fixture checksum");
    std::ranges::copy(checksum, corrupt.begin() + 96);
    verifyCorrupt(corrupt);

    auto higher = f.policy;
    higher.authority = f.checkpoint(second);
    ManifestRevisionStore recovery(f.state, higher);
    auto unknown = first;
    unknown.checkpoint.revision = 3;
    expect(recovery.recover(second, unknown), RevisionStatus::RecoveryDenied, "recovery cannot lower known high water");
    expect(recovery.recover(second, first), RevisionStatus::Recorded, "explicit recovery from independent checkpoint");
    f.current(2);
    const auto accepted = *f.store().read().record;
    require(fs::remove(statePath), "simulate lost fixture state");
    expect(f.store().record(second), RevisionStatus::StateMissing, "missing former record blocks ordinary record");
    expect(f.store().recover(f.root / L"first", accepted), RevisionStatus::RecoveryDenied, "older recovery denied");
    expect(recovery.recover(second, accepted), RevisionStatus::Recorded, "same trusted checkpoint recovery");
    f.current(2);
    expect(recovery.recover(second, accepted), RevisionStatus::RecoveryDenied, "cannot replace healthy state through recovery");
}

void boundaries() {
    Fixture f;
    expect(f.store().initialize(f.state), RevisionStatus::UnsafeLocation, "package and state overlap");
    expect(f.store().initialize(f.root), RevisionStatus::UnsafeLocation, "ancestor package overlaps state");
    const auto insecure = f.root / L"insecure";
    secureDirectory(insecure, true);
    expect(ManifestRevisionStore(insecure, f.policy).read(), RevisionStatus::UnsafeLocation, "broad write ACL rejected");
    f.enroll();
    const auto statePath = f.state / L"revision.state";
    const auto linked = f.root / L"link-to-record";
    require(CreateHardLinkW(linked.c_str(), statePath.c_str(), nullptr) != FALSE, "create isolated test hard link");
    expect(f.store().read(), RevisionStatus::UnsafeLocation, "linked state file rejected");
    require(fs::remove(linked), "remove fixture link");
    f.current(1);
    const auto directoryLink = f.root / L"state-link";
    require(CreateSymbolicLinkW(directoryLink.c_str(), f.state.c_str(),
        SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != FALSE, "create fixture state link");
    expect(ManifestRevisionStore(directoryLink, f.policy).read(), RevisionStatus::UnsafeLocation, "reparse root rejected");
    require(fs::remove(directoryLink), "remove fixture directory link");
    const auto pendingLink = f.state / L"revision.pending";
    require(CreateSymbolicLinkW(pendingLink.c_str(), statePath.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != FALSE,
        "create fixture staging link");
    const auto second = f.package(L"second", 2);
    expect(f.store().record(second), RevisionStatus::UnsafeLocation, "staging link cannot be removed or replaced");
    require(fs::is_symlink(pendingLink), "unexpected staging file preserved");
    require(fs::remove(pendingLink), "remove fixture staging link");
    f.current(1);
}

bool interruptAt(CommitStep step, void* target) noexcept {
    return step != *static_cast<CommitStep*>(target);
}

void interruptedWrites() {
    Fixture f;
    require(signing::WriteAll(f.state / L"revision.pending", "partial", 7), "simulate interrupted enrollment");
    expect(f.store().initialize(f.root / L"first"), RevisionStatus::RecoveryRequired, "pending enrollment is not silently restarted");
    require(fs::remove(f.state / L"revision.pending"), "remove synthetic uncommitted enrollment fixture");
    f.enroll();
    const auto second = f.package(L"second", 2);
    for (auto step : {CommitStep::BeforeWrite, CommitStep::AfterWrite, CommitStep::AfterFlush, CommitStep::BeforeReplace}) {
        expect(f.store(interruptAt, &step).record(second), RevisionStatus::StateIoError, "precommit failure");
        f.current(1);
        require(fs::exists(f.state / L"revision.pending"), "interrupted staging retained");
    }
    auto after = CommitStep::AfterReplace;
    const auto ambiguous = f.store(interruptAt, &after).record(second);
    expect(ambiguous, RevisionStatus::CommitUncertain, "failure after replacement is ambiguous");
    require(!ambiguous.record, "uncertain commit publishes no receipt");
    f.current(2);
    expect(f.store().record(second), RevisionStatus::AlreadyRecorded, "retry revalidates committed candidate");
    require(!fs::exists(f.state / L"revision.pending"), "staging removed after commit");
}

struct ReplacementBlocker {
    fs::path current;
    HANDLE reader{INVALID_HANDLE_VALUE};
    ~ReplacementBlocker() { if (reader != INVALID_HANDLE_VALUE) CloseHandle(reader); }
    void release() {
        if (reader != INVALID_HANDLE_VALUE) CloseHandle(reader);
        reader = INVALID_HANDLE_VALUE;
    }
};

bool blockReplacement(CommitStep step, void* context) noexcept {
    if (step != CommitStep::BeforeReplace) return true;
    auto& blocker = *static_cast<ReplacementBlocker*>(context);
    // Share read but not delete: the real filesystem replacement must fail.
    blocker.reader = CreateFileW(blocker.current.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return blocker.reader != INVALID_HANDLE_VALUE;
}

void storageFailureRecovery() {
    Fixture f;
    f.enroll();
    const auto second = f.package(L"second", 2);
    const auto third = f.package(L"third", 3);
    const auto current = f.state / L"revision.state";
    const auto pending = f.state / L"revision.pending";
    const auto before = bytes(current);
    ReplacementBlocker blocker{current};
    const auto blocked = f.store(blockReplacement, &blocker).record(second);
    require(blocker.reader != INVALID_HANDLE_VALUE, "replacement blocker obtained real file handle");
    expect(blocked, RevisionStatus::CommitUncertain, "OS rejects replacement of open committed record");
    require(!blocked.record, "no success record on replacement failure");
    blocker.release();
    require(bytes(current) == before && fs::exists(pending), "failed replacement preserved committed bytes and stage");
    f.current(1);
    expect(f.store().record(second), RevisionStatus::Recorded, "retry after replacement blocker released");
    f.current(2);

    require(signing::WriteAll(pending, "partial", 7), "create interrupted fixture stage");
    ReplacementBlocker stage{pending};
    require(blockReplacement(CommitStep::BeforeReplace, &stage), "hold staging file open");
    const auto busy = f.store().record(third);
    expect(busy, RevisionStatus::StateBusy, "real staging sharing failure");
    require(fs::exists(pending), "busy staging file retained");
    stage.release();
    f.current(2);
    expect(f.store().record(third), RevisionStatus::Recorded, "retry safely removes abandoned stage");
    f.current(3);
}

struct Barrier {
    std::mutex mutex;
    std::condition_variable cv;
    bool entered{}, release{};
};

void runChild(const Fixture& f, const fs::path& package, const wchar_t* mode, DWORD expected = 55);

bool pauseBeforeWrite(CommitStep step, void* context) noexcept {
    if (step == CommitStep::BeforeWrite) {
        auto& barrier = *static_cast<Barrier*>(context);
        std::unique_lock guard(barrier.mutex);
        barrier.entered = true;
        barrier.cv.notify_one();
        barrier.cv.wait(guard, [&] { return barrier.release; });
    }
    return true;
}

void concurrency() {
    Fixture f;
    f.enroll();
    const auto second = f.package(L"second", 2);
    const auto third = f.package(L"third", 3);
    Barrier barrier;
    RevisionResult first;
    std::thread writer([&] { first = f.store(pauseBeforeWrite, &barrier).record(third); });
    bool entered{};
    {
        std::unique_lock guard(barrier.mutex);
        entered = barrier.cv.wait_for(guard, std::chrono::seconds(5), [&] { return barrier.entered; });
        if (!entered) barrier.release = true;
    }
    if (!entered) {
        barrier.cv.notify_one();
        writer.join();
        throw std::runtime_error("writer did not reach persistence barrier");
    }
    const auto contender = f.store().record(second);
    const auto reader = f.store().read();
    {
        std::lock_guard guard(barrier.mutex);
        barrier.release = true;
    }
    barrier.cv.notify_one();
    writer.join();
    expect(contender, RevisionStatus::StateBusy, "competing writer bounded failure");
    expect(reader, RevisionStatus::StateBusy, "competing reader cannot observe in-progress state");
    expect(first, RevisionStatus::Recorded, "first writer completes");
    const auto retry = f.store().record(second);
    expect(retry, RevisionStatus::VerificationFailed, "retry reads current high-water mark");
    require(retry.verification == security::Status::Rollback, "no lost newer revision");
    f.current(3);

    // Hold the stable lock with an independent OS handle and prove that a
    // separate test process also returns the bounded contention diagnostic.
    const HANDLE lock = CreateFileW((f.state / L"revision.lock").c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(lock != INVALID_HANDLE_VALUE, "open fixture lock handle");
    OVERLAPPED offset{};
    const auto locked = LockFileEx(lock, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &offset);
    if (!locked) { CloseHandle(lock); throw std::runtime_error("hold fixture lock"); }
    try {
        runChild(f, third, L"--busy", 56);
    } catch (...) {
        UnlockFileEx(lock, 0, 1, 0, &offset);
        CloseHandle(lock);
        throw;
    }
    UnlockFileEx(lock, 0, 1, 0, &offset);
    CloseHandle(lock);
    expect(f.store().record(third), RevisionStatus::AlreadyRecorded, "retry after process contention");

    const auto independentRoot = f.root / L"independent-state";
    secureDirectory(independentRoot);
    auto otherPolicy = f.policy;
    otherPolicy.catalog[0] = 2;
    const ManifestRevisionStore independent(independentRoot, otherPolicy);
    expect(independent.initialize(f.root / L"first"), RevisionStatus::Recorded, "distinct stream enrolls independently");
    expect(independent.record(second), RevisionStatus::Recorded, "distinct stream advances independently");
    const auto other = independent.read();
    require(other.record && other.record->checkpoint.revision == 2 && other.record->catalog == otherPolicy.catalog,
        "distinct stream identity and revision preserved");
    f.current(3);
}

bool crashAt(CommitStep step, void* context) noexcept {
    if (step == *static_cast<CommitStep*>(context)) ExitProcess(55);
    return true;
}

int child(int argc, wchar_t** argv) {
    if (argc != 6) return 2;
    TrustedPolicy policy;
    policy.catalog[0] = 1;
    policy.authority.revision = 1;
    const auto key = bytes(argv[4]);
    const auto digest = bytes(argv[5]);
    require(key.size() == policy.publicKey.size() && digest.size() == policy.authority.manifestDigest.size(), "child policy sizes");
    std::ranges::copy(key, policy.publicKey.begin());
    std::ranges::copy(digest, policy.authority.manifestDigest.begin());
    if (std::wstring_view(argv[1]) == L"--busy") {
        const ManifestRevisionStore store(argv[2], policy);
        return store.record(argv[3]).status == RevisionStatus::StateBusy ? 56 : 3;
    }
    auto step = std::wstring_view(argv[1]) == L"--before" ? CommitStep::BeforeReplace : CommitStep::AfterReplace;
    const ManifestRevisionStore store(argv[2], policy, crashAt, &step);
    const auto result = store.record(argv[3]);
    std::cerr << "Child did not reach expected interruption boundary: " << static_cast<int>(result.status) << '\n';
    return 3;
}

void runChild(const Fixture& f, const fs::path& package, const wchar_t* mode, DWORD expected) {
    const auto keyPath = f.root / L"test.pub";
    const auto checkpointPath = f.root / L"checkpoint.digest";
    put(keyPath, f.policy.publicKey);
    put(checkpointPath, f.policy.authority.manifestDigest);
    std::wstring exe(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    require(size && size < exe.size(), "get test executable path");
    exe.resize(size);
    const auto quote = [](const std::wstring& value) { return L"\"" + value + L"\""; };
    std::wstring command = quote(exe) + L" " + mode + L" " + quote(f.state.wstring()) + L" " +
        quote(package.wstring()) + L" " + quote(keyPath.wstring()) + L" " + quote(checkpointPath.wstring());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &process) != FALSE, "start isolated persistence test child");
    CloseHandle(process.hThread);
    const auto wait = WaitForSingleObject(process.hProcess, 5000);
    DWORD exitCode{};
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exitCode);
    else {
        TerminateProcess(process.hProcess, 4);
        WaitForSingleObject(process.hProcess, 5000);
    }
    CloseHandle(process.hProcess);
    require(wait == WAIT_OBJECT_0 && exitCode == expected, "child returned expected boundary result");
}

void processRecovery() {
    Fixture f;
    f.enroll();
    const auto second = f.package(L"second", 2);
    const auto third = f.package(L"third", 3);
    runChild(f, second, L"--before");
    f.current(1);
    require(fs::exists(f.state / L"revision.pending"), "crash before replacement leaves staging");
    expect(f.store().record(second), RevisionStatus::Recorded, "restart reconciles uncommitted stage");
    runChild(f, third, L"--after");
    f.current(3);
    expect(f.store().record(third), RevisionStatus::AlreadyRecorded, "restart after replacement is idempotent");
    require(f.store().record(second).verification == security::Status::Rollback, "restart retained committed floor");
}

}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc > 1) return child(argc, argv);
        revisionPolicy();
        stateAndRecovery();
        boundaries();
        interruptedWrites();
        storageFailureRecovery();
        concurrency();
        processRecovery();
        std::cout << "Manifest revision persistence, rollback, concurrency and recovery tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
