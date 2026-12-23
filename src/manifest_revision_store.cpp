#include "manifest_revision_store.h"
#include <windows.h>
#include <aclapi.h>
#include <algorithm>
#include <limits>
#include <utility>

namespace uc::release {
namespace {

using Bytes = std::array<std::uint8_t, kRevisionRecordSize>;
constexpr std::array<std::uint8_t, 8> magic{'U', 'C', 'R', 'E', 'V', '0', '0', '1'};
constexpr std::size_t checksumOffset = 96;
constexpr std::uint32_t schema = 1;

struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    explicit operator bool() const noexcept { return value != INVALID_HANDLE_VALUE && value != nullptr; }
    bool close() noexcept {
        if (!*this) return true;
        const auto old = std::exchange(value, INVALID_HANDLE_VALUE);
        return CloseHandle(old) != FALSE;
    }
};

bool allZero(std::span<const std::uint8_t> bytes) {
    return std::ranges::all_of(bytes, [](auto value) { return value == 0; });
}

void put32(Bytes& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::uint32_t get32(const Bytes& bytes, std::size_t offset) {
    std::uint32_t value{};
    for (unsigned i = 0; i < 4; ++i) value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
    return value;
}

bool encode(const RevisionRecord& record, Bytes& bytes) {
    std::ranges::copy(magic, bytes.begin());
    put32(bytes, 8, schema);
    std::ranges::copy(record.catalog, bytes.begin() + 12);
    put32(bytes, 28, record.checkpoint.revision);
    std::ranges::copy(record.checkpoint.manifestDigest, bytes.begin() + 32);
    std::ranges::copy(record.keyDigest, bytes.begin() + 64);
    Digest checksum{};
    if (security::Sha256(std::span(bytes).first(checksumOffset), checksum) != security::Status::Ok) return false;
    std::ranges::copy(checksum, bytes.begin() + checksumOffset);
    return true;
}

RevisionStatus decode(const Bytes& bytes, RevisionRecord& record) {
    if (!std::ranges::equal(magic, std::span(bytes).first(magic.size())) || get32(bytes, 8) != schema)
        return RevisionStatus::StateCorrupt;
    Digest checksum{};
    if (security::Sha256(std::span(bytes).first(checksumOffset), checksum) != security::Status::Ok)
        return RevisionStatus::StateIoError;
    if (!std::ranges::equal(checksum, std::span(bytes).subspan(checksumOffset)))
        return RevisionStatus::StateCorrupt;
    RevisionRecord decoded;
    std::copy_n(bytes.begin() + 12, decoded.catalog.size(), decoded.catalog.begin());
    decoded.checkpoint.revision = get32(bytes, 28);
    std::copy_n(bytes.begin() + 32, decoded.checkpoint.manifestDigest.size(), decoded.checkpoint.manifestDigest.begin());
    std::copy_n(bytes.begin() + 64, decoded.keyDigest.size(), decoded.keyDigest.begin());
    if (!decoded.checkpoint.revision || allZero(decoded.catalog) || allZero(decoded.checkpoint.manifestDigest) ||
        allZero(decoded.keyDigest)) return RevisionStatus::StateCorrupt;
    record = decoded;
    return RevisionStatus::Ok;
}

bool policyValid(const TrustedPolicy& policy) {
    const security::Limits defaults;
    const auto& lim = policy.limits;
    return !allZero(policy.catalog) && !allZero(policy.publicKey) && policy.authority.revision != 0 &&
        !allZero(policy.authority.manifestDigest) && lim.min_manifest_version <= UINT32_MAX &&
        lim.max_manifest_bytes <= defaults.max_manifest_bytes && lim.max_vehicles <= defaults.max_vehicles &&
        lim.max_file_bytes <= defaults.max_file_bytes && lim.max_total_bytes <= defaults.max_total_bytes &&
        lim.max_path_length <= defaults.max_path_length && lim.max_path_segments <= defaults.max_path_segments &&
        lim.max_json_depth <= defaults.max_json_depth;
}

bool samePath(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
        static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool contained(std::wstring_view root, std::wstring_view candidate) {
    return samePath(root, candidate) || (candidate.size() > root.size() &&
        samePath(root, candidate.substr(0, root.size())) &&
        (root.back() == L'\\' || candidate[root.size()] == L'\\'));
}

bool finalPath(HANDLE handle, std::wstring& path) {
    std::wstring buffer(32768, L'\0');
    const auto length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()),
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!length || length >= buffer.size()) return false;
    buffer.resize(length);
    path = std::move(buffer);
    return true;
}

// Restrict write-capable ACL entries to the trusted tool identity, SYSTEM and
// administrators. A null DACL or an unfamiliar effective ACE type fails closed.
bool protectedAcl(HANDLE file) {
    Handle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value)) return false;
    DWORD size{};
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &size);
    if (!size) return false;
    std::vector<std::uint8_t> tokenInfo(size);
    if (!GetTokenInformation(token.value, TokenUser, tokenInfo.data(), size, &size)) return false;
    const auto user = reinterpret_cast<const TOKEN_USER*>(tokenInfo.data())->User.Sid;
    alignas(DWORD) std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> system{}, admins{};
    DWORD systemSize = static_cast<DWORD>(system.size()), adminsSize = static_cast<DWORD>(admins.size());
    if (!CreateWellKnownSid(WinLocalSystemSid, nullptr, system.data(), &systemSize) ||
        !CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admins.data(), &adminsSize)) return false;
    const auto trusted = [&](PSID sid) {
        return sid && IsValidSid(sid) && (EqualSid(sid, user) || EqualSid(sid, system.data()) || EqualSid(sid, admins.data()));
    };

    PSID owner{};
    PACL dacl{};
    PSECURITY_DESCRIPTOR descriptor{};
    const auto error = GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        &owner, nullptr, &dacl, nullptr, &descriptor);
    struct FreeDescriptor { PSECURITY_DESCRIPTOR value; ~FreeDescriptor() { if (value) LocalFree(value); } } free{descriptor};
    if (error != ERROR_SUCCESS || !dacl || !IsValidAcl(dacl) || !trusted(owner)) return false;

    constexpr DWORD writeAccess = GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA |
        FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER;
    for (DWORD index = 0; index < dacl->AceCount; ++index) {
        void* raw{};
        if (!GetAce(dacl, index, &raw)) return false;
        const auto header = static_cast<const ACE_HEADER*>(raw);
        // Inheritable ACEs matter too: they can grant access to new state files.
        if (header->AceType == ACCESS_DENIED_ACE_TYPE) continue;
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) return false;
        const auto ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
        if ((ace->Mask & writeAccess) != 0 && !trusted(&ace->SidStart)) return false;
    }
    return true;
}

