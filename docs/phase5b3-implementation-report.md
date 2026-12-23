# UnityCore — Phase 5B.3 offline protocol implementation

Date — 2026-12-23. Repository — `D:\unitycore`.

**GO for standalone offline Phase 5B.3 acceptance. NO-GO for production integration or runtime acceptance.** Phase 3B.2 remains on HOLD. Runtime activation remains disabled.

## 1. Implemented contracts

The development harness implements the approved [Phase 5B.2 contract, section 15](phase5b2-protocol-contract.md). The binary v2 codec and reference transcript operate on bounded synthetic inputs. The existing [v1 protocol](protocol/PROTOCOL.md), [assignment manager](asset-assignments.md), [event coordinator](assignment-events.md), signature verification and [revision store](phase5a1-implementation-report.md) retain their accepted contracts.

| Component | Implemented behavior |
| --- | --- |
| Local link | Bounded v2 header/body decoding, capability intersection, independent directional sequences, heartbeat ordering, close notification and explicit single v1 fallback. A subsequent probe after downgrade requires synthetic evidence of a new launcher or elapsed backoff. |
| Logical asset channel | All 13 documented kinds, bounded exact bodies, direction, sequence, capability and session checks, fixed error diagnostics and synthetic timeout/close events. No message contains paths, asset bytes or executable content. |
| Authentication | Required P-256 proof verified using the existing security component, with pinned server public key, catalog scope, distinct catalog signer identity, both nonces, issued asset session, catalog identity/revision/digest and granted capabilities bound into the signed transcript. |
| Catalog | Read-only inspection of a locally enrolled signed package. Existing signature, asset size/hash, path and rollback checks run before the catalog is copied. The harness additionally requires the exact recorded revision and digest. Mismatch degrades to stock or fails authentication when outside the trusted key's scope. Catalog change invalidates the adapter. |
| Assignment adapter | Translates validated server assign/remove/retire messages into the accepted coordinator. Generation, revision, absence watermarks, duplicate/stale handling, session isolation and atomic mock publication reuse 4C. |
| Reconciliation | Exactly one full initial snapshot per session, 0–64 distinct active subjects, matching begin/end counts and no incremental assignments/removals outside the specified order. The mock visibility gate remains stock until reconciliation succeeds. |
| Cleanup and fallback | Immediate stock gate on terminal conditions; retryable close publication with explicit pending-cleanup diagnostic. A fresh link and asset session require new identities, clean manager history and new snapshot. Entity-scoped rejection leaves the coordinator transaction unchanged. |
| Resources | 288-byte maximum link frame, 256-byte logical asset message, one asset session per fixture, existing 256 catalog assets / 64 active assignments / 256 historical entity IDs per manager session. Fixture-only freshness and synthetic message budget bounds described below. |

The reference expects the synthetic owner to serialize calls, supply correct directions and retain the session object across reconnects. It exposes mock metadata visibility and diagnostic results. The synthetic owner explicitly advances fixture windows, triggers timeout or link-loss events, and retries failed cleanup. It supplies ephemeral test identities and keys.

The implementation uses conservative stock fallback during reconciliation and immediately after session loss. For a rejected operation requiring entity stock fallback, the adapter suppresses visibility of the affected active identity without rewriting the coordinator's accepted history. An invalid older generation or revision cannot suppress a newer accepted identity. A later accepted server event may change that selection. The reference closes the synthetic link on asset session failure or end, ensuring that subsequent fixture attempts establish fresh sessions.

## 2. Architectural decisions

| Decision | Compliance |
| --- | --- |
| D3 | P-256 signature proof is mandatory before catalog status and Ready. The test suite generates distinct ephemeral catalog and server credentials. The catalog and server public keys are independently scoped. No production trust anchors or private keys were provisioned. |
| D4 | v1 source, schema and message behavior remain frozen. v2 is a distinct harness-only reference. Downgraded v1 links grant zero asset capabilities. Real launcher observation, reconnect scheduling and backoff timing stay external. |
| D5 | Standard PC and Android fixtures cannot obtain asset authority. A verified catalog and an enhanced PC fixture with the asset capability are prerequisites to the synthetic exchange. |
| D1 / D2 | Open. Both logical messages and synthetic local-link CHANNEL frames are tested. The owner supplies direction and delivery in memory. Transport selection and player binding remain unresolved. |
| D6 / D7 / D8 | Open. Immediate stock is the conservative fixture behavior. Explicit synthetic timeout/window events and a fixed 256-message burst ceiling exercise failure handling. Snapshot scope is the supplied fixture data. Production grace behavior, timing, rates and server scope require approval and workload evidence. |
| D9 / D10 | Open. Existing v1 documentation and IPC implementation were left unchanged. |

