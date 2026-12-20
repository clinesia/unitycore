# UnityProtocol v1 local transport

Production UnityCore connects to a same-user Windows byte-mode pipe after its GTA executable and installed SA-MP DLL pass compatibility checks. The launcher watches GTA at the selected installation path and listens at `UnityCore.Game.<pid>.<creation-filetime>` with decimal values. It checks the peer PID reported by Windows against that game before reading frames. Creation time disambiguates reused PIDs and lets a restarted launcher rediscover the same game. The client uses identification-only impersonation. This link reports local liveness and version. Player authentication and gameplay authorization require a separate server integration.

The development ASI uses an explicit `UnityCore.` pipe name followed by 32 lowercase random hex digits. Development endpoint discovery is compiled only into that target. The two endpoints share the wire format below.

## Frame format

The [decoded frame schema](schemas/frame-v1.schema.json) is for inspection tools. Apply session and sequence checks at runtime.

All offsets are byte offsets. Integers are unsigned little-endian. Validate the full header before allocating or reading the body.

| Offset | Size | Meaning |
| --- | ---: | --- |
| 0 | 4 | ASCII `UNCP` |
| 4 | 1 | Protocol version, currently 1 |
| 5 | 1 | Message type |
| 6 | 2 | Payload length, 0–64 |
| 8 | 8 | Message identifier, monotonically increasing per connection |
| 16 | 16 | Opaque session identifier |
| 32 | variable | Payload |

| Type | Direction | Payload |
| --- | --- | --- |
| 1 CLIENT_HELLO | Host → launcher | 1–64 bytes of ASCII version text using letters, digits, period and hyphen. Message ID 1, zero session. |
| 2 CLIENT_HELLO_ACK | Launcher → host | Launcher version. Message ID 1, fresh nonzero random session. |
| 3 CLIENT_HEARTBEAT | Host → launcher | Empty. First ID 2, increment once per heartbeat. |
| 4 CLIENT_HEARTBEAT_ACK | Launcher → host | Empty. Echo the current ID and session. |

Each frame read or write has a three-second deadline. UnityCore sends heartbeats approximately once per second and retries after a disconnect. Reconnection generates a new session. An unsupported version, invalid length, stale session, out-of-order message, or invalid payload closes the connection. Timeout and transport close are distinct from malformed frames in launcher diagnostics. No wire error response is defined for v1. Stream-level framing is independent of the Windows pipe and can be exercised with a local stream fixture.

Feature changes, asset reports, authenticated game-session binding and a wire shutdown notification are reserved for later protocol versions. Closing the transport stops local negotiation. Nicknames, credentials and secrets are absent from v1.
