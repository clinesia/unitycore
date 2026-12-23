# UnityCore — Phase 5A.2 offline asset package validator and catalog administration

Verification date: 2026-12-23. Configuration: MSVC Win32 Release.

**Recommendation: GO for standalone Phase 5A.2 acceptance.** Phase 5A.1 remains accepted, Phase 3B.2 is on HOLD, and production readiness remains NO-GO. Phase 5A.3 has not been implemented.

## 1. Implementation summary

Implemented `UnityCoreAssetPackage.exe`, a development-harness-only command-line tool with a reusable offline administration library. The tool uses the existing signed manifest parser, ECDSA verification, SHA-256 digest and declared-asset checks through the accepted Phase 5A.1 revision store. It does not introduce another package parser or trust the candidate's own key. Policy, state and package roots must be independently supplied, protected where required, local, canonical and disjoint.

The revision store now exposes read-only `inspect` under its existing lock, with the exact verified manifest metadata returned only after the entire declared catalog passes the existing signature, rollback, conflict and file checks. The inspection path opens the existing lock only and never initializes state, writes a committed revision, clears an interrupted staging artifact or changes the package. Missing state remains a failure. The explicit state-changing operations reuse the accepted `record`, `initialize` and `recover` transactions. The persisted format and rollback/recovery rules are preserved.

Administration operations list declared assets and compare two independently verified catalogs by asset ID and signed metadata. Compare requires matching observed accepted revision state and rejects conflicting authenticated manifests at the same revision. Local comparison and recording do not grant assignment authorization, issue revisions, sign assets, edit manifests or install assets. The authorized server/release authority remains the source of catalog content, revision and trust policy.

The tool reads a protected, bounded development-policy file with a strict schema, duplicate-key rejection, explicit initialization permission and optional independent recovery checkpoint. It rejects overlapping or unsafe roots, and policy contained in a candidate package is never used. Diagnostic output is JSON with stable status, stage and exit code, existing verifier reason, bounded detail where available, accepted checkpoint information and relevant catalog metadata. The stored record remains authoritative; inspection output is a snapshot of verification evidence rather than a runtime permission or release decision.

## 2. Modified file inventory

| File | Change |
| --- | --- |
| `src/manifest_revision_store.h` and `.cpp` | Add read-only verification and protected development-policy file reading, bounded verification diagnostics. Existing record/enrollment/recovery semantics retained. |
| `src/asset_package.h`, `src/asset_package.cpp` | Standalone policy parser, administration operations, comparison, result and exit-code mapping. |
| `tools/asset_package_main.cpp` | CLI argument dispatch, JSON stdout and process exit codes. |
| `tests/asset_package.cpp` | Deterministic positive and negative tests with signed synthetic fixtures and actual CLI subprocess execution. |
| `CMakeLists.txt` | Development-harness-only administration library, CLI and test target. |
| `docs/asset-package.md` | CLI usage, policy schema and operational limitations. |
| `docs/phase5a2-implementation-report.md` | This report. |

The accepted asset security verifier, asset registry, existing Phase 5A.1 persistence tests, Phase 4 assignment components, native integration, lifecycle remediation and production target declarations were preserved.

## 3. Usage and diagnostic contract

See [offline asset package administration usage](asset-package.md) for policy format, examples and the development-only initialization and recovery contract. The artifact is `build/Release/UnityCoreAssetPackage.exe`.

| Exit | Meaning |
| --- | --- |
| 0 | Complete requested operation succeeded |
| 2 | Invalid CLI usage |
| 3 | Manifest, signature, integrity, revision or conflict rejection |
| 4 | Policy, state, ownership or recovery rejection |
| 5 | Storage I/O, contention, ambiguous commit or operational failure |

For the default or explicit `inspect` operation, code 0 means read-only verification succeeded against the observed trusted floor. It does not mean a revision was recorded. For `record`, `initialize` and `recover`, code 0 means `Recorded` or `AlreadyRecorded`. Successful `list` reports declared inventory and `compare` reports added, removed and changed IDs. Only listed manifest assets are verified; unrelated files are outside the approved inventory.

## 4. Reproducible verification

| Check | Actual result |
| --- | --- |
| Win32 Release development build | PASS |
| Win32 Release production build | PASS |
| Phase 5A.1 revision store regression | 3/3 consecutive targeted executions PASS |
| Phase 5A.2 validator and CLI regression | 3/3 consecutive targeted executions PASS |
| Complete offline CTest suite | **13/13 PASS** |
| Existing security cases | **83 passed, 0 failed, 0 skipped** |
| Temporary fixture cleanup | PASS, zero new package, revision or security fixture directories remaining; new standalone test fixture removed |
| Production artifact isolation | PASS |

The new tests exercise read-only default CLI behavior, no implicit enrollment, trusted initialization, inspection/list/compare, explicit recording, same-revision conflict, duplicate/idempotent record, rollback, invalid/missing signatures, modified/missing declared files, unchanged committed bytes on rejection, malformed and duplicate policy keys, overlapping package/policy roots, interrupted staging preservation, corrupt-state rejection, explicitly authorized recovery, error exit codes and the actual CLI using test-only protected directories and ephemeral signing fixtures. Existing persistence tests continue to exercise process interruption, concurrent access and explicit recovery. No production keys, game installation or external service was used.

Run from the repository with the existing Win32 Release build caches and installed CMake:

```powershell
cmake --build build --config Release --parallel 4
cmake --build build/phase3b-production --config Release --parallel 4
ctest --test-dir build -C Release -R '^UnityCoreAssetPackage$|^UnityCoreManifestRevisionStore$' --repeat until-fail:3 --output-on-failure
ctest --test-dir build -C Release --output-on-failure
```

The final CTest execution log is `build/Testing/Temporary/LastTest.log`. It records the package administration and CLI test result, revision persistence test result and the security suite's `83 passed, 0 failed, 0 skipped` result.

Generated production project and solution exclude the package CLI, administration library, revision store and new tests. Existing development ASI and native prototype projects also exclude them. The harness-disabled `UnityCore.asi` SHA-256 remains identical to the Phase 5A.1 inspected artifact:

`CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5`

## 5. Remaining operational and security limitations

- The trusted development operator must independently establish policy provenance, initial enrollment authorization and any recovery checkpoint. File ACL checks and local persistent revision state protect ordinary rollback in the trusted environment; privileged modification or whole-state restoration can defeat local history. Production requires approved external checkpoints and trust custody.
- Inspection is a point-in-time verification of an isolated, immutable staging input. It does not pin the directory contents for later use. A subsequent `record` performs fresh verification within its own transaction; a future byte consumer must use the existing verified-byte interface. Comparison uses two read-only transactions and rejects an observed change in the accepted state between them.
- The existing state lock must be present for read-only verification. The tool never creates it during inspection; missing lock/state requires manual investigation and the authorized enrollment/recovery policy. Read-only verification does not remove ordinary interrupted staging data; unsafe staging paths are rejected.
- The development policy uses existing default security limits, explicit schema 1 and pinned public key. It is supplied out of band by the authorized owner. Production policy deployment, key rotation, externally authenticated recovery and power-loss assurance remain open. No private key is accepted by the CLI. There is no package extraction, installer, network delivery or launcher dependency.

**GO for standalone Phase 5A.2 acceptance.** Phase 5A.3 and production trust provisioning remain pending separate approval. Phase 3B.2 remains on HOLD, runtime activation remains disabled, and work stops here awaiting project owner approval.
