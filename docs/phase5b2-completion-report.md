# UnityCore — Phase 5B.2 completion report

Date: 2026-12-23. Objective: protocol contract definition for future server-authoritative asset management. Scope: documentation only.

**Status: PASS (documentation scope).** **GO for offline protocol implementation (proposed Phase 5B.3) after the owner approves D3, D4 and D5 and accepts the remaining decisions as open.** NO-GO for live integration, production transport or runtime activation. Phase 3B.2 remains on HOLD.

## 1. Phase identifier

The Phase 5B.1 report names protocol contract definition as the next roadmap item. No existing document assigns another identifier, so Phase 5B.2 is used and `docs/phase5b2-protocol-contract.md` is the canonical deliverable.

## 2. Independent Phase 5B.1 conformance review

Reviewed `docs/protocol/PROTOCOL.md`, `frame-v1.schema.json`, `src/protocol_v1_offline.*`, `tests/protocol_v1_offline.cpp`, `src/ipc.cpp` and `CMakeLists.txt`. Security areas already audited in Phase 5A were not repeated.

| ID | Severity | Confirmed finding | Evidence | Disposition |
| --- | --- | --- | --- | --- |
| R1 | Low (documentation) | PROTOCOL.md calls the message identifier "monotonically increasing per connection", but HELLO and HELLO_ACK both use ID 1 and HEARTBEAT_ACK echoes the request ID. The real rule is a request sequence with echoed responses. | `PROTOCOL.md` lines 18, 25–28. The reference implements the precise rule (`protocol_v1_offline.cpp` lines 23, 70). | No v1 change. v2 defines per-direction sequences (§4.4). Wording-only clarification is decision D9. |
| R2 | Medium (spec/implementation drift) | PROTOCOL.md describes production UnityCore connecting to the launcher pipe, but `src/ipc.cpp` is not in any CMake target and nothing calls `run_production_pipe` or `run_fixture_pipe`. The current production `UnityCore.asi` therefore contains no v1 local link. This has been true since the first commit. | `CMakeLists.txt` `configure_core` and `UnityCore` sources; no source or test references `ipc`. | Recorded in the compatibility matrix as "no local link compiled". Not a 5B.1 defect; 5B.1 reported that `ipc.cpp` is absent from targets. Decision D10. |
| R3 | Informational | The reference rejects a HELLO_ACK that reuses the previous session (`StaleSession`). `ipc.cpp` resets its session on every reconnect and does not check this. PROTOCOL.md makes session freshness a launcher obligation, so the reference check models launcher conformance, not a host requirement. | `protocol_v1_offline.cpp` line 60; `ipc.cpp` line 82. | No action. Documented so later host work does not treat it as a host defect. |
| R4 | Informational | Real timing (3 s deadline, ~1 s heartbeat) is not checked by the reference. Timeouts are explicit synthetic events. | 5B.1 report §7. | Already disclosed. Unchanged. |

The 5B.1 decoder and transcript conform to the four v1 message types, header validation order, payload bounds, session rules, direction, sequence and close-on-violation behaviour. The corrected schema matches the specification. No blocking findings.

## 3. Completed protocol contracts

All are in `docs/phase5b2-protocol-contract.md`:

| Required area | Section |
| --- | --- |
| Version and capability negotiation | §3, §4.3 |
| Standard and enhanced client compatibility | §1.2, §12 |
| Session identity and lifecycle | §1.2, §6 |
| Authentication and authorization | §5.4, §10 |
| Catalog identity and revision sync | §5.2–5.5, §6.3 |
| Assignment and removal semantics | §5.7, §7.2 |
| Entity identity and generation | §7.1 |
| Duplicate and stale events | §7.3 |
| Reconnection and reconciliation | §7.4 |
| Errors and fallback | §5.8, §9 |
| Ordering and resource limits | §4.5, §8 |
| Compatibility and migration | §12, §13 |
| Message contracts, state transitions, component mapping, test cases, next scope, owner decisions | §5, §6, §11, §14, §15, §16 |

## 4. Proposed architectural decisions and rationale

1. **v1 stays frozen; a new protocol version 2 is proposed.** v1 peers close on any other version and v1 has no extension field, so negotiation inside v1 would redefine existing messages. A bounded v2 probe with a single v1 fallback can only remove features.
2. **Transport-independent asset channel.** The server transport and player binding are unresolved (D1, D2). Defining messages independently lets offline work proceed without committing to either.
3. **Assignments map one-to-one onto the accepted Phase 4C events.** No new assignment operations are introduced; the coordinator and manager stay unchanged and the adapter only translates.
4. **Assignments select, never deliver.** Only asset IDs from the locally verified signed catalog can be referenced. This bounds the impact of any server compromise to visual selection.
5. **Server proof reuses existing P-256 verification.** No new cryptographic dependency.
6. **No session resumption; full snapshot on every new session.** Matches v1 reconnect rules and the coordinator's "close clears history" contract, and makes stale events from earlier sessions rejectable by session ID alone.
7. **Immediate stock fallback** for any fatal condition, consistent with the Phase 3A design.
8. **Catalog revision change ends the session** because `AssetAssignments::initialize` accepts one catalog per instance.

## 5. Unresolved dependencies

- No server-side implementation or owner exists in the repository.
- Transport (D1) and player binding (D2).
- Server key custody and production trust policy (D3; extends the open Phase 5A item).
- Native identity binding and visual consumer (Phase 3B.2, ON HOLD).
- Workload evidence for rate and capacity limits (D7; existing handover item).
- Android treatment is an assumption (D5); the repository does not mention Android clients.

## 6. Files changed

| File | Change |
| --- | --- |
| `docs/phase5b2-protocol-contract.md` | New: proposed protocol contract |
| `docs/phase5b2-completion-report.md` | New: this report |

No source, test, schema, build file or existing document was modified. Pre-existing uncommitted Phase 5A.3 and 5B.1 work was left as found.

## 7. Verification actually performed

| Check | Result |
| --- | --- |
| Complete offline CTest suite, existing Release build (`ctest --test-dir build -C Release`) | 14/14 PASS. No rebuild performed; existing binaries tested |
| Security suite internal cases (`LastTest.log`) | 83 passed, 0 failed, 0 skipped |
| Production `build/phase3b-production/Release/UnityCore.asi` SHA-256 | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5`, matches the accepted 5A.3/5B.1 value |
| Builds | Not run. No buildable input changed |
| Runtime, network, game launch | None performed |

## 8. Compatibility and integrity assessment

Standard PC and Android clients are unaffected by design: the server sends asset traffic only after `ASSET_HELLO`, and vehicle models and sync never change. Enhanced functionality is optional and falls back to stock. Asset validation, rollback floor and signed-catalog integrity from Phase 5A are reused, not bypassed. Runtime activation remains disabled.

## 9. Recommendation

**GO** for an offline, harness-only Phase 5B.3 limited to the scope in contract §15, once the owner approves D3 (server proof), D4 (v2 approach) and D5 (Android as standard). **NO-GO** for live transport, server integration, `ipc.cpp` changes or native work. Await project owner approval; no next phase has been started.