The proof establishes possession of the pinned server key for the synthetic handshake transcript. Subsequent synthetic deliveries come from the trusted fixture owner. Authenticated delivery, real-player association, production freshness guarantees and actual server behavior are separate requirements.

## 3. Findings and remediation

The new reference was checked against the accepted contracts while it was being implemented. The following corrections were included before the final verification run.

- Catalog replacement invalidates the current adapter. A catalog-change event cannot reopen a manager bound to the prior revision.
- Snapshot completeness is checked against both event count and the coordinator's active-subject count. A second assignment of another generation of an already counted subject cannot satisfy the snapshot total.
- Failed mock publication leaves the prior atomic snapshot intact. Failed close publication makes the fixture immediately stock, reports pending cleanup, and prevents another session from opening until a successful retry.
- Error-driven stock suppression respects the active generation and revision. Older invalid deliveries cannot hide a newer accepted assignment.
- The downgrade reference requires explicit new-launcher or elapsed-backoff evidence for another v2 probe after fallback. It cannot alternate versions indefinitely under the same synthetic evidence.
- Freshness history does not evict entries. When the fixed table fills, a new identity fails closed.

The accepted Phase 4 and Phase 5A components and F01–F08 lifecycle implementation required no changes for these corrections.

## 4. Changed file inventory

| File | Purpose |
| --- | --- |
| `src/protocol_v2_offline.h`, `src/protocol_v2_offline.cpp` | Bounded v2 framing, asset message validation, sequence checking and synthetic error codec |
| `src/asset_session_offline.h`, `src/asset_session_offline.cpp` | Serialized reference negotiator, authenticated synthetic session, snapshot and fallback state |
| `src/asset_protocol_adapter.h`, `src/asset_protocol_adapter.cpp` | Read-only verified catalog adapter and coordinator diagnostic mapping |
| `tests/protocol_v2_offline.cpp` | Framing, version, capability, sequence and error regressions |
| `tests/asset_session_offline.cpp` | Synthetic authentication, catalog, lifecycle, assignment, reconciliation, bounds and failure regressions |
| `tests/protocol_v2_fixture.h` | Shared synthetic byte-building helpers and deterministic assertions |
| `docs/protocol/PROTOCOL-v2-draft.md` | Development-only usage, ownership and limitations |
| `docs/protocol/schemas/frame-v2.schema.json` | Draft structural decoded-frame inspection schema |
| `CMakeLists.txt` | Three harness-only targets and two new CTest entries |
| `docs/phase5b3-implementation-report.md` | This report |

The pre-existing uncommitted Phase 5A and 5B.1/5B.2 work was preserved. The CMake additions are confined to `UNITYCORE_BUILD_HARNESS`. The production target, `src/ipc.cpp`, native implementation, executable profiles and accepted assignment/persistence files were not edited in Phase 5B.3.

## 5. Requirements-to-tests mapping

Test identifiers follow section 14 of the [Phase 5B.2 contract](phase5b2-protocol-contract.md).