struct Directory {
    Handle handle;
    std::wstring path;
};

RevisionStatus openDirectory(const std::filesystem::path& input, Directory& directory, bool state) {
    const auto path = input.lexically_normal();
    if (!input.is_absolute() || path.root_name().native().size() != 2 ||
        path.root_name().native()[1] != L':' || GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED)
        return RevisionStatus::UnsafeLocation;
    for (const auto& component : input.relative_path()) {
        if (component == L".." || component == L".") return RevisionStatus::UnsafeLocation;
    }
    auto prefix = path.root_path();
    for (const auto& component : path.relative_path()) {
        prefix /= component;
        const auto attributes = GetFileAttributesW(prefix.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) return RevisionStatus::StateIoError;
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return RevisionStatus::UnsafeLocation;
    }
    directory.handle.value = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | (state ? READ_CONTROL : 0),
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (!directory.handle) return RevisionStatus::StateIoError;
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t filesystem[16]{};
    if (!GetFileInformationByHandle(directory.handle.value, &info) ||
        !GetVolumeInformationByHandleW(directory.handle.value, nullptr, 0, nullptr, nullptr, nullptr,
            filesystem, static_cast<DWORD>(std::size(filesystem))) || !finalPath(directory.handle.value, directory.path))
        return RevisionStatus::StateIoError;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !samePath(filesystem, L"NTFS") || !samePath(directory.path, L"\\\\?\\" + path.native()))
        return RevisionStatus::UnsafeLocation;
    if (state && !protectedAcl(directory.handle.value)) return RevisionStatus::UnsafeLocation;
    return RevisionStatus::Ok;
}

struct StatePaths {
    explicit StatePaths(const std::wstring& root) : current(root + L"\\revision.state"),
        pending(root + L"\\revision.pending"), lock(root + L"\\revision.lock") {}
    std::wstring current, pending, lock;
};

