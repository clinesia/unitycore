# UnityCore — Phase 5A.3 security and offline release assurance

Verification date: 2026-12-23. Configuration: MSVC Windows Win32 Release.

**Recommendation: GO for standalone Phase 5A.3 acceptance.** Phase 5A.1 and Phase 5A.2 remain accepted. Phase 3B.2 remains on HOLD and production readiness remains NO-GO. Runtime activation remains disabled.

## 1. Scope and implementation summary

Reviewed the accepted [Phase 5A implementation plan](phase5a-implementation-plan.md), [Phase 5A.1 report](phase5a1-implementation-report.md), [Phase 5A.2 report](phase5a2-implementation-report.md), [asset package tool documentation](asset-package.md), and [runtime readiness handover](runtime-readiness-handover.md). Review was limited to offline catalog verification, policy handling, persistent revision state, CLI outcomes and release assurance.

The existing signed manifest verifier, bounded file-integrity checks, trusted catalog/key policy, monotonic revision rules, persistence encoding, initialization/recovery authority and storage locking remain the basis of the implementation. New coverage uses synthetic temporary packages and ephemeral test signing keys. No production key provisioning, runtime interface, executable compatibility change, delivery integration or launcher dependency was introduced.

## 2. Confirmed findings and remediation

| Finding | Remediation and verification |
| --- | --- |
| CLI could return exit code zero when its output destination closed before its JSON diagnostic was delivered. | A new subprocess regression with a closed output destination failed against the previous implementation. The CLI now explicitly flushes stdout and returns code 5 on output failure. The regression passes for both inspection and recording. |
| Idempotent recording reported a different diagnostic phase from a successful new recording. | Both successful record outcomes now report the `Commit` phase. Verified on retry after a lost receipt. |
| Real filesystem replacement failure and staging contention warranted direct coverage in addition to the existing injected failures. | Added tests using ordinary isolated file handles that temporarily prevent the store from completing a replacement or removing a stage. They verify conservative failure, preserved prior committed bytes and successful revalidation on retry. The existing transaction sequencing and recovery implementation passed those tests. |
| Release validation boundary coverage required additional evidence. | Added cases for untrusted signing authority, oversized and incorrectly typed policy, stable diagnostic output, exact manifest receipt digest, missing state lock, signed empty catalog and revision consistency after catalog removal. Existing verification and rollback controls passed without changes. |

An output failure can occur after an explicit recording transaction has committed. The CLI now returns a nonzero result for the failed receipt, and `record` retried with the same authenticated package returns `AlreadyRecorded` when the commit is present. This behavior and its operational limitation are documented in the usage guide. An inspection output failure does not modify the committed record.

## 3. Changed files

| File | Change |
| --- | --- |
| `tools/asset_package_main.cpp` | Checked JSON output delivery and output-failure exit code. |
| `src/manifest_revision_store.cpp` | Consistent diagnostic phase for an idempotent successful commit. |
| `tests/asset_package.cpp` | Targeted deterministic policy, signer, receipt, read-only, catalog and rollback regressions. |
| `tests/manifest_revision_store.cpp` | Real filesystem sharing-failure and interrupted-stage retry regressions. |
| `docs/asset-package.md` | Clarified receipt failure, idempotent retry and diagnostic phase. |
| `docs/phase5a3-implementation-report.md` | This report. |

Existing manifest/signature verifier, persistent record format, trust model, build target declarations, accepted Phase 1–5A.2 behavior, F01–F08 lifecycle implementation, native integration and host compatibility profiles were preserved. Pre-existing work was preserved. No source files outside the offline release assurance scope were edited.

## 4. Actual verification and reproducible evidence

