# Phase 4C acceptance and integration readiness

Verification date: 2026-12-23. Configuration: MSVC Visual Studio 2022, Win32 Release.

## 1. Decision

**Phase 4C — GO for standalone offline acceptance.** The event coordinator and the Phase 4B direct-call manager satisfy their current documented synthetic-event contracts. Phase 4A and 4B remain accepted within their offline scope.

**Production readiness — NO-GO. Phase 3B.2 remains OPEN.** The existing runtime acceptance requirements still require independent evidence. Runtime activation remains disabled.

## 2. Verification and changes

| Requirement | Result |
| --- | --- |
| Duplicate, delayed and out-of-order event handling | PASS |
| Removal and retirement delivered before assignment | PASS |
| Generation, revision and maximum-value boundaries | PASS |
| Mock publication rollback, including full capacity | PASS |
| Session closure, reconnection and isolation | PASS |
| Active and historical capacity exhaustion and recovery | PASS |
| Phase 4B direct-call behavior | PASS |
| Development-only assignment target isolation | PASS |

No confirmed implementation defect was found within the documented offline contracts. The acceptance review added regression coverage for a failed active-generation replacement and failed assignment removal at active capacity, publication failure when recording the last available entity history slot, failed closure of an empty but history-full session, isolation of an independent session, and maximum entity ID, generation, revision and open-request values. The test also reports compiled object sizes.

The transaction guarantee depends on the consumer's documented atomic publication contract. A rejected publication restores the prior manager state and leaves the request eligible for retry. For a failed open, the allocated session ID remains consumed as documented. The event source owner must retry failed ordering-dependent operations before forwarding dependent events. An explicit successful close releases history and invalidates pending events in that session.

Files changed during this acceptance review:

- `tests/assignment_events.cpp` — additional boundary regressions and storage-size measurements.
- `docs/phase4c-acceptance.md` — this completion report.

Assignment implementation, native integration, accepted F01–F08 lifecycle implementation files and CMake target declarations were preserved during this review.

## 3. Actual build and regression results

| Check | Result |
| --- | --- |
| Win32 Release development build, harness enabled | PASS |
| Win32 Release production build, harness disabled | PASS |
| Targeted `UnityCoreAssetAssignments` and `UnityCoreAssignmentEvents` | 2/2 PASS |
| Complete offline CTest suite | 11/11 PASS |
| Security test internal cases | 81 passed, 0 failed, 2 skipped |
| Production target source and project exclusion | PASS |

CTest results: `UnityCoreNativeVisuals`, `UnityCoreNativeLifecycle`, `UnityCoreAssetAssignments`, `UnityCoreAssignmentEvents`, `UnityCoreLifecycle`, `UnityCoreRejectsUnsupportedHost`, `UnityCoreStandalone`, `UnityCoreAssetRegistry`, `UnityCoreNativeAssets`, `UnityCoreOfflineVisuals` and `UnityCoreAssetSecurity` all passed. The extended 40-session synthetic simulation is included in the event test.

The security test skipped two internal cases because symlink creation requires Windows privilege or developer mode: a file symlink with matching hash and a directory symlink escaping the root. These cases remain open for production security acceptance. The production build generated only the UnityCore and asset security projects plus CMake utility projects. Inspection of the generated production, development ASI and native prototype projects found no Phase 4 assignment source or library references.

## 4. Capacity assessment

Compiled `sizeof` measurements from the Win32 Release event test:

| Object | Bytes |
| --- | ---: |
| AssetAssignments manager | 84,112 |
| AssignmentEventCoordinator (includes manager) | 84,128 |
| SnapshotAssignment | 96 |
| SessionSnapshot (64 entries) | 6,160 |
| MockConsumer (eight snapshot slots) | 49,296 |
| AssignmentEvent | 56 |

A coordinator plus the test mock consumer occupies 133,424 bytes (approximately 130.3 KiB of fixed object storage). A mutation also uses a temporary copy of the affected session and a snapshot. The Win32 field layout gives approximately 8,208 bytes for one session copy and 6,160 bytes for the snapshot, or about 14 KiB of additional temporary values. Actual peak stack usage, allocator overhead outside these objects and runtime asset memory are excluded from those figures. The fixed storage is allocated regardless of occupancy.