RevisionStatus openFile(const std::wstring& path, DWORD access, DWORD share, DWORD disposition, Handle& file) {
    file.value = CreateFileW(path.c_str(), access | READ_CONTROL, share, nullptr, disposition,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (!file) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return RevisionStatus::StateMissing;
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) return RevisionStatus::StateBusy;
        return RevisionStatus::StateIoError;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    std::wstring resolved;
    if (!GetFileInformationByHandle(file.value, &info) || !finalPath(file.value, resolved))
        return RevisionStatus::StateIoError;
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nNumberOfLinks != 1 || !samePath(path, resolved) || !protectedAcl(file.value))
        return RevisionStatus::UnsafeLocation;
    return RevisionStatus::Ok;
}

struct Lock {
    Handle file;
    OVERLAPPED offset{};
    bool acquired{};
    ~Lock() { if (acquired) UnlockFileEx(file.value, 0, 1, 0, &offset); }
    RevisionStatus acquire(const std::wstring& path, bool create = true) {
        const auto result = openFile(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            create ? OPEN_ALWAYS : OPEN_EXISTING, file);
        if (result != RevisionStatus::Ok) return result;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.value, &size)) return RevisionStatus::StateIoError;
        if (size.QuadPart != 0) return RevisionStatus::StateCorrupt;
        if (!LockFileEx(file.value, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &offset)) {
            const DWORD error = GetLastError();
            return error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING ? RevisionStatus::StateBusy : RevisionStatus::StateIoError;
        }
        acquired = true;
        return RevisionStatus::Ok;
    }
};

RevisionStatus readRecord(const std::wstring& path, RevisionRecord& record) {
    Handle file;
    const auto status = openFile(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, file);
    if (status != RevisionStatus::Ok) return status;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.value, &size)) return RevisionStatus::StateIoError;
    if (size.QuadPart != kRevisionRecordSize) return RevisionStatus::StateCorrupt;
    Bytes bytes{};
    DWORD read{};
    if (!ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) return RevisionStatus::StateIoError;
    if (read != bytes.size()) return RevisionStatus::StateCorrupt;
    return decode(bytes, record);
}

RevisionStatus pendingStatus(const std::wstring& path, bool remove) {
    Handle file;
    const auto status = openFile(path, GENERIC_READ | (remove ? DELETE : 0), 0, OPEN_EXISTING, file);
    if (status != RevisionStatus::Ok) return status;
    if (!remove) return RevisionStatus::RecoveryRequired;
    FILE_DISPOSITION_INFO disposition{TRUE};
    if (!SetFileInformationByHandle(file.value, FileDispositionInfo, &disposition, sizeof(disposition)) || !file.close())
        return RevisionStatus::StateIoError;
    return RevisionStatus::Ok;
}

RevisionStatus commit(const StatePaths& paths, const RevisionRecord& record, bool replace,
                      CommitObserver observer, void* context) {
    const auto proceed = [&](CommitStep step) { return !observer || observer(step, context); };
    Bytes bytes{};
    if (!encode(record, bytes)) return RevisionStatus::StateIoError;
    Handle stage;
    const auto opened = openFile(paths.pending, GENERIC_READ | GENERIC_WRITE, 0, CREATE_NEW, stage);
    if (opened != RevisionStatus::Ok) return opened;
    DWORD written{};
    if (!proceed(CommitStep::BeforeWrite) ||
        !WriteFile(stage.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size() ||
        !proceed(CommitStep::AfterWrite) || !FlushFileBuffers(stage.value) || !proceed(CommitStep::AfterFlush))
        return RevisionStatus::StateIoError;
    LARGE_INTEGER start{};
    Bytes actual{};
    DWORD read{};
    if (!SetFilePointerEx(stage.value, start, nullptr, FILE_BEGIN) ||
        !ReadFile(stage.value, actual.data(), static_cast<DWORD>(actual.size()), &read, nullptr) ||
        read != actual.size() || actual != bytes || !stage.close() || !proceed(CommitStep::BeforeReplace))
        return RevisionStatus::StateIoError;

    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(paths.pending.c_str(), paths.current.c_str(), flags) || !proceed(CommitStep::AfterReplace))
        return RevisionStatus::CommitUncertain;
    try {
        RevisionRecord committed;
        if (readRecord(paths.current, committed) != RevisionStatus::Ok || committed != record)
            return RevisionStatus::CommitUncertain;
    } catch (...) {
        return RevisionStatus::CommitUncertain;
    }
    return RevisionStatus::Recorded;
}

bool boundTo(const RevisionRecord& record, const TrustedPolicy& policy, const Digest& key) {
    return record.catalog == policy.catalog && record.keyDigest == key;
}

bool conflicts(const Checkpoint& a, const Checkpoint& b) {
    return a.revision == b.revision && a.manifestDigest != b.manifestDigest;
}

}

