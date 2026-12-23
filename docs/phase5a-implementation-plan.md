# UnityCore — Phase 5A implementation plan

**Offline Asset Package Management and Release Assurance**

Planning date: 2026-12-23. Repository: `D:\unitycore`.

**Recommendation: GO for the standalone development implementation after project owner approval.** Production provisioning, integration and release remain NO-GO. Phase 3B.2 remains on HOLD. Runtime activation remains disabled.

## 1. Baseline and reuse

The accepted Phase 1–4 implementation is the baseline. The latest recorded offline verification is 11/11 CTest cases, 83/83 internal security cases with zero skips, and Win32 Release development and production builds passing. This planning review introduces no implementation changes or new test results.

| Existing component | Verified current responsibility | Phase 5A reuse decision |
| --- | --- | --- |
| `src/asset_security.h` and `.cpp` | ECDSA P-256 signature verification of exact manifest bytes, schema validation, bounded path/file reads, SHA-256 and caller-supplied `Limits::min_manifest_version` | Reuse the existing verification operations. Add only the ability to obtain the digest of the exact verified manifest bytes from the existing safe file-reading path. |
| `VerifyManifest`, `VerifyManifestFile`, `VerifyAllFiles`, `LoadVerifiedFile` | Verify signed manifest and referenced bytes. `VerifyAllFiles` releases each verified file buffer after checking it. | Use authoritative verifier results and existing file limits. Do not duplicate a manifest parser, signature implementation, or path-validation pipeline. |
| `AssetRegistry::load_verified` | Loads signed metadata, rejects revision zero and revisions above `UINT32_MAX`, resolves paths. File integrity is verified through the existing security API. | Preserve the public registry API and behavior. Package inspection uses the verified `Manifest` directly, avoiding dependency on the game-directory convention or a second registry parser. |
| `src/asset_id.h` | Shared bounded asset ID validation | Reuse for asset identity rules. |
| `AssetAssignments` and `AssignmentEventCoordinator` | Accepted synthetic catalog, assignment and ordering contracts | Preserve unchanged. Package release metadata remains compatible with their 32-bit asset versions. |
| `tests/asset_security.cpp` and `tests/uc_signing.h` | Existing positive and negative signature, manifest, rollback-floor, file-integrity and symbolic-link tests, with ephemeral signing keys | Reuse test helpers and existing regression suite. Signing helpers remain test-only. |
| `docs/manifest.example.json` | Legacy unsigned draft/registry example | Preserve. A new documentation example will describe the signed package format without changing the accepted legacy file. |

The existing signed manifest has three top-level fields: `schema_version`, `manifest_version` and `vehicles`. Schema 1 defines the catalog metadata and the relative DFF/TXD paths, lengths and digests. `manifest.sig` contains the existing 64-byte signature. Each manifest revision identifies the whole catalog, and the signed registry uses that revision as the asset version of every entry. The current verifier rejects revisions below `Limits::min_manifest_version`; the floor itself is presently caller-supplied and non-persistent.

Phase 5A adds an offline package assurance workflow and persistent local revision tracking. Existing native interfaces, runtime policy, IPC and assignment delivery remain outside this work.

## 2. Proposed architecture and dependency mapping

```text
Authorized release authority
      |  signed package supplied offline
      v
Offline package inspector/administrator
      |  trusted development policy + existing verifier
      v
Verified manifest metadata and exact manifest digest
      |  verify all declared asset files
      v
Release revision policy -- protected local revision record
      |
      v
Structured validation result / explicit local acceptance record
```

Two small standalone responsibilities are sufficient:

1. Package inspector: accepts an explicit directory containing `manifest.json`, `manifest.sig` and declared assets. Validates the signed manifest with the configured trusted public key and effective floor, obtains its exact byte digest, then checks every declared asset using the existing verifier. Provides an inventory and validation diagnostics.
2. Revision store: maintains the highest locally accepted revision and its manifest digest for one configured authority/catalog stream. Provides consistent read, initialization, compare and commit operations under serialized storage ownership.

