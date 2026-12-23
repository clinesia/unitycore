# Offline synthetic assignment events

`AssignmentEventCoordinator` owns an `AssetAssignments` manager and delivers session snapshots to an `IMockAssignmentConsumer`. The coordinator consumes one synthetic event per call. The owner serializes every call, maintains any pending events outside the coordinator and keeps the mock consumer alive until all sessions have closed.

## Event ordering

| Event | Contract |
| --- | --- |
| Open session | A nonzero request number must exceed the last accepted open request. Success returns a fresh session ID. |
| Assign | Validate catalog identity, version, generation and revision using the existing manager. A higher generation can replace an older active identity. |
| Remove assignment | The event revision establishes an inclusive removal watermark for its generation. A delayed assignment at or below that revision is rejected. This also applies when the removal arrives first. |
| Retire entity | Retires the supplied generation, even when its assignment has yet to arrive. A higher retirement generation supersedes earlier generations. Reuse requires a strictly higher generation. |
| Close session | Clear all active assignments and history for the supplied session. Pending events carrying that closed session ID are rejected. |

Lower generations are rejected. Removal at an older revision cannot affect a newer active assignment. The Phase 4B duplicate-assignment rule still applies within an active generation. If a later assignment arrives before removal of the previous assignment, the owner may retry it after the removal succeeds. Events are processed in delivery order, with no internal reordering buffer.

The direct Phase 4B manager API retains its exact-revision removal and observed-generation retirement contracts. The coordinator's private absence operation records event watermarks in the same entity records.

## Diagnostics and mock consumer recovery

`EventResult` includes a status, the manager result, a capacity category when applicable and a session ID. `Accepted` indicates that the state and mock snapshot were committed. `Rejected` includes the manager's validation reason. `StaleOpenRequest` and `SessionIdExhausted` describe session-open failures. Mock rejection produces `ConsumerRejected` with the manager result `Ok`, indicating that validation succeeded and the proposed operation was rolled back.

On a valid transition, the coordinator publishes a complete snapshot for the affected session. The snapshot is a bounded, owned value including catalog ID copies. The mock consumer must replace the session snapshot atomically, return false with its prior state intact on failure, avoid reentrant calls and copy any retained data. A failed publish restores the manager's previous session record table, including revision and retirement history. Rejected validation does not invoke the consumer.

The owner retries a failed publication before advancing dependent events. This includes retirement or removal events that establish future rejection watermarks. A failed open consumes a session ID but can retry the request number. A failed close leaves the session active and can retry closure. Successfully closed sessions have no remaining mock snapshot. Cleanup uses explicit close events, allowing publication failures to be reported and retried.

## Capacity

| Limit | Capacity | Recovery |
| --- | ---: | --- |
| Sessions | 8 active | Close a session and retry the open request. |
| Catalog | 256 unique IDs, 64 characters per ID | Initialize with a catalog within the fixed bound. |
| Active assignments | 64 per session | Remove or retire an assignment, then retry. A generation replacement of an active ID uses its existing capacity. |
| Entity history | 256 distinct IDs per session | Reuse a known ID at a higher generation or close the session and open a new one. |

Removal and retirement events for previously unseen IDs consume entity history, even when they produce an empty active snapshot. History remains until successful session close. When history is full, an unseen ID's absence event and assignment both fail with `EntityHistory`, preserving the existing history. The manager, rollback copy and snapshot use fixed storage. No queue, external transport, or runtime consumer is included.