RevisionStatus ReadDevelopmentPolicy(const std::filesystem::path& policyRoot,
    const std::filesystem::path& stateRoot, std::span<const std::filesystem::path> packageRoots,
    std::string& bytes) noexcept {
    try {
        Directory policy, state;
        auto status = openDirectory(policyRoot, policy, true);
        if (status != RevisionStatus::Ok) return status;
        status = openDirectory(stateRoot, state, true);
        if (status != RevisionStatus::Ok) return status;
        if (contained(policy.path, state.path) || contained(state.path, policy.path)) return RevisionStatus::UnsafeLocation;
        for (const auto& root : packageRoots) {
            Directory package;
            status = openDirectory(root, package, false);
            if (status != RevisionStatus::Ok) return status;
            if (contained(policy.path, package.path) || contained(package.path, policy.path) ||
                contained(state.path, package.path) || contained(package.path, state.path)) return RevisionStatus::UnsafeLocation;
        }
        Handle file;
        status = openFile(policy.path + L"\\release-policy.json", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, file);
        if (status != RevisionStatus::Ok) return status;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.value, &size)) return RevisionStatus::StateIoError;
        if (size.QuadPart <= 0 || size.QuadPart > 4096) return RevisionStatus::InvalidPolicy;
        std::string data(static_cast<std::size_t>(size.QuadPart), '\0');
        DWORD got{};
        if (!ReadFile(file.value, data.data(), static_cast<DWORD>(data.size()), &got, nullptr) || got != data.size())
            return RevisionStatus::StateIoError;
        bytes = std::move(data);
        return RevisionStatus::Ok;
    } catch (...) { return RevisionStatus::StateIoError; }
}

ManifestRevisionStore::ManifestRevisionStore(std::filesystem::path stateRoot, TrustedPolicy policy,
                                             CommitObserver observer, void* context)
    : stateRoot_(std::move(stateRoot)), policy_(std::move(policy)), observer_(observer), context_(context) {}

RevisionResult ManifestRevisionStore::read() const noexcept {
    try { return run(Operation::Read, {}, nullptr); } catch (...) { return {RevisionStatus::StateIoError}; }
}

PackageInspection ManifestRevisionStore::inspect(const std::filesystem::path& packageRoot) const noexcept {
    try {
        PackageInspection inspection;
        inspection.result = run(Operation::Inspect, packageRoot, nullptr, &inspection);
        return inspection;
    } catch (...) { return {{RevisionStatus::StateIoError}}; }
}

RevisionResult ManifestRevisionStore::record(const std::filesystem::path& packageRoot) const noexcept {
    try { return run(Operation::Record, packageRoot, nullptr); } catch (...) { return {RevisionStatus::StateIoError}; }
}

RevisionResult ManifestRevisionStore::initialize(const std::filesystem::path& packageRoot) const noexcept {
    try { return run(Operation::Initialize, packageRoot, nullptr); } catch (...) { return {RevisionStatus::StateIoError}; }
}

RevisionResult ManifestRevisionStore::recover(const std::filesystem::path& packageRoot,
                                              const RevisionRecord& lastKnown) const noexcept {
    try { return run(Operation::Recover, packageRoot, &lastKnown); } catch (...) { return {RevisionStatus::StateIoError}; }
}

