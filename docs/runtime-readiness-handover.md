# UnityCore — Phase 3B.2 runtime readiness handover

Date: 2026-12-23. Repository: `D:\unitycore`. Configuration reviewed: Win32 Release.

## 1. Decision and verified status

**GO for developer handover, offline regression and isolated test planning.** Phase 4A, 4B and 4C remain accepted within their standalone offline scope. The existing components and the accepted F01–F08 lifecycle fixes are preserved.

**NO-GO for runtime activation or production release. Phase 3B.2 remains OPEN.** A qualified native integration developer must resolve and independently demonstrate the remaining supported-interface, lifecycle and compatibility requirements. The technical and security acceptance gates below remain open.

| Evidence | Status |
| --- | --- |
| Win32 Release development build, harness enabled | PASS, rerun during this handover |
| Win32 Release production build, harness disabled | PASS, rerun during this handover |
| Complete offline CTest suite | 11/11 PASS, rerun after final symbolic-link verification |
| Phase 4A–4C synthetic assignment and event tests | Accepted offline, regression tests passed |
| F01–F08 lifecycle remediation | Prior independent acceptance, lifecycle regression passed |
| Unmodified GTA single-player baseline | PASS, reported by the project owner. No independent runtime repetition was performed here |
| Native runtime compatibility, lifecycle and visual behavior | Untested in this handover, acceptance outstanding |
| Production target and artifact isolation | PASS, verified below |
| Security tests | 83 passed, 0 failed, 0 skipped, final verification complete |

The reported unmodified single-player baseline establishes the owner's reference for application stability and default behavior. It does not establish compatibility of the development prototype. No game was launched, native integration source was changed, or production connection made during this handover.

## 2. Existing reusable implementation

| Component | Established capability and remaining boundary |
| --- | --- |
| `AssetRegistry`, asset ID validation and asset security verification | Existing offline catalog, signed manifest and file integrity checks. Production trust policy remains outstanding. |
| `AssetAssignments` | Bounded session and entity metadata, version and revision consistency, direct-call contracts. No game identity source is supplied. |
| `AssignmentEventCoordinator` | Synthetic event ordering, retirement/removal history, transaction rollback and bounded mock publication. Its existing contract requires a serialized owner and an atomic consumer. |
| Existing offline lifecycle and asset ownership components | Accepted mock-host and offline ownership regressions. The native host contracts and application lifecycle still require independent runtime evidence. |
| Local protocol v1 | Documented local version and liveness negotiation. Authenticated assignment delivery and feature negotiation are outside v1. |
| Development prototype and test fixtures | Built and isolated from the production target. Runtime acceptance and the supported test host contract remain unverified. |

The current capacity decisions remain unchanged: 256 catalog assets, eight concurrent sessions, 64 active assignments and 256 distinct tracked IDs per session. Historical records remain until a successful session close. The Phase 4C acceptance report contains the measured storage sizes and exhaustion behavior.

## 3. Outstanding dependencies and ownership contracts

The following requirements identify the evidence and responsible person needed for a supported implementation review. Existing approved source and documentation are the reference for the developer. Each runtime requirement is open until the evidence is independently reviewed.

| Dependency or contract | Owner | Required evidence |
| --- | --- | --- |
| Supported host and exact configuration | Qualified native integration developer and runtime owner | Record the approved application build, platform, supported extension interfaces, documented versions and compatibility evidence. Reject unsupported configurations. |
| Initialization and lifecycle ownership | Qualified native integration developer | Demonstrate one consistent owner, appropriate initialization readiness, callback lifetime, serialized owner operations and harmless handling of concurrent or invalid calls. The remaining initialization and eligibility-snapshot concurrency concerns from Phase 3B.2 require targeted independent verification. |
| Eligibility and default behavior | Qualified native integration developer | Demonstrate a consistent, read-only eligibility decision through supported interfaces, with default behavior for unsupported or uncertain conditions. Establish the supported scope in writing. |
| Entity identity and assignment provenance | Application developer and security owner | Agree on an authoritative, authorized source of session, identity, generation, version and revision metadata. Demonstrate identity continuity and invalidation on removal, replacement and session end. |
| Asset resource ownership | Qualified native integration developer | Establish who owns prepared resources, individual instances and outstanding operations. Prove consistent failure recovery, bounded resources, cancellation completion and balanced release. |
| Device loss, callback quiescence and shutdown | Qualified native integration developer and runtime owner | Demonstrate normal and interrupted lifecycle handling with no outstanding callbacks or resource ownership after successful shutdown. Any uncertainty must preserve safe default behavior. |
| Event publication and retry | Application developer | Provide evidence of atomic accepted/rejected consumer updates, serialized ownership, explicit session closure, and retry ordering consistent with the existing Phase 4C contract. Resolve epoch and pending-event policy for restarts. |
| Catalog authorization and version policy | Security owner | Approve trust anchors and key custody, immutable validated catalog snapshots, revision policy, persisted rollback floor and authenticated authorized assignment provenance. |
| Workload and capacity | Application owner and release owner | Establish actual catalog size, session concurrency, peak active assignments, distinct-ID churn, session duration and measured resource budget. Approve capacity limits against that evidence. |
| Independent acceptance | QA reviewer and release owner | Record repeatable test evidence for the agreed supported configuration, security tests, compatibility and release/rollback criteria. |