| ID | Regression coverage and evidence |
| --- | --- |
| T-V1-01 | Existing `UnityCoreProtocolConformance` passes. |
| T-NEG-01–02 | `negotiation` — actual v1 reference rejects a v2 probe, explicit fallback once, direct v1 HELLO accepted, mixed version rejected, zero asset authority and restricted reprobe. |
| T-NEG-03–04 | `negotiation` — non-overlapping local version ranges, unknown offered bit ignored, unauthorized grant rejected, grant restricted by policy. |
| T-NEG-05 | `negotiation`, `additionalContracts` — channel without capability and ungranted apply-status rejection, standard PC/Android and unverified-catalog rejection. |
| T-FRM-01–02 | `framing` — all truncated HELLO prefixes and assign-message prefixes, coalesced frames, maximum 256-byte payload and 257-byte rejection; reserved type/kind, flags, malformed strings and trailing asset bytes. |
| T-SEQ-01–02 | `negotiation`, `assignmentsAndReconnect` — ordered directional heartbeat/ACK, repeats/gaps/decrease and terminal max sequence tested at the sequence helper boundary, duplicate logical delivery closes. |
| T-AUTH-01 | `authentication`, `catalogAndLifecycle` — signed synthetic P-256 proof transitions to CatalogCheck before Ready. |
| T-AUTH-02 | `authentication` — altered nonce, session, catalog revision/digest/ID, capability, key ID and signature; replay of previous proof/session/client nonce. All reject and stay stock. |
| T-CAT-01 | `catalogAndLifecycle`, newer-catalog fixture — exact match, client older/newer, digest mismatch and stream mismatch. A proof outside the trusted catalog scope fails authentication; authorized remote stream mismatch remains degraded. |
| T-CAT-02 | `catalogAndLifecycle` — catalog change closes session, clears mock snapshot and invalidates adapter. |
| T-ASN-01–03 | `assignmentsAndReconnect`, `framing`, `snapshotsAndLimits` — shared/different assets, independent removal, removal-before-assign, retirement-before-assign, generation reuse, wrong version, unknown asset, malformed/overlong ID, assign before Ready. |
| T-DUP-01–02 | `assignmentsAndReconnect` — semantic duplicate, stale revision/generation, previous-session discard before sequence validation; session continues after valid nonfatal errors. |
| T-SNP-01 | `snapshotsAndLimits`, `assignmentsAndReconnect` — snapshots of 0/1/2/64 subjects, gated visibility, mismatched count, 65-entry rejection, incremental during reconciliation, duplicated subject/generation and missing begin. |
| T-REC-01 | `assignmentsAndReconnect`, `additionalContracts` — carrier loss, retry cleanup, new session without prior history, CHANNEL input, close notice and normal session end. |
| T-LIM-01 | `snapshotsAndLimits` — 64 active assignments, remove and recover, 256 historical IDs, distinct-ID exhaustion and higher-generation reuse. |
| T-LIM-02 | `snapshotsAndLimits` — explicit synthetic window rejects message 257 with RateLimit. |
| T-TMO-01 | `catalogAndLifecycle` — explicit timeout in Hello, Authenticating, CatalogCheck and AwaitReady. |
| T-CON-01 | `assignmentsAndReconnect` — rejected assignment and retirement publication, state rollback, entity stock and later accepted server event; failed close and successful retry. |
| T-ERR-01 | `framing`, `snapshotsAndLimits`, `additionalContracts` — fixed error round trips for codes 0–22, unknown code terminal, optional apply status has no authority. |
| T-ISO-01 | Harness-disabled Win32 Release build and exact production fingerprint comparison in section 7. |

The sequence exhaustion case exercises the actual shared counter helper at its numeric boundary instead of attempting an infeasible number of transcript deliveries. The draft JSON inspection schema parsed successfully in PowerShell. It is a structural inspection aid; binary field validation and cross-message state are covered by the C++ test suites.

## 6. Actual verification results

Both preconfigured build trees use Win32 MSVC Release. The development tree has the harness enabled. The production tree has the harness disabled.

| Acceptance gate | Actual result |
| --- | --- |
| Win32 Release development build | PASS, exit 0 |
| Win32 Release production build | PASS, exit 0 |
| Existing 14 CTest suites | 14/14 PASS |
| New `UnityCoreProtocolV2Conformance` | PASS, 5 consecutive executions |
| New `UnityCoreAssetSessionOffline` | PASS, 5 consecutive executions |
| Complete offline CTest regression suite | **16/16 PASS**, 0 failed |
| Existing security internal tests | **83 passed, 0 failed, 0 skipped** |
| Production artifact isolation and fingerprint | PASS, exact SHA-256 match |
| Temporary fixture cleanup | PASS, zero `uc-v2-*`, `uc-package-*`, `uc-revision-*` and `ucsec_*` temporary directories remaining. The standalone fixtures generated during this phase were removed; earlier pre-existing fixture directories were retained. |

