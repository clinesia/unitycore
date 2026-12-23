# UnityCore — Phase 5A.1 implementation report

Date: 2026-12-23. Repository: `D:\unitycore`. Configuration: MSVC Windows Win32 Release.

**Recommendation: GO for standalone Phase 5A.1 acceptance.** Production provisioning, deployment and runtime integration remain NO-GO. Phase 3B.2 remains on HOLD. Phase 5A.2 has not been implemented.

## 1. Implementation summary

Implemented the revision store from the approved [Phase 5A plan](phase5a-implementation-plan.md) as a development-harness-only static library. It owns trusted policy values provided by the development caller and records a local high-water mark for a verified catalog stream. No CLI, catalog administration utility, package installer, launcher dependency, IPC, network delivery or runtime adapter was added.

The new `ManifestRevisionStore` API exposes `read`, `record`, explicit `initialize` and explicit `recover`. Ordinary reads/records reject unavailable, corrupt or mismatched revision state. The caller explicitly supplies a trusted authority checkpoint with revision and exact manifest digest. Initialization is reserved for an independently established first enrollment. Recovery requires a trusted known last accepted record and an authoritative checkpoint at least as high, and is accepted only for missing/corrupt state. No automatic recovery or reset is performed.

The store uses the additive `VerifyManifestFileWithDigest` entry point in the existing security library. It shares the existing bounded manifest/signature file read and verifier and returns the exact authenticated manifest-byte digest without rereading or reserializing the manifest. The previous verification entry point retains its contract. Before recording or idempotently accepting a candidate, the store supplies the effective rollback floor to `Limits::min_manifest_version`, verifies the signature and schema, enforces the nonzero 32-bit revision range, compares equal-revision digests, and calls `VerifyAllFiles` to verify every declared asset. Policy may tighten limits within the existing defaults. Invalid candidates do not advance revision state.

The effective floor is the maximum of the trusted authority checkpoint revision, the existing caller-supplied minimum and the stored accepted revision. The equal-revision digest must agree with the applicable local or authority checkpoint. Verified higher revisions can advance the record. Same-revision, same-digest packages are idempotent after full file revalidation. A same-revision, different-digest manifest is rejected even when validly signed. The catalog identity and pinned key digest bind the record to the trusted policy. Key or stream mismatches fail closed.

## 2. Storage and transaction implementation

The record is exactly 128 bytes, with explicit little-endian numeric encoding:

| Field | Bytes |
| --- | ---: |
| Magic, `UCREV001` | 8 |
| State schema version, 1 | 4 |
| Stable catalog ID | 16 |
| Accepted revision | 4 |
| Exact manifest digest | 32 |
| Pinned public-key digest | 32 |
| SHA-256 checksum of preceding 96 bytes | 32 |

`revision.state` is the single authoritative record. `revision.lock` is stable across replacements. `revision.pending` is the only staging path. The store requires explicitly supplied separate package/state roots, local fixed-drive NTFS, canonical path identity, no reparse-point components, regular single-link state/lock/staging files, and a state-root/file ACL restricting write-capable entries to the development caller identity, SYSTEM and administrators. Unfamiliar ACE types and unsafe locations fail closed. The store uses a nonblocking exclusive lock on the stable file for thread and process serialization. No production directory is provisioned by the component.

Under that lock the store rereads the current state, validates policy and package, writes the full staged record, flushes and reads it back, and uses a checked same-directory replacement with write-through semantics. First enrollment uses a non-replacing move. After replacement the authoritative file is reread and validated before returning `Recorded`. An ambiguous replacement or read-back result returns `CommitUncertain` and no success receipt. The caller can retry under the lock; current state is reread and the candidate reverified. A valid committed record remains authoritative over an interrupted staging file. Recovery never promotes a staging file or automatically restores a lower backup. The known staging file is removed by its verified file handle when safe and appropriate; unsafe staging paths block recording.

Explicit recovery of corrupt state requires the trusted owner to preserve the invalid evidence separately before authorizing recovery. The store verifies the supplied last-known record's identity and known high-water mark and the authority checkpoint, rejects a lower or conflicting checkpoint, and fully verifies the matching recovery package. Normal operations preserve corrupt state for diagnosis. The store does not infer first enrollment from missing state; only an explicitly authorized caller may invoke `initialize`.

The minimal commit observer is a development-only failure/interruption test seam. It can abort a transaction at defined boundaries and is unable to replace policy or verification results.

## 3. Modified file inventory

| File | Change |
| --- | --- |
| `src/asset_security.h` | Additive exact-authenticated-manifest-digest API. |
| `src/asset_security.cpp` | Shared existing manifest/signature read operation and new digest-returning verification entry point, with previous API preserved. |
| `src/manifest_revision_store.h` | Trusted policy, checkpoint, revision record, result and store API. |
| `src/manifest_revision_store.cpp` | Strict fixed record, policy, path/ACL validation, lock, verification, checked persistence and recovery. |
| `tests/manifest_revision_store.cpp` | Deterministic development fixture tests, real Windows locking/file operations and interrupted child-process tests. |
| `CMakeLists.txt` | Harness-enabled store library and CTest executable, linking the existing verifier. Windows security API dependency is confined to the development-only store/test targets. |
| `docs/phase5a1-implementation-report.md` | This report. |

