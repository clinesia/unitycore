#include "asset_package.h"
#include "uc_signing.h"
#include <sddl.h>
#include <iostream>
#include <stdexcept>

using namespace uc;
using namespace uc::release;
namespace fs = std::filesystem;
using nlohmann::json;
namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

// Test-only protected directories, with the same owner/SYSTEM/admin policy as
// the revision-store fixtures. The package itself is ordinary untrusted input.
void protectedDirectory(const fs::path& path) {
    HANDLE token{};
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE, "fixture token");
    DWORD size{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<std::uint8_t> info(size);
    const auto ok = GetTokenInformation(token, TokenUser, info.data(), size, &size);
    CloseHandle(token);
    require(ok != FALSE, "fixture token user");
    LPWSTR sid{};
    require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid, &sid) != FALSE, "fixture SID");
    std::wstring sddl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;";
    sddl += sid;
    LocalFree(sid);
    sddl += L")";
    PSECURITY_DESCRIPTOR descriptor{};
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE, "fixture ACL");
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    const auto created = CreateDirectoryW(path.c_str(), &attributes);
    LocalFree(descriptor);
    require(created != FALSE, "create protected fixture directory");
}

struct Fixture {
    fs::path root, policyRoot, state;
    std::vector<std::uint8_t> privateKey, publicKey;
    json policy;
    explicit Fixture() {
        root = fs::temp_directory_path() / (L"uc-package-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        require(fs::create_directory(root), "temporary package root");
        try {
            state = root / L"state";
            policyRoot = root / L"policy";
            protectedDirectory(state);
            protectedDirectory(policyRoot);
            require(signing::GenerateKeyPair(privateKey, publicKey) == security::Status::Ok, "ephemeral signing key");
            const auto first = package(L"first", 1, {{"alpha", 400}, {"gone", 400}});
            policy = {{"schema_version", 1}, {"catalog_id", "01000000000000000000000000000000"},
                {"public_key", security::ToHex(publicKey)}, {"authority_revision", 1},
                {"authority_manifest_sha256", digest(first)}, {"authorize_initialize", false}, {"recovery_checkpoint", nullptr}};
            writePolicy();
        } catch (...) { std::error_code error; fs::remove_all(root, error); throw; }
    }
    ~Fixture() { std::error_code error; fs::remove_all(root, error); }
    void writePolicy() const { write(policyRoot / L"release-policy.json", policy.dump()); }
    static void write(const fs::path& path, std::string_view bytes) {
        require(signing::WriteAll(path, bytes.data(), bytes.size()), "write fixture");
    }
    static std::vector<std::uint8_t> read(const fs::path& path) {
        std::vector<std::uint8_t> data;
        require(signing::ReadAll(path, data), "read fixture");
        return data;
    }
    static std::string digest(const fs::path& package) {
        Digest value{};
        require(security::Sha256(read(package / "manifest.json"), value) == security::Status::Ok, "digest fixture");
        return security::ToHex(value);
    }
    fs::path package(const wchar_t* name, unsigned revision, std::initializer_list<std::pair<std::string, int>> entries) {
        const auto dir = root / name;
        require(fs::create_directory(dir), "package fixture directory");
        json manifest = {{"vehicles", json::array()}};
        for (const auto& [id, model] : entries) {
            const auto dff = id + ".dff", txd = id + ".txd";
            write(dir / dff, "DFF"); write(dir / txd, "TXD");
            manifest["vehicles"].push_back({{"asset_id", id}, {"base_model", model}, {"dff", dff}, {"txd", txd}});
        }
        write(dir / "manifest.json", manifest.dump());
        require(signing::SignAssetRoot(dir, privateKey, revision) == security::Status::Ok, "sign synthetic package");
        return dir;
    }
    PackageResult call(PackageOperation op, const fs::path& p, const fs::path& q = {}) const {
        const std::array paths{p, q};
        return administerPackage(op, policyRoot, state, std::span(paths).first(q.empty() ? 1 : 2));
    }
};

void expect(const PackageResult& result, int code, std::string_view status) {
    if (result.exitCode != code || result.diagnostic.at("status").get<std::string>() != status) {
        std::cerr << result.diagnostic.dump() << '\n';
        throw std::runtime_error("unexpected diagnostic");
    }
    require(result.diagnostic.at("exit_code") == code, "structured exit code");
}

void testAdministration() {
    Fixture f;
    const auto first = f.root / L"first";
    const auto second = f.package(L"second", 2, {{"alpha", 401}, {"beta", 400}});
    const auto conflict = f.package(L"conflict", 2, {{"alpha", 402}});
    const auto higher = f.package(L"higher", 3, {{"alpha", 403}});
    const auto unsignedPackage = f.package(L"unsigned", 3, {{"alpha", 404}});
    require(fs::remove(unsignedPackage / L"manifest.sig"), "remove synthetic signature");
    expect(f.call(PackageOperation::Inspect, first), 4, "StateMissing");
    require(fs::is_empty(f.state), "read-only inspection does not create state or lock");
    expect(f.call(PackageOperation::Initialize, first), 4, "RecoveryDenied");
    f.policy["authorize_initialize"] = true;
    f.writePolicy();
    expect(f.call(PackageOperation::Initialize, second), 4, "RecoveryDenied");
    expect(f.call(PackageOperation::Initialize, first), 0, "Recorded");
    const auto original = Fixture::read(f.state / L"revision.state");
    const auto packageBytes = Fixture::read(second / L"manifest.json");
    const auto listed = f.call(PackageOperation::List, second);
    expect(listed, 0, "Verified");
    require(listed.diagnostic["manifest_revision"] == 2 && listed.diagnostic["asset_count"] == 2, "verified metadata");
    require(listed.diagnostic["assets"][0]["asset_id"] == "alpha", "declared inventory");
    const auto compared = f.call(PackageOperation::Compare, first, second);
    expect(compared, 0, "Verified");
    require(compared.diagnostic["changes"] == json({{"added", {"beta"}}, {"removed", {"gone"}}, {"changed", {"alpha"}}}), "catalog changes");
    expect(f.call(PackageOperation::Compare, second, conflict), 3, "RevisionConflict");
    require(Fixture::read(f.state / L"revision.state") == original && Fixture::read(second / L"manifest.json") == packageBytes,
        "all reviews leave trusted record and manifest bytes unchanged");
    Fixture::write(f.state / L"revision.pending", "unfinished");
    expect(f.call(PackageOperation::Inspect, second), 0, "Verified");
    require(fs::exists(f.state / L"revision.pending"), "inspection does not clean stage");
    expect(f.call(PackageOperation::Record, second), 0, "Recorded");
    require(!fs::exists(f.state / L"revision.pending"), "explicit record reconciles stage");
    const auto committed = Fixture::read(f.state / L"revision.state");
    expect(f.call(PackageOperation::Record, second), 0, "AlreadyRecorded");
    const auto unsignedRejected = f.call(PackageOperation::Record, unsignedPackage);
    expect(unsignedRejected, 3, "VerificationFailed");
    require(unsignedRejected.diagnostic["verifier_status"] == "NotFound", "missing signature is not accepted");
    expect(f.call(PackageOperation::Inspect, conflict), 3, "RevisionConflict");
    const auto stale = f.call(PackageOperation::Inspect, first);
    expect(stale, 3, "VerificationFailed");
    require(stale.diagnostic["verifier_status"] == "Rollback", "rollback diagnostic");
    Fixture::write(higher / L"alpha.dff", "BAD");
    const auto bad = f.call(PackageOperation::Record, higher);
    expect(bad, 3, "VerificationFailed");
    require(bad.diagnostic["verifier_status"] == "HashMismatch" && bad.diagnostic["phase"] == "Assets", "asset diagnostic");
    fs::remove(higher / L"alpha.dff");
    expect(f.call(PackageOperation::Inspect, higher), 3, "VerificationFailed");
    auto sig = Fixture::read(higher / L"manifest.sig");
    sig[0] ^= 1;
    require(signing::WriteAll(higher / L"manifest.sig", sig.data(), sig.size()), "alter synthetic signature");
    const auto rejected = f.call(PackageOperation::Inspect, higher);
    expect(rejected, 3, "VerificationFailed");
    require(rejected.diagnostic["verifier_status"] == "BadSignature" && rejected.diagnostic["phase"] == "Manifest", "signature diagnostic");
    require(Fixture::read(f.state / L"revision.state") == committed, "invalid inputs cannot advance record");

    // Recovery is an explicit operation with independent trusted policy evidence.
    Fixture::write(f.state / L"revision.state", "corrupt");
    expect(f.call(PackageOperation::Inspect, second), 4, "StateCorrupt");
    expect(f.call(PackageOperation::Recover, second), 4, "RecoveryDenied");
    f.policy["authority_revision"] = 2;
    f.policy["authority_manifest_sha256"] = Fixture::digest(second);
    f.policy["recovery_checkpoint"] = {{"revision", 2}, {"manifest_sha256", Fixture::digest(second)}};
    f.writePolicy();
    expect(f.call(PackageOperation::Recover, second), 0, "Recorded");
    require(Fixture::read(f.state / L"revision.state") == committed, "recovery reproduces trusted record");
    expect(f.call(PackageOperation::Inspect, second), 0, "Verified");
}

void testPolicy() {
    Fixture f;
    const auto first = f.root / L"first";
    const auto original = f.policy;
    f.policy["extra"] = 1;
    f.writePolicy();
    expect(f.call(PackageOperation::Inspect, first), 4, "InvalidPolicy");
    f.policy = original;
    Fixture::write(f.policyRoot / L"release-policy.json", "{\"schema_version\":1," + f.policy.dump().substr(1));
    expect(f.call(PackageOperation::Inspect, first), 4, "InvalidPolicy");
    Fixture::write(f.policyRoot / L"release-policy.json", std::string(4097, ' '));
    expect(f.call(PackageOperation::Inspect, first), 4, "InvalidPolicy");
    f.policy = original;
    f.policy["authority_revision"] = 1.0;
    f.writePolicy();
    expect(f.call(PackageOperation::Inspect, first), 4, "InvalidPolicy");
    f.policy = original;
    f.writePolicy();
    const std::array paths{first};
    expect(administerPackage(PackageOperation::Inspect, first, f.state, paths), 4, "UnsafeLocation");
    require(fs::is_empty(f.state), "invalid policy cannot initialize state");
}

PackageResult cli(const fs::path& executable, const Fixture& f, const std::vector<std::wstring>& args, bool closeOutput = false) {
    const auto outputPath = f.root / L"cli-output.json";
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE output = INVALID_HANDLE_VALUE;
    if (closeOutput) {
        HANDLE reader{};
        require(CreatePipe(&reader, &output, &inherit, 0) != FALSE, "create output pipe fixture");
        CloseHandle(reader);
    } else {
        output = CreateFileW(outputPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(output != INVALID_HANDLE_VALUE && input != INVALID_HANDLE_VALUE, "CLI fixture handles");
    auto quote = [](const std::wstring& s) { return L"\"" + s + L"\""; };
    std::wstring command = quote(executable.wstring());
    for (const auto& arg : args) command += L" " + quote(arg);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = output;
    startup.hStdInput = startup.hStdError = input;
    PROCESS_INFORMATION process{};
    const auto created = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &process);
    CloseHandle(output); CloseHandle(input);
    require(created != FALSE, "launch standalone CLI test");
    CloseHandle(process.hThread);
    const auto wait = WaitForSingleObject(process.hProcess, 5000);
    DWORD code{};
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
    else { TerminateProcess(process.hProcess, 1); WaitForSingleObject(process.hProcess, 5000); }
    CloseHandle(process.hProcess);
    require(wait == WAIT_OBJECT_0, "CLI exits");
    if (closeOutput) return {static_cast<int>(code), {}};
    const auto data = Fixture::read(outputPath);
    return {static_cast<int>(code), json::parse(data)};
}

void testReleaseReceipt(const fs::path& executable) {
    Fixture f;
    const auto first = f.root / L"first";
    const auto second = f.package(L"second", 2, {{"alpha", 401}});
    f.policy["authorize_initialize"] = true;
    f.writePolicy();
    expect(f.call(PackageOperation::Initialize, first), 0, "Recorded");
    const auto before = Fixture::read(f.state / L"revision.state");
    const auto policy = f.policyRoot.wstring(), state = f.state.wstring(), candidate = second.wstring();

    const auto inspection = cli(executable, f, {L"inspect", policy, state, candidate}, true);
    require(inspection.exitCode == 5, "failed inspection output must return failure");
    require(Fixture::read(f.state / L"revision.state") == before, "failed inspection receipt leaves state unchanged");
    const auto recording = cli(executable, f, {L"record", policy, state, candidate}, true);
    require(recording.exitCode == 5, "failed recording receipt must return failure");
    const auto retry = cli(executable, f, {L"record", policy, state, candidate});
    expect(retry, 0, "AlreadyRecorded");
    require(retry.diagnostic["accepted_revision"] == 2 && retry.diagnostic["phase"] == "Commit",
        "retry recovers committed result with a consistent commit diagnostic");
}

void testCli(const fs::path& executable) {
    Fixture f;
    const auto p = (f.root / L"first").wstring(), policy = f.policyRoot.wstring(), state = f.state.wstring();
    expect(cli(executable, f, {L"record", policy, state}), 2, "UsageError");
    expect(cli(executable, f, {policy, state, p}), 4, "StateMissing");
    require(fs::is_empty(f.state), "default command is read-only");
    f.policy["authorize_initialize"] = true;
    f.writePolicy();
    expect(cli(executable, f, {L"initialize", policy, state, p}), 0, "Recorded");
    expect(cli(executable, f, {policy, state, p}), 0, "Verified");
    expect(cli(executable, f, {L"list", policy, state, p}), 0, "Verified");
    expect(cli(executable, f, {L"record", policy, state, p}), 0, "AlreadyRecorded");
}

void testReleaseAssurance() {
    Fixture f;
    const auto first = f.root / L"first";
    const auto later = f.package(L"later", 2, {{"alpha", 401}});
    const auto empty = f.package(L"empty", 3, {});
    const auto unauthorized = f.package(L"unauthorized", 4, {{"alpha", 404}});
    std::vector<std::uint8_t> otherPrivate, otherPublic;
    require(signing::GenerateKeyPair(otherPrivate, otherPublic) == security::Status::Ok, "independent fixture signer");
    require(signing::SignAssetRoot(unauthorized, otherPrivate, 4) == security::Status::Ok, "sign package with untrusted test key");
    f.policy["authorize_initialize"] = true;
    f.writePolicy();
    expect(f.call(PackageOperation::Initialize, first), 0, "Recorded");
    f.policy["authorize_initialize"] = false;
    f.writePolicy();
    const auto initial = Fixture::read(f.state / L"revision.state");
    const auto inspection = f.call(PackageOperation::Inspect, later);
    expect(inspection, 0, "Verified");
    require(inspection.diagnostic == f.call(PackageOperation::Inspect, later).diagnostic, "repeated inspection diagnostic is deterministic");
    require(inspection.diagnostic["manifest_sha256"] == Fixture::digest(later), "receipt describes exact signed manifest bytes");
    require(inspection.diagnostic.dump().find(f.policy["public_key"].get<std::string>()) == std::string::npos,
        "diagnostic omits policy key material");
    const auto rejected = f.call(PackageOperation::Record, unauthorized);
    expect(rejected, 3, "VerificationFailed");
    require(rejected.diagnostic["verifier_status"] == "BadSignature", "untrusted signer rejected through CLI contract");
    require(Fixture::read(f.state / L"revision.state") == initial, "untrusted signed package cannot mutate accepted record");

    const auto lock = f.state / L"revision.lock";
    const auto held = f.state / L"fixture-held.lock";
    fs::rename(lock, held);
    expect(f.call(PackageOperation::Inspect, later), 4, "StateMissing");
    require(!fs::exists(lock) && Fixture::read(f.state / L"revision.state") == initial,
        "read-only inspection never recreates a missing lock");
    fs::rename(held, lock);

    expect(f.call(PackageOperation::Record, later), 0, "Recorded");
    const auto listed = f.call(PackageOperation::List, empty);
    expect(listed, 0, "Verified");
    require(listed.diagnostic["asset_count"] == 0 && listed.diagnostic["assets"] == json::array(), "signed empty inventory is valid");
    const auto compared = f.call(PackageOperation::Compare, later, empty);
    expect(compared, 0, "Verified");
    require(compared.diagnostic["changes"]["removed"] == json::array({"alpha"}), "empty catalog comparison");
    expect(f.call(PackageOperation::Record, empty), 0, "Recorded");
    expect(f.call(PackageOperation::Record, later), 3, "VerificationFailed");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc == 2, "CLI executable argument");
        testAdministration();
        testPolicy();
        testCli(fs::path(argv[1]));
        testReleaseAssurance();
        testReleaseReceipt(fs::path(argv[1]));
        std::cout << "Offline asset package administration and CLI tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
