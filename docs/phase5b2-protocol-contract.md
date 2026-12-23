# UnityCore — Phase 5B.2 protocol contract definition

Status: **PROPOSED**. Date: 2026-12-23. Repository: `D:\unitycore`.

This document defines proposed application-level contracts for future server-authoritative vehicle asset management. It is a specification for owner review. It adds no message handler, transport, network connection or native integration. Nothing here changes UnityProtocol v1 as documented in [`protocol/PROTOCOL.md`](protocol/PROTOCOL.md). Phase 3B.2 remains on HOLD and runtime activation remains disabled.

Normative keywords MUST, MUST NOT, SHOULD and MAY apply only to a future implementation approved by the project owner.

## 1. Scope, terminology and baseline

### 1.1 Phase identifier

The [Phase 5B.1 report](phase5b1-implementation-report.md) names "project-owner-approved protocol contract definition for the outstanding requirements" as the next roadmap item. No existing document assigns another identifier to this work. **Phase 5B.2** is used, and this file is the canonical path because no roadmap document specifies another.

### 1.2 Terms

| Term | Meaning | Source |
| --- | --- | --- |
| Host | UnityCore inside the game process | PROTOCOL.md (existing) |
| Launcher | Local process that owns the v1 pipe endpoint | PROTOCOL.md (existing) |
| Local link | Host ↔ launcher pipe, UnityProtocol v1 | PROTOCOL.md (existing) |
| Link session | 16-byte opaque v1 session issued in `CLIENT_HELLO_ACK` | PROTOCOL.md (existing) |
| Game server | Server that owns gameplay state and is the sole assignment authority | PHASE3A_DESIGN.md ("future server assignments") |
| Standard client | Any client without UnityCore asset support: stock PC client, Android client, or a PC client with UnityCore that did not negotiate asset capability | PHASE3A_DESIGN.md ("standard clients continue receiving model 560"); Android: **assumption**, not mentioned elsewhere in the repository |
| Enhanced client | PC client with UnityCore that successfully negotiated the asset capability in the current session | New, proposed |
| Asset session | Proposed server-issued session for asset control, distinct from the link session | New, proposed |
| Manager session | `unity::offline::SessionId` (uint64) inside `AssetAssignments` | `asset_assignments.h` (existing) |
| Catalog stream | 16-byte `catalog_id` from the trusted release policy | `asset-package.md` (existing) |
| Catalog revision | Signed `manifest_version`, nonzero uint32; equal to every `AssetDefinition.version` | Phase 5A plan §3 (existing) |
| Catalog digest | SHA-256 of the exact authenticated `manifest.json` bytes | Phase 5A plan §3 (existing) |
| Entity identity | `EntityIdentity { id, generation }`, both nonzero uint64 | `asset_assignments.h` (existing) |
| Assignment revision | Nonzero uint64, strictly increasing within one entity generation | `asset-assignments.md` (existing) |

The three session kinds (link, asset, manager) are distinct values with distinct lifetimes. An implementation MUST NOT use one as another.

### 1.3 Existing protocol v1 behaviour (unchanged)

| Item | v1 contract (existing, unchanged by this document) |
| --- | --- |
| Frame | 32-byte header `UNCP`, version `1`, type, uint16 LE length 0–64, uint64 LE message ID, 16-byte session; payload follows |
| Types | `1 CLIENT_HELLO`, `2 CLIENT_HELLO_ACK`, `3 CLIENT_HEARTBEAT`, `4 CLIENT_HEARTBEAT_ACK` only |
| Purpose | Local liveness and version text. No authentication, authorization, assets, features or shutdown message |
| Failure | Any violation closes the connection. No wire error response |
| Timing | 3 s per frame read/write deadline; heartbeat about 1 s; reconnect creates a new link session |
| Reference | `src/protocol_v1_offline.*` (harness-only conformance reference, Phase 5B.1) |

v1 type numbers 1–4, the v1 header layout, the v1 payload bound and the v1 close-on-violation rule are frozen. Proposed contracts below use protocol version **2** on the local link and a separate logical asset channel. A v1 peer never receives a v2 frame except during the bounded probe in §3.3, which a v1 peer already rejects by closing.

### 1.4 Accepted invariants that every contract preserves

1. **Server authority.** Only the game server decides which entity uses which asset. The client never proposes, requests or persists assignments.
2. **Bytes come only from the verified catalog.** An assignment selects an asset ID already present in the locally verified, signed catalog (Phase 5A). No protocol message carries asset bytes, paths, URLs or code.
3. **Gameplay is unchanged.** Vehicle model, collision, handling and normal synchronization stay stock (model 560 in the Phase 3A prototype). Assignments affect only the local visual.
4. **Default is stock.** Any doubt, error, mismatch, timeout or loss of session restores the stock visual for the affected scope.
5. **Standard clients are unaffected.** No change to what a standard client sends, receives or renders.
6. **Bounded resources.** All buffers, tables and queues have fixed limits that match or tighten accepted limits.

## 2. Architecture

