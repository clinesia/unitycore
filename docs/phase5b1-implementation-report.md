# UnityCore — Phase 5B.1 offline protocol conformance

Verification date: 2026-12-23. Configuration: MSVC Win32 Release.

**Recommendation: GO for standalone Phase 5B.1 acceptance.** Production readiness remains NO-GO. Phase 3B.2 remains on HOLD and runtime activation remains disabled.

## 1. Phase identifier and scope

The owner-approved reconstructed roadmap and the [Phase 5A.3 completion report](phase5a3-implementation-report.md) identify offline v1 protocol conformance as the next independent work item. Phase 5B.1 is the owner-approved identifier for this milestone; no prior report assigned a conflicting number.

Reviewed the existing [UnityProtocol v1 specification](protocol/PROTOCOL.md), [decoded frame inspection schema](protocol/schemas/frame-v1.schema.json), [assignment data model](asset-assignments.md), [assignment event contracts](assignment-events.md) and Phase 5A.3 report. The existing `src/ipc.cpp` source combines protocol handling with OS transport operations and is absent from the current generated build targets. It remains unchanged. The new conformance library is a fixed-storage, transport-independent reference validator and synthetic transcript checker. It is built only with the development harness, and has no OS transport, launcher, game, asset-authorization, or network dependency. It covers only the four types already specified by v1.

## 2. Implemented conformance and test mapping

| Documented requirement | Regression evidence in `tests/protocol_v1_offline.cpp` |
| --- | --- |
| Four defined message types and v1 version | `framing`, `invalidFrames`, `inspectionSchema`: valid HELLO, HELLO_ACK, HEARTBEAT, HEARTBEAT_ACK; unsupported type and version rejected. |
| Full fixed header, exact unsigned little-endian fields | `framing`, `invalidFrames`: every truncated prefix, distinct byte-order ID, maximum unsigned 64-bit ID, required header and malformed magic. |
| Bounded payload and resource use | Header is validated before body processing. Fixed 32-byte header plus at most 64 bytes payload, no dynamic allocation in the decoder or transcript. `framing` tests all split positions, maximum payload and coalesced frame prefixes; `invalidFrames` tests oversized declarations and nonzero high length byte. |
| Message fields and payload rules | `invalidFrames`: HELLO ID 1 with zero session, HELLO_ACK ID 1 with nonzero session, heartbeats use ID at least 2 and empty payload; permitted ASCII version string only. Zero IDs, empty version, nonempty heartbeat body, invalid version characters and zero/mismatched sessions rejected. |
| Handshake and direction | `ordering`: handshake required before heartbeat, wrong direction and repeated handshake messages rejected. |
| Sequence and echo consistency | `lifecycle`, `ordering`: sequential heartbeat/acknowledgment transcript, wrong ID, old ID, out-of-order type, duplicate event/ACK and invalid session rejected. Exact-frame transcript entry rejects trailing bytes. |
| Closure and reconnection | `lifecycle`, `ordering`: rejection closes the transcript and clears its active session. Closed transcript refuses events, a new connection begins with HELLO, prior session reuse and delayed previous-session events are rejected. |
| Diagnostic distinctions | `invalidFrames`, `lifecycle`, `ordering`: truncated final input distinguished from an incomplete fragment, explicit synthetic timeout distinguished from transport closure and malformed data. Deterministic status values; no wire error response added. |
| Decoded inspection schema | `inspectionSchema`: checks required field declarations, additional-property rule, supported message enum, v1 version/payload bound, ASCII version pattern, canonical decimal uint64 range and heartbeat minimum. The test checks documented schema rules and boundary patterns directly; it is not a general JSON Schema engine. |
| Existing offline component compatibility | All 13 previously accepted CTest suites passed unchanged, including assignment manager, coordinator, lifecycle, security, persistence and package administration. v1 messages are local liveness/version metadata and cannot create or change asset assignments. |

The decoder returns a bounded frame prefix and consumed byte count on success. Partial input returns `NeedMore` until the owner identifies final input, at which point incomplete input is `Truncated`. Tests assemble fragments into fixed local storage and decode coalesced prefixes independently. The transcript reference requires exact complete frames and validates both directions in the documented request/response order. It exposes only synthetic state transitions, no transport or wire responses.

## 3. Confirmed findings and remediation

The previous decoded inspection schema allowed decimal IDs above the unsigned 64-bit maximum because its pattern checked only digit count. Its heartbeat branch required an empty payload but still allowed message ID `1`, reserved by the specification for the greeting. Both discrepancies have been corrected without changing schema fields, wire bytes, version or message types. Regression checks cover numerical boundaries through `18446744073709551615`, malformed decimal values, and rejection of heartbeat ID 1.

