# Offline asset assignment data model

`unity::offline::AssetAssignments` owns synthetic asset metadata and session-scoped entity assignments. The catalog is copied once after complete validation. Asset IDs are unique and case-sensitive, and assignments require the exact catalog version.

## Identity and lifetime

- An assignment is identified by its session, nonzero synthetic entity ID and nonzero generation. Multiple entities can reference the same catalog asset independently.
- The manager accepts one active assignment per entity ID in each session. Assigning again within an active generation returns `DuplicateAssignment`, or `StaleRevision` for a lower revision.
- Removing an assignment requires its current generation and exact revision. A subsequent assignment in that generation requires a strictly higher revision, even if it references a different catalog asset.
- A valid assignment at a higher generation replaces the previous generation atomically and can start with revision 1. Older generations are rejected. Failed validation or capacity checks preserve the current record.
- `removeEntity` retires the currently observed generation, including an inactive assignment record. A retired generation cannot be reassigned. Unknown entities and generation mismatches are rejected. Reuse of a retired ID requires a higher generation.
- Closing a session clears every assignment and recorded generation in that session. Session IDs increase for the manager's lifetime. A new session has independent entity histories.

The Phase 4B interface takes an `EntityIdentity` for assignment, removal and lookup. Lookups return asset metadata and revision for the requested active generation.

## Capacity and ownership

| Resource | Fixed limit |
| --- | ---: |
| Catalog assets | 256 |
| Asset ID length | 64 characters |
| Concurrent sessions | 8 |
| Active assignments per session | 64 |
| Distinct entity IDs tracked per session | 256 |

The entity record limit includes inactive and retired records so delayed assignments cannot restore discarded history. Removing an assignment or retiring an entity frees active capacity. A higher generation reuses its existing entity record. After 256 distinct IDs have been recorded, an unseen ID requires a fresh session. Closing a session releases its entire record table for reuse.

The manager uses fixed-size storage and performs no dynamic allocations for assignment operations. It owns all catalog strings and records. Assignment lookups return value snapshots whose asset ID views remain valid until the manager is destroyed. The caller owns the synthetic identity, generation and revision values and must serialize all manager calls. Inputs must remain valid for the duration of the call. Identity and revision history are local to this manager's lifetime.

The component is built exclusively with the development harness option and has no native integration dependencies.