RevisionResult ManifestRevisionStore::run(Operation operation, const std::filesystem::path& packageRoot,
                                           const RevisionRecord* lastKnown, PackageInspection* inspection) const {
    if (!policyValid(policy_)) return {RevisionStatus::InvalidPolicy};
    Digest key{};
    const auto hashed = security::Sha256(policy_.publicKey, key);
    if (hashed != security::Status::Ok) return {RevisionStatus::StateIoError, hashed};

    Directory state, package;
    auto status = openDirectory(stateRoot_, state, true);
    if (status != RevisionStatus::Ok) return {status};
    if (operation != Operation::Read) {
        status = openDirectory(packageRoot, package, false);
        if (status != RevisionStatus::Ok) return {status};
        if (contained(state.path, package.path) || contained(package.path, state.path))
            return {RevisionStatus::UnsafeLocation};
    }
    const StatePaths paths(state.path);
    Lock lock;
    status = lock.acquire(paths.lock, operation != Operation::Inspect);
    if (status != RevisionStatus::Ok) return {status};

    RevisionRecord current;
    const auto loaded = readRecord(paths.current, current);
    auto floor = std::max(policy_.limits.min_manifest_version, static_cast<std::uint64_t>(policy_.authority.revision));
    std::optional<RevisionRecord> prior;
    if (loaded == RevisionStatus::Ok) {
        if (!boundTo(current, policy_, key) || conflicts(current.checkpoint, policy_.authority))
            return {RevisionStatus::StatePolicyMismatch};
        floor = std::max(floor, static_cast<std::uint64_t>(current.checkpoint.revision));
        prior = current;
    }
    if (operation == Operation::Read) {
        if (loaded != RevisionStatus::Ok) return {loaded};
        return {loaded, security::Status::Ok, prior, floor};
    }
    if ((operation == Operation::Record || operation == Operation::Inspect) && loaded != RevisionStatus::Ok) return {loaded};
    if (operation == Operation::Initialize) {
        if (loaded == RevisionStatus::Ok) return {RevisionStatus::AlreadyInitialized, security::Status::Ok, prior, floor};
        if (loaded != RevisionStatus::StateMissing) return {loaded};
        const auto pending = pendingStatus(paths.pending, false);
        if (pending != RevisionStatus::StateMissing) return {pending};
    }
    if (operation == Operation::Recover) {
        if (loaded == RevisionStatus::Ok) return {RevisionStatus::RecoveryDenied, security::Status::Ok, prior, floor};
        if (loaded != RevisionStatus::StateMissing && loaded != RevisionStatus::StateCorrupt) return {loaded};
        if (!lastKnown || !lastKnown->checkpoint.revision || allZero(lastKnown->checkpoint.manifestDigest) ||
            !boundTo(*lastKnown, policy_, key) || lastKnown->checkpoint.revision > policy_.authority.revision ||
            conflicts(lastKnown->checkpoint, policy_.authority)) return {RevisionStatus::RecoveryDenied};
    }

    auto limits = policy_.limits;
    limits.min_manifest_version = floor;
    security::Manifest manifest;
    Digest digest{};
    std::string detail;
    auto verified = security::VerifyManifestFileWithDigest(package.path, policy_.publicKey, limits, manifest, digest, &detail);
    if (verified != security::Status::Ok) return {RevisionStatus::VerificationFailed, verified, prior, floor, RevisionResult::Stage::Manifest, std::move(detail)};
    if (!manifest.manifest_version || manifest.manifest_version > UINT32_MAX)
        return {RevisionStatus::InvalidRevision, verified, prior, floor, RevisionResult::Stage::Manifest};
    const Checkpoint candidate{static_cast<std::uint32_t>(manifest.manifest_version), digest};
    if (conflicts(candidate, policy_.authority) || (prior && conflicts(candidate, current.checkpoint)))
        return {RevisionStatus::RevisionConflict, verified, prior, floor, RevisionResult::Stage::Manifest};
    if ((operation == Operation::Initialize || operation == Operation::Recover) && candidate != policy_.authority)
        return {RevisionStatus::RecoveryDenied, verified, prior, floor};
    verified = security::VerifyAllFiles(package.path, manifest, limits, &detail);
    if (verified != security::Status::Ok) return {RevisionStatus::VerificationFailed, verified, prior, floor, RevisionResult::Stage::Assets, std::move(detail)};

    if (operation == Operation::Inspect) {
        const auto pending = pendingStatus(paths.pending, false);
        if (pending != RevisionStatus::StateMissing && pending != RevisionStatus::RecoveryRequired)
            return {pending, verified, prior, floor};
        inspection->manifest = std::move(manifest);
        inspection->digest = digest;
        return {RevisionStatus::Ok, verified, prior, floor, RevisionResult::Stage::Assets};
    }

    if (operation != Operation::Initialize) {
        const auto pending = pendingStatus(paths.pending, true);
        if (pending != RevisionStatus::Ok && pending != RevisionStatus::StateMissing)
            return {pending, verified, prior, floor};
    }
    if (prior && candidate == prior->checkpoint)
        return {RevisionStatus::AlreadyRecorded, verified, prior, floor, RevisionResult::Stage::Commit};
    const RevisionRecord next{policy_.catalog, candidate, key};
    status = commit(paths, next, loaded != RevisionStatus::StateMissing, observer_, context_);
    if (status == RevisionStatus::CommitUncertain) return {status, verified, {}, 0, RevisionResult::Stage::Commit};
    if (status != RevisionStatus::Recorded) return {status, verified, prior, floor, RevisionResult::Stage::Commit};
    return {RevisionStatus::Recorded, verified, next, candidate.revision, RevisionResult::Stage::Commit};
}

}