```text
 Game server (authority)                 Enhanced PC client
 ┌──────────────────────┐   asset channel   ┌───────────────────────────────────────────┐
 │ assignment decisions │ ◄──────────────►  │ Asset channel endpoint (D1: launcher or    │
 │ catalog policy       │  (transport: D1)  │ in-band adapter)                           │
 └──────────────────────┘                   │        │ validated AssetMessage            │
            │ normal game sync              │        ▼                                   │
            │ (unchanged)                   │ Protocol adapter ── catalog check (5A)     │
            ▼                               │        │ AssignmentEvent                   │
     standard + enhanced                    │        ▼                                   │
     clients identical                      │ AssignmentEventCoordinator (4C)            │
                                            │   └─ AssetAssignments (4B)                 │
                                            │        │ SessionSnapshot                   │
                                            │        ▼                                   │
                                            │ Visual consumer (Phase 3B.2: ON HOLD)      │
                                            └───────────────────────────────────────────┘
```

The asset channel is defined as an ordered, reliable, message-oriented logical channel. Its physical transport is owner decision **D1** (§12). The message contracts in §5 are transport-independent. When the channel crosses the local link, the frames in §4 carry it.

## 3. Version and capability negotiation

### 3.1 Protocol versions

| Version | Status | Scope |
| --- | --- | --- |
| 1 | Existing, frozen | Local liveness and version text |
| 2 | Proposed | v1 semantics plus capability negotiation and the asset channel |
| 3+ | Reserved | Not defined |

### 3.2 Capabilities

Capabilities are a 64-bit little-endian bit set. Unknown bits MUST be ignored by the receiver and MUST NOT be echoed as granted.

| Bit | Name | Meaning |
| ---: | --- | --- |
| 0 | `LIVENESS` | v1-equivalent heartbeat. Always set in v2 |
| 1 | `ASSET_ASSIGNMENT_V1` | Vehicle asset assignment messages in §5 |
| 2 | `ASSET_STATUS_REPORT` | Client may send non-authoritative apply status (§5.9) |
| 3 | `SHUTDOWN_NOTICE` | Graceful close notice (§5.10) |
| 4–63 | Reserved | Must be zero when sent |

Granted capabilities = offered ∩ supported ∩ policy-enabled. The responder returns the granted set. Every message requiring a capability that was not granted is a protocol violation (§9).

### 3.3 Local link version selection

v1 peers close on any version other than 1, so v2 cannot be negotiated inside v1. Proposed procedure:

1. A v2-capable host opens the local link and sends a v2 `HELLO` (§4.3).
2. A v2-capable launcher replies with v2 `HELLO_ACK`. Negotiation continues in v2.
3. A v1-only launcher closes. If the close occurs before any reply, the host MAY reconnect once and use v1 exactly as specified. The v1 link carries no asset features.
4. The host records the selected version for the link lifetime. It retries v2 only after a new launcher process is observed (new pipe instance) or after a fixed back-off of at least 60 s, to avoid an alternating probe loop.
5. A v2-capable launcher MUST also accept a v1 `CLIENT_HELLO` and then apply v1 rules only.

Downgrade can only remove asset functionality. It can never grant authority, so a forced downgrade is a denial of enhanced visuals, not an escalation. This is acceptable because invariant 4 holds.

### 3.4 Asset channel negotiation

The asset channel has its own `ASSET_HELLO`/`ASSET_HELLO_ACK` exchange (§5.1–5.2) carrying asset-protocol version, capabilities and catalog identity. This is independent of the local link version, so the same contracts work over either D1 transport option.

## 4. Proposed v2 local-link frame

### 4.1 Header

The v2 header keeps the v1 offsets so the existing bounded-prefix decoding approach carries over.

| Offset | Size | v2 meaning | Difference from v1 |
| --- | ---: | --- | --- |
| 0 | 4 | ASCII `UNCP` | Same |
| 4 | 1 | Protocol version `2` | Value |
| 5 | 1 | Message type (§4.2) | New type space for version 2 only |
| 6 | 2 | Payload length, 0–256 | Larger bound |
| 8 | 8 | Per-direction sequence number | Clarified (see §4.4) |
| 16 | 16 | Link session; zero only in `HELLO` | Same rule |
| 32 | ≤256 | Payload | |

The decoder MUST validate magic, version, type, length ≤ 256 and type-specific length rules before reading the body, as in v1.

### 4.2 v2 type numbers

Version-2 type numbers are a separate namespace from version-1 type numbers. No v1 type number is reused with a different meaning inside version 1.

| Type | Name | Direction | Payload |
| ---: | --- | --- | --- |
| 1 | `HELLO` | Host → launcher | §4.3 |
| 2 | `HELLO_ACK` | Launcher → host | §4.3 |
| 3 | `HEARTBEAT` | Host → launcher | Empty |
| 4 | `HEARTBEAT_ACK` | Launcher → host | Empty, echoes the heartbeat sequence |
| 5 | `CHANNEL` | Both | One asset-channel message (§5), ≤256 bytes |
| 6 | `CLOSE_NOTICE` | Both | 2-byte reason code; requires `SHUTDOWN_NOTICE` |
| 7–255 | Reserved | | Unsupported type: close |