| Limit | Assessment and exhaustion recovery |
| --- | --- |
| 256 unique catalog assets | Appropriate for the bounded offline catalog and aligned with the existing security manifest default. An oversized catalog is rejected atomically. Actual asset catalog demand remains unmeasured. |
| 8 concurrent sessions | Supports the tested isolated sessions. A ninth open is rejected and can retry after a successful close. The intended number of concurrently active sessions needs a documented workload requirement. |
| 64 active assignments per session | Appropriate for the accepted synthetic fixture and consistent with the existing offline visual capacity. The aggregate ceiling is 512 across eight sessions. Remove or retire an assignment to free active capacity. A higher generation of an active ID can replace it at capacity. |
| 256 tracked IDs per session | The principal long-session constraint. The limit counts every distinct ID observed during a session, including absence-only and retired records. Active removal does not release history. A 257th distinct ID is rejected even if active count is zero. Existing IDs remain reusable at higher generations. Session close releases the complete history table. |

The current limits are sufficient for the verified offline milestone. Production suitability requires measured peak asset counts, simultaneous assignments, concurrent sessions, distinct-ID churn and session duration. For example, after 256 distinct IDs, a session seeing ten new IDs per minute reaches history capacity in about 26 minutes from empty regardless of active count. Retain generation and revision history until its owning session can be closed safely. No capacity increase or history eviction is recommended without a workload and consistency requirement.

## 5. Reusable components and remaining dependencies

| Existing component | Accepted offline scope or unresolved dependency |
| --- | --- |
| `AssetRegistry`, asset ID validation and asset security verification | Existing catalog and verification functionality. Production ownership, approved verification key, immutable manifest policy and persisted rollback floor remain unresolved. |
| `AssetAssignments` | Fixed-capacity session/entity metadata and direct-call contracts, accepted. The approved source of catalog, identity and revision values remains to be established externally. |
| `AssignmentEventCoordinator` | Synthetic event ordering, diagnostics and atomic mock publication, accepted. An approved event source must define session boundaries, ordering guarantees and retry ownership. |
| Local protocol v1 | Existing documented liveness and version negotiation. Assignment delivery, authenticated session binding and feature negotiation remain outside the current protocol. |
| Existing lifecycle and asset ownership components | Prior offline verification remains accepted. Independent runtime lifecycle, compatibility and ownership evidence remains outstanding under Phase 3B.2. |

The existing mock consumer contract requires a complete atomic snapshot replacement, including consistent failure behavior, owner serialization and explicit close. A supported future consumer would need to satisfy that contract or have its behavior separately reviewed. Process restart, external pending events and catalog changes require an agreed session epoch and ownership policy. No persistent event history or transport is provided by the current component.

## 6. Remaining production blockers and human responsibilities

- The application owner must specify and measure expected catalog size, session lifetime, peak concurrency, ID churn, retry policy and memory budget. Accept the capacity limits or approve evidence-based requirements before any change.
- The responsible application developers must establish supported interface documentation, ownership and compatibility requirements. Existing offline components alone cannot establish live session identity, publication semantics or authenticated event provenance.
- The security owner must approve verification and rollback policies, establish authenticated authorized assignment provenance and complete the two skipped security checks in an appropriate controlled environment.
- The runtime owner and independent reviewer must satisfy the outstanding Phase 3B.2 acceptance requirements documented in the existing phase reports, including supported host compatibility, owner-thread initialization, callback lifetime, device-loss recovery, shutdown quiescence, resource ownership and safe fallback. Earlier offline passes do not close this requirement.
- The release owner must independently sign off on compatibility, security, failure recovery, build isolation and release/rollback criteria. Production deployment remains blocked until those checks and the outstanding runtime acceptance are complete.

## 7. Minimum remaining milestones

1. Accept Phase 4C in its standalone offline scope, retain the existing capacity limits and document the intended workload and interface ownership requirements.
2. Resolve the outstanding Phase 3B.2 independent runtime acceptance and production security acceptance under separate authorization, using supported interfaces and approved testing arrangements.
3. Complete the authorized integration and release acceptance review once the interface, security, capacity and runtime evidence are available. Production approval depends on these results and an explicit release decision.

These are completion gates for the existing work. No additional development phase, speculative binding, mock layer or live activation is introduced by this report.

Repository references: [offline assignment model](asset-assignments.md), [synthetic event contracts](assignment-events.md), [protocol v1](protocol/PROTOCOL.md), [Phase 3B offline report](../PHASE3B_OFFLINE_REPORT.md) and [Phase 3B native report](../PHASE3B_NATIVE_REPORT.md).