## 4. Build dependencies, supported versions and preparation

### Verified build environment

| Requirement | Current evidence |
| --- | --- |
| UnityCore | CMake project version 0.1.0 |
| Platform | Windows x86, Win32 generator, Release |
| Compiler | MSVC Visual Studio 2022, v143 toolset, compiler 19.44.35230.0 |
| Build system | CMake minimum 3.21, installed 3.31.6-msvc6 and MSBuild 17.14.60 |
| Windows SDK | 10.0.26100.0 in generated projects |
| Language | C++20, Windows resource compiler |
| Libraries | Vendored nlohmann JSON 3.12.0, Windows CNG (`bcrypt`), standard MSVC and Windows C runtime libraries |
| Build configuration | Harness enabled for development tests, harness disabled for the production artifact |

The repository uses an approved exact-host compatibility profile. Both build caches contain a configured SHA-256 value. Compilation establishes configuration validity. The actual host configuration and supported interfaces still require runtime approval. A broadly supported GTA or client version range cannot be inferred from the current offline evidence. The reported single-player baseline has no supplied build/version record in this handover. A qualified developer must record the precise permitted host version and verify it independently. No additional host or extension version is approved here.

Offline build and test commands, run from the repository using the existing build directories:

```powershell
cmake --build build --config Release
cmake --build build/phase3b-production --config Release
ctest --test-dir build -C Release --output-on-failure
ctest --test-dir build -C Release -R '^UnityCoreAssetSecurity$' -V
```

The supplied CMake installations may need to be on PATH, or invoked by their installed absolute path. Confirm the development cache uses `UNITYCORE_BUILD_HARNESS=ON`, the production cache uses `OFF`, and both use `Win32`. The build commands above compile existing targets and run only the offline tests.

### Isolated acceptance environment prerequisites

- A separately approved, licensed non-personal test installation or synthetic supported host environment and independent permission for any subsequent runtime test.
- A reproducible environment inventory with application version, OS, supported interface version, compiler and dependency versions, artifact fingerprints and test-date information.
- A test-only catalog, signed synthetic fixtures and ephemeral test credentials. Production assets, signing keys and credentials stay outside the test environment.
- A clean reference configuration with the owner's reported baseline behavior recorded and reproducible. Independent acceptance must compare outcomes against this reference.
- An isolated test workspace with appropriate write permissions for temporary fixtures, available diagnostic logging and an account authorized to execute the symbolic-link security cases.
- An agreed scope, rollback and stop criteria owned by the qualified developer and independent reviewer. Runtime activation remains disabled pending the outstanding prerequisites and explicit authorization.

## 5. Manual acceptance checklist — pending independent runtime evidence

This is an outcome-based checklist for a separately approved test session. The source of supported runtime functionality and the test method must be agreed before any runtime test. All items below are pending. The project owner's reported unmodified baseline is separate evidence.

| Check | Acceptance evidence |
| --- | --- |
| Application baseline and stability | Repeat approved reference start, ordinary use and normal exit. Record configuration, logs and any crash or hang. Baseline and test behavior meet the agreed stability criteria. |
| Initialization and supported identity | Only the agreed configuration is accepted. Initialization and readiness observations are consistent, including failure and repeated requests. |
| Independent visual assignments | In an approved supported test arrangement, two independent assignment subjects retain their own distinct expected visual results. A separate unassigned subject retains its default appearance. Capture comparative evidence and assignment diagnostics. |
| Removal, replacement and session boundaries | Removing one assignment preserves other independent assignments. Old identity or revision data cannot restore retired state. Session closure and subsequent session creation remain isolated. |
| Unchanged default behavior | Compare against the reference for ordinary appearance and standard application behavior. Unsupported or uncertain inputs retain default behavior. Record differences as failures. |
| Resource ownership and bounds | Record resource counts before and after assignment, removal and cleanup. Confirm capacity limits, no unexpected retention, and consistent handling of failed operations. |
| Interruption and device recovery | Under an approved supported test condition, verify safe behavior through interruption or device loss, consistent recovery and no stale ownership. |
| Normal shutdown | Observe clean return to the normal exit path, no outstanding callback or resource ownership, no hang, no crash and no residue in the approved test workspace apart from expected logs. |
| Repeatability and compatibility | Repeat the agreed supported cases and review results independently. Record every untested state and maintain the documented supported scope. |