### 4.3 v2 HELLO / HELLO_ACK payload

| Field | Size | Rule |
| --- | ---: | --- |
| `min_version` | 1 | ≥ 2 |
| `max_version` | 1 | ≥ `min_version` |
| `capabilities` | 8 | Offered (HELLO) or granted (HELLO_ACK) |
| `version_text_len` | 1 | 1–64 |
| `version_text` | 1–64 | Same character set as v1 |

`HELLO_ACK` selects one version within both ranges in `max_version` and sets `min_version` equal to it. No overlap: launcher closes without reply. The host then follows §3.3 step 3 only if the close came from a v1-only peer (no v2 frame received).

### 4.4 Sequence numbers

v1 states that the message identifier is "monotonically increasing per connection", while HELLO and HELLO_ACK both use 1 and HEARTBEAT_ACK echoes the request ID (see completion report, finding R1). v2 defines this explicitly:

- Each direction has its own sequence counter. The first frame in each direction uses 1. Each later frame in that direction uses exactly previous + 1.
- `HEARTBEAT_ACK` carries its own direction sequence. The heartbeat being answered is identified by the payload-free ordering rule: one outstanding heartbeat at a time, as in v1.
- A gap, repeat or decrease closes the link (`WrongSequence`). There is no wraparound; reaching 2⁶⁴−1 closes the link (`SequenceExhausted`), matching the Phase 5B.1 reference.

### 4.5 Limits

| Limit | v1 (existing) | v2 (proposed) |
| --- | ---: | ---: |
| Payload | 64 B | 256 B |
| Frame | 96 B | 288 B |
| Frame read/write deadline | 3 s | 3 s |
| Heartbeat interval | ≈1 s | ≈1 s |
| Outstanding heartbeats | 1 | 1 |
| Received frames per second per direction | Not defined | ≤ 256, else close (`RateLimit`) |

## 5. Asset channel message contracts

### 5.1 Common message envelope

Every asset-channel message begins with:

| Field | Size | Rule |
| --- | ---: | --- |
| `kind` | 1 | Message kind below |
| `flags` | 1 | Must be zero; reserved |
| `asset_seq` | 8 | Per-direction, starts at 1, +1 per message, no wrap |
| `asset_session` | 16 | Zero only in `ASSET_HELLO`; otherwise the issued asset session |

Envelope size is 26 bytes; the body follows. Integers are unsigned little-endian. Strings are length-prefixed (1 byte) and never NUL-terminated. A message longer than its kind's fixed or maximum size, or with trailing bytes, is malformed.

| Kind | Name | Direction | Capability |
| ---: | --- | --- | --- |
| 1 | `ASSET_HELLO` | Client → server | — |
| 2 | `ASSET_HELLO_ACK` | Server → client | — |
| 3 | `ASSET_AUTH_PROOF` | Server → client | — |
| 4 | `CATALOG_STATUS` | Client → server | `ASSET_ASSIGNMENT_V1` |
| 5 | `SESSION_READY` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 6 | `SNAPSHOT_BEGIN` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 7 | `ASSIGN` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 8 | `REMOVE` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 9 | `RETIRE` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 10 | `SNAPSHOT_END` | Server → client | `ASSET_ASSIGNMENT_V1` |
| 11 | `APPLY_STATUS` | Client → server | `ASSET_STATUS_REPORT` |
| 12 | `ERROR` | Both | — |
| 13 | `SESSION_END` | Both | — |
| 14–255 | Reserved | | Unsupported kind: `ERROR` + session close |

### 5.2 `ASSET_HELLO` (client → server)

| Field | Size | Rule |
| --- | ---: | --- |
| `asset_proto_min`, `asset_proto_max` | 1 + 1 | Currently both 1 |
| `capabilities` | 8 | Offered |
| `client_nonce` | 16 | Fresh random per attempt |
| `catalog_id` | 16 | Locally verified catalog stream |
| `catalog_revision` | 4 | Locally verified, nonzero |
| `catalog_digest` | 32 | Exact manifest SHA-256 |

Body 78 bytes; total 104. A client without a verified catalog MUST NOT send `ASSET_HELLO`; it behaves as a standard client.

### 5.3 `ASSET_HELLO_ACK` (server → client)

| Field | Size | Rule |
| --- | ---: | --- |
| `asset_proto` | 1 | Selected version |
| `capabilities` | 8 | Granted |
| `asset_session` | 16 | Fresh nonzero random; also in envelope |
| `server_nonce` | 16 | Fresh random |
| `catalog_id` | 16 | Catalog the server is authorized for |
| `catalog_revision` | 4 | Revision the server assigns from |
| `catalog_digest` | 32 | Expected digest |

Body 93 bytes; total 119.

### 5.4 `ASSET_AUTH_PROOF` (server → client)

| Field | Size | Rule |
| --- | ---: | --- |
| `key_id` | 32 | SHA-256 of the server verification key in trusted policy |
| `signature` | 64 | ECDSA P-256 (r‖s) over the transcript below |