The offline transcript also conservatively refuses continuation after the maximum sequence is exhausted rather than permitting wraparound. The maximum binary representation is exercised directly; advancing an entire connection through every possible sequence number is outside feasible test coverage. The reference does not expand the production protocol.

## 4. Changed files

| File | Change |
| --- | --- |
| `src/protocol_v1_offline.h`, `src/protocol_v1_offline.cpp` | Bounded v1 frame-prefix decoder, synthetic transcript validation and local diagnostic statuses. |
| `tests/protocol_v1_offline.cpp` | Deterministic synthetic framing, malformed inputs, session/order, closure and inspection-schema tests. |
| `docs/protocol/schemas/frame-v1.schema.json` | Corrected uint64 ID bound and heartbeat ID constraint. |
| `CMakeLists.txt` | Harness-only offline protocol library and CTest executable. |
| `docs/phase5b1-implementation-report.md` | This report. |

No accepted assignment, asset security, rollback, package administration, native integration or compatibility-profile implementation was modified. Pre-existing Phase 5A.3 uncommitted work was preserved. No live IPC source or production target declaration was changed.

## 5. Actual build and test results

| Verification | Actual result |
| --- | --- |
| Win32 Release development build | PASS |
| Win32 Release production build | PASS |
| `UnityCoreProtocolConformance` targeted regression | 5/5 consecutive executions PASS |
| Existing 13 CTest suites | 13/13 PASS |
| Complete offline CTest suite with new target | **14/14 PASS** |
| Existing security suite internal cases | **83 passed, 0 failed, 0 skipped** |
| F01–F08, Phase 4 and Phase 5A regressions | PASS |
| Temporary fixture cleanup | PASS, zero `uc-package-*`, `uc-revision-*` and `ucsec_*` directories remaining; newly generated standalone fixture removed. The protocol test uses local memory and reads the existing schema file. |

Reproducible commands for the existing configured Win32 build directories:

```powershell
cmake --build build --config Release --parallel 4
cmake --build build/phase3b-production --config Release --parallel 4
ctest --test-dir build -C Release -R '^UnityCoreProtocolConformance$' --repeat until-fail:5 --output-on-failure
ctest --test-dir build -C Release --output-on-failure
```

The final `build/Testing/Temporary/LastTest.log` records the new offline v1 framing, schema-boundary and transcript test result, accepted lifecycle regression output and the 83 successful security tests.

## 6. Production artifact verification

The harness-disabled generated project and solution contain the existing production and asset security targets plus CMake utility projects. The new protocol library/test/source are absent from the production project, development ASI and native prototype project. There are zero matching offline protocol references in these generated runtime projects.

| Artifact | SHA-256 |
| --- | --- |
| Accepted Phase 5A.3 production `UnityCore.asi` | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |
| Current production `UnityCore.asi` | `CDBC75527933224C332AF681C3336B0B11D1B91568B1C841B638F928F5A68DD5` |

**Exact fingerprint match.** Production target isolation is preserved. No application launch, connection to a live endpoint, native runtime operation, or deployment took place.

## 7. Remaining limitations and next roadmap item

- These tests establish the offline reference v1 framing and transcript contracts. The existing OS transport, real deadlines, reconnect scheduling, same-user endpoint security and actual peer identity remain unverified by this suite. Timeout and closure tests use synthetic explicit events. A real session source must guarantee fresh nonzero session identifiers; the reference checks reuse of the immediately previous session within its own transcript lifetime and does not prove entropy or cross-process freshness.
- Assignment delivery, authenticated game-session or server identity binding, feature negotiation, asset reports and wire shutdown notification are explicitly reserved or unavailable in v1. The accepted Phase 4 assignment data model and Phase 5A verified package/rollback controls remain independent. A future protocol requires an authoritative, approved specification before implementing any new messages, limits or integration. No wire message in this phase has asset authorization semantics.
- Phase 3B.2 remains on HOLD, and production trust, authenticated provenance, checkpoint and release approval blockers remain in the existing handover.

**Recommended next roadmap item:** project-owner-approved protocol contract definition for the outstanding requirements, with defensive authentication, authorization, limits and failure semantics reviewed before any new message implementation. Continue to use synthetic local fixtures. Production delivery and native integration remain separately blocked. No new phase is started by this report.

**Phase 5B.1: recommended for standalone acceptance.** Stop after this report and await project owner approval.
