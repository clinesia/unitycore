#pragma once
#include "asset_security.h"
#include <filesystem>
#include <optional>

namespace uc::release {

using Digest = std::array<std::uint8_t, security::kSha256Size>;
using CatalogId = std::array<std::uint8_t, 16>;

inline constexpr std::size_t kRevisionRecordSize = 128;

struct Checkpoint {
    std::uint32_t revision{};
    Digest manifestDigest{};
    bool operator==(const Checkpoint&) const = default;
};

struct RevisionRecord {
    CatalogId catalog{};
    Checkpoint checkpoint{};
    Digest keyDigest{};
    bool operator==(const RevisionRecord&) const = default;
};

// Supplied by the trusted development owner, never read from a package.
// authority is an independently approved exact revision and manifest digest.
struct TrustedPolicy {
    CatalogId catalog{};
    std::array<std::uint8_t, security::kPublicKeyBlobSize> publicKey{};
    Checkpoint authority{};
    security::Limits limits{};
};

enum class RevisionStatus {
    Ok, Recorded, AlreadyRecorded, StateMissing, StateCorrupt, StatePolicyMismatch,
    StateBusy, StateIoError, UnsafeLocation, InvalidPolicy, VerificationFailed,
    InvalidRevision, RevisionConflict, AlreadyInitialized, RecoveryRequired,
    RecoveryDenied, CommitUncertain
};

struct RevisionResult {
    RevisionStatus status{RevisionStatus::StateIoError};
    security::Status verification{security::Status::Ok};
    std::optional<RevisionRecord> record{};
    std::uint64_t effectiveFloor{};
    enum class Stage { State, Manifest, Assets, Commit } stage{Stage::State};
    std::string detail{};
};

struct PackageInspection {
    RevisionResult result;
    std::optional<security::Manifest> manifest;
    Digest digest{};
};

// Read a bounded policy file from a separately protected development root.
// The state and every package root must be disjoint from that policy root.
RevisionStatus ReadDevelopmentPolicy(const std::filesystem::path& policyRoot,
    const std::filesystem::path& stateRoot, std::span<const std::filesystem::path> packageRoots,
    std::string& bytes) noexcept;

// Development-only fault/interruption seam. Returning false aborts at a
// transaction boundary; never used to bypass validation or authorize a write.
enum class CommitStep { BeforeWrite, AfterWrite, AfterFlush, BeforeReplace, AfterReplace };
using CommitObserver = bool (*)(CommitStep, void*) noexcept;

// Offline store. The caller supplies a pre-provisioned, isolated, trusted
// local NTFS root with restrictive ACLs. Package directories are separate and
// must be controlled, immutable staging inputs for the duration of a call.
// All operations serialize using the same stable on-disk lock. The policy
// and root are immutable after construction. No runtime publication occurs.
class ManifestRevisionStore {
public:
    ManifestRevisionStore(std::filesystem::path stateRoot, TrustedPolicy policy,
                          CommitObserver observer = nullptr, void* context = nullptr);

    RevisionResult read() const noexcept;
    // Read-only verification under the existing lock. Never creates a lock,
    // cleans staging, initializes state or records an acceptance.
    PackageInspection inspect(const std::filesystem::path& packageRoot) const noexcept;
    // Verify signature, effective floor and every declared file before recording.
    RevisionResult record(const std::filesystem::path& packageRoot) const noexcept;
    // Explicit, trusted first enrollment only. Caller must know enrollment has
    // never occurred; an ordinary read or record never initializes missing state.
    RevisionResult initialize(const std::filesystem::path& packageRoot) const noexcept;
    // Only missing/corrupt state. The trusted owner supplies independent evidence
    // of the last accepted record; authority must be at least as high and match
    // the fully verified recovery package. Preserve corrupt evidence separately.
    RevisionResult recover(const std::filesystem::path& packageRoot,
                           const RevisionRecord& lastKnown) const noexcept;

private:
    enum class Operation { Read, Inspect, Record, Initialize, Recover };
    RevisionResult run(Operation operation, const std::filesystem::path& packageRoot,
                       const RevisionRecord* lastKnown, PackageInspection* inspection = nullptr) const;

    const std::filesystem::path stateRoot_;
    const TrustedPolicy policy_;
    const CommitObserver observer_;
    void* const context_;
};

}
