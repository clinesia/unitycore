# Technical request for the SA-MP client maintainer

**Subject — Supported identity and render bridge for stock SA-MP 0.3.DL-R1**

UnityCore is a standalone Windows x86 ASI for server-assigned vehicle and held-weapon cosmetics. Can you provide or authorize a versioned, read-only client bridge for the build below? The game connection would continue to carry stock gameplay. The UnityCore ASI would own its separate authenticated asset session and private visual resources.

| Target | Requirement |
| --- | --- |
| GTA San Andreas | PC `1.0 US`, Win32 x86. `gta_sa.exe` SHA-256 `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC` |
| Multiplayer client | Stock SA-MP `0.3.DL-R1`. Local reference `samp.dll` SHA-256 `BCCDB297464BD382625635BE25585DF07A8FA6668BC0015650708E3EB4FFCD4B`. Please confirm the canonical distribution, this hash, and any required support modules. |
| Server | open.mp `1.6.7.3218` on Linux i386 for private development and Windows x86 for isolated testing. Unmodified PC and supported Android clients remain on the normal stock server path. The bridge is required only on the enhanced PC. |

**Minimum interface**

- Expose the current game connection and an identity that changes on reconnect, so UnityCore can correlate the local view with the connection independently verified by server pairing. A player slot, nickname or IP cannot serve as connection identity alone.
- Resolve a server vehicle ID or player ID in that connection to the current streamed local vehicle or ped instance. Return an opaque instance handle, lifetime token and stock model. For held weapons, expose the current equipped weapon render instance and base weapon model for the bound ped. Unavailable, ambiguous and stale results must be detectable.
- Publish creation and invalidation in an order that makes stale use impossible. Stream-out, destruction, respawn, slot reuse, held-weapon switches and disconnect must invalidate the relevant token before the old instance can be rendered again or reused. A new instance receives a new token even if its server ID is unchanged. A documented snapshot with equivalent timing guarantees would also work.
- Specify the supported game/render-thread callback or equivalent cosmetic submission API for the intended vehicle and held-weapon draw, including how the stock draw is selected. Provide safe points for creating and retiring private RenderWare resources and a teardown callback before device or engine resources become invalid. State callback ordering, ownership and deregistration rules.

Please provide a versioned header or ABI specification, a hash-pinned test package, a minimal lifecycle example, and the supported build matrix. Please confirm in writing that UnityCore may use the interface and that we may distribute the independent ASI and any required bridge artifacts under the stated terms. Identify third-party dependencies and their licenses. If client changes are needed, provide a maintainer-issued build or separately authorize the source changes and redistribution under explicit terms. The package must run alongside an independent ASI without a launcher-managed asset connection or a `sampar.dll` dependency.