The offline CLI composes those responsibilities. It has no game-directory discovery, native backend, launcher, IPC, server connection, archive extractor or asset installer. It does not copy package files into an application, generate production signatures or publish runtime assignments. Inspection does not mint catalog revisions. Only the authorized release authority determines asset contents, catalog membership, revision and signing policy.

Recommended CLI operations (design names subject to implementation approval):

| Operation | Purpose | Mutation |
| --- | --- | --- |
| `inspect` | Validate the package against trusted policy and readable revision state, report declared inventory, revision, digest and errors | None to package or committed revision record |
| `list` / `compare` | Show authenticated catalog entries and differences between independently verified packages, within existing limits | None |
| `record` | Explicitly record a fully verified, policy-valid release as the local accepted revision | Revision record only |
| Development-only `initialize` | Create the initial record from a separately authorized synthetic checkpoint and matching fully verified package | New revision record only |
| Development-only `recover` | Demonstrate explicit recovery using an independently supplied, trusted synthetic checkpoint that satisfies the known high-water mark | Revision record only, under recovery contract below |

The tool lists declared entries only; unrelated files have no verified status and are never copied or exposed as approved inventory. It returns results for an immutable staging snapshot supplied by its owner. Checking every declared file is a point-in-time integrity verification; package contents must be reverified for a subsequent use and any actual byte consumer must retain the existing verified-byte read contract. No Phase 5A output grants runtime authorization. Release approval and authenticated server assignment decisions remain external responsibilities.

## 3. Trust boundaries and version policy

