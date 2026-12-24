# UnityCore V1 handoff

**NO-GO for enhanced multiplayer runtime testing.** The selected client is stock SA-MP 0.3.DL-R1 with GTA SA 1.0 US on Windows x86. No approved, documented bridge for this pair is available in the checkpoint. The [maintainer request](docs/client-bridge-maintainer-request.md) is ready for the owner to submit.

## Accepted work

- Offline foundation closed. Single-player vehicle and weapon acceptance passed. Combined Runtime Run 2 passed 12/12. Preserve the accepted artifacts and host guards.
- Clean-stock multiplayer and local Pawn pairing passed. Remote transport, Debian 12 i386 deployment and private Pterodactyl startup passed. The standalone consumer receives server-authorized assignment metadata.
- [Remote Pairing Run 1](docs/server-integration.md#remote-pairing-run-1) is closed at 11/12 verified checks per the owner. Old-code rejection is owner-reported. Revocation with assignments active at disconnect lacks independent evidence. The fresh `snapshot 2 0` confirms an empty replacement session. Do not repeat accepted tests.

## Resume point

The owner should send the maintainer request and return the written authorization, versioned API or ABI, supported build matrix, lifecycle example and hash-pinned test package. Check those against the exact client and executable fingerprints in the request. The [existing contract](docs/server-integration.md#required-client-bridge-contract) requires per-connection server ID mapping, local instance lifetimes, held-weapon identity, ordered invalidation and safe rendering and teardown callbacks.

Until that dependency arrives, keep native multiplayer rendering disabled. The [prototype guard](src/native_prototype.cpp#L754) rejects SA-MP. Preserve it and the existing executable integrity checks. Avoid private client offsets, unsupported hooks and launcher dependencies.

After bridge approval and separate host-profile acceptance, reuse the authenticated assignment consumer, signed catalog, assignment planner and accepted vehicle and weapon runtimes. Follow the [minimum isolated acceptance](docs/server-integration.md#smallest-enhanced-acceptance-after-approval) for one Sultan and one held AK-47. Confirm stock fallback on invalidation, stream-out, weapon change, disconnect and reconnect, and preserve original gameplay for ordinary PC and Android clients.

This checkpoint changed documentation only. No runtime tests, deployment or production connections were performed.