Stop on crash, hang, unsupported configuration, unexplained default-behavior change, stale assignment, ownership uncertainty, leak or unsuccessful cleanup. Document observed results and leave the requirement open until the issue is resolved and retested.

## 6. Security verification

Final verification on 2026-12-23 used the existing `UnityCoreAssetSecurity` test, which creates temporary signed fixture data with ephemeral verification keys. The initial handover runs, including an approved run outside the workspace sandbox, reported 81 passed, 0 failed, 2 skipped. On the final authorized local rerun, Windows reported Developer Mode enabled (`AllowDevelopmentWithoutDevLicense=1`), and the same test executed every internal case.

| Previously outstanding test | Expected result | Final result |
| --- | --- | --- |
| File symbolic link with matching hash | Reject the symbolic link as `BadPath` | PASS, executed and returned `BadPath` |
| Directory symbolic link escaping the fixture root | Reject the symbolic link as `BadPath` | PASS, executed and returned `BadPath` |

| Final execution | Result |
| --- | --- |
| Targeted `UnityCoreAssetSecurity` CTest | 1/1 PASS, 83 internal passed, 0 failed, 0 skipped |
| Complete offline CTest regression suite | 11/11 PASS, 83 security internal passed, 0 failed, 0 skipped |
| Fixture cleanup | PASS, zero security fixture directories and zero new regression fixture directories remaining. The new standalone harness fixture was removed. |

The current Windows token still reports no `SeCreateSymbolicLinkPrivilege`. The enabled Developer Mode allowed the existing fixture operations to succeed. No privilege-related blocker remains for these two tests in the verified environment. No operating-system settings, security test source or production verification rules were changed during this verification. Pre-existing build fixtures were preserved, and the temporary fixtures generated by this verification were cleaned up.

**Symbolic-link security verification: CLOSED.** The security owner must still approve production key ownership, provenance and rollback policy before production acceptance.

## 7. Production artifact isolation

Fresh harness-enabled and harness-disabled Win32 Release builds completed successfully. The harness-disabled generated project contains only the production UnityCore target, the asset security library and CMake utility targets. The production project and solution were inspected for Phase 4 assignment/event, native prototype, lifecycle prototype and development target references. No such references were found.

Static inspection of the production artifact `build/phase3b-production/Release/UnityCore.asi` with the installed MSVC binary inspection tool found:

- File size: 213,504 bytes.
- Machine: x86 (PE32).
- Three named exports, matching the production declaration. The development prototype exports are absent.
- Dependencies: Windows Kernel32 and CNG, MSVC 140 runtime and Universal C Runtime API sets. The development libraries are absent from the import list.
- SHA-256 of the inspected build: `0FD602CF51D9243DAA6CE093BD868F51B4F5EFBEA1B6CD97583001893EF98A8A`.

This is static artifact and generated-build evidence. It establishes production target separation for the inspected build. Runtime compatibility and production release acceptance remain separate gates.

## 8. Consolidated release blockers and handover actions

| Order | Action | Responsible owner | Closure condition |
| --- | --- | --- | --- |
| 1 | Confirm supported versions, permitted interface contracts and the isolated test arrangement | Application owner and qualified native integration developer | Documented, independently reviewed compatibility and ownership requirements |
| 2 | Resolve the pending lifecycle consistency and runtime acceptance requirements | Qualified native integration developer and independent QA reviewer | All applicable Phase 3B.2 outcome checks with recorded evidence |
| 3 | Complete production security acceptance | Security owner | All 83 internal security checks passed without skips. Approval of trust, provenance and rollback policies remains outstanding. |
| 4 | Confirm event-source, publication, epoch and capacity requirements | Application developer and owner | Supported interface agreement and workload evidence |
| 5 | Complete integrated acceptance and independent release review | Release owner and QA reviewer | Required compatibility, cleanup, security and regression evidence, artifact isolation, approved rollback and explicit release decision |

These are outstanding gates within the existing work. No additional development phase is required by this handover. **Phase 3B.2 remains OPEN and production remains NO-GO.**

## References

- [Phase 4C acceptance and integration readiness](phase4c-acceptance.md)
- [Offline assignment data model](asset-assignments.md)
- [Synthetic event ordering and ownership contracts](assignment-events.md)
- [Documented local protocol v1](protocol/PROTOCOL.md)
- [Phase 3B offline report](../PHASE3B_OFFLINE_REPORT.md)
- [Phase 3B native prototype report](../PHASE3B_NATIVE_REPORT.md)
