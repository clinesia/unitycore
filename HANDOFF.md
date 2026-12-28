# UnityCore V1 handoff

**V1 asset delivery and persistent cache closed at 11/11 PASS. Startup rendering NO-GO.** Retain the exact stock host pair. Per-entity development is deferred. Resume at the [startup loading blocker](#outstanding-owner-action-and-resume-point).

## Accepted work

- Offline foundation closed. Single-player vehicle and weapon acceptance passed. Combined Runtime Run 2 passed 12/12. Preserve the accepted artifacts and host guards.
- Clean-stock multiplayer and local Pawn pairing passed. Remote transport, Debian 12 i386 deployment and private Pterodactyl startup passed. The standalone consumer receives server-authorized assignment metadata.
- [Remote Pairing Run 1](docs/server-integration.md#remote-pairing-run-1) is closed at 11/12 verified checks per the owner. Old-code rejection is owner-reported. Revocation with assignments active at disconnect lacks independent evidence. The fresh `snapshot 2 0` confirms an empty replacement session. Do not repeat accepted tests.

## Checkpoint — 2026-12-26

The previous session finalized the maintainer request, [integration checklist](docs/server-integration.md#client-bridge-integration-checklist), [minimum multiplayer acceptance](docs/server-integration.md#smallest-enhanced-acceptance-after-approval), [release and rollback checklist](docs/server-integration.md#v1-release-checklist) and [independent deployment checks](docs/pterodactyl-development-deployment.md#outstanding-deployment-checks-independent-of-rendering). The working tree contains those three documentation edits and this handoff. The staged clean `gta_sa.exe`, `samp.dll` and `samp.exe` hashes match the request. No approved bridge package or maintainer authorization was found.

### Independent bridge decision

Reviewed the current upstream revisions and compared the staged stock files. Akionka/rak-samp at `c658b939` (MIT) exposes vehicle and ped handle lookups. The staged `samp.dll` matches its DL-R1 probe hash and entry point. Its GTA service requires `A559AA77…BD26` while our executable is `F01A00CE…43AC`. The SDK's temporary handles and tick callbacks leave connection correlation, ordered invalidation, held-object identity, cosmetic draw and teardown unresolved. BlastHackNet/SAMP-API provides pool pointers. The two CEF projects target browser rendering. See the [pinned sources and full hashes](docs/server-integration.md#independent-client-bridge-review--2026-12-26).

Verification covered public source, licenses, local SHA-256 and the DLL PE entry point. No dependency was installed, built or executed. The host mismatch and missing lifecycle contract block integration and runtime tests. Native multiplayer rendering remains disabled.

### Internal bridge implementation

- [ClientBridge](tools/server_dev/client_bridge.cpp) is a development-only static library. [DevLink](tools/dev_link_main.cpp#L155) creates it after proof verification for both carriers. It checks the signed catalog, paired session and full snapshot before publishing. Any malformed or withdrawn session closes permanently. Transport failure destroys the connection-owned bridge. The shared ID offset moved from [pairing_component.cpp](tools/server_dev/pairing_component.cpp) to [pairing_protocol.h](tools/server_dev/pairing_protocol.h). The wire format is unchanged.
- The [planner](src/native_assignment_plan.cpp) carries local lifetime and held-object tokens. Each plan uses fresh observations scoped to the proof session, paired session, subject kind, raw server ID and generation. Missing or ambiguous observations, model mismatch, driving or missing held-object identity select stock for the affected subject. No local handles are retained across calls. A plan is valid only for its observation.
- [CMakeLists.txt](CMakeLists.txt) adds the library and [bridge regression](tests/client_bridge.cpp). Win32 Release built `UnityCoreDevLink` with remote TLS and both test executables in `build/server-dev/client-bridge`. The initial static OpenSSL link needed `-DOPENSSL_USE_STATIC_LIBS=TRUE` to include Windows certificate dependencies. The build passed with that setting. CTest passed 2/2 (`UnityCoreClientBridge`, `UnityCoreNativeAssignmentPlan`). Run `ctest --test-dir build/server-dev/client-bridge -C Release -R '^UnityCore(ClientBridge|NativeAssignmentPlan)$' --output-on-failure`.
- Tests use simulated observations. The consumer publishes snapshots, but only the tests supply local bindings and call `plan`. No game process, live transport test, new ASI, external SDK or deployment was involved. The [pinned review](docs/server-integration.md#independent-client-bridge-review--2026-12-26) remains the host evidence.

### Exact stock host check

- Added [host_identity.cpp](tools/server_dev/host_identity.cpp) and [host_identity.h](tools/server_dev/host_identity.h) to the development bridge in [CMakeLists.txt](CMakeLists.txt). [DevLink host-check](tools/dev_link_main.cpp#L245) verifies the exact SHA-256 pair, PE32 x86 headers, GTA image base, DL-R1 entry RVA, original US `RpClumpRender` entry bytes and the three vehicle and weapon call targets. [matchesLoadedHost](tools/server_dev/host_identity.cpp#L103) also checks the current executable, the loaded DLL path, both mapped PE headers and the live GTA draw spans using read-only Win32 APIs. These checks establish identity evidence only. The loaded check is compiled into the development library and has no activation path.
- Win32 Release `UnityCoreDevLink` and `UnityCoreClientBridgeTests` rebuilt successfully. [Bridge regression](tests/client_bridge.cpp) passed 1/1 including rejection of the test process and missing files. From the repo root run `& .\build\server-dev\client-bridge\Release\UnityCoreDevLink.exe host-check .\build\server-dev\GTA-Clean-Stock-US`. The clean pair passed with `stock_host_files_verified rendering_disabled`. The earlier `GTA-Stock-US` Addon DLL and the build output directory each failed with exit 1. The loaded check has no positive live result. No GTA launch, ASI build, production changes or deployment.
- The exact [GTA hash](src/gta_native_profile.h#L7) and [stock DLL hash](docs/stock-multiplayer-acceptance.md) match the owner target. The production [core guard](src/core.cpp#L133) requires `10D12316…B12880` and rejects the stock DLL. Preserve that check and the prototype's SA-MP refusal. The stock DLL has no exported API in the local `dumpbin /exports` result.
- The pinned MIT SDK requires [separate evidence for each build](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/docs/adr/0002-require-exact-target-identity-and-grade-b-evidence.md). Its [GTA service](https://github.com/Akionka/rak-samp/blob/c658b939a3d5b5be512b5b27ea869995bc37b44d/crates/modkit-abi/src/gta_sa.rs) exposes ticks and snapshots. Extending the hash selector would leave the authorized game connection, instance lifetime and draw callbacks unresolved. No SDK code was imported.

## V1 global model replacement — 2026-12-26

The owner deferred per-entity replacement beyond V1. Preserve the earlier bridge and evidence. Retain GTA SA 1.0 US `F01A00CE…43AC` and stock SA-MP 0.3.DL-R1 `BCCDB297…CD4B` on Win32.

- [Server selection](tools/server_dev/pairing_component.cpp#L87) reads `UNITYCORE_DEV_SULTAN_ASSET` and `UNITYCORE_DEV_AK47_ASSET` at startup. Omit a setting or use `-` for stock. Incorrect IDs, kinds or models disable the component. The [model request](tools/server_dev/model_selection.h) uses the existing authenticated pairing channel. Wait for `pending` before pairing and `models <session> <catalog-version> <sultan-ID-or-dash> <AK-ID-or-dash>` after pairing. Each choice applies model-wide. The per-entity wire format remains available.
- [DevLink](tools/dev_link_main.cpp#L146) provides `pair-models` for the protected pipe and `remote-models` for the existing mTLS arguments. The [model consumer](tools/server_dev/model_consumer.cpp) checks the full response against the verified schema-2 catalog, rechecks signed file hashes during native preparation and publishes both prepared assets together. Sultan 560 uses the vehicle loader. Weapon ID 30 uses model 355 and the weapon loader. Invalid responses clear both assets and close the consumer. Disconnect destroys the session. DevLink is a test client. A standalone ASI would run the consumer in-process.
- Before automatic delivery, [CMake](CMakeLists.txt#L172) builds the development library, server, consumer and [model regression](tests/model_selection.cpp). Win32 Release passed CTest 1/1, the signed A/B fixture run and the exact-pair file check. The [loopback regression](tests/server_pairing_loopback.ps1) passed with isolated open.mp 1.6.7.3218. Wrong session pin and different signed catalog were rejected. The unpaired client stayed pending. The paired consumer received `models 1 1 variant_a weapon_a`. Vehicle destruction and weapon change preceded game disconnect and `stock_fallback`. The server shut down cleanly. That run used preinstalled client fixtures. The delivery tests below supersede that workflow.

### Model-level interface decision

open.mp artwork adds object IDs. Plugin-SDK (zlib) exposes clump assignment and streaming operations. Mod Loader (MIT) injects files into game streaming. These interfaces lack documented guarantees that replacing a template updates all live instances, preserves stock vehicle structure, collision and weapon behavior, and restores resources safely during streaming or disconnect on this host. The SDK's vehicle and ped render callbacks lack a documented held-weapon substitution contract. No third-party code was imported. [Artwork](https://open.mp/docs/scripting/functions/AddSimpleModel) · [AK-47](https://open.mp/docs/scripting/resources/weaponids) · [Clump API](https://github.com/DK22Pac/plugin-sdk/blob/15f15b60bbf74c106e1b496ff92c98764abf4605/plugin_sa/game_sa/CClumpModelInfo.h) · [Streaming](https://github.com/DK22Pac/plugin-sdk/blob/15f15b60bbf74c106e1b496ff92c98764abf4605/plugin_sa/game_sa/CStreaming.h) · [Events](https://github.com/DK22Pac/plugin-sdk/blob/15f15b60bbf74c106e1b496ff92c98764abf4605/shared/Events.h) · [Mod Loader](https://github.com/thelink2012/modloader/blob/c44a5bdbf2e56223ca0023f25d4d2d1d996ec9b5/README.md)

### Automatic delivery and persistent cache — current checkpoint

The [development package](build/server-dev/global-models/acceptance) contains Windows x86 DevLink, model tests, the Windows server DLL, Debian 12 i386 server SO and SHA256SUMS. No assets, keys, game files or ASI are bundled. The Linux component resolves against the target loader and OpenSSL 3 with maximum GLIBC_2.33 and GLIBCXX_3.4.29. Use the matching new client and server.

- Point `UNITYCORE_DEV_CATALOG` at the private server directory containing the existing public pins, `catalog.json`, `catalog.sig` and the files named by the signed schema-2 catalog. This can be the VPS models directory with relative paths under it. Keep the session private key separate. The administrator registers the two model mappings with file sizes and hashes, increments `manifest_version` for changes, signs with the existing development signer and restarts the development component. Choose the active IDs through the two server settings above. The component validates and stages the selected files at startup. The stock artwork service and its object and skin registrations are independent.
- [DevLink](tools/dev_link_main.cpp#L146) model modes need only the trusted catalog and session public keys in the client root, plus existing TLS credentials for remote mode. The server's digest is authenticated by the existing fresh signed proof. The paired client retrieves the signed catalog and only the selected missing or damaged files. [Server requests](tools/server_dev/pairing_component.cpp) use bounded chunks over the existing pipe or mTLS connection. No client-supplied file paths. The existing `pair` and `remote` modes retain their local catalog requirement.
- [Model cache](tools/server_dev/model_cache.cpp) serializes updates with an exclusive lock. It verifies the signed catalog against the proof digest, rejects lower or conflicting revisions while a verified index exists, checks exact file size and SHA-256, and atomically publishes content-addressed files. It commits `model-cache/catalog.bin` only after both selected models pass native preparation. Old verified files may remain reusable. A damaged index fails closed. The existing limits are 256 KiB for the manifest, 8 MiB per file and 128 MiB per catalog, with a 60-second download deadline per file.
- Cached bytes confer no activation authority. A fresh paired response is required to select models. Prepared data is released after validation. The cache stores no active selection or game state. No startup replacement, restart prompt or ASI integration is enabled. The existing asset registry and host guards remain intact.
- Win32 Release and Debian i386 builds passed. [Model regression](tests/model_selection.cpp) passed 1/1, including a separate signed fixture run. The update test used a damaged transfer, preserved the previous catalog, reused unchanged files on revision 2, fetched only the missing file for a changed selection and rejected rollback. The [Windows loopback](tests/server_pairing_loopback.ps1) started with pins only, rejected the wrong session pin, verified pairing and stock fallback, downloaded four files, reused four on reconnect and repaired one corrupted texture. The Windows client also completed a cold download over mutual TLS from the isolated Linux server. Both servers shut down cleanly. No production or VPS deployment.

### Asset delivery acceptance closed — 2026-12-26

The owner reported 10/11 PASS. The only failure was a locked `unpaired.out` during cleanup. The owner confirmed all processes had exited. The [loopback script](tests/server_pairing_loopback.ps1) now waits for termination, retries exclusive file access for up to five seconds, redacts both output streams, removes leftover request files and reports PASS only after cleanup succeeds. Three residual outputs from the owner run were redacted before the rerun.

Only the affected `-Models` test was rerun at 14:03 +07:00 using the packaged client and matching staged Windows component. Exit 0. Wrong session pin rejected, unpaired consumer pending, paired selection `variant_a` and `weapon_a`, downloads/hits 4/0, 0/4 and 1/3, stock fallback and clean server exit. All ten output files were checked for pairing-code markers and 32-digit hex tokens with zero matches. No request files or test processes remained. The owner's host, signed fixture, transfer recovery and rollback results stand. **11/11 accepted.** No further delivery rerun is required.

### Owner-operated verification reference

Run from `D:\unitycore` with the existing development fixtures and an unused loopback port 17777. The staged `delivery` directory contains the NPC test gamemode and rebuilt server component. Use a dedicated PowerShell window with permission to run the script and read the development session key. No GTA is needed.

```powershell
$base = 'D:\unitycore\build\server-dev'
$build = "$base\global-models"
$bin = "$build\acceptance\windows-x86"
& "$bin\UnityCoreDevLink.exe" host-check "$base\GTA-Clean-Stock-US"
if ($LASTEXITCODE) { throw 'Host check failed' }
& "$bin\UnityCoreModelTests.exe" "$base\catalog" "$base\other-valid-catalog"
if ($LASTEXITCODE) { throw 'Model tests failed' }
& .\tests\server_pairing_loopback.ps1 -Models -Run "$build\delivery" -DevLink "$bin\UnityCoreDevLink.exe" -Catalog "$base\catalog" -SessionKey 'D:\UnityCoreDevTrust\server-dev-20261224\session.key' -WrongPin "$base\wrong-session-pin" -OtherCatalog "$base\other-valid-catalog"
```

Expect `stock_host_files_verified rendering_disabled`, `Cache update, failed transfer and rollback tests passed`, one wrong-pin rejection, `models 1 1 variant_a weapon_a` and `stock_fallback`. Verify the three cache lines in order.

```text
model_cache catalog=downloaded downloads=4 hits=0
model_cache catalog=cached downloads=0 hits=4
model_cache catalog=cached downloads=1 hits=3
```

The script stops the server, redacts codes and creates a fresh pins-only test directory under `delivery`. Close the test shell to discard its environment settings. For a separately authorized private development deployment use the existing [network and certificate runbook](docs/pterodactyl-development-deployment.md), the new Linux component, and the same `remote` arguments with `remote-models` and a dedicated pins-only client root. Never copy the private signing keys or server asset directory to the client.

## Outstanding owner action and resume point

The startup check remains blocked. The [production host check](src/core.cpp#L133) requires a different SA-MP DLL hash. The [prototype](src/native_prototype.cpp#L754) refuses SA-MP. The [native loader](src/native_assets.h#L63) can own a private clump and dictionary, but provides no supported startup registration of model-wide visuals. The previous SDK and Mod Loader findings remain applicable. No new authorization or compatible loading mechanism was supplied.

The owner selected native UnityCore loading. The focused SDK check found `CModelInfo::AddVehicleModel` and `AddWeaponModel` for model records, a single `CFileLoader::LoadClumpFile` call for a stream and model index, and RenderWare initialization and shutdown events. These provide no documented persistent visual override for existing stock model IDs, no guarantee that subsequent streaming uses a private clump, and no retirement barrier for outstanding instances. The SDK event declarations use call-site hooks, which require separate host authorization. [Model records](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CModelInfo.h) · [Loader](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CFileLoader.cpp) · [Events](https://github.com/DK22Pac/plugin-sdk/blob/master/shared/Events.h)

Obtain an authorized **startup-only** contract for the retained pair. Either a model-level visual provider that remains registered across streaming or a documented cosmetic draw callback covering all instances of models 560 and 355 would work. The latter must allow registration only at startup. Both require owner-thread ordering, stock fallback on authorization loss, a barrier before teardown and evidence that vehicle structure, collision, weapon behavior and animation remain stock. UnityCore owns the loader. No new runtime dependency, acceptance ASI or rendering tests were introduced. Preserve both host guards.

Resume at [syncModels](tools/server_dev/model_cache.cpp) and [ModelConsumer](tools/server_dev/model_consumer.cpp). Integrate the authenticated consumer in-process only with an approved host path. Require fresh selection before activation, revalidate cached bytes, and request restart only when the selected model content changes. Test two Sultans and two AK-47 holders, stock controls, streaming, disconnect, re-pairing and shutdown before release. No per-entity work, live swaps, automatic GTA launch or production deployment.
