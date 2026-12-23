# UnityCore — Phase 3B.2 independent runtime acceptance report

Date: 2026-12-23. Repository: `D:\unitycore`. Build configuration: Win32 Release.

## Decision

**Independent runtime acceptance: BLOCKED. Phase 3B.2 remains OPEN.** The available test executable is incompatible with the configured host fingerprints, and the required supported lifecycle interface has not been independently established for that executable. No game process was started and no runtime activation or production deployment occurred.

**GO for accepted standalone lifecycle remediation and offline regression evidence. NO-GO for runtime activation and production release.** This verification preserves the prior Phase 4A–4C and F01–F08 acceptance scope.

## Compatibility and acceptance criteria

Reviewed [runtime readiness handover](runtime-readiness-handover.md), the prior [offline acceptance report](../PHASE3B_OFFLINE_REPORT.md), the [native prototype report](../PHASE3B_NATIVE_REPORT.md) and the current lifecycle test coverage.

The previously supplied isolated test executable at `D:\UnityClientTesting\GTA-Clean\gta_sa.exe` was verified through a read-only SHA-256 calculation:

`403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765`

The fingerprint matches the owner's supplied value. Both existing build caches retain configured host fingerprints that differ from this executable. The compatibility checks and configuration were preserved. The owner's reported unmodified single-player baseline remains historical baseline evidence. No independent native lifecycle result is available for this test executable.

## Acceptance results

| Requirement | Executed offline evidence | Actual application-runtime result |
| --- | --- | --- |
| Initialization and notification preservation | PASS, including device-loss and disable notification delivery during initialization | BLOCKED |
| Initialization retry | PASS, failed host-readiness attempt releases owner claim and retains pending notifications through retry | BLOCKED |
| Owner-thread exclusivity | PASS, competing initialization and off-thread owner-only operations rejected in the synthetic host tests | BLOCKED |
| Device loss | PASS, deferred loss reconciles and accepted concurrency regressions pass | BLOCKED |
| Recovery | PASS, reset regression checks preserve pending notifications and disabled routing | BLOCKED |
| Shutdown | PASS, synthetic host exercises idempotence, failed-step retry and resource ownership | BLOCKED |
| F01–F08 preservation | PASS, existing lifecycle regressions and repeated test runs | BLOCKED for independent runtime evidence |
| Default application behavior and resource cleanup | Prior owner-reported unmodified baseline and offline fixture ownership checks available | BLOCKED for integrated runtime evidence |

### Crash and stability findings

The lifecycle regression executable completed 20 consecutive CTest executions without a crash, hang, timeout or assertion failure. That suite includes deterministic concurrency, initialization retry, device-loss/reset, owner-thread and shutdown checks. All 11 subsequently executed offline tests passed. Actual application-runtime stability, callback consistency, device recovery, resource ownership and shutdown remain unobserved. The offline results establish only the standalone and mock-host behavior exercised by the tests.

## Build and full regression results

| Verification | Actual result |
| --- | --- |
| Win32 Release development build (`UNITYCORE_BUILD_HARNESS=ON`) | PASS |
| Win32 Release production build (`UNITYCORE_BUILD_HARNESS=OFF`) | PASS |
| Targeted `UnityCoreNativeLifecycle`, repeat until failure (20 executions) | 20/20 PASS |
| Complete CTest offline suite | 11/11 PASS |
| Security suite internal results | 83 passed, 0 failed, 0 skipped |
| Production artifact target isolation | PASS |

All CTest cases executed successfully: `UnityCoreNativeVisuals`, `UnityCoreNativeLifecycle`, `UnityCoreAssetAssignments`, `UnityCoreAssignmentEvents`, `UnityCoreLifecycle`, `UnityCoreRejectsUnsupportedHost`, `UnityCoreStandalone`, `UnityCoreAssetRegistry`, `UnityCoreNativeAssets`, `UnityCoreOfflineVisuals` and `UnityCoreAssetSecurity`.

The production project and solution exclude the development prototype, standalone development lifecycle source and Phase 4 assignment/event components. The production artifact SHA-256 remains identical to the prior handover:

`0FD602CF51D9243DAA6CE093BD868F51B4F5EFBEA1B6CD97583001893EF98A8A`

The development controller's live integration constant remains false. No changes were made to implementation, build configuration or compatibility profiles during this acceptance review.

### Reproducible offline evidence

Run from `D:\unitycore` in the verified MSVC/CMake environment using the existing configured build directories:

```powershell
cmake --build build --config Release --parallel 4
cmake --build build/phase3b-production --config Release --parallel 4
ctest --test-dir build -C Release -R '^UnityCoreNativeLifecycle$' --repeat until-fail:20 --output-on-failure
ctest --test-dir build -C Release --output-on-failure
```

Final CTest log: `build/Testing/Temporary/LastTest.log`. The log confirms the existing F01–F08 lifecycle regression message and all 83 passing security cases. The preceding repeated lifecycle run completed 20 passes. These commands build and run the existing offline harnesses only.

## Remaining blockers and limitations

- The isolated host executable has a verified fingerprint mismatch with both configured compatibility profiles. It requires a documented supported interface and compatibility evidence for the exact executable supplied.
- A qualified native integration developer and independent reviewer need to establish the supported initialization, lifecycle callback, eligibility consistency, cancellation, device recovery and shutdown ownership contracts. They must provide an approved test arrangement and independently observed acceptance evidence.
- Existing mock-host and synthetic regression results cannot establish real application stability, actual resource cleanup or callback lifetime under runtime conditions. No runtime outcome is accepted in this report.
- Production trust, provenance and rollback policy, workload capacity and release acceptance remain subject to the previously documented handover requirements. The symbolic-link security verification is already closed.

## Files modified and stopping point

Created `docs/phase3b2-runtime-acceptance.md` only. The accepted lifecycle initialization remediation, F01–F08 implementation, other previously accepted source and production isolation remain unchanged.

**Phase 3B.2 remains OPEN, actual runtime acceptance is BLOCKED, and production readiness is NO-GO.** Acceptance work stops here pending approval and the missing supported-interface evidence.
