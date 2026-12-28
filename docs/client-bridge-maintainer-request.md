# Technical request for the SA-MP client maintainer

**Subject — Supported identity and render bridge for stock SA-MP 0.3.DL-R1**

UnityCore is a standalone Windows x86 ASI for server-assigned vehicle and held-weapon cosmetics. Can you provide or authorize a versioned client interface for the exact build below? We need read-only game identity and lifecycle information and a supported cosmetic draw path. The game connection would continue to carry stock gameplay. UnityCore would own its separate authenticated asset session and private visual resources.

| Target | Requirement |
| --- | --- |
| GTA San Andreas | PC `1.0 US`, Win32 x86. `gta_sa.exe` SHA-256 `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC` |
| Multiplayer client | Stock SA-MP `0.3.DL-R1`. Local reference `samp.dll` SHA-256 `BCCDB297464BD382625635BE25585DF07A8FA6668BC0015650708E3EB4FFCD4B`. Please confirm the canonical distribution, this hash, and any required support modules. |
| Browser reference | Stock `samp.exe` SHA-256 `B21351FBCD10FFA0F47A453BC2D193CC820919DBA7240CDDA7A32C21BB21FB14`. Please identify any startup or loader requirements. |
| Server | open.mp `1.6.7.3218` on Linux i386 for private development and Windows x86 for isolated testing. Unmodified PC and supported Android clients remain on the normal stock server path. The bridge is required only on the enhanced PC. |

**Minimum interface**

- Expose the current game connection and an identity that changes on reconnect. Document how to correlate the local view with the connection independently verified by server pairing and detect a mismatch. A player slot, nickname or IP cannot serve as connection identity alone.
- Resolve a server vehicle ID or player ID in that connection to the current streamed local vehicle or ped instance. Return an opaque instance handle, lifetime token and stock model. For held weapons, expose the current equipped weapon render instance and base weapon model for the bound ped. Unavailable, ambiguous and stale results must be detectable.
- Publish creation and invalidation in an order that makes stale use impossible. Stream-out, destruction, respawn, slot reuse, held-weapon switches and disconnect must invalidate the relevant token before the old instance can be rendered again or reused. A new instance receives a new token even if its server ID is unchanged. A documented snapshot with equivalent timing guarantees would also work.
- Specify the supported game/render-thread callback or equivalent cosmetic submission API for the intended vehicle and held-weapon draw, including how the stock draw is selected and how to detect driving so held-weapon cosmetics can be suppressed. Provide safe points for creating and retiring private RenderWare resources and a teardown callback before device or engine resources become invalid. State callback ordering, ownership, thread affinity and deregistration rules.

**Authorization and deliverables**

Please provide a versioned header or ABI specification, a hash-pinned test package, a minimal lifecycle and draw example, and a supported build matrix. Specify the calling convention, compatibility checks, failure behavior and dependency licenses. Please confirm in writing the permitted integration, testing and redistribution terms for the independent ASI and every required bridge artifact. If client changes are needed, supply a maintainer-issued build or separately authorize the exact changes and redistribution. The package must run alongside an independent ASI without a launcher-managed asset connection or a `sampar.dll` dependency.

**Acceptance criteria**

- The documented example resolves one streamed stock Sultan and one ped holding an AK-47 and supports both cosmetic draws in the same session. Stock physics, handling, collision, animations, weapon behavior and synchronization stay intact.
- Stream-out, destruction, respawn, slot reuse, weapon change and reconnect demonstrate ordered invalidation. A stale or ambiguous reference selects stock. Both resources can be retired independently and shutdown completes without outstanding callbacks or owned resources.
- The exact host pair and required modules can be verified before activation. Unsupported configurations remain stock. Ordinary PC and supported Android clients continue to join and play without the bridge.

If the exact pair cannot be supported, please identify the unavailable guarantees and any maintainer-approved version that satisfies them. We will review any different build separately before activation.