Transcript = `"UNCP-ASSET-AUTH-1"` ‖ `client_nonce` ‖ `server_nonce` ‖ `asset_session` ‖ `catalog_id` ‖ `catalog_revision` (LE) ‖ `catalog_digest` ‖ granted `capabilities` (LE). The client verifies it with the existing `VerifySignature` (P-256/SHA-256, `asset_security.h`) against a key pinned in trusted policy for that `catalog_id`. Body 96 bytes. Whether this proof is required, and who owns the server key, is decision **D3**.

### 5.5 `CATALOG_STATUS` (client → server)

| Field | Size | Rule |
| --- | ---: | --- |
| `result` | 1 | 0 `Match`, 1 `RevisionOlder`, 2 `RevisionNewer`, 3 `DigestMismatch`, 4 `StreamMismatch` |

`Match` requires equal `catalog_id`, `catalog_revision` and `catalog_digest`. Anything else means the client stays stock for the whole asset session and the server SHOULD send `SESSION_END(CatalogMismatch)`. No in-protocol catalog download is defined; catalog delivery remains the Phase 5A offline package workflow.

### 5.6 `SESSION_READY` (server → client)

Empty body. The server sends it after receiving `CATALOG_STATUS(Match)`. Assignment messages before `SESSION_READY` are violations.

### 5.7 Assignment messages

These map one-to-one onto the accepted Phase 4C synthetic events (`assignment_events.h`). They do not add operations.

| Message | Body fields (sizes in bytes) | Maps to | Max total |
| --- | --- | --- | ---: |
| `ASSIGN` | `entity_id` 8, `generation` 8, `revision` 8, `catalog_revision` 4, `asset_id_len` 1, `asset_id` 1–64 | `AssignEvent` | 119 |
| `REMOVE` | `entity_id` 8, `generation` 8, `revision` 8 | `RemoveEvent` | 50 |
| `RETIRE` | `entity_id` 8, `generation` 8 | `RetireEvent` | 42 |
| `SNAPSHOT_BEGIN` | `count` 2 (0–64) | — (§7) | 28 |
| `SNAPSHOT_END` | `count` 2 (must equal begin) | — (§7) | 28 |

Field rules: `entity_id`, `generation`, `revision`, `catalog_revision` nonzero. `asset_id` satisfies `valid_asset_id` (`asset_id.h`: 1–64 chars, `[A-Za-z0-9_][A-Za-z0-9_.-]*`, case-sensitive). `catalog_revision` equals the session catalog revision. Asset ID MUST exist in the verified catalog.

### 5.8 `ERROR` (both directions)

| Field | Size | Rule |
| --- | ---: | --- |
| `code` | 2 | §9.1 |
| `in_reply_to` | 8 | `asset_seq` of the offending peer message, or 0 |
| `fatal` | 1 | 1 = sender closes the asset session after sending |

No free text. Body 11 bytes.

### 5.9 `APPLY_STATUS` (client → server, optional)

| Field | Size | Rule |
| --- | ---: | --- |
| `in_reply_to` | 8 | `asset_seq` of the server message |
| `entity_id`, `generation` | 8 + 8 | As received |
| `outcome` | 1 | 0 `Applied`, 1 `Rejected`, 2 `Fallback` |
| `reason` | 2 | §9.1 code or 0 |

Non-authoritative diagnostics only. The server MUST NOT use it for authorization or game logic. Rate-limited with the client's outbound budget (§8).

### 5.10 `SESSION_END` (both)

| Field | Size | Rule |
| --- | ---: | --- |
| `reason` | 2 | §9.1 code; 0 = normal |

After sending or receiving `SESSION_END`, both sides discard the asset session. The client restores stock visuals for every entity in it.

## 6. Session lifecycle

### 6.1 Local link (v1, existing, as implemented by the Phase 5B.1 reference)

```text
Closed --begin--> AwaitHello --HELLO--> AwaitHelloAck --HELLO_ACK(fresh session)--> AwaitHeartbeat
AwaitHeartbeat --HEARTBEAT(seq)--> AwaitHeartbeatAck --ACK(seq)--> AwaitHeartbeat (seq+1)
AwaitHeartbeatAck --ACK at max seq--> Exhausted --any--> Closed(SequenceExhausted)
any --violation | timeout | transport close--> Closed
```

### 6.2 Asset session (proposed)

| State | Entered when | Allowed inbound (client side) | Next state |
| --- | --- | --- | --- |
| `Idle` | No channel, or capability not granted | — | `Hello` on channel up |
| `Hello` | Client sent `ASSET_HELLO` | `ASSET_HELLO_ACK` | `Authenticating` |
| `Authenticating` | ACK received, fields valid | `ASSET_AUTH_PROOF` (if D3 requires) | `CatalogCheck` |
| `CatalogCheck` | Proof valid or not required | — (client sends `CATALOG_STATUS`) | `AwaitReady` on Match; `Degraded` otherwise |
| `AwaitReady` | `CATALOG_STATUS(Match)` sent | `SESSION_READY` | `Ready` |
| `Ready` | Ready received; manager session opened | `ASSIGN`, `REMOVE`, `RETIRE`, `SNAPSHOT_*`, `ERROR`, `SESSION_END` | `Ready`, `Closing` |
| `Degraded` | Catalog mismatch | `SESSION_END`, `ERROR` only; all entities stock | `Closing` |
| `Closing` | `SESSION_END` sent/received, fatal error, timeout, link loss | — | `Closed` |
| `Closed` | Manager session closed via `CloseSessionEvent`; consumer snapshot cleared | — | `Idle` (new attempt with a new nonce) |