Final suite results included both native development mock-test suites, the existing lifecycle/unsupported-host/standalone regressions, asset registry, native asset and offline visual tests, the existing v1 protocol conformance, assignment manager and coordinator, revision-store and package administration tests, and the security suite. No CTest test was skipped. Actual application runtime validation was outside the approved scope.

Reproduction in the existing configured build environment:

```powershell
$cmakeBin = 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin'
& "$cmakeBin/cmake.exe" --build build --config Release --parallel 4
& "$cmakeBin/cmake.exe" --build build/phase3b-production --config Release --parallel 4
& "$cmakeBin/ctest.exe" --test-dir build -C Release -R 'UnityCoreProtocolV2Conformance|UnityCoreAssetSessionOffline' --repeat until-fail:5 --output-on-failure
& "$cmakeBin/ctest.exe" --test-dir build -C Release --output-on-failure
Get-FileHash build/phase3b-production/Release/UnityCore.asi
```

The final CTest transcript is recorded in `build/Testing/Temporary/LastTest.log`. Its new test output includes `PASS v2 framing, negotiation, sequence and error contracts` and `PASS synthetic v2 authentication, catalog, lifecycle, assignments, snapshots, capacity and cleanup`. The security output records `results: 83 passed, 0 failed, 0 skipped`.

## 7. Production artifact verification

The harness-disabled tree generated `UnityCore.vcxproj`, `UnityCoreAssetSecurity.vcxproj` and CMake utility projects only. A search of those projects, plus the development ASI and native prototype projects, returned zero references to the v2 protocol, adapter or session sources and new targets. The harness-only test targets contain the new code.

| Artifact | SHA-256 |
| --- | --- |
| Accepted 5A.3/5B.2 production fingerprint, also observed before this implementation | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |
| Rebuilt `build/phase3b-production/Release/UnityCore.asi` | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |

**Exact fingerprint match.** No live transport, production credentials, application launch or game files were involved.

## 8. Remaining dependencies and limitations

- A production security owner must approve the server and catalog trust anchors, key custody/rotation/revocation, independently maintained checkpoints and trusted policy deployment. The existing local rollback protection limitations continue to apply. Catalog inspection here is point-in-time evidence from immutable staged data.
- The replay tables retain 256 asset session IDs, 256 link session IDs and 256 nonce identities (at most 128 completed asset handshakes per fixture). Exhaustion is terminal for that fixture. The synthetic owner supplies nonce freshness. Persistent/process-wide freshness across fixture replacement, restart and catalog replacement remains a production requirement.
- D1 and D2 require transport selection, real message authentication and binding an asset session to the correct game-side player. The reference uses trusted synthetic delivery after the proof. There is no server or launcher implementation in this phase.
- D7 requires measured workload, rate limits, deadlines and outbound diagnostic scheduling. Explicit fixture windows model a hard 256-event burst and contain no timing or queue implementation. Applying the optional status report has no authorization effect; real diagnostic correlation and outbound scheduling remain external.
- D6 and D8 require owner decisions on grace policy and server snapshot scope. The fixture provides immediate stock and reconciles only the supplied bounded set. The existing 256-entity history ceiling remains important for long sessions. The production model and ID generation contracts remain external.
- The mock visibility gate establishes metadata fallback only. Native resource ownership, independent visual assignment, actual rendering, supported host interfaces and lifecycle acceptance remain blocked under Phase 3B.2.
- D9 and D10 remain pending. The original v1 wording and inactive IPC reference were untouched.

## 9. Recommendation and next roadmap item

**GO for standalone Phase 5B.3 acceptance.** All requested offline verification gates are met. **NO-GO for live protocol delivery, native integration or production readiness.** The accepted offline foundation, v1 freeze, security controls and production artifact isolation are preserved.

The next roadmap requirement is project owner resolution of the outstanding transport/player-binding contract (D1/D2), production trust/security ownership (D3), and workload/interface decisions (D6/D7/D8). This is the prerequisite to any separately approved protocol integration work. No new phase identifier or transport implementation is authorized by this completion report. Phase 3B.2 remains on HOLD pending the existing compatibility resolution.

Stop after Phase 5B.3 and await project owner approval.