| Acceptance gate | Actual result |
| --- | --- |
| Win32 Release development build | PASS |
| Win32 Release production build | PASS |
| Targeted `UnityCoreManifestRevisionStore` | 5/5 consecutive executions PASS |
| Targeted `UnityCoreAssetPackage` | 5/5 consecutive executions PASS |
| Complete existing CTest registration with new regression cases | **13/13 PASS** |
| Existing security suite internal results | **83 passed, 0 failed, 0 skipped** |
| Accepted lifecycle and Phase 4 regression coverage | PASS |
| Production artifact isolation | PASS |
| Temporary fixture cleanup | PASS, zero `uc-package-*`, `uc-revision-*` and `ucsec_*` directories remaining; new standalone fixture removed |

The new cases are within the two existing CTest executables. No additional test target or unrelated test framework was needed. The existing 83 security cases executed without skips. The original CLI receipt failure was reproduced before the fix, and the final suite passed afterward.

Reproduction commands in the existing configured Win32 build environment:

```powershell
cmake --build build --config Release --parallel 4
cmake --build build/phase3b-production --config Release --parallel 4
ctest --test-dir build -C Release -R '^UnityCoreAssetPackage$|^UnityCoreManifestRevisionStore$' --repeat until-fail:5 --output-on-failure
ctest --test-dir build -C Release --output-on-failure
```

Final CTest evidence is in `build/Testing/Temporary/LastTest.log`. It reports the package administration and CLI tests passed, the manifest revision persistence suite passed, the F01–F08 lifecycle regression passed, and `83 passed, 0 failed, 0 skipped` for the security suite.

## 5. Production artifact verification

Both build configurations were rebuilt. The harness-disabled production build generated only the existing UnityCore, asset security and CMake utility projects. Inspection of the generated production project/solution found no revision store, package CLI, administration library or development prototype references. The offline administration/tool code is also excluded from the development ASI and native prototype projects.

| Artifact fingerprint | SHA-256 |
| --- | --- |
| Previously accepted Phase 5A.2 `UnityCore.asi` | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |
| Inspected Phase 5A.3 `UnityCore.asi` | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |

**Exact fingerprint match.** Static inspection of `build/phase3b-production/Release/UnityCore.asi` confirmed x86 PE32, the same three named exports (`InitializeASI`, `UnityCoreShutdown`, `UnityCoreStatus`), and the existing Windows/CNG and MSVC runtime dependency set. No new production dependency or source reference was found. Runtime activation remains disabled; a matching compiled artifact is offline release-isolation evidence, not independent application-runtime acceptance.

## 6. Remaining blockers and limitations

- Local rollback protection depends on trusted policy, protected state and independently maintained authoritative checkpoints. A privileged actor, an untrusted operator, or restoration of an older complete state snapshot can defeat a purely local revision history. Production trust anchors, key custody, authenticated provenance, checkpoint retention and administrative recovery policy still require security owner approval.
- The real NTFS sharing-failure regressions supplement controlled fault injection and process interruption. Physical power-loss behavior, actual storage exhaustion and production storage durability require separate environment-specific evidence. An uncertain commit or lost receipt requires revalidation and retry of the same authenticated package. The record is not automatically lowered or reset.
- Verification is point-in-time evidence for controlled immutable staging data. The package tool cannot grant runtime authorization, and a future consumer must verify the actual file bytes used. No package installation or delivery is provided.
- Phase 3B.2 remains on HOLD under the existing project-owner compatibility and supported-interface dependencies. No compatibility reassessment or runtime validation was performed.

## 7. Recommendation and next roadmap item

**GO for standalone Phase 5A.3 acceptance, closing the planned offline Phase 5A work. NO-GO for production deployment, production key provisioning or native runtime activation.** All required offline acceptance gates passed. Further work requires project owner approval.

The next independent roadmap item is offline protocol v1 conformance and clarification of the documented event/authorization contract, initially limited to planning and synthetic local fixtures. The protocol documentation establishes local liveness/version negotiation, with authenticated assignment delivery and feature negotiation still outstanding. Review the existing [`docs/protocol/PROTOCOL.md`](protocol/PROTOCOL.md) before proposing changes. Any actual delivery or production integration remains separately gated. Production security owner approval of authoritative trust and recovery policy is also outstanding. This report does not start either next item.

Stop after Phase 5A.3 and await project owner approval.