Rules:

- Each state has a deadline: `Hello`, `Authenticating`, `AwaitReady` 5 s each (D7). Expiry → `Closing(Timeout)`.
- Entering `Ready` issues one `OpenSessionEvent` with a new strictly increasing request number. The returned manager session ID is private to the client.
- Leaving `Ready` for any reason issues `CloseSessionEvent`. A failed close publication is retried per the Phase 4C contract; until it succeeds, the visual consumer MUST already render stock (fallback is not conditional on bookkeeping).
- An asset session never outlives its carrier. When the asset channel runs over the local link, loss of the link session ends the asset session.
- Session IDs are never reused. A client rejects an `ASSET_HELLO_ACK` whose `asset_session` equals any previous session it observed in the current process (bounded memory: at least the last one, as in the 5B.1 reference).

### 6.3 Catalog change during a session

`AssetAssignments::initialize` accepts one catalog per instance (`AlreadyInitialized` otherwise). A new verified catalog revision therefore requires: `SESSION_END(CatalogChanged)`, close of all manager sessions, a new manager/coordinator instance initialized with the new catalog, then a new asset session. Revision changes are never applied in place.

## 7. Assignment, identity, duplicate and reconciliation semantics

### 7.1 Entity identity

- `entity_id` is a server-scoped vehicle identifier that is stable for the life of one server-side vehicle instance. `generation` is a server-maintained counter for that identifier, incremented whenever the server destroys, respawns or reuses the identifier. Both are nonzero.
- Local GTA pool handles (slot plus 7-bit generation, PHASE3A_DESIGN.md) are local, wrap quickly and MUST NOT appear on the wire. Mapping server identity to a live local vehicle is the native binding responsibility of Phase 3B.2 (ON HOLD).
- The server MUST increment `generation` before reusing an `entity_id` for a different vehicle instance. The client cannot detect a reuse that the server fails to signal; this is a server conformance requirement.

### 7.2 Semantics (reusing Phase 4B/4C rules)

| Event | Client outcome |
| --- | --- |
| `ASSIGN` new entity or higher generation | Accepted; replaces older generation atomically; revision may restart at 1 |
| `ASSIGN` same generation, active assignment | `DuplicateAssignment` (same or higher revision) or `StaleRevision` (lower). Remove first, then assign at higher revision |
| `ASSIGN` same generation after removal at revision *r* | Accepted only if revision > *r* (inclusive removal watermark) |
| `ASSIGN` lower generation | `StaleGeneration` |
| `ASSIGN` unknown asset, wrong catalog revision | `UnknownAsset` / `WrongVersion`; entity stays stock |
| `REMOVE` (entity, generation, *r*) | Watermark *r* recorded even if assign not yet seen; older revisions cannot affect newer assignments |
| `RETIRE` (entity, generation) | Generation retired; reuse requires higher generation; stock visual |
| Capacity reached | `Capacity` with category (`ActiveAssignments`, `EntityHistory`); entity stays stock |

### 7.3 Duplicates and stale events

Two layers are distinguished:

1. **Transport duplicates/reordering** (same or out-of-order `asset_seq`): impossible on the required reliable ordered channel. Detection is a protocol violation: `ERROR(SequenceViolation, fatal)` and session close. No reorder buffer.
2. **Semantic duplicates/staleness** (valid sequence, outdated content): rejected by the Phase 4B/4C rules above with a non-fatal `ERROR` (and optional `APPLY_STATUS`). The session continues; the affected entity keeps its last accepted state or stock.

A message carrying an `asset_session` other than the current one is stale and is discarded with `ERROR(StaleSession)`; it is fatal only if received before `Ready`.

### 7.4 Reconnection and reconciliation

- There is no session resumption. Every reconnect creates a new link session (v1 rule) and a new asset session.
- On `Ready`, the server MUST send exactly one snapshot: `SNAPSHOT_BEGIN(n)`, then *n* `ASSIGN` messages describing every currently active assignment for that client's streamed scope (n ≤ 64), then `SNAPSHOT_END(n)`. Count mismatch → `ERROR(SnapshotMismatch, fatal)`.
- Until `SNAPSHOT_END`, the client renders stock for all entities. Incremental messages are rejected between `SNAPSHOT_BEGIN` and `SNAPSHOT_END`.
- Between losing a session and completing the next snapshot, the client renders stock (decision **D6** may allow a short hold; recommended: none).
- Because each session starts with empty manager history, an old-session event that is delayed into a new session is rejected by the `asset_session` check before it reaches the coordinator.

## 8. Ordering and resource limits

