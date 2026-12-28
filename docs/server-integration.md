# UnityCore V1: server integration and testing (development)

**Remote Pairing Run 1 is closed at 11/12 verified checks. Enhanced multiplayer rendering remains BLOCKED** pending supported host identity, lifecycle and drawing capabilities. See the [remote acceptance record](#remote-pairing-run-1) and [internal client bridge](#internal-client-bridge).

## 1. Starting point

| Milestone | State |
| --- | --- |
| Single-player custom vehicles | Closed (11/11) |
| Single-player custom weapons | Closed (12/12) |
| Single-player combined runtime | Closed (Run 2, 12/12, `combined-runtime.md` §13) |
| Signed catalog, revision store, package administration (5A) | Accepted offline |
| Assignment manager and event coordinator (4A–4C) | Accepted offline |
| Protocol v2 asset channel: authenticated session, catalog check, reconciliation, stock fallback (5B.3) | Accepted offline, transport not selected |

## 2. Reused infrastructure (reviewed)

| Component | What it provides to server integration |
| --- | --- |
| `asset_security` and `ManifestRevisionStore` | Signed catalog (P-256), file hashes, path checks, rollback floor, enrolled checkpoint |
| `AssetSession` (v2) | Server proof bound to nonces, session, catalog identity, revision and digest; Ready gate; one full snapshot per session; immediate stock on timeout, link loss or catalog change; retryable close |
| `AssetProtocolAdapter` and `AssignmentEventCoordinator` | Validated assign, remove and retire with generation and revision rules; atomic snapshot publication to one consumer (`IMockAssignmentConsumer`) |
| Native runtime (prototype) | Per-session vehicle and weapon contexts, shared gateway, signed local assets, stock fallback, ownership tracking |

The missing link was a consumer that turns the accepted, visible assignment snapshot into something the native runtime can bind. That is the component implemented here.

## 3. Development integration architecture

```
game server (dev) --[transport: D1, open]--> AssetSession (v2, authenticated)
                                                 |  validated events
                                                 v
                                   AssetProtocolAdapter -> AssignmentEventCoordinator
                                                 |  atomic SessionSnapshot
                                                 v
                                   NativeAssignmentBridge (implemented)
                                    + VisibilityGate  = AssetSession::visible
                                    + SubjectResolver = server entity -> local entity (D2, open)
                                                 |  NativePlan: per kind, slots A/B + stock
                                                 v
                          native vehicle / weapon sessions (Prepare, Enable, Stop)
```

`NativeAssignmentBridge` (`src/native_assignment_plan.h/.cpp`, harness only):
- It replaces the mock consumer: it keeps the latest accepted snapshot and increments a revision on every publish.
- Its catalog is built only from a verified catalog: `vehicleCatalog` (schema-1 manifest, vehicles 400..611) or `catalogAssets` (development schema 2, vehicles and weapons, section 6). Version = catalog revision.
- `plan(gate, resolver)` produces the native binding plan. Each entity becomes **Custom** (slot 1 or 2 of its kind) or **stock**, with an explicit reason:
  - not visible (reconciling, suppressed, session lost);
  - unknown asset;
  - wrong revision;
  - unresolved local entity;
  - kind mismatch;
  - base-model mismatch;
  - ambiguous local entity (two server entities bound to it, so both stock);
  - over capacity.
- **Capacity** follows the accepted native runtime: two custom subjects per kind. Slots are taken in ascending server entity ID, independent of delivery order.
- **Stock by default:** a stock entity can become custom only through an accepted, visible assignment of a verified catalog asset. Any doubt keeps it stock.

Gameplay, physics and synchronisation are untouched by design: assignments select a locally verified visual only.


## 4. Owner decisions and status

| ID | Owner decision (2026-12-24) | Status |
| --- | --- | --- |
| B1 | In-band game communication preferred; standalone, no launcher; confirm interface availability first | **Blocked.** No documented or supported in-band interface found (5.2) |
| B2 | Server-authoritative identities, verified local resolution, generation tracking, ambiguity rejection, stock fallback | **Implemented in the bridge** (identity + generation, ambiguity → both stock, every doubt → stock). The local resolution *source* in a multiplayer client is blocked (5.3) |
| B3 | Target the Unity Project development environment and its supported PC client; documented interfaces only; keep host restrictions | **Partially verified.** The supported PC client is present locally and matches the production profile (5.1). The native runtime under that client is not supported (5.3) |
| B4 | Versioned catalog schema for vehicles and weapons; keep validation, signatures, compatibility | **Implemented (development)**, section 6.1 |
| B5 | Isolated development-only signing and authentication keys; production trust kept separate | **Implemented (development)**, section 6.2 |
| B6 | Reuse the assignment bridge and accepted native architecture | **Partial.** The bridge consumes the schema-2 catalog including weapons (6.1). Native re-preparation per plan revision is not wired because there is no real entity source (B1–B3) |
| B7 | Conservative development limits, workload evidence before production limits | **Implemented (development)**, section 6.3. Evidence needs live development sessions |

## 5. Compatibility findings (verified read-only, 2026-12-24)

### 5.1 Supported PC client is available locally

| File in `D:\Rockstar Games\GTA San Andreas` | Measured | Production profile |
| --- | --- | --- |
| `gta_sa.exe` | SHA-256 `F01A00CE…9343AC` | `UNITYCORE_GTA_SHA256`: **match** |
| `samp.dll` | SHA-256 `10D12316…B12880`, FileVersion 0.3.8.0, "SA-MP Client DLL" | `gta_profile::samp_hash`: **match** |

- This corrects the earlier note that the approved configuration was not available locally.
- The install also contains:
  - `samp.asi` (SAMPFix 1.0.0.136), `modloader.asi`, `audio.asi` and other ASIs;
  - `UnityCore.asi` 0.1.0, SHA `00327334…`, which differs from the archived production build `CBB6C76E…`.
- **Not modified.** The install was only hashed and read.
- `GTA-Standard` and `GTA-Enhanced` carry a different `samp.dll` (0.3.8.0, `BCCDB297…`) on the EU executable `403EB9EC…`. That is **not** the supported client.
- The production core (`core.cpp`, `gta_native.cpp`) already verifies this exact client. It checks the samp hash, the SA-MP `CGame::Process` wrapper chain at `samp+0xA23D0`, module pinning and wrapper signatures, and accepts `0x53E981 → samp` only for the approved `samp.dll`.

### 5.2 In-band transport (B1): no documented interface

- SA-MP 0.3.8 publishes **no** client-side plugin or extension API for custom server-to-client data.
- open.mp documents **server-side** extension only: Pawn, the C++ SDK and components.
- Tools that inject or read custom packets on the client (RakNet hooks, Lua packet libraries) are built on reverse-engineered `samp.dll` internals. They are undocumented, version-specific and a memory modification of a third-party module. **Not used.**
- Documented server functions can change client game state that UnityCore could observe, for example number plate text or object material text. Using them as a data channel would repurpose game state in an undocumented way and change what other players see. **Not adopted.**
- Conclusion: an in-band channel needs either an interface documented by the Unity Project client/server owners, or a new owner decision. The contract's option (c), a standalone authenticated UnityCore connection to a development asset server with no launcher, remains available for that decision.

### 5.3 Native runtime and local resolution under the supported client (B2, B3)

- The accepted native prototype is profiled for EU `403EB9EC…` and **refuses to run when `samp.dll` is loaded**. Its script interface refuses too. The guard is kept, as the owner instructed.
- Coexistence with SA-MP is not evidenced:
  - SA-MP owns the `0x53E981` call;
  - SA-MP hooks its own rendering and entity pools;
  - the prototype's RpClumpRender gateway, script VM use and test-entity spawning were accepted in single-player only.
- In a SA-MP client, the mapping from server vehicle and player IDs to local game handles lives in `samp.dll`'s internal pools. No documented interface exposes it, so a `SubjectResolver` for a multiplayer client cannot be built on supported interfaces.

**Unsupported integration requirements (explicit):**
1. A documented in-band data interface between the Unity Project server and the client (B1).
2. A documented mapping from server entity ID to local game entity in the supported client (B2).
3. Compatibility evidence for the native runtime alongside the approved `samp.dll` on `F01A00CE…`. This needs owner approval of a multiplayer host profile and a separate test, without relaxing the existing guard (B3).

No local development server is designated. The machine holds copies of live server data (`urp-live`, a backup named after a live server address). They are production material and were not opened, run or modified.

## 6. Implementation (development harness only)

None of this is linked into the production `UnityCore.asi`. Production sources are identical to HEAD.

### 6.1 Versioned catalog, vehicles and weapons (B4): `src/dev_catalog.h/.cpp`

- **Signature first:** `verifyCatalog` checks the ECDSA P-256 signature over the exact bytes before any parsing, for every schema. Then the strict parse, then the rollback floor. Output is written only on success.
- **Schema 1 (backward compatibility):** passed unchanged to the production `uc::security::ParseManifest`. The test asserts identical accept/reject decisions and identical records against the production parser under the same limits:
  - valid manifests;
  - extra key, out-of-range model, uppercase hash, path traversal;
  - schema 3, schema as text, over the vehicle cap;
  - duplicate key, BOM, excessive nesting, syntax error, empty input.
- **Schema 2:** `{"schema_version":2,"manifest_version":N,"assets":[{"asset_id","kind","base_model",dff/txd path,size,sha256}]}`.
  - `kind` is `vehicle` (400..611) or `weapon` (321..372).
  - Exact keys, no duplicate JSON keys, nesting bounded before parsing, valid asset IDs.
  - Safe relative paths with `.dff`/`.txd`, lowercase SHA-256, non-zero sizes within limits.
  - Unique IDs and case-insensitive unique paths, per-kind and total caps.
- **File integrity:** each file's size and hash are still enforced later, on the exact in-memory bytes, by the unchanged `LoadVerifiedFile`.
- **Bridge reuse (B6):** `catalogAssets(catalog, revision)` feeds `NativeAssignmentBridge::setCatalog`. Vehicles and weapons from one signed catalog are planned with two slots per kind.

### 6.2 Development trust (B5): `tools/dev_trust_main.cpp` (`UnityCoreDevTrust`)

- `keygen OUT_DIR` creates two independent P-256 key pairs, `catalog.*` (catalog signing) and `session.*` (server session proof), plus `DEVELOPMENT_ONLY.txt`.
  - It refuses any path inside the source tree.
  - It refuses any directory inside a GTA installation (one containing `gta_sa.exe`).
  - It refuses a non-empty existing directory, and never overwrites a file.
- `sign KEY CATALOG SIG` refuses a catalog that fails the schema, verifies its own signature again, and never overwrites the output.
- `verify PUBLIC CATALOG SIG` checks the signature, then the schema.
- `checkDevTrust` requires distinct, well-formed catalog and session keys, and rejects any key the caller declares as production trust material.
- No keys were generated outside the test's temporary directory, which is deleted after the test. None are in the repository.

### 6.3 Conservative limits and workload evidence (B7)

- `CatalogLimits::development()`:
  - 16 vehicles and 16 weapons;
  - 256 KiB manifest, 8 MiB per file, 128 MiB total;
  - JSON depth 4.
- Unchanged by this work: native capacity of 2 custom subjects per kind, and the assignment limits (64 per session, 8 sessions).
- `Workload::record(plan)` counts plans, peak assignments, peak custom subjects per kind, and every outcome reason. `report()` produces one log line per sample for the development server run. Production limits are chosen from that evidence.

## 7. Verification (executed 2026-12-24)

- **New CTest `UnityCoreDevCatalog`:**
  - schema-1 equivalence with the production parser (15 cases);
  - schema-2 acceptance and 20 rejection cases;
  - signature tamper, wrong key, rollback floor, signed-but-invalid schema, no partial output, signed schema 1;
  - bridge planning of vehicles and weapons from one catalog (custom, model mismatch, stale version);
  - workload counters;
  - trust separation;
  - CLI: keygen, refused overwrite, refused source tree, refused GTA install, sign, refused re-sign, verify, wrong key, refused invalid catalog.
- **Mutation checks:**
  - signature check removed: the test failed at the tamper assertion;
  - weapon range check removed: the test failed at the range rejection;
  - the code was restored and confirmed byte-identical to the backup.
- **Builds and regression:** three build trees built with no errors or warnings. **CTest 18/18 passed.**
- **Isolation:**
  - production `UnityCore.asi` `CBB6C76E…` not relinked (timestamp 02:07:41), equal to the archive;
  - the production project has no reference to the new sources;
  - production sources identical to HEAD;
  - GTA-Clean 416 files, 0 differences;
  - GTA-Vehicle unchanged: prototype `B70AC211…`, INI `B6A1653D…`, MouseFix `AA320C6E…`, `dinput8.ini` `B4FFC24F…`;
  - `D:\Rockstar Games` read only.
- **Earlier pass (still valid):** `UnityCoreNativeAssignmentPlan`, and the end-to-end case in `UnityCoreAssetSessionOffline` (signed package, P-256 proof, `AssetSession` → adapter → coordinator → bridge).

## 8. Next development-server acceptance procedure

### 8.1 Prerequisites (gating; each needs an owner or Unity Project interface owner)

| # | Prerequisite | Resolves |
| --- | --- | --- |
| P1 | A documented server-to-client data interface for the supported client, **or** an owner decision for the standalone authenticated development connection (contract option c) | B1 |
| P2 | A documented server-entity-to-local-entity mapping for that client, or, under option c, server messages carrying identities that the client can resolve through documented game state | B2 |
| P3 | Owner approval of a development multiplayer host profile (`F01A00CE…` + `samp.dll` `10D12316…`) and a separate coexistence test plan. The existing guard stays until that evidence is accepted | B3 |
| P4 | A designated **development** server, isolated from the live server and its data | Environment |

### 8.2 Executable now (no GTA, no server)

1. Generate development trust outside the repository and outside any GTA install: `UnityCoreDevTrust keygen D:\UnityCoreDevTrust\<date>`. Record the two public-key hashes it prints.
2. Write a schema-2 catalog for the development fixtures (2 vehicles on 560, 2 weapons on 355), then run `UnityCoreDevTrust sign` and `UnityCoreDevTrust verify`.
3. Keep `session.key` for the development server only. Never copy it into a client install or the repository.

### 8.3 Live development-server checks (after P1–P4)

Client: a new copy `GTA-ServerDev` of the supported client configuration, separate from `D:\Rockstar Games`, with the development catalog and `catalog.public` enrolled. Server: the designated development server holding `session.key`.

| # | Check | Expected result |
| --- | --- | --- |
| S1 | Standard client joins | No asset traffic, stock visuals, gameplay unchanged |
| S2 | Enhanced client handshake | Proof verified with the development session key, catalog matched, Ready; wrong key or catalog: stock and a logged reason |
| S3 | Initial snapshot, vehicles and weapons | Two vehicles and two weapons custom, the third of each stock (`Capacity`); stock while reconciling |
| S4 | Server removes one assignment | That subject returns to stock; the other stays custom |
| S5 | Unknown, wrong-kind or old-revision asset | Rejected or planned stock with its reason; session continues |
| S6 | Link loss or server restart | Immediate stock; a new session needs a full snapshot |
| S7 | Two server entities resolve to one local entity | Both stock (`DuplicateSubject`) |
| S8 | Entity despawn and respawn | Unresolved, so stock; the new generation is re-bound on the next snapshot |
| S9 | Client shutdown during a session | Clean stop, entry restored, no retained ownership |
| S10 | Workload sample | `Workload::report()` logged per plan; peaks within the development limits |
| S11 | Regression | Single-player F6–F10 checks from Run 2 still pass; standard PC and Android clients unaffected |

Stop on any of:
- a custom visual without an accepted visible assignment;
- any gameplay, physics or synchronisation difference;
- crash or hang;
- `shared_render_state_fault`;
- retained ownership;
- a compatibility refusal.

## 9. Recommendation

- **GO:**
  - accept the development catalog schema 2, the development trust tool and the limits;
  - run step 8.2.
- **NO-GO** for the live development-server run until P1–P4 are resolved. The in-band interface (B1), entity mapping (B2) and multiplayer coexistence (B3) cannot be satisfied through documented or supported interfaces today.
- **NO-GO** for production. Production weapon authorization is a separate, owner-approved change to the production parser and artifact.

## 10. Owner decisions P1–P4 and executable development checks

### Standalone connection and game identity

Option C is selected. UnityCore will connect directly to the development assignment service. The open.mp game connection remains responsible for standard gameplay and server entity ownership. The assignment service must obtain vehicle/player identities and generations from server lifecycle events. It must bind each authenticated asset session to one verified, current game connection, revoke that binding on disconnect, and send a fresh authoritative snapshot on reconnect. An asset socket should never acquire game authority from a claimed player ID, nickname or shared loopback IP. The future transport must protect every assignment frame after authentication. Schema 2, the existing signed-catalog limits and separate development signing/session keys apply.

`UnityCoreDevLink` is the first executable transport check. It verifies the signed schema-2 catalog and all asset bytes at both endpoints, then authenticates the server on TCP `127.0.0.1:17778` using a fresh challenge and a P-256 proof bound to the exact catalog digest and a fresh session ID. The client pins `session.public`. The probe closes after the proof and grants no assignment authority. The protected assignment carrier, game-connection binding and integration of schema 2 with the existing v2 session adapter remain pending. The current adapter initializes from a schema-1 revision-store record. There is no launcher dependency.

The supported open.mp [server SDK](https://github.com/openmultiplayer/open.mp-sdk), [C API](https://github.com/openmultiplayer/open.mp-capi), and Pawn [vehicle](https://open.mp/docs/scripting/callbacks/OnVehicleStreamIn) and [player](https://open.mp/docs/scripting/callbacks/OnPlayerStreamIn) stream callbacks can observe server IDs per viewer. None of these documented interfaces provides the corresponding client pool handle or object lifetime. A supported client interface still needs to expose server ID to local vehicle/player bindings and their stream-out and replacement events. A separate connection supplies none of that identity evidence. Coordinate/model matching and private `samp.dll` pools stay outside the design. Unresolved entities stay stock.

### Isolated environment and evidence

| Item | Verified state |
| --- | --- |
| open.mp server | Official Windows x86 `v1.6.7.3218` archive verified against its release SHA-256 `DB44B6CEDC78E79FA4C7470EC81186AD9E880AD34529AE78FDDFEA70EC603223`. Staged under `build/server-dev/openmp/Server`. |
| Game listener | The compiled `unitycore_dev` gamemode started and created three stock model-560 cars. The process exposed one UDP listener, `127.0.0.1:17777`, and exited with code 0 after a console `exit`. Configuration disables announcement, public queries, RCON, artwork, and legacy plug-ins. The gamemode loads no database or credentials. [open.mp configuration](https://open.mp/docs/server/config.json) |
| Trust and fixtures | `build/server-dev/catalog` holds `catalog.json`, `catalog.sig`, public trust files and two vehicle/two weapon DFF/TXD pairs. `UnityCoreDevTrust` signed and verified revision 1, schema 2. Private keys are outside the source tree and GTA at `D:\UnityCoreDevTrust\server-dev-20261224`. |
| US candidate | Original local files match `gta_sa.exe` SHA-256 `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC` and `samp.dll` SHA-256 `10D12316C2977AB6F9041B615003B6D2F2ADEED0A414045493B9F2B8D3B12880`. The on-disk US `RpClumpRender` prologue and vehicle and weapon call targets match the source profile. The production core's compatibility profile does not establish that the cosmetic prototype can coexist. The candidate has not joined the new open.mp server. The prototype's SA-MP refusal and existing host gates remain in place. |

The loopback probe authenticated with the enrolled key and revision-1 catalog. It rejected an unrelated session pin and a separately signed revision-2 catalog. Targeted CTest passed 4/4 (`UnityCoreProtocolV2Conformance`, `UnityCoreNativeAssignmentPlan`, `UnityCoreDevCatalog`, `UnityCoreAssetSessionOffline`). The accepted single-player ASI and the production ASI and backup retain `B70AC211…DDD1` and `CBB6C76E…F2D4`, respectively.

### Next executable acceptance procedure

1. From the repository, run the server identity probe in two PowerShell terminals. The server waits up to 30 seconds for a single connection. Use only the development trust path.

   ```powershell
   .\build\Release\UnityCoreDevLink.exe serve .\build\server-dev\catalog D:\UnityCoreDevTrust\server-dev-20261224\session.key
   ```

   ```powershell
   .\build\Release\UnityCoreDevLink.exe check .\build\server-dev\catalog
   ```

   Expect `dev_link_authenticated`. A different session pin or a different valid signed catalog must fail authentication. The probe does not bind any in-game player or deliver assignments.
2. To repeat the server-only check, run `omp-server.exe` from `build/server-dev/openmp/Server`. Verify the PID owns only `127.0.0.1:17777` and the log contains three `unitycore_dev vehicle=` records. Stop the server at the end of the check.
3. The isolated client and server are staged for the owner-operated [stock multiplayer acceptance](stock-multiplayer-acceptance.md). This run measures stock interoperability and server-side identity events with cosmetic activation disabled.
4. Before the enhanced run in section 8.3, require a supported client mapping interface, player-to-asset-session binding, a protected assignment carrier with verified schema-2 enrollment, and explicit approval of a separately evidenced multiplayer prototype profile. Verify generation invalidation across stream-out, despawn, reconnect and ID reuse before applying any native assignments.

## 11. Stock acceptance and enhanced integration decision gate

Stock Run 1 is accepted, with 10/10 owner-operated checks reported. The archived server log confirms loopback startup, the `0.3.DL-R1` join and spawn, all three vehicle stream-ins, driver/on-foot transitions, vehicle 3 stream-out and re-entry, and intentional disconnect (`reason=1`). The shutdown callback is logged; clean process exit is owner-reported. Player-to-player streaming was unexercised. [Stock acceptance evidence](stock-multiplayer-acceptance.md)

### Pairing over the standalone connection

The supported server interface is a private Pawn dialog backed by an open.mp component. `OnDialogResponse` supplies the server-side player context; the component must also check the current connection generation. The protected standalone service issues an expiring, single-use challenge for its authenticated asset session. The owner enters it in the game dialog. The component consumes the challenge atomically, binds that asset session to the current game connection, and revokes the binding on either disconnect. Dialog responses from stale connections, expired or replayed challenges, and catalog mismatches leave the session unbound. Record only outcomes in logs. The loopback probe currently closes after server proof, so this requires a protected, persistent carrier and verified schema-2 enrollment before pairing can grant assignment authority. [Pawn dialog](https://open.mp/docs/scripting/functions/ShowPlayerDialog) · [Pawn response callback](https://open.mp/docs/scripting/callbacks/OnDialogResponse) · [open.mp component template](https://github.com/openmultiplayer/full-template)

### Required client bridge contract

- Identify each assignment subject by server connection epoch, entity kind, server ID and entity generation. The authoritative server advances the generation before reusing an ID. The client bridge reports the current local instance for that subject, including a lifetime token and base vehicle or equipped weapon model. A ped weapon binding must identify the current equipped render object and invalidate on weapon switch.
- Supply stream-in, stream-out, destroy, replacement and connection-loss notifications on a documented owner thread. Invalidate the local instance before freeing or reusing it. Stream-in after stream-out gives a new local instance lifetime, even when the server generation is unchanged. Unknown, stale, ambiguous and base-model-mismatched subjects draw stock.
- Provide a supported draw integration point and safe points for RenderWare resource creation, retirement and shutdown. The bridge must state callback order relative to stock rendering and device and game shutdown. UnityCore owns and restores only its private visual state. The accepted single-player patch points and SA-MP guard cannot serve as multiplayer compatibility evidence.
- Keep the signed catalog, assignment coordinator, reconciled snapshot and visibility checks as the authority chain. Player pairing and local instance resolution are both required for a custom draw. Loss of either binding returns the subject to stock without touching game synchronization or stock clients.

### Maintainer options and dependencies

| Option | Dependency and implication |
| --- | --- |
| Retain the accepted `0.3.DL-R1` candidate | A client maintainer must provide or authorize a versioned bridge for the exact US executable and client DLL. It must expose the lifecycle and rendering contract above and ship a separately testable development package. This preserves the stock client for other players and keeps UnityCore launcher-free. |
| Evaluate another maintained client | The owner selects a PC client with documented, maintained bindings and rendering callbacks. Its maintainer must confirm that it can host the standalone ASI and join the stock open.mp server alongside standard PC and Android clients. Repeat exact-binary and isolated host acceptance for that client. |
| Keep stock multiplayer for V1 | No new client dependency. Leave the accepted single-player cosmetic implementation available and defer enhanced multiplayer until a supported bridge exists. |

The open.mp SDK and C API expose server-side entities and events. The owner selected stock DL-R1 with GTA SA 1.0 US and an independent open-source bridge. Pairing works independently of rendering. [Server SDK](https://github.com/openmultiplayer/open.mp-sdk) · [Server C API](https://github.com/openmultiplayer/open.mp-capi)

### Independent client bridge review — 2026-12-26

**Select `rak-samp` as the mapping reference. No runtime dependency qualifies.** The review used the four named upstream repositories at their pinned default-branch heads. GitHub reported verified commit signatures for Akionka and BlastHackNet. The two CEF heads lacked that verification. These are source comparisons and upstream test reports. UnityCore has no runtime acceptance evidence for these packages.

- **Akionka/rak-samp** (`c658b939`, MIT) provides a Rust 1.98 Windows x86 host ASI and a versioned service ABI. Building requires `i686-pc-windows-msvc` and Visual Studio C++ tools. The `samp` facade uses the host and workspace services. The host implements fixed native layouts and RakClient hooks, including network operations outside the required read-only scope. The smallest useful reference is the pool service. Using it as shipped requires the host. [License](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/LICENSE) · [Host](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/Cargo.toml) · [SDK](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/README.md) · [Architecture](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/ARCHITECTURE.md)
- **Exact host check.** The staged `samp.dll` SHA-256 `BCCDB297464BD382625635BE25585DF07A8FA6668BC0015650708E3EB4FFCD4B` and PE entry point `0x0FDB60` match the upstream DL-R1 probe. Runtime selection uses version and entry point. The SDK's GTA native service requires SHA-256 `A559AA772FD136379155EFA71F00C47AAD34BBFEAE6196B0FE1047D0645CBD26`. UnityCore's staged `gta_sa.exe` hashes to `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC`. That service rejects this executable. Preserve both checks. [DL-R1 evidence](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/docs/native-capability-matrix.md) · [SA-MP selector](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/samp-native/src/profile.rs) · [GTA selector](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/gta-sa-native/src/profile.rs)
- **Lifetime gap.** `Vehicles::handle` and `Player::ped_handle` resolve optional GTA handles and support reverse lookup. The SDK describes handles as ephemeral and requires revalidation. Server metadata gives address, hostname and port. The reviewed services lack a pairing-correlated connection identity, ordered instance invalidation through draw, an equipped render-object binding and vehicle/weapon draw and RenderWare teardown guarantees. A tick or weapon sync value cannot establish these guarantees. [Pools](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/samp/src/pools.rs) · [Players](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/samp/src/players.rs) · [Server metadata](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/samp/src/types.rs) · [Snapshots](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/gta-sa/src/snapshot.rs) · [GTA ABI](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/modkit-abi/src/gta_sa.rs)
- **BlastHackNet/SAMP-API** (`6d4db99a`, MIT) is a smaller C++11 library built with CMake 3.15+ for the 32-bit client. Its DL-1 bindings expose vehicle and player pool pointers, GTA references and current weapon ID. The address helper uses the loaded DLL base and offsets. The reviewed API supplies neither exact-pair validation nor the required lifetime and cosmetic draw contract. [License](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/LICENSE) · [Build](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/CMakeLists.txt) · [Address helper](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/include/sampapi/sampapi.h) · [Vehicles](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/include/sampapi/0.3.DL-1/CVehiclePool.h) · [Players](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/include/sampapi/0.3.DL-1/CPlayerPool.h) · [Ped](https://github.com/BlastHackNet/SAMP-API/blob/6d4db99ab41f19d1a6a7c6cd48f5878bd1e14b62/include/sampapi/0.3.DL-1/CPed.h)
- **Architecture references.** Both advertise DL-R1 and open.mp support for browser UI and object textures. Aurora's `omp-cef` (`94f50e6c`, MIT) uses CEF 158, DX9, a Win32 client and server component, with VS 2022, CMake, vcpkg and Windows SDK. Zottce's `samp-cef` (`f14fe4fa`, GPL-3.0) uses Rust x86, C++ build tools, CEF 150, a separate renderer and a server plugin or component. Their browser surfaces provide no documented vehicle and held-weapon lifetime contract for the exact pair. [Aurora license](https://github.com/aurora-mp/omp-cef/blob/94f50e6c404115775054ad2f4d02e1b0e6ec4712/LICENSE) · [omp-cef](https://github.com/aurora-mp/omp-cef/blob/94f50e6c404115775054ad2f4d02e1b0e6ec4712/README.md) · [Zottce license](https://github.com/zottce/samp-cef/blob/f14fe4fa7f0d036edf445ba02b4bddd4cccac377/LICENSE) · [samp-cef](https://github.com/zottce/samp-cef/blob/f14fe4fa7f0d036edf445ba02b4bddd4cccac377/readme.md) · [Browser ABI](https://github.com/zottce/samp-cef/blob/f14fe4fa7f0d036edf445ba02b4bddd4cccac377/clientapi.h)

MIT distribution requires retaining the copyright and permission notices. Any GPL reuse would require a separate distribution review. Project licenses cover their own code. Obtain explicit support and authorization for the exact host integration and any required client changes using the [existing request](client-bridge-maintainer-request.md). Keep UnityCore's authenticated transport and existing host refusal.

### Internal client bridge

UnityCore owns the bridge. The [development consumer](../tools/dev_link_main.cpp#L155) constructs one [ClientBridge](../tools/server_dev/client_bridge.h) after the pinned session proof succeeds. Both pipe and TLS paths use it. The bridge copies the verified schema-2 catalog into the existing planner, validates every changed full snapshot and publishes it atomically. The two subject namespaces preserve raw ID zero and distinguish a vehicle from a player's weapon at the same numeric ID. The [shared protocol](../tools/server_dev/pairing_protocol.h) retains the existing wire format.

[Planning](../tools/server_dev/client_bridge.cpp#L113) uses only the caller's current observations. It requires the proof session, paired assignment session, kind, server ID, generation, unique handle and local lifetime. A held weapon needs a separate render-object token and an on-foot ped. The planner checks the stock model and carries both tokens into its slots. No local handles persist between calls. Pending, invalid input, withdrawal, disconnect and missing observations leave stock. A fresh connection needs a new proof and snapshot.

The [regression](../tests/client_bridge.cpp) supplies simulated observations. The proof session identifies the assignment connection. The client still needs a supported way to correlate that connection with the actual game session and verify local observations through each draw. The development consumer has no live observation source. Its plans confer no permission to draw.

### Client bridge integration checklist

The authenticated snapshot path and observation checks work in the development harness. The remaining items require an authorized host path for the exact stock pair.

| Required evidence | Existing integration point and check |
| --- | --- |
| Exact approved host and documented callback ABI | [Host profiles](../src/native_host_profiles.h) and [prototype guards](../src/native_prototype.cpp#L395). Verify hashes, module list, thread rules and permissions. Require separate enhanced host approval. Preserve the single-player SA-MP refusal. |
| Game connection identity and fresh epoch | [Pairing component](../tools/server_dev/pairing_component.cpp#L424) and [consumer](../tools/dev_link_main.cpp#L155). Match the current paired connection to the local view. Reject stale epochs and clear all bindings on either disconnect. |
| Authenticated, complete assignment state | [Trust loading](../tools/dev_link_trust.h#L44), [snapshot validation](../tools/server_dev/client_bridge.cpp#L83) and [planner](../src/native_assignment_plan.h#L102). Preserve the verified catalog and pinned proof. Serialize publication and planning on the owner thread before enabling any draw. |
| Server ID, generation, streamed instance, model and lifetime | [SubjectResolver and VisibilityGate](../src/native_assignment_plan.h#L39) and [LocalResolver](../src/native_visuals.hpp#L75). Check kind, model and unique binding. Revalidate the lifetime on use. Preserve logical vehicle assignment across respawn while retiring the old local instance. |
| Held-object identity, switch and driving state | [Weapon runtime](weapon-runtime.md) and [native visuals](../src/native_visuals.hpp#L61). Invalidate the old held object before reuse. Suppress custom held-weapon draws while driving. Leave stock gameplay intact. |
| Supported draw, resource ownership and teardown | [ResidentBackend](../src/native_visuals.hpp#L27), [DrawRouter](../src/native_visuals.hpp#L211), [SessionDispatch and SessionLifecycle](../src/native_visuals.hpp#L252). Use only approved safe points. Stop routing before releasing private resources. Verify independent cleanup, shared-fault fallback and callback quiescence. |

### Smallest enhanced acceptance after approval

**Entry conditions** require written authorization, a hash-pinned bridge, a separately approved multiplayer host profile and an isolated private server. Use one enhanced PC, one unpaired stock PC and one supported Android control. Controls can join sequentially. Record exact builds, catalog revision, redacted session and entity generations, and observed draws. Use one existing Sultan (560) and one ped holding an AK-47 (weapon 30, model 355).

| Step | Required observation |
| --- | --- |
| 1. Join and pair | All clients join and spawn normally. The enhanced PC starts stock. Pair through the private dialog and verify the fresh empty snapshot. Controls receive no assignment session. |
| 2. Assign and combine | Assign `variant_a` to the Sultan, then `weapon_a` to the held object. Observe each intended cosmetic and both together. Verify stock appearance on the controls. Compare driving, handling, collision, animations, weapon behavior and synchronization with stock. |
| 3. Remove independently | Remove the vehicle assignment while the weapon remains custom. Restore the vehicle assignment and remove the weapon while the vehicle remains custom. Restore both for lifecycle checks. |
| 4. Invalidate | Stream the vehicle out and back in, then respawn it. Require fresh local lifetimes before drawing again. Destroy and reuse its ID and require a new assignment. Switch weapons and verify the old cosmetic disappears. Reassign the AK-47 and verify stock weapon presentation while driving. |
| 5. Lose the session | With both assignments active, interrupt the carrier. Require stock fallback and revocation. Re-pair with a fresh code and empty snapshot. Reassign both and disconnect the game. Rejoin on the reused slot and verify no inherited binding or draws. |
| 6. Exit | Verify stock restoration, callback deregistration and balanced resource release. Record clean exit and continued ordinary PC and Android gameplay. |

Stop on a stale or wrong-subject draw, gameplay change, failed restoration, unresolved ownership or crash. Record unexercised checks separately. A consumer snapshot alone cannot establish a visual pass.

## 12. Existing client dependency identification (static, read-only)

Nothing was executed, loaded, modified or hooked. Method: SHA-256, Authenticode status, PE header, section, import, export and string parsing, `dumpbin` static disassembly, byte comparison, and the install's own installer records.

### Candidate client (`D:\Rockstar Games\GTA San Andreas`)

| Module | Size | SHA-256 | Signature | Version info |
| --- | --- | --- | --- | --- |
| `gta_sa.exe` (1.0 US) | 14,383,616 | `F01A00CE…9343AC` | not checked here | n/a |
| `samp.dll` | 1,466,368 | `10D12316C2977AB6F9041B615003B6D2F2ADEED0A414045493B9F2B8D3B12880` | not signed | 0.3.8.0, "SA-MP Client DLL" |
| `sampar.dll` | 2,759,680 | `48E5193F41074067A9CA1DB4FBBA52A3BBE51B06940268F0233F145CA2C47B9B` | not signed | none |
| `samp.asi` (SAMPFix 1.0.0.136) | 859,136 | `BE83A78E…E7C4D` | not signed | SAMPFix |
| `samparc.dll` | not present on disk | n/a | n/a | n/a |

### Verified findings

1. **The candidate `samp.dll` is stock DL-R1 with 7 bytes changed.**
   - Compared with `BCCDB297…` (`GTA-Standard`): same size, entry point `0x0FDB60`, timestamp 2018-01-25, section layout and import tables.
   - The only difference is at `.rdata` `0x11B940..0x11B94C`: the strings `user32.dll` → `sampar.dll` and `ShowCursor` → `DhowCursor`.
   - Those strings feed two runtime `LoadLibrary`/`GetProcAddress` lookups (code references at `0x623FB` and `0x10ECC2`). The static `ShowCursor` import is unchanged. So the candidate resolves a cursor function from `sampar.dll` instead of `user32.dll`.
   - This corrects an earlier description that called the change an import-table redirect.
2. **`sampar.dll` is a native Win32 DLL, not packed.**
   - Internal name `samparc.dll`. Single export `DhowCursor`.
   - Built with MSVC (link timestamp 2016-09-25). No debug directory, no PDB path, no version resource, no signature. Section entropy is normal, with no packer markers.
   - Imports only `USER32!ShowCursor` and `KERNEL32` (including `VirtualProtect`, `VirtualQuery`, `GetModuleHandleA`, `FlushInstructionCache`). There are no network, process-creation or file-write imports (no `CreateFile`, `WriteFile`, sockets).
3. **`DhowCursor` is a pass-through.** It forwards its argument to `USER32!ShowCursor`.
4. **On load, `sampar.dll` patches `samp.dll` in memory** (static reading of its attach routine):
   - It resolves only the module named `samp.dll` (`GetModuleHandleA` is called at two sites, both with that string).
   - It reads a global pointer table from `samp.dll`.
   - It makes code writable with `VirtualProtect` at 8 call sites and writes a 2-byte NOP at `samp+0x73086`, plus a 5-byte JMP detour at `samp+0x730FA` with a small trampoline.
   - Both sites lie in `samp.dll`'s window-message path for mouse and cursor handling, next to `ShowCursor` calls. No `gta_sa.exe` address and no `RpClumpRender` or call-site address is involved.
   - Inference only: the module is a cursor or mouse behaviour patch. Its purpose is not documented.
5. **`sampar.dll` embeds about 2.5 MB of text that matches stock GTA data files** (`.data` begins with the `ar_stats.dat` header, and the strings name `gta.dat`, `handling.cfg`, `weapon.dat`, `vehicles.ide` and similar). The code path that uses them was not established.
6. **Provenance records on this machine**
   - Windows records "GTA San Andreas SA-MP Addon 2.4", publisher "Absolute Play www.gta-samp.ru", install location `D:\Rockstar Games\GTA San Andreas\`.
   - The NSIS installer `D:\SAMP_Addon_2.4_Setup.exe` (38,389,336 bytes, SHA-256 `AEFE4C1A…509B78`, unsigned, mtime 2018-11-20) is still on disk.
   - Its payload could not be enumerated with 7-Zip, so membership of `sampar.dll` and `samp.dll` in that package is **not confirmed**. The file times are consistent with it: `sampar.dll` 2018-02-22, `samp.dll` 2018-03-04, both earlier than the installer.
   - `samp.asi` (SAMPFix) was built from `D:\Addon\SAMPFix\…`, which also points to the Add-on. It injects `samp.dll` itself.
7. **No documentation, license text or extension interface exists for `sampar.dll`.** The install has no README for it, and web search found nothing. Its only export is the cursor pass-through, so there is no documented or authorized interface for entity or lifecycle data.
8. **The production profile pins `samp.dll` only.** The source tree has no reference to `sampar.dll`. The approved profile therefore depends on an unhashed companion module that patches the pinned DLL at runtime.
9. **License context.** The bundled `samp-license.txt` forbids derivative works (f) and distribution without written permission (e). A byte-modified `samp.dll` distributed by a third party is a question for the owner or counsel, not decided here.

### Comparison with stock DL-R1

| Aspect | Stock DL-R1 (`GTA-Standard`) | Candidate |
| --- | --- | --- |
| `samp.dll` SHA-256 | `BCCDB297…FCD4B` | `10D12316…B12880` |
| Byte difference | none | 7 bytes (cursor module name and export name) |
| Extra runtime dependency | none | `sampar.dll`, 2.7 MB, unsigned, unversioned |
| Runtime memory patches in `samp.dll` | none | 2 sites by `sampar.dll` (static finding) |
| Matches the production `samp_hash` | no | yes |
| Third-party recognition | rak-samp DL-R1 profile is validated for this hash | not covered |

### Unresolved provenance questions

1. Does the Add-on 2.4 package contain `sampar.dll` and the modified `samp.dll`, and who authored `sampar.dll`?
2. What is the purpose of the two patches and of the embedded GTA data text?
3. Is the Add-on distribution licensed or authorized, and under what terms?
4. Does the production profile intend `sampar.dll` to be part of the approved client?
5. Does the Unity Project distribute this same Add-on build to its players?

### Recommendation for isolated development testing

Historical recommendation. The owner selected stock DL-R1 as the preferred baseline in section 13.

**Retain the candidate, with conditions.**
- It is the approved profile, the client the owner already ran in accepted stock Run 1, and the closest match to the real player environment.
- Replacing it with stock DL-R1 would change the approved profile and the `samp_hash` gate, and would no longer represent the production client.
- Conditions:
  - record `sampar.dll` SHA-256 `48E5193F…C47B9B` in every acceptance evidence set, and treat any change as a new candidate;
  - do not extend the production profile or claim compatibility until questions 1, 3 and 4 are answered;
  - keep the SA-MP guard and all host gates unchanged.
- The stock DL-R1 build (`BCCDB297…`) may be used as a control in the same isolated test when a result needs an explanation. This is a control, not a new phase.
- The static patch sites do not overlap UnityCore's gateway or call sites. That is an inference and is not coexistence evidence.

## 13. Owner baseline decision

Stock SA-MP `0.3.DL-R1` paired with the verified GTA SA `1.0 US` executable is the preferred isolated development baseline. The stock DLL reference is `BCCDB297464BD382625635BE25585DF07A8FA6668BC0015650708E3EB4FFCD4B` in `GTA-Standard`. The accepted Run 1 evidence belongs to the earlier Addon-associated `10D12316…B12880` candidate. That candidate is retained for future compatibility evaluation. Run 1 does not qualify the new binary pair, and the production hash gate is unchanged. `sampar.dll` is outside the UnityCore dependency and trust boundary.

The [host requirements](client-bridge-maintainer-request.md) define the minimum identity and lifecycle API, exact target and permission requirements. Enhanced testing requires authorized host capabilities, the exact stock pair and approval of a separate enhanced host profile.

The owner reported 10/10 PASS for the exact clean-stock pair in `build/server-dev/GTA-Clean-Stock-US` on 2026-12-24, closing isolated stock multiplayer acceptance. The server and client logs confirm the DL-R1 loopback join, and the server records spawn, all three Sultan stream-ins, driver transitions and a normal disconnect. The staged file hashes and browser path were verified. The in-game module check, vehicle stream-out and return, normal handling and clean shutdown are owner-reported. The original server process was still listening at evidence collection. Player-to-player streaming remains unexercised. The loopback configuration and compiled gamemode match the earlier Addon archive. The new evidence is recorded separately in the [clean-stock acceptance record](stock-multiplayer-acceptance.md#clean-stock-run-1-evidence).

## 14. Server-side pairing and assignments

The Windows x86 development component uses the official open.mp SDK for Pawn native registration, player connection lifecycle, and vehicle pool lifecycle. It loads only with the isolated game listener configured at `127.0.0.1:17777` and explicit development trust paths. Build target `UnityCoreServerDev` is available under `UNITYCORE_BUILD_HARNESS` with `UNITYCORE_OPENMP_SOURCE` pointing to the release checkout. The tested release is `v1.6.7.3218` at `3d20f3dc0e26917264cdc8585c65913e080a143c` with SDK `08cc69a32d96c0eb8fe063d26c78259e54ca853f` and the release-pinned Pawn headers. [open.mp release source](https://github.com/openmultiplayer/open.mp/tree/v1.6.7.3218) · [Pawn dialog callback](https://open.mp/docs/scripting/callbacks/OnDialogResponse)

`UnityCoreDevLink pair <catalog-dir>` is the simulated enhanced consumer. It opens a Windows named pipe restricted to the server's Windows account on the local machine. The existing P-256 proof binds a fresh client nonce, session identifier, verified schema-2 catalog digest and random pairing code. The Windows pipe provides local peer access control and transport protection. The original `serve` and `check` commands remain the separate TCP identity probe. Each code expires in 60 seconds, can be used once, and belongs to the pipe that received it. The game dialog supplies the current player connection for binding. Neither nickname, player ID submitted over the carrier, nor loopback IP grants authority. The code is shown only to the operator in the consumer console. Pawn should never log it.

### Pawn API

Include `<unitycore_pairing>` from `tools/server_dev`. The isolated `unitycore_dev` gamemode implements the optional `/ucpair` command and private password-style dialog. Keep that command in the isolated development gamemode. The file-driven regression commands belong only to the separate NPC test gamemode. Each native returns a Pawn boolean.

The component trusts every AMX script loaded by this development server. A loaded script can invoke the same pairing and assignment natives as the gamemode. Load only reviewed gamemodes and filterscripts. Scripts must pass the player ID from the actual dialog callback and enforce their own authorization before invoking assignment natives. Keep pairing codes out of logs and chat.

| Native | Behavior |
| --- | --- |
| `UC_BeginPair(playerid)` | Arms one response for the current player connection. Show the pairing dialog only on success. |
| `UC_FinishPair(playerid, accepted, code[])` | Consumes the armed response and attempts to bind a live one-time code. Pass `false` on cancel or if showing the dialog fails. A successful replacement revokes the prior carrier and starts with an empty assignment snapshot. |
| `UC_IsPaired(playerid)` | Reports whether the current player connection has an active paired carrier. |
| `UC_AssignVehicle(viewerid, vehicleid, assetId[])` | Assigns a verified vehicle cosmetic to an existing vehicle for one paired viewer. |
| `UC_RemoveVehicle(viewerid, vehicleid)` | Removes that viewer's active cosmetic for the vehicle. |
| `UC_AssignHeldWeapon(viewerid, subjectid, assetId[])` | Assigns a verified held-weapon cosmetic for one paired viewer. The subject must hold the supported stock AK-47 (weapon 30, model 355). |
| `UC_RemoveHeldWeapon(viewerid, subjectid)` | Removes that viewer's active cosmetic for the subject's held weapon. |

Assignment natives reject unpaired viewers, missing entities, unauthorized asset IDs, catalog kind or base-model mismatches and duplicate active assignments. Remove an active assignment before assigning a different asset. The component verifies the exact catalog signature and each DFF/TXD hash at startup, then uses the existing assignment coordinator to publish scoped snapshots. Respawning the same logical vehicle preserves its assignment. Destruction retires that vehicle generation, and reuse of its numeric ID starts with no assignment. Weapon switching, death and player removal retire the held-weapon generation. Closing a game connection or carrier revokes that viewer's session. These natives do not change gameplay state. Ordinary PC and Android connections continue to receive standard game traffic.

The future client renderer must suppress custom held-weapon visuals while the subject is driving, preserving stock weapon, driving and gameplay behavior. Implement that render gate only after the supported client bridge is available.

### Isolated verification and owner procedure

1. Use the staged server at `D:\unitycore\build\server-dev\pairing-owner`. To restage it, copy the verified open.mp development server and its loopback configuration into a fresh directory. Place `UnityCoreServerDev.dll` in the copy's `components` directory. Build `tools/server_dev/unitycore_dev.pwn` with the server's `qawno/pawncc.exe`, adding both `qawno/include` and `tools/server_dev` with `-i`, and select `unitycore_dev 1` as the main script.
2. In the server PowerShell window, run the following. Leave the server console open. Expect `Legacy Network started on 127.0.0.1:17777` and `unitycore_pairing ready schema=2`.

   ```powershell
   $env:UNITYCORE_DEV_CATALOG = 'D:\unitycore\build\server-dev\catalog'
   $env:UNITYCORE_DEV_SESSION_KEY = 'D:\UnityCoreDevTrust\server-dev-20261224\session.key'
   Set-Location -LiteralPath 'D:\unitycore\build\server-dev\pairing-owner'
   .\omp-server.exe
   ```

3. In a second PowerShell window, check the listener and open the staged stock client browser. Match the server process PID to the UDP listener. In **Tools → Settings**, select `D:\unitycore\build\server-dev\GTA-Clean-Stock-US`. In **Favorites**, join **UnityCore isolated development** at `127.0.0.1:17777` and spawn. Use the existing [stock-client procedure](stock-multiplayer-acceptance.md#owner-operated-run) for browser settings and the client module check.

   ```powershell
   Get-Process omp-server | Select-Object Id, Path
   netstat -ano -p UDP | Select-String '127\.0\.0\.1:17777\s'
   Set-Location -LiteralPath 'D:\unitycore\build\server-dev\GTA-Clean-Stock-US'
   .\samp.exe
   ```

4. In a third PowerShell window under the same Windows account, start the standalone consumer. The consumer retries an absent or busy local pipe for up to five seconds and requests Windows identification-level security context.

   ```powershell
   & 'D:\unitycore\build\server-dev\pairing-build\Release\UnityCoreDevLink.exe' pair 'D:\unitycore\build\server-dev\catalog'
   ```

   Expect `pairing_code` and `pending`. In the game, type `/ucpair` and enter the displayed code within 60 seconds. Expect **UnityCore session paired.** and `snapshot 1 0` on the first pairing after a fresh server start. Submit the same code again through a new `/ucpair` dialog and expect rejection while the first session stays paired. Quit with `/q` and expect `stock_fallback` and a disconnect log. In the server console, type `exit` and expect `unitycore_dev shutdown`. Close the stock browser and restore its prior settings.

The automated regression uses the separate `tests/server_pairing_loopback.pwn` gamemode and `tests/server_pairing_loopback.ps1` with two official open.mp NPC slots (`max_bots=2`). Keep that gamemode outside owner and production sessions.

The protected carrier is local Windows development only. Enhanced multiplayer remains **BLOCKED** until the internal bridge has supported host access for server ID to local entity mapping, stream and held-object lifecycle, and safe render and teardown points. Native multiplayer rendering remains disabled.

The private Pterodactyl development deployment passed startup and remote pairing. See [Remote Pairing Run 1](#remote-pairing-run-1).

The final targeted loopback regression passed. It preserved the assignment through a same-vehicle respawn and verified retirement on destruction and ID reuse. A consumer started before the server connected successfully, and a consumer started after shutdown timed out. The regression also verified wrong-trust rejection, pairing-code replay and expiry, scoped assignment validation, removal, weapon generation change and session revocation. Existing assignment event and catalog tests passed (2/2).

### Local in-game pairing acceptance closed

The owner reported **14/14 PASS** on 2026-12-24, including replay and invalid-code rejection, cancellation, expiry, consumer disconnect, re-pairing, game disconnect, reconnect isolation and normal shutdown. The supplied consumer excerpt shows `pending`, `snapshot 1 0`, `stock_fallback` and `dev_link_failed pairing session closed`.

The owner-run server log independently confirms the loopback listener and schema-2 readiness, two DL-R1 joins and spawns on player slot 0, and two normal client disconnects. The SA-MP chat log confirms a successful pairing at `12:58:10` and a rejection at `12:58:35` local time. The rejection reason and other individual dialog outcomes are owner-reported. The owner-run server log ends at the second disconnect without a shutdown callback, and the same server process was still listening during collection. Normal server shutdown remains owner-reported.

The separate archive at `D:\UnityCoreArchive\runtime-evidence\local-pairing-acceptance-run1` contains allowlisted server and client log excerpts, the owner-supplied consumer excerpt, verification notes and artifact fingerprints. Pairing codes and private keys were excluded. The production artifact, production backup and accepted single-player prototype match their recorded fingerprints.

### Remote development transport

The Linux x86 open.mp component and Windows x86 standalone development consumer use OpenSSL mutual TLS 1.3. The consumer checks the explicit server CA and exact DNS SAN, and the server verifies client certificates against the explicit development client CA. TLS tickets and session caching are disabled. Over TLS, the existing P-256 session proof authenticates the fresh challenge, session ID, signed catalog digest and one-time pairing code under a remote-specific domain. The binary asset protocol carries bounded, length-prefixed messages and complete assignment snapshots. The existing Pawn dialog, connection generations, signed catalog and assignment coordinator remain authoritative. The Windows named-pipe mode and the TCP identity probe remain available for their accepted local uses. [OpenSSL peer verification](https://docs.openssl.org/3.0/man3/SSL_CTX_set_verify/) · [OpenSSL hostname verification](https://docs.openssl.org/3.0/man3/SSL_set1_host/)

An unpaired code expires after 60 seconds. An authenticated connection that stops polling is revoked after five seconds without a valid request. On carrier loss or game disconnect, the consumer falls back to stock and the server removes that viewer's scoped assignments. Restarting the consumer establishes fresh TLS and proof authentication, requires a fresh in-game pairing code and starts with an authoritative snapshot for the new session. No previous assignments are inherited. The game protocol and stock gameplay remain unchanged. The Windows transport is exercised through `UnityCoreDevLink`, with no launcher or runtime client hook.

#### Isolated verification

- The official Linux x86 open.mp `v1.6.7.3218` ran under local WSL with the component built against the release-pinned SDK and OpenSSL 3.5.7. `tests/server_remote_loopback.py` verified certificate and hostname rejection, TLS 1.2 rejection, signed assignment scoping, replay, one-time-code expiry, heartbeat expiry, disconnect in both directions and fresh snapshots on reconnect. The regression used the existing NPC test gamemode and exited cleanly.
- The actual Windows x86 `UnityCoreDevLink` paired over TLS with the isolated Linux instance. It rejected the wrong server CA, wrong hostname, untrusted client certificate, wrong session pin and a different valid signed catalog. It received the vehicle and weapon assignment snapshot together, reported stock fallback on disconnect, rejected the old code and received an empty snapshot after fresh authentication and pairing. Windows assignment-event and catalog tests passed (2/2).
- The production ASI, production backup, accepted single-player prototype and accepted local pairing binaries retained their recorded SHA-256 fingerprints. Native rendering, GTA and the existing live development server were outside this verification.

#### Deployment requirements

Use the [Debian 12 Pterodactyl handoff](pterodactyl-development-deployment.md) and the `pterodactyl-development-debian12.zip` package for the inspected development container. The packaged Linux component passed the isolated remote transport regression and clean shutdown with the matching i386 runtime libraries.

- Obtain explicit owner authorization and confirm the nonproduction host's exact open.mp build, x86 component ABI and runtime dependencies. The isolated target is the official Linux x86 `v1.6.7.3218` release. Pin the matching open.mp SDK and Pawn headers.
- Build the server separately from any ASI. For the tested x86 toolchain use `cmake -S tools/server_dev/linux -B <linux-build> -DCMAKE_CXX_FLAGS=-m32 -DUNITYCORE_OPENMP_SOURCE=<release-source> -DOPENSSL_ROOT_DIR=<linux-x86-openssl>`. Build the Windows harness with `-A Win32 -DUNITYCORE_BUILD_HARNESS=ON -DUNITYCORE_BUILD_REMOTE_DEV=ON -DOPENSSL_ROOT_DIR=<windows-x86-openssl>` and build only `UnityCoreDevLink`. Use a maintained OpenSSL 3 release. Static linking is supported with `-DOPENSSL_USE_STATIC_LIBS=TRUE`.
- Provision distinct development credentials for catalog signing, session proof, TLS server and TLS clients. Keep the catalog signing private key off the server. Give the server the signed schema-2 assets, matching development session proof key, server TLS chain and key, and the dedicated client CA. Give each consumer the signed catalog and pins, the server CA and its own client certificate and key. Use role-specific short-lived leaf certificates. Restrict key files to their owners and rotate development credentials independently from production.
- Provide an authorized private encrypted route for the game connection, such as a development VPN. The stock SA-MP dialog carries the one-time code over the game connection. Restrict test game UDP and pairing TLS TCP to the authorized development network. Keep the normal public game route outside pairing acceptance. Configure the development instance with only reviewed Pawn scripts.

Set `UNITYCORE_DEV_CATALOG` and `UNITYCORE_DEV_SESSION_KEY` to absolute paths. Set `UNITYCORE_DEV_GAME_BIND` and `UNITYCORE_DEV_GAME_PORT` to the expected development game listener values. Set `UNITYCORE_DEV_REMOTE_BIND` to an explicit private IPv4 interface address and `UNITYCORE_DEV_REMOTE_PORT` to the approved TLS TCP port. Set `UNITYCORE_DEV_TLS_CLIENT_CA`, `UNITYCORE_DEV_TLS_CERT` and `UNITYCORE_DEV_TLS_KEY` to absolute PEM paths. Use a certificate DNS SAN that matches the client argument.

#### Minimum remote acceptance after authorization

1. Start the authorized nonproduction instance and verify the game and TLS listeners and the schema-2 ready message. Join the game using the isolated stock client over the private development route. Keep a second unpaired PC or Android client as a stock control if available.
2. Run `UnityCoreDevLink.exe remote <catalog-dir> <dev-ipv4> <tls-port> <server-dns-san> <server-ca.pem> <client-cert.pem> <client-key.pem>`. Confirm that incorrect CA, hostname, client credential and session/catalog pins fail closed. With the approved inputs, enter the displayed code in the development gamemode's `/ucpair` dialog and observe the initial scoped snapshot.
3. Assign one signed vehicle and held-weapon cosmetic through trusted Pawn calls. Confirm that only the paired consumer receives the snapshot and the stock control's gameplay is unaffected. Interrupt the carrier and verify stock fallback and revocation. Reconnect the consumer, pair again with a fresh code, and confirm a fresh snapshot without inherited assignments. Verify revocation on game disconnect and rejection of a replayed or expired code. Preserve redacted logs.

This acceptance covers the remote carrier and server-side pairing. The supported client identity and lifecycle bridge remains the dependency for native multiplayer rendering.

#### Remote Pairing Run 1

**Closed at 11/12 verified checks** on the owner’s acceptance report. The Debian 12 i386 component and integrated Roleplay development gamemode started successfully on the private Pterodactyl instance. The following results summarize the supplied checkpoint. No new remote tests were run.

| Check | Result |
| --- | --- |
| Remote mutual TLS authentication and in-game pairing | PASS |
| Initial empty assignment snapshot | PASS |
| Vehicle `variant_a` and held weapon `weapon_a` | PASS for each assignment |
| Both assignments active together | PASS |
| Independent removal | PASS. Each removal preserved the other assignment. |
| Disconnect and stock fallback | PASS |
| Fresh authentication and re-pairing | PASS. The consumer received `snapshot 2 0`. |
| Old pairing code rejection | PASS, owner-reported |
| Revocation with assignments still active | **No independent evidence for this run.** The empty replacement snapshot establishes fresh session state. The record does not establish that assignments were active at the moment of disconnect. |

The 11/12 count is the owner’s aggregate for the run. These grouped results cover server-side assignment delivery and consumer fallback. Native multiplayer rendering remains disabled.

### V1 release checklist

**Release status is NO-GO.** The following are future release gates. The current deployment is private development only.

- [ ] Verify [host authorization and interface requirements](client-bridge-maintainer-request.md), approve the exact host and dependencies, and complete the [integration checklist](#client-bridge-integration-checklist) and [isolated acceptance](#smallest-enhanced-acceptance-after-approval). Record the verified host matrix and stock control versions.
- [ ] Resolve the [remaining deployment checks](pterodactyl-development-deployment.md#outstanding-deployment-checks-independent-of-rendering). Obtain security-owner approval for production trust, key custody and rotation, session freshness, assignment limits and catalog revision policy. The existing [package tool](asset-package.md) handles schema 1. Require a verified production path for the typed vehicle and weapon catalog before release.
- [ ] Verify the release candidate with the harness disabled. Record the source revision, build settings, exact binary and dependency hashes, and targeted regression and runtime evidence. Require explicit owner approval for release and distribution rights for every included dependency.

**Package contents.** Publish a versioned, hash-manifested client package containing only the approved Win32 ASI, authorized bridge and required redistributable dependencies, public trust material, signed catalog and referenced DFF/TXD files, licenses and installation instructions. Keep the matching server component, reviewed gamemode and server configuration in a separate operator package. Exclude development tools, test fixtures, prototype ASIs, private keys, credentials, pairing codes and game binaries. The current development package is for isolated testing.

**Installation after approval.** Back up the existing client files and server configuration and record the active versions and catalog checkpoint. Verify the release manifest and exact host hashes against independently supplied pins. With the game closed, stage the approved client files in the documented locations for the authorized loader and bridge. Use the approved catalog enrollment procedure and the matching server package. Keep ordinary PC and Android clients on the stock path. Verify the loaded versions and stock fallback before enabling assignments. Stop on a mismatch or incomplete verification.

**Rollback.** Disable new assignments and revoke active sessions. Close the game and stop the affected server before restoring files. Restore the previous approved client and server versions, configuration and component list together. Remove only files introduced by that release. Preserve the trusted catalog high-water mark and evidence. If the old catalog is below the accepted revision, stay stock until an authorized compatible package is available. Verify a stock join, normal gameplay and clean disconnect. For the private instance use the [existing deployment rollback](pterodactyl-development-deployment.md#3-stage-accept-and-roll-back).