- **Authority:** the approved release authority owns manifests, signing keys, revision issuance and authorized catalog policy. An operator or client cannot override a rejected signature, invent a release revision, or use a key obtained from the package as a trust anchor. A local acceptance record represents verified offline release evidence, not server authorization.
- **Policy:** the development tool receives a test-only trusted policy from a directory separate from untrusted packages. It contains a stable catalog stream identifier, pinned test public key, approved initial checkpoint (revision and exact manifest digest), and an externally established minimum allowed checkpoint. The policy is selected by the authorized operator; package metadata cannot select a different namespace or policy. Production policy provisioning and key rotation require a separate security-owner decision.
- **Untrusted data:** package directory contents, manifest/signature, referenced files and user-provided package locations. Require the existing bounded verifier and path protections; reject access to a state root from a package. Use a controlled read-only staging directory for each validation. Do not trust unlisted files.
- **Local state and storage:** protected state directory and lock belong to the offline release-administration identity, outside package folders and game installations. A local state writer must be trusted separately from package authors. Restrictive ACLs, canonical path checks and separate test/production namespaces are required. Windows directory/file ACLs govern access to the records; owners and privileged processes can change access policy. [Microsoft Learn — file security and access rights](https://learn.microsoft.com/en-us/windows/win32/FileIO/file-security-and-access-rights).
- **Security limit:** local persistence detects ordinary delivery rollback against an intact, correctly initialized state record. Corruption checks protect against accidental damage. A privileged actor or restoration of a previously valid whole state directory can defeat a purely local high-water mark. Production therefore requires an independently maintained authoritative minimum/checkpoint and a separately reviewed administrative recovery policy. Do not claim tamper-proof or hardware-backed rollback prevention in Phase 5A.

### Manifest revision policy

Use the existing schema version 1 unchanged, whole-catalog revision range `1..UINT32_MAX`, and the exact SHA-256 digest of the successfully authenticated manifest bytes. The range matches `AssetRegistry::load_verified` and Phase 4 asset versions. A signed empty catalog remains supported as a legitimate catalog containing no assets, with the same revision requirements. Schema version and manifest revision remain distinct from persistent state format version.

For a given stable catalog stream, the effective floor is the greater of the committed local revision and the trusted authority checkpoint revision. Pass it through `Limits::min_manifest_version` to the existing verifier. Retain a trusted digest when the candidate equals an authoritative checkpoint, and require equality with the stored digest whenever the candidate equals the committed revision.

| Candidate | Decision |
| --- | --- |
| Invalid signature, schema, path, bounds, file size or digest | Reject, local revision state unchanged. |
| Revision zero, above supported range, or below effective floor | Reject, no revision truncation or wrap. |
| Revision equals local accepted revision and exact manifest digest matches | Idempotent after full package revalidation. No rewrite required. |
| Revision equals local or authority checkpoint revision but manifest digest differs | Reject as a revision conflict, including a valid signature on different manifest bytes. |
| Higher valid revision, all declared files verified | Eligible for explicit local record advancement. Inspection alone does not advance the floor. |
| Maximum revision already recorded | Revalidation at that revision and digest is possible. Rollover requires a separately authorized namespace/version migration; no automatic reset. |

An authorized re-release of earlier asset contents requires a newly signed higher revision from the authority. No local downgrade exception. The catalog stream identifier remains stable across future key changes; rotating a key cannot authorize resetting its revision history. Phase 5A rejects key identity mismatches. Any production rotation or schema migration must preserve the established high-water mark and receive separate approval.

## 4. Storage format and locations

Recommend a single fixed, versioned binary record for the revision high-water mark. The CLI translates it to structured human-readable output; the record is intended to be written exclusively by the store. Its exact layout is small enough to validate before allocation and avoids duplicate JSON keys and ambiguous numeric encodings. All numeric fields are explicitly little-endian. Proposed state format version 1:

| Field | Size | Contract |
| --- | ---: | --- |
| Record magic | 8 bytes | Fixed identifier for revision records |
| State schema version | 4 bytes | `1` |
| Catalog stream ID | 16 bytes | Policy-assigned opaque identity, stable across revisions |
| Accepted revision | 4 bytes | Nonzero unsigned 32-bit revision |
| Manifest SHA-256 | 32 bytes | Digest of the exact accepted signed manifest bytes |
| Public-key SHA-256 | 32 bytes | Identifier of pinned verification key, for policy binding and audit |
| Record checksum | 32 bytes | SHA-256 of the preceding 96 encoded bytes; accidental-corruption check |
| Total | **128 bytes** | Reject short, long, invalid or unknown-schema records |

Records with invalid values, identity mismatch, unknown schema, malformed content or checksum mismatch are invalid. Store one record per explicitly configured catalog stream; no unbounded per-revision history or state scanning. The record contains no private key, credential or asset content. A valid checksum is an integrity check against accidental corruption, not an authorization proof; trusted directory ownership and external checkpoint evidence remain necessary.

| Environment | Proposed location and rules |
| --- | --- |
| Unit and integration tests | Per-test unique temporary directory containing separate `package`, `policy` and `state` roots. Remove all generated fixtures, including interrupted-write test files. |
| Standalone development administration | Dedicated local NTFS root such as `%LOCALAPPDATA%\UnityCore\OfflineReleaseDev\<catalog-id>\state`, separate from any package. The approved developer identity owns it. Explicitly selected temporary roots are allowed for tests. |
| Future production release state | Candidate `%ProgramData%\UnityCore\ReleaseState\<catalog-id>\` with administrator-provisioned ACLs and an approved least-privilege writer identity. This is a proposal only; Phase 5A builds and tests must not access or create this location. |

Each development state directory has a fixed `revision.state`, a dedicated stable `revision.lock` (never renamed during an operation), and at most one known staging path `revision.pending` managed exclusively under the lock. No automatic creation or overwrite of committed state when it is missing. No root selection via manifest fields, no symlink/reparse-point or untrusted writable directory for the state store, and no state under the package/delivery tree. Validate the expected directory and actual file handles/attributes and verify destination security policy before using them. Enforce local NTFS same-directory operations and a bounded state-file size. A state root inaccessible to the approved identity is a hard failure.

## 5. Atomic persistence, interrupted writes and recovery

### Serialized commit contract

Serialize across both threads and cooperating tool processes, using the dedicated stable lock file and exclusive Windows file lock. Use a bounded nonblocking acquire result (`StateBusy`) and allow the operator to retry, rather than waiting indefinitely. Hold the lock throughout the read/validate/commit transaction. Re-read the latest state and effective floor after acquiring the lock. This prevents stale validations from racing a higher accepted revision. The Windows locking API releases a process's outstanding locks on close/termination, with possible delay, so recovery must retry lock acquisition and never remove another owner's lock. [Microsoft Learn — LockFileEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex).

Proposed write sequence for an explicit `record` operation:

1. Validate trusted policy and state root, acquire the exclusive lock, handle prior interrupted staging, and read the current record. Missing/corrupt/inconsistent committed state blocks normal operation.
2. Verify the package manifest and signature against the effective floor and trusted key, check revision/digest conflict rules, verify every declared file. A read/verification failure does not alter the committed record.
3. For a strictly advancing accepted revision, prepare the complete 128-byte next record in the same protected directory. Create the known staging file exclusively after reconciliation of any prior staging file; use a verified restrictive access policy and full-length writes. Flush the file buffers and verify complete staged bytes. A staged write or flush failure does not replace the current record. [Microsoft Learn — FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers).
4. Replace the committed record with a single same-volume file transition. Candidate implementation is `MoveFileExW` with replacement and write-through semantics, no cross-volume copy or delayed move, using the same verified security context and ACL on the new file. Initialization must use an exclusive, non-replacing transition so an existing record cannot be overwritten inadvertently. [Microsoft Learn — MoveFileExW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexw).
5. Check operation status, re-open the authoritative record and validate exact new values and file security under the lock. Report success only after successful replacement and read-back. Release the lock and emit the structured result. If the replacement or read-back has an ambiguous outcome, report `CommitUncertain`; no success receipt or accepted result is issued until state and candidate have been revalidated on retry.

This is a single-record commit. There is no second catalog pointer or installation to keep synchronized. Use the filesystem replacement as the commit boundary and test interruption at every observable step. The implementation must check all OS return values and treat ambiguous file-system errors conservatively. Do not claim that an arbitrary filesystem, storage controller or power-loss scenario is durable solely because a rename or flush returned success. `ReplaceFileW` is another documented replacement API, but its write-through flag is unsupported; the plan uses the candidate same-volume move with flush and read-back above and requires validation on the specified NTFS environment. [Microsoft Learn — ReplaceFileW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew).

### Recovery and failure policy

| Condition | Required outcome |
| --- | --- |
| Interrupted before record replacement | Prior valid committed record remains authoritative. Incomplete `revision.pending` is uncommitted; under the lock remove/quarantine only this known staging file after validating root and identity. Reverify candidate on retry. |
| Interruption at or after replacement, before acknowledgment | A complete valid current record defines the observed committed revision. Reverify the candidate; equal digest is idempotent and an older revision remains rejected. Never infer acceptance from a staged file. |
| Replacement/read-back error with valid current state | Return an explicit failure or `CommitUncertain` as appropriate. A retry acquires the lock, rereads the current record and repeats package verification. Do not restore an old record automatically. |
| Missing current record during ordinary operation | `StateMissing`; fail closed, no implicit floor of zero. A leftover staging file is insufficient evidence to recreate the record. |
| Invalid, corrupt, or mismatched current record | Reject with `StateCorrupt` or `StatePolicyMismatch`; preserve evidence and block commits. No automatic recovery from backup, checksum-only file or an arbitrary package. |
| Explicit first initialization | Authorized test policy supplies an independent exact initial revision/digest checkpoint. Fully verify the matching signed package. Create a new record only in the approved development state namespace and only when current state is known never to have been initialized. |
| Explicit recovery from lost/corrupt state | Requires an independently trusted authority checkpoint with revision and digest at least as high as the last reliably accepted revision, plus verification of the matching package. The recovery path is separate from normal initialization. If the last high-water mark cannot be established, leave recovery blocked. Never lower it. Test recovery with synthetic policy and fixtures only. |
| Lock contention or permissions denial | Bounded failure; no acceptance and no partial update. Retry only under normal lock acquisition after correcting the issue. |

The operator must distinguish authorized first initialization from a missing record after an established deployment. Phase 5A development fixtures supply that independent evidence. The future production policy must define the authenticated external checkpoint and enrollment/recovery authority before this design can be relied upon for production rollback protection. Copying an old backup over a record, deleting the record to reset the floor, or auto-promoting a pending file are outside the recovery contract.

## 6. Structured diagnostics and administration

Return a stable result with operation, phase (`Policy`, `State`, `Manifest`, `Assets`, `Commit`), outcome, existing verifier status where applicable, catalog stream ID, manifest revision and verified manifest digest when available, effective floor, accepted revision before/after when trustworthy, declared asset count, and first failing asset ID/relative path when available. Do not include secrets, private key blobs, raw asset bytes, user-identifying absolute paths or unbounded untrusted text. Sanitize and bound detail strings and emit JSON with a schema version, plus a concise CLI summary. Existing verifier errors such as `BadSignature`, `BadSchema`, `BadPath`, `Rollback` and `HashMismatch` retain their meaning.

Add distinct offline-tool result codes for policy failures (`PolicyUnavailable`, `PolicyMismatch`, `RevisionConflict`), store failures (`StateMissing`, `StateCorrupt`, `StatePolicyMismatch`, `StateBusy`, `StateIoError`, `CommitUncertain`) and outcomes (`Verified`, `AlreadyRecorded`, `Recorded`). An unsigned or unverifiable package cannot report `Verified`. A package may be accurately described as signature-valid while its rollback/asset verification is incomplete, but the overall result remains failure. Process exit status is zero only for the requested operation's complete success. Define a stable nonzero classification for validation, state/policy and I/O failures in the CLI documentation.

Catalog administration is read-only with respect to package contents: list declared assets with IDs, base model, revision and sizes; compare two verified manifest digests and declared entry changes; report rejected packages and record eligible releases. A signed manifest must remain byte-for-byte unchanged, and the tool cannot edit an accepted entry or issue its own revision. If an owner wants to change an asset, the authorized release authority supplies a new signed catalog revision. Keep audit output bounded by the existing maximum asset count, and retain only the result requested by the caller rather than implementing an unbounded local audit database.

## 7. Proposed file-level implementation plan

The following files are proposed for after approval. Names are suggested, not existing implementations.

| File | Proposed change |
| --- | --- |
| `src/asset_security.h`, `src/asset_security.cpp` | Add a separate additive verification entry point exposing the parsed manifest and SHA-256 of the exact signed byte buffer already read by the existing file verifier. Factor only the existing shared bounded read/verify operation as necessary; retain current public APIs, accepted validation order, error outcomes and limits. Publish new verified results only on complete success. Avoid reopening `manifest.json` to hash it and avoid hashing a reserialized manifest. |
| `src/manifest_revision_store.h`, `src/manifest_revision_store.cpp` | New small offline-only persistence component. Fixed state format, policy binding, guarded root and lock, exact encode/decode, checked atomic commit and explicit interrupted-state/recovery handling. Reuse `Sha256` and existing status conventions where appropriate. |
| `src/asset_package.h`, `src/asset_package.cpp` | New standalone coordinator for trusted development policy, package verification, revision comparison, state transaction and structured results. Reuse `VerifyAllFiles` and existing limits. Keep ownership serialized, separate inspection from commit and pass existing verifier diagnostics through. |
| `tools/asset_package_main.cpp` | Offline development CLI with explicit package and trusted policy/state roots; inspection, review/compare, recording and synthetic bootstrap/recovery. No signing, install or runtime functionality. |
| `tests/manifest_revision_store.cpp` | Deterministic state encoding, corruption, restart, locking and interrupted-I/O recovery tests. Use a narrow test-only fault-injection seam for existing file operations where necessary and real NTFS fixture tests. |
| `tests/asset_package.cpp` | Signed ephemeral fixtures, package validation, policy/revision rules, state commit and diagnostics tests using existing `tests/uc_signing.h`. |
| `CMakeLists.txt` | Add standalone library/CLI and unit targets inside the existing harness option. Link the existing `UnityCoreAssetSecurity` library. Build and test source isolation against both production and existing native targets. |
| `docs/asset-package.md` | Document signed directory format, inspection/recording semantics, diagnostic codes, storage location, development-only initialization and recovery, and the limits of local rollback protection. |

Existing `src/assets.*`, `src/asset_id.h`, Phase 4 components, lifecycle code, native code, IPC, existing manifest example and production target declarations need no functional change. The minimal additive exact-digest verifier API is the only proposed common-security-source extension. The existing verification APIs and calling behavior remain unchanged and new Phase 5A dependencies stay in development-only targets. Verify production exports, generated project inputs and dependencies after implementation. Existing production artifacts must not gain package-tool code, test credentials, state-store dependencies or new runtime behavior.

### Backward compatibility and bounded usage

- Preserve signed manifest schema 1, exact-byte ECDSA/SHA-256 verification and existing file/path limits. No unsigned fallback in Phase 5A. The legacy registry/draft path keeps its accepted existing behavior.
- Validate package revision as a nonzero unsigned 32-bit value before using it as catalog identity. Preserve the verifier's original API and 64-bit floor capability for existing callers.
- Keep default verifier limits of 1 MiB manifest, 256 catalog entries, 8 MiB per declared asset file, 256 MiB declared total, and the existing hard cap and path/depth limits. Policy may tighten these limits; Phase 5A cannot relax them. No arbitrary Phase 4 capacity changes.
- Use the existing per-file bounded buffer and discard verified file buffers after inspection. Retain only bounded parsed metadata, exact manifest digest and the compact revision record. Compare only authenticated metadata and avoid loading all package data simultaneously.
- A new store begins only with explicit authorized enrollment; existing absent state in prior application versions is not an implicit migration. Any future production migration requires an authoritative checkpoint and separate acceptance review. New state schema versions require an explicit, monotonic migration; unknown versions fail closed.

## 8. Deterministic acceptance test matrix

All new tests use temporary package/policy/state roots and ephemeral trusted and nontrusted test keypairs via the existing fixture helpers; no production keys or live assets. Test signed malformed and changed metadata only within synthetic fixture directories. Use deterministic revision/digest comparisons and synchronized contention tests, controlled failure injection at persistence boundaries, and real local NTFS tests. Fixture destruction and explicit cleanup must leave zero newly generated temporary directories, including recovery cases. Process-interruption tests must run only a standalone test child and demonstrate state recovery after restarting it. Actual hardware power-loss assurance remains a separate environment-specific acceptance requirement.

| Area | Cases | Required results |
| --- | --- | --- |
| Signature and schema | Valid schema-1 signed package; unsigned legacy draft; missing signature; invalid or wrong authority key; modified manifest; malformed schema/duplicates | Only valid signed package passes; established verifier errors preserved. Failed candidates leave committed state intact. |
| Referenced files | Missing, changed bytes, wrong length, bounded-size violation, invalid path, file/directory reparse-point rejection, open writer | Existing verifier safely rejects invalid inputs; no partial record advancement. All required cases execute, zero skips. |
| Manifest digest | Exact signed bytes, same revision/different signed bytes; independent verified comparison | Receipt digest matches authenticated byte buffer; same revision/different digest is rejected. No hash from a separate reopened or reserialized manifest. |
| Revision policy | Below floor; equal and identical; equal and conflicting; valid newer; revision 0; `UINT32_MAX`; out-of-range 64-bit revision; signed empty catalog | Correct stable diagnostics; repeat is idempotent, advances never lower floor; maximum revision cannot wrap; catalog limits preserved. |
| Enrollment and identity | Missing state, explicit synthetic enrollment, duplicate enrollment, wrong catalog stream, wrong pinned key, raised trusted minimum | Normal operations cannot silently initialize; explicit approved checkpoint matches; no identity switch resets history. |
| Encoding and corruption | Short/long/truncated record, magic, unknown state version, invalid fields/checksum, wrong stream/key, inaccessible state root | Strict bounded parse, fail closed, no reset or auto-recovery. |
| Storage boundary | State/package overlap, reparse or nonregular state path, denied write, stale staging artifact | Reject unsafe paths, no package mutation, retain safe current state or block. Controlled known staging cleanup only. |
| Atomic write failure | Fail stage creation, short write, flush, replacement, final read-back, insufficient disk | No false success. Prior valid record or fully committed valid new record is recovered; uncertain outcomes are explicit. Missing/corrupt current blocks. |
| Interrupted process | Stop child before replacement and after replacement but before successful receipt, restart and retry | Valid committed record determines floor, no acknowledged decrease, pending data never promoted automatically, revalidation required. |
| Concurrent administration | Two processes contend and attempt different valid revisions, contention and subsequent retry; two independent stream roots | Single-writer transaction, bounded `StateBusy`, re-read before retry, no lost higher committed revision or cross-stream history. |
| Explicit recovery | Missing/corrupt state, trusted same/higher synthetic checkpoint, lower/uncertain checkpoint, mismatched digest | Only independently authorized recovery meeting established floor succeeds. Recovery cannot lower known high-water mark; otherwise remains blocked. |
| Inspect and catalog review | Read-only inspect/list/compare, malformed package, repeated identical operation, structured diagnostics | No mutation of signed package or revision record from review operations; report contains bounded inventory/status and no secrets; correct exit status. |
| Backward compatibility and isolation | Existing verifier/registry API behavior, Phase 4 tests, F01–F08 lifetime regressions, harness-off project and artifacts | Existing 11/11 CTest baseline passes, all 83 prior security cases pass with no skips, new targets pass, production excludes tool/store/test artifacts and retains existing exports and behavior. |

Acceptance requires successful Win32 Release development and harness-disabled production builds, all targeted tests, the complete existing plus new offline CTest suite, no unexpected skips, verified fixture cleanup and documented output/exit code contracts. No native runtime or production acceptance is implied. Power-loss guarantees beyond the tested local NTFS and process-interruption model, key rotation and production external checkpoint custody require independent evidence and separate approval.

## 9. Implementation estimate and owner decisions

| Work package | Complexity / estimated effort |
| --- | --- |
| Additive exact-manifest digest output from existing verifier | Low–medium, 0.5–1 developer day |
| Package inspector, revision policy and development CLI | Medium, 1–2 days |
| Revision store, lock, atomic persistence and conservative recovery | Medium–high, 2–3 days |
| Deterministic fault, concurrency, fixture and compatibility coverage; documentation and builds | Medium, 1–2 days |

Estimated total **4.5–8 developer days** for the expanded standalone scope, assuming the verified MSVC environment and approval of the proposed synthetic policy. This excludes production policy/provisioning, broader storage durability sign-off and Phase 3B.2 work.

Owner decisions requested before implementation:

1. Approve the standalone CLI scope (inspect/list/compare/record plus synthetic enrollment/recovery), single state record and version range policy.
2. Approve development-only state location, stable catalog identity, and a test-only, independently supplied bootstrap/recovery checkpoint. Tests use ephemeral credentials. Production key material and policies remain separate.
3. Confirm the security owner for future authenticated authority checkpoints, production trust/rollback policy and approved administrative recovery; confirm the explicit limitation of local rollback protection against privileged modification or whole-state restoration.
4. Approve the acceptance matrix and independent release review criteria. Production authority, deployment and live integration remain pending their existing approvals.

**GO for Phase 5A standalone implementation once the owner approves these decisions. NO-GO for production trust provisioning, deployment or runtime integration.** Phase 3B.2 remains on HOLD, and no additional compatibility assessment is proposed.

Planning deliverable: this file only. No implementation or tests were modified or executed during planning. Await project owner approval.