| Resource | Limit | Basis | On exceed |
| --- | ---: | --- | --- |
| Asset-channel message size | 256 B | §4.5 | Malformed, fatal |
| Asset sessions per client | 1 active | One game server at a time | New attempt closes the old |
| Manager sessions | 8 | `AssetAssignments::maxSessions` (existing) | Close stale sessions first |
| Active assignments per session | 64 | Existing | `Capacity(ActiveAssignments)` non-fatal |
| Distinct entity IDs per session | 256 | Existing | `Capacity(EntityHistory)` non-fatal; server SHOULD end session to reset |
| Catalog assets | 256 | Existing | Package rejected offline |
| Snapshot entries | 64 | = active limit | `SnapshotMismatch` fatal |
| Inbound server messages | ≤ 128/s average, burst 256 (D7) | Proposed | `ERROR(RateLimit, fatal)` |
| Outbound client messages | ≤ 16/s (`APPLY_STATUS`, `ERROR`) | Proposed | Drop oldest diagnostic, never block |
| Handshake state deadline | 5 s each (D7) | Proposed | `Timeout` |

Ordering: all messages are processed strictly in `asset_seq` order, one at a time, by a single serialized owner (the coordinator's existing contract). No message may be processed before the previous one's consumer publication succeeded or failed definitively. The client never queues more than one unprocessed inbound message per asset session beyond the transport buffer bound.

## 9. Errors and fallback

### 9.1 Error codes

| Code | Name | Fatal default | Client fallback |
| ---: | --- | --- | --- |
| 0 | `None` | — | — |
| 1 | `Malformed` | Yes | All stock |
| 2 | `UnsupportedKind` | Yes | All stock |
| 3 | `CapabilityNotGranted` | Yes | All stock |
| 4 | `SequenceViolation` | Yes | All stock |
| 5 | `StaleSession` | Before Ready | Discard message |
| 6 | `AuthFailed` | Yes | All stock |
| 7 | `CatalogMismatch` | Yes | All stock |
| 8 | `CatalogChanged` | Yes | All stock |
| 9 | `UnknownAsset` | No | Entity stock |
| 10 | `WrongVersion` | No | Entity stock |
| 11 | `DuplicateAssignment` | No | Keep current |
| 12 | `StaleRevision` | No | Keep current |
| 13 | `StaleGeneration` | No | Keep current |
| 14 | `NotAssigned` / `UnknownEntity` | No | Keep current |
| 15 | `Capacity` | No | Entity stock |
| 16 | `SnapshotMismatch` | Yes | All stock |
| 17 | `RateLimit` | Yes | All stock |
| 18 | `Timeout` | Yes | All stock |
| 19 | `ConsumerRejected` | No | Entity stock; coordinator rolled back |
| 20 | `Shutdown` | Yes | All stock |
| 21 | `InternalError` | Yes | All stock |
| 22–65535 | Reserved | Yes | All stock |

Codes 9–15 and 19 correspond to existing `unity::offline::Result` and `EventStatus` values; the mapping is fixed in §11.

### 9.2 Fallback rules

- **Entity scope**: a rejected message leaves that entity at its last accepted state, or stock if none.
- **Session scope**: any fatal error, timeout, link loss, `SESSION_END` or catalog mismatch restores stock for every entity of the session immediately.
- **Client scope**: no verified catalog, capability not granted, or v1-only link → standard client behaviour.
- A client MUST NOT retry a rejected assignment itself; only a new server message can change state.
- Errors never block or alter gameplay, vehicle sync or other mods.

## 10. Authentication and authorization

| Requirement | Contract |
| --- | --- |
| A1 Local link peer | Existing: same-user pipe, launcher verifies peer PID/creation time, identification-only impersonation. Unchanged |
| A2 Server authority | The server is the sole source of assignments. Client-originated messages are diagnostics with no authority |
| A3 Server authentication | Client accepts assignments only from an asset session whose server proved possession of a key pinned in trusted policy for the catalog stream (§5.4), unless D3 decides that transport authentication is sufficient |
| A4 Catalog authorization | A server may assign only from the `catalog_id` its key is authorized for. Mismatch → `AuthFailed` |
| A5 Bounded impact | Even a fully authenticated malicious server can only select assets from the locally verified signed catalog, on entities, as visuals. No bytes, paths or code are transferred |
| A6 No secrets on the wire | No nicknames, credentials, tokens or private keys in any message, consistent with v1 |
| A7 Player binding | The server must bind an asset session to the correct in-game player. Mechanism depends on D1/D2 and is **unresolved** |
| A8 Replay | Fresh nonces in both directions and per-session signatures prevent replay of a previous session's proof |

## 11. Requirements-to-component mapping

| Requirement | Existing component (reuse) | Gap / proposed component |
| --- | --- | --- |
| v1 framing and transcript | `protocol_v1_offline.*` (5B.1) | None; v1 frozen |
| v2 framing, limits, sequence | Decoder pattern of `protocol_v1_offline::decode` | New harness-only `protocol_v2_offline` codec |
| Capability negotiation, version probe | — | New reference negotiator with synthetic transcripts |
| Asset session state machine | `protocol_v1_offline::Connection` pattern | New reference `AssetSession` |
| Server authentication proof | `asset_security::VerifySignature`, `Sha256` | Policy field for server key per catalog (D3) |
| Catalog identity check | `release-policy.json` `catalog_id`, `VerifyManifestFileWithDigest`, `manifest_revision_store` | Adapter compares hello fields with verified catalog |
| Assignment semantics | `AssetAssignments`, `AssignmentEventCoordinator` (unchanged) | Adapter: message → `AssignmentEvent`, `EventResult` → error code |
| Snapshot reconciliation | Coordinator snapshot publication | Adapter enforces `SNAPSHOT_BEGIN/END` gating |
| Fallback to stock | Phase 3A design, `IMockAssignmentConsumer` atomic replace | Visual consumer (Phase 3B.2, ON HOLD) |
| Local transport | `src/ipc.cpp` (not compiled into any target, see completion report R2) | Untouched in 5B.3; real transport later and gated |
| Server-side implementation | None in repository | Out of scope; external owner |

Result mapping used by the adapter:

| `EventStatus` / `Result` | Error code |
| --- | --- |
| `Accepted` / `Ok` | none |
| `Rejected` / `UnknownAsset` | 9 |
| `Rejected` / `WrongVersion` | 10 |
| `Rejected` / `DuplicateAssignment` | 11 |
| `Rejected` / `StaleRevision` | 12 |
| `Rejected` / `StaleGeneration` | 13 |
| `Rejected` / `NotAssigned`, `UnknownEntity` | 14 |
| `Rejected` / `Capacity` | 15 |
| `Rejected` / `InvalidInput`, `UnknownSession`, `NotInitialized` | 1 (adapter bug or malformed input), fatal |
| `ConsumerRejected` | 19 |
| `StaleOpenRequest`, `SessionIdExhausted` | 21 `InternalError`, fatal, all stock |

## 12. Compatibility matrix

Rows: client. Columns: server/launcher combination. "Stock" = unchanged visuals and behaviour.

| Client | Legacy server (no asset channel) | Asset server, client has v1-only link | Asset server, v2 link, catalog match | Asset server, catalog mismatch |
| --- | --- | --- | --- | --- |
| Standard PC (no UnityCore) | Stock | Stock (server sends nothing) | Stock | Stock |
| Android client | Stock | Stock | Stock | Stock |
| UnityCore PC, current build (no local link compiled, R2) | Stock | Stock | Stock | Stock |
| UnityCore PC, v1 link only | Stock | Stock | n/a | n/a |
| UnityCore PC, v2, asset capability | Stock (no `ASSET_HELLO_ACK`; times out to `Idle`) | n/a | **Enhanced visuals** | Stock (`Degraded`) |

| Launcher ↔ host | v1 host | v2 host |
| --- | --- | --- |
| v1 launcher | v1 (existing) | v2 probe closes → v1, no assets |
| v2 launcher | v1 rules applied | v2 negotiated |

Server requirement for standard clients: the server sends asset-channel traffic only to clients that completed `ASSET_HELLO`. It never alters vehicle models, IDs or sync for any client.

## 13. Migration requirements

1. v1 remains supported indefinitely on both host and launcher; removal requires a separate owner decision.
2. New asset-protocol versions are added by range negotiation (`asset_proto_min/max`); a peer with no overlapping version sends `ERROR(UnsupportedKind, fatal)` and ends the session; the client falls back to stock.
3. New capabilities use reserved bits only; meaning of an assigned bit never changes.
4. Catalog schema, catalog revision and state-record versions (Phase 5A) stay independent from protocol versions.
5. Enlarging any limit requires a new capability or protocol version and owner approval; tightening is allowed by policy.
6. The Phase 5A rollback floor is unaffected: the server cannot select a catalog revision below the client's verified floor; such a mismatch is `CatalogMismatch`.

## 14. Proposed deterministic offline test cases (next phase)

All tests synthetic, in-memory, harness-only, no transport, no clock (explicit timeout events), ephemeral P-256 keys from `tests/uc_signing.h`.

| ID | Area | Case | Expected |
| --- | --- | --- | --- |
| T-V1-01 | v1 regression | Existing `UnityCoreProtocolConformance` unchanged | PASS, unchanged |
| T-NEG-01 | Version probe | v2 host ↔ v1 reference launcher | v1 launcher closes; host falls back to v1 once; no assets |
| T-NEG-02 | Version probe | v2 launcher receives v1 HELLO | v1 rules only; any v2 frame afterwards closes |
| T-NEG-03 | Version range | Non-overlapping ranges | Close without reply |
| T-NEG-04 | Capabilities | Unknown bits offered | Ignored, not granted |
| T-NEG-05 | Capabilities | Message requiring ungranted capability | `CapabilityNotGranted`, fatal |
| T-FRM-01 | v2 framing | Every truncated prefix, split, coalesced, max 256 payload, 257 | `NeedMore`/`Truncated`/`Ok`/`PayloadLimit` |
| T-FRM-02 | v2 framing | Reserved type, non-zero flags, trailing bytes, bad string length | Malformed, fatal |
| T-SEQ-01 | Sequence | Gap, repeat, decrease, per-direction independence | `WrongSequence` close; independent counters OK |
| T-SEQ-02 | Sequence | Max sequence | `SequenceExhausted`, no wrap |
| T-AUTH-01 | Auth | Valid proof with pinned key | `CatalogCheck` |
| T-AUTH-02 | Auth | Wrong key, altered nonce/session/catalog field/capabilities, replayed prior proof | `AuthFailed`, all stock |
| T-CAT-01 | Catalog | Match / older / newer / digest mismatch / stream mismatch | `Ready` only for Match; others `Degraded` |
| T-CAT-02 | Catalog | Catalog changed during `Ready` | `SESSION_END(CatalogChanged)`, new manager required |
| T-ASN-01 | Assignment | Assign, remove watermark, retire, generation replace | Identical outcomes to existing 4C tests via adapter |
| T-ASN-02 | Assignment | Unknown asset, wrong catalog revision, invalid asset ID chars, 65-char ID | Entity stock, non-fatal / malformed for invalid encoding |
| T-ASN-03 | Assignment | Assign before `SESSION_READY` | Violation, fatal |
| T-DUP-01 | Duplicates | Semantic duplicate, stale revision, stale generation | Non-fatal errors, state unchanged |
| T-DUP-02 | Stale session | Message with previous `asset_session` | Discarded `StaleSession` |
| T-SNP-01 | Snapshot | 0, 1, 64 entries; count mismatch; 65 entries; incremental inside snapshot | Correct gating; mismatch fatal |
| T-REC-01 | Reconnect | Link loss mid-session, then new session + snapshot | All stock until `SNAPSHOT_END`; old history absent |
| T-LIM-01 | Limits | Capacity 64 / 256 via protocol | `Capacity` non-fatal with category |
| T-LIM-02 | Rate | Inbound burst above budget | `RateLimit`, fatal |
| T-TMO-01 | Timeout | Each handshake state deadline (synthetic) | `Timeout`, `Closed`, stock |
| T-CON-01 | Consumer | Mock consumer rejects publish | `ConsumerRejected`, rollback, entity stock |
| T-ERR-01 | Errors | Every error code encodes/decodes; reserved code | Fixed mapping; reserved → fatal |
| T-ISO-01 | Isolation | Harness-off production build | New sources absent; production `UnityCore.asi` SHA-256 unchanged |

## 15. Implementation scope for the next phase (proposed Phase 5B.3, requires approval)

In scope, harness-only:

- `src/protocol_v2_offline.h/.cpp`: bounded v2 frame and asset-message codec, no allocation, no transport.
- `src/asset_session_offline.h/.cpp`: reference negotiator and asset-session state machine with explicit synthetic events.
- `src/asset_protocol_adapter.h/.cpp`: maps validated messages onto the unchanged `AssignmentEventCoordinator`; catalog identity check; error mapping.
- `tests/protocol_v2_offline.cpp`, `tests/asset_session_offline.cpp`: cases in §14.
- `docs/protocol/PROTOCOL-v2-draft.md` and an inspection schema, both marked draft.
- `CMakeLists.txt`: harness-only targets.

Out of scope: `src/ipc.cpp`, launcher, real pipe or network transport, server implementation, native/visual consumer, production target changes, Phase 3B.2.

Estimated effort: 4–7 developer days, assuming D1–D8 are decided.

## 16. Outstanding owner decisions

| ID | Decision | Recommendation |
| --- | --- | --- |
| D1 | Asset channel transport: (a) launcher-held separate authenticated connection relayed over v2 local link, or (b) in-band over the game-server connection | Keep contracts transport-independent; choose after a separate feasibility review. (b) binds naturally to the player session but needs native integration (blocked by 3B.2 HOLD) |
| D2 | Player-to-asset-session binding mechanism | Depends on D1; must be decided before any live work |
| D3 | Server authentication: signed proof (§5.4) vs transport-only; server key custody and rotation | Require the signed proof; reuse existing P-256 verification; server key distinct from catalog signing key |
| D4 | Confirm v2 local-link approach (new version, probe-then-fallback) instead of extending v1 | Approve; v1 stays frozen |
| D5 | Treatment of Android clients | Confirm "always standard client"; server sends no asset traffic |
| D6 | Grace period before stock fallback on session loss | None (immediate stock) |
| D7 | Concrete rate limits and handshake deadlines | Values in §8 as initial bounds, revisit with workload evidence |
| D8 | Snapshot scope: all active assignments vs streamed-in vehicles only | Streamed scope, bounded at 64 |
| D9 | Approve PROTOCOL.md clarification of v1 message-ID wording (R1) as documentation-only | Approve wording-only clarification in a later change |
| D10 | Status of `src/ipc.cpp` relative to PROTOCOL.md production claims (R2) | Record as unbuilt reference; decide in the transport phase |

## 17. Unresolved dependencies

- Server-side implementation and owner: none exists in the repository.
- Player binding (D2) and transport (D1).
- Production trust policy and key custody (existing Phase 5A open item, extended by D3).
- Native vehicle identity binding and visual consumer (Phase 3B.2, ON HOLD).
- Workload evidence for capacity and rate limits (existing handover item).