Accepted registry, Phase 4 assignment components, native lifecycle, integration, IPC and compatibility-profile implementation files were preserved. Existing security tests and signing helper source were preserved.

## 4. Verification results and reproducible evidence

| Check | Actual result |
| --- | --- |
| Win32 Release development build, harness enabled | PASS |
| Win32 Release production build, harness disabled | PASS |
| Targeted `UnityCoreManifestRevisionStore` | 5/5 consecutive executions PASS |
| Complete offline CTest regression | **12/12 PASS** (11 existing plus new revision store suite) |
| Existing security internal tests | **83 passed, 0 failed, 0 skipped** |
| F01–F08 and Phase 4 offline regression | PASS |
| New revision and security temporary fixture cleanup | PASS, zero `uc-revision-*` test directories and zero `ucsec_*` directories remaining; new standalone harness fixture also removed |
| Production target and artifact isolation | PASS |

New test coverage includes:

- Exact manifest digest, correct checkpoint enrollment, stable persisted identity, identical-revision revalidation, conflicting signed bytes, rollback and caller/authority floor enforcement, invalid/newer signatures and asset-file failures, zero and out-of-range revisions and highest-revision handling.
- Wrong catalog/key policy, attempted limit relaxation, truncated/overlength/checksum/unknown-schema corruption, preservation of corrupt evidence, explicit trusted recovery, denied downgrade and denied recovery through healthy state.
- Package/state overlap, restrictive ACL validation, hard-link and state/staging reparse-point rejection.
- Fault seams before write, after write, after flush, before replacement and after replacement. No false commit receipt and successful controlled revalidation after uncertain replacement. Interrupted enrollment requires explicit recovery.
- Deterministically synchronized competing threads, independent process lock contention, re-read on retry, independent catalog streams, and child termination before and after replacement followed by normal restart and verified revision enforcement. The child processes are standalone test executables only.

From the repository with the verified CMake/MSVC environment and existing Win32 build caches:

```powershell
cmake --build build --config Release --parallel 4
cmake --build build/phase3b-production --config Release --parallel 4
ctest --test-dir build -C Release -R '^UnityCoreManifestRevisionStore$' --repeat until-fail:5 --output-on-failure
ctest --test-dir build -C Release --output-on-failure
```

The final `build/Testing/Temporary/LastTest.log` records the new revision persistence, rollback, concurrency and recovery suite passing, the F01–F08 regression message and `83 passed, 0 failed, 0 skipped` for security. Both build commands completed successfully. All new fixtures were isolated and used ephemeral test keys.

## 5. Production isolation

The harness-disabled generated project/solution contain only UnityCore, the existing asset security library and CMake utility projects. They contain no revision store, revision test, assignment-event or native prototype references. Static binary inspection confirmed the production `UnityCore.asi` remains 213,504 bytes, x86/PE32, with the same three declared exports and the same imported dependency set as the runtime handover. No additional production library dependency was introduced.

The production artifact was rebuilt after the additive common verifier source change and now has SHA-256 `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5`, differing from the previously recorded artifact. This is the fingerprint of the inspected build, not a claim of binary identity with the earlier build. Production never calls the new revision store or applies its policy. No game installation, configuration or production state directory was modified.

## 6. Remaining security and operational limitations

- The record checksum detects accidental corruption and is unauthenticated local metadata. A privileged writer, the trusted caller itself, or an older complete state snapshot can defeat purely local rollback tracking. Production requires independently maintained authenticated authoritative checkpoints, approved trust and recovery policy, and appropriate storage ownership. The store treats policy and known recovery evidence supplied by its trusted caller as authoritative; it cannot independently establish their provenance or decide whether a missing record represents first enrollment.
- The transaction and process interruption tests cover the specified local NTFS environment, controlled error boundaries and process termination. Physical power loss, arbitrary filesystem/storage-controller behavior, and actual disk exhaustion were not experimentally tested. The tool checks full writes, flush, replacement and read-back and reports uncertain commits conservatively. Storage hardware durability and production recovery procedures require separate acceptance.
- The caller must supply controlled immutable staging for the duration of verification and an authorized isolated state root; package checks verify the exact bytes read at the time. A later consumer must continue to use the existing verified-byte interface or revalidate its input. No package installation, runtime publication or persistent trusted package copy is created here.
- Key rotation, production trust provisioning, catalog administration/CLI and further release assurance features remain outside Phase 5A.1. No production keys were generated or accessed. The new store is compiled only with the development harness option.

## 7. Acceptance decision

**GO for standalone Phase 5A.1 acceptance:** versioned local persistence, monotonic revision enforcement, exact manifest conflict detection, explicit initialization and recovery, failure handling, thread/process serialization and existing verifier integration pass the executed offline tests. Production assurance remains NO-GO pending the external trust, checkpoint and operational requirements described above. Phase 3B.2 remains on HOLD and runtime activation remains disabled.

Work stops after Phase 5A.1. Await project owner approval before Phase 5A.2 or any further implementation.
