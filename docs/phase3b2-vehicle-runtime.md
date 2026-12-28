# UnityCore — Phase 3B.2 custom vehicle runtime

Date: 2026-12-24. Repository: `D:\unitycore`. Configuration: Win32 Release, MSVC v143.

## 1. Status

**PARTIAL: development runtime implemented and verified offline. The runtime acceptance run is ready for the project owner, pending approval.**

- Compatibility with the isolated test executable is established from static evidence. The runtime check of live bytes runs automatically before any binding.
- A self-contained owner-thread runtime driver now exists. The development prototype no longer needs an external SDK test driver.
- Real San Andreas vehicle DFF/TXD files now pass the native preflight and vehicle visual preparation. Before this change the existing preflight rejected every stock vehicle TXD.
- Nobody has launched GTA, installed a hook in a live game or modified an installation. No production connection was made. Production `UnityCore.asi` contains none of this functionality.

## 2. Compatibility of the isolated executable (root cause and resolution)

The fingerprint mismatch recorded in Phase 3B.2A has an identified cause. The two executables are two different known retail builds of the same release.

| Executable | SHA-256 | Build identity (entry signature used by ASI loaders) | Special section |
| --- | --- | --- | --- |
| `D:\Rockstar Games\GTA San Andreas\gta_sa.exe` (approved Phase 2/3A profile) | `F01A00CE…9343AC` | 1.0 US: `[0x82457C] == 0x94BF` | `.HOODLUM` |
| `D:\UnityClientTesting\GTA-Clean\gta_sa.exe` (and the identical Standard/Enhanced copies) | `403EB9EC…A9B765` | 1.0 EU: `[0x8245BC] == 0x94BF` | `.securom` |

Read-only static comparison of the two images (same image base `0x400000`, same section layout and SizeOfImage) gave these results:

| Area | Result |
| --- | --- |
| `CGame::Process` (0x53BEE0) and its call site and neighbour context at 0x53E977–0x53E98B | Byte-identical, same address |
| `CPools::GetVehicle` 0x54FFF0, `RegisterReference` 0x571B70, `CleanUpOldReference` 0x571A00, `CEntity::Render` 0x534310, draw return 0x5343A1 | Byte-identical, same address |
| Data globals: vehicle pool 0xB74494, `RwEngineInstance` 0xC97B24 | Identical operands inside identical function bodies |
| RpClump block (`RpClumpRender`, `RpClumpClone`, `RpClumpDestroy`, `RpClumpStreamRead`, `RpClumpForAllAtomics`, `RpAtomicClone`) | Bodies identical, relocated **+0x50**. The `RpClumpRender` entry bytes `8B 44 24 04 53 55 56 8B` are unchanged |
| RwStream / RwFrame / RwTexDictionary functions | Bodies identical, relocated **+0x40** |
| CALL at 0x53439C | Targets 0x749B70 (EU `RpClumpRender`), as expected |

Each mapping comes from a 32-byte signature search within ±0x400. It produced exactly one match per function. The only masked bytes were rel32 or absolute operands that point into relocated code.

Resolution: `src/native_host_profiles.h` adds a second exact-hash profile, `eu10`, with this address table. A `static_assert` guards the relocation. Selection remains exact-hash only, and the existing live-versus-disk 16-byte entry comparison runs before binding. The development prototype accepts a profile only when the build configuration also approves its hash, either through the existing `UNITYCORE_GTA_SHA256` or the new development-only `UNITYCORE_PROTOTYPE_HOST_SHA256` (empty by default). The production core and its compatibility gate are unchanged and still reject the 1.0 EU host.

## 3. Lifecycle interface used

There is no vendor SDK for San Andreas, and Phase 3B.2A's search of publisher documentation confirmed this. The integration therefore uses the interfaces this project has already accepted and documented, plus SDK-documented ABI:

| Contract | Implementation |
| --- | --- |
| Owner thread and safe point | The Phase 2B `CGame::Process` call site (0x53E981; plugin-sdk `Events::gameProcessEvent` location). The tick runs on the game thread after `CGame::Process` returns, outside rendering. Prepare, Pump, gateway install/restore, enable and stop run only there. |
| Patch technique | The same aligned 8-byte compare/exchange that preserves the neighbours. It is accepted only when the complete original instruction context is present, so any foreign hook fails closed. The module is pinned. |
| Draw substitution | The existing Phase 3B gateway at the profile's `RpClumpRender` entry, filtered by caller 0x5343A1. Stock clump, model, collision, handling and physics are untouched. |
| Eligibility | Read-only and allocation-free. The router revalidates identity, registration, model 560 and stock clump on every draw. The driver adds a stationary predicate (plugin-sdk `CPhysical::m_vecMoveSpeed` 0x44 and `m_vecTurnSpeed` 0x50, both below 0.001) by default. With `stationary_only=0` the predicate checks identity only. |
| Activation gate | Dormant unless `UnityPrototype.ini` next to the ASI sets `enabled=1`. F7 arms, F8 disables and stops. Stop restores the gateway exactly and releases resources. If stop fails, routing stays off and resources are retained. |

## 4. Vehicle visual preparation

`vehicle_visual_subset()` is a pure byte transform. It runs after the existing signed-manifest verification and preflight and produces the private clone:

- Removes `*_dam`, `*_vlo` and `extra*` atomics.
- Attaches the single `wheel` mesh to every `wheel_{l,r}{f,m,b}_dummy` through a new child frame. The frame carries the front wheel scale from model 560's entry in `data\vehicles.ide` (Sultan: 0.7), and left wheels are rotated 180° about Z, as in the stock at-rest orientation.
- Remaps SA paint and light placeholder material colours to fixed neutral colours, because the private clone never passes through `CVehicleModelInfo` colour setup.
- Revalidates the result.

The existing TXD preflight rejected all stock vehicle textures. Stock DXT1 and DXT3 textures record the RenderWare raster depth (16 for formats 565/4444) instead of the block bit depth. The check now also accepts a depth that matches the raster format: 16 for 1555/565/4444 and 32 for 8888. Per-mip size validation, hash and signature verification are unchanged. Inconsistent depths are still rejected, and regression tests cover both outcomes.

Checked against real game data (extracted read-only from GTA-Clean `gta3.img` into a temporary directory):

| Asset | Result |
| --- | --- |
| `sultan.dff/txd` | Preflight PASS. Subset 24 → 16 atomics (10 `_dam`, `chassis_vlo` and the template wheel removed; 4 wheels attached with correct left/right orientation). 18 primary placeholders remapped, 0 remaining |
| `elegy.dff/txd` | Preflight PASS. Subset 22 → 15 atomics, 4 wheels attached |
| Both used as variants A/B | Signed fixture created successfully |

## 5. Changed files

| File | Change |
| --- | --- |
| `src/native_host_profiles.h` (new) | Exact-hash 1.0 US and 1.0 EU profiles, shared identical addresses, relocation `static_assert` |
| `src/native_prototype.cpp` | Profile-aware compatibility, binding and gateway. Owner-thread runtime driver (INI gate, game-loop tick, F7/F8, Sultan pool discovery, predicates, log) |
| `src/native_visuals.hpp/.cpp` | `gatewayPatch(target, entry)`. The default entry is unchanged |
| `src/native_assets.h/.cpp` | `vehicle_visual_subset`, `prepare_vehicle_visual`, placeholder colour remap, raster-depth acceptance for compressed textures |
| `tests/native_assets.cpp`, `tests/native_visuals.cpp` | Subset, wheel, colour, texture-depth and EU gateway encoding regressions |
| `tests/native_fixture.h`, `tests/create_native_fixture.cpp` | Signs owner-supplied DFF/TXD variants with an ephemeral key after preflight. No private key is written |
| `CMakeLists.txt` | `UNITYCORE_PROTOTYPE_HOST_SHA256` (development only, default empty). The fixture tool links the preflight |
| `docs/phase3b2-vehicle-runtime.md` | This report |

## 6. Build and verification results (executed)

| Verification | Result |
| --- | --- |
| Baseline before changes: development build and CTest | PASS, 16/16 |
| Development build `build` (harness ON, existing cache) | PASS, no errors or warnings |
| Production build `build/phase3b-production` (harness OFF) | PASS. Exports unchanged (`InitializeASI`, `UnityCoreShutdown`, `UnityCoreStatus`), import set unchanged, 213,504 bytes, no prototype strings. New SHA-256 `5DA4C495…364D25` (`native_assets.cpp` is shared) |
| EU-approved prototype `build/vehicle-eu10` (`UNITYCORE_PROTOTYPE_HOST_SHA256=403EB9…`) | PASS: `build/vehicle-eu10/Release/UnityCoreNativePrototype.asi`, 232,960 bytes, SHA-256 `45F0C9B7EF5F801F91600FC8348166BC01EC39972BDED46BEA0740AFF9ACB25D` |
| Full CTest after all changes | **16/16 PASS** |
| Driver gate in a 32-bit non-GTA host (LoadLibrary) | No INI: dormant, no log. `enabled=0`: dormant. Invalid INI: `driver_disabled invalid_fixture_or_wheel_scale`. Non-GTA host: `driver_disabled host_profile_not_approved_or_engine_not_ready` after the bounded wait. No patch attempted |

Not executed: any GTA run. Live gateway, ABI, visuals, transforms, device loss and shutdown behaviour remain runtime evidence for the acceptance run below.

## 7. Minimal manual acceptance procedure (requires owner approval to run)

Prerequisites: a separate copy of the isolated installation, so that `GTA-Clean` itself stays unmodified, and the owner's own ASI loader. `GTA-Clean` has no loader; `GTA-Enhanced\dinput8.dll` is one.

1. Copy `D:\UnityClientTesting\GTA-Clean` to `D:\UnityClientTesting\GTA-Vehicle`. Into it, copy only `dinput8.dll` (ASI loader) and `D:\unitycore\build\vehicle-eu10\Release\UnityCoreNativePrototype.asi`. Do not add the production `UnityCore.asi` or any `native-test.txt` marker, because both would compete for the same call site.
2. Create the signed variants in a new directory outside the game folder:
   `D:\unitycore\build\vehicle-eu10\Release\UnityCoreNativeFixture.exe D:\UnityClientTesting\vehicle-fixture <A.dff> <A.txd> <B.dff> <B.txd>`
   The tool refuses an existing directory and reports any unsupported asset format. Without the four file arguments it produces the simple synthetic markers.
3. Create `D:\UnityClientTesting\GTA-Vehicle\UnityPrototype.ini`:
   ```ini
   [prototype]
   enabled=1
   fixture=D:\UnityClientTesting\vehicle-fixture
   stationary_only=1
   ```
   `wheel_scale=` is optional and is read from `data\vehicles.ide` by default.
4. Start `GTA-Vehicle\gta_sa.exe` and load a single-player game. `UnityPrototype.log` (next to the ASI) must show `driver_ready_press_F7_to_arm_F8_to_stop gta_sa 1.0 EU`. Any `driver_disabled …` line means the run stops there. Confirm that the game looks and behaves as in the baseline.
5. Put exactly three Sultans (model 560) in the world, parked side by side, using any spawning method you already use. Move away from other traffic Sultans: arming requires exactly three in the vehicle pool.
6. Press **F7**. The log must show `prepared custom_a=… custom_b=… stock=…`, `gateway_installed_passthrough` and `routing_enabled stationary_only`. Expected result: two Sultans show visual A and visual B, and the third stays the original Sultan. In pool-slot order, the first Sultan gets A, the second gets B and the third stays stock.
7. Drive and collide each car. Handling, collision and damage behaviour must be the stock Sultan's. With `stationary_only=1` a car shows the stock visual while it moves and the custom visual again when it stops. To test custom visuals while driving, rerun with `stationary_only=0`.
8. Press **F8** before exiting. The log must show `stopped user_stop`, and all three cars must show the stock visual. Exit normally.

Stop and report on: a crash, a hang, any `*_failed`/`driver_disabled` line, a custom visual on the wrong car, a duplicate body, a changed collision/handling, or `stop_failed_routing_disabled_resources_retained`. Send `UnityPrototype.log` and screenshots of steps 4, 6 and 8.

## 8. Known limitations and remaining blockers

> This table describes the single-player prototype. The player module `UnityCoreModels.asi` (`src/model_runtime.cpp`) mirrors wheels, paint, paint jobs, doors, bonnet and boot, merges the shared `vehicle.txd` textures and draws tuning components on top of the custom body (`src/model_parts.cpp`). Body damage is still not mirrored. The reflection data of car materials (MatFX environment map, reflection and specular plugins) is kept when it has exactly the form that the stock cars use; any other form is dropped, and the paint then stays matte. The module gives the custom body the game's own reflective car pipeline (`0x5D5B40`), unless an addon changed that code. Weapons keep no reflection data. Doors, tuning and reflections are tested offline only until an in-game run is recorded.

| Item | Status |
| --- | --- |
| Live runtime evidence (gateway passthrough, visuals, transforms, restore) | Pending the owner's acceptance run. This is the next gate |
| SecuROM 1.0 EU executable together with the owner's ASI loader | Unverified. The worker waits up to about 2 minutes for the exact profile and the engine |
| Wheels on the custom visual | Static at the stock at-rest pose. They do not spin or steer, and the suspension does not move |
| Doors, bonnet, boot and damage on the custom visual | Shown as the intact `_ok` parts. Stock damage is not mirrored |
| Paint | Fixed neutral colours. Per-vehicle colours are not mirrored |
| Textures from the shared `vehicle.txd` | Not linked to the private TXD. Affected materials render untextured |
| Device loss (Alt-Tab) and exit without F8 | Not specifically handled by the driver. Press F8 before exiting |
| Arming | Requires exactly three Sultans. Assignment follows pool-slot order |
| Production integration and custom weapons | Out of scope until vehicle runtime acceptance passes |

## 9. Revision 2 (2026-12-24): F6 test-vehicle spawning and first runtime evidence

- **SA-MP evaluated and rejected for this test.** The prototype's `samp.dll` guard must stay. SA-MP owns the 0x53E981 call site, and the available SA-MP 0.3.8 / 1.0 EU client combination is not approved.
- **F6 (development only)** spawns three Sultans 8 m in front of the player, 4 m apart and facing the player. It runs stock script commands through `CRunningScript::ProcessOneCommand` (0x469EB0). This is the documented plugin-sdk `CallCommandById` flow:
  - zeroed 0xE0-byte script state, non-mission;
  - opcode plus typed arguments;
  - outputs read from the locals at 0x3C;
  - the command must consume exactly the encoded bytes.
- `ProcessOneCommand` is plain code, byte-identical in both images, and is now part of the live-versus-disk entry check. `CRunningScript::Init` (0x4648E0) is a protection-section thunk in both images (`.HOODLUM` and `.securom`), so it is not called. The state is zero-initialised, as plugin-sdk's `memset` does.
- **Duplicates:** F6 is rejected while any spawned test car exists.
- **Arming:** F7 uses the spawned handles: left = A, middle = B, right = stock.
- **Release:** F8 releases the cars with `MARK_CAR_AS_NO_LONGER_NEEDED`, but only after a successful stop or while idle. If stop fails, the cars are retained.
- **Build and tests:** development, EU-prototype and production builds pass without warnings. CTest 16/16 PASS, including new script-encoding and placement tests. The driver gate tests were repeated on the new ASI. The production artifact is unchanged (`5DA4C495…`). The new ASI is `66E2B91A…1288`.
- **Run 1 (owner, 2026-12-24 00:07):**
  - Showed: the loader loaded the ASI on the real 1.0 EU executable; the exact `eu10` profile was accepted; the game-loop hook ran; pool reads worked; arm was safely rejected (`sultans=1`, then `2`).
  - Not yet established: gateway, visual, transform and cleanup behaviour.

**GO** for the owner's isolated runtime acceptance run with the procedure in `docs/phase3b2-vehicle-acceptance-test.md` (revision 2). **NO-GO** for production. Custom weapon work stays deferred until vehicle runtime acceptance is complete.

## 10. Revision 3 (2026-12-24): F6 player-position fix

- **Runtime evidence (owner run 2):** the line `driver_ready_F6_spawn_F7_arm_F8_stop gta_sa 1.0 EU` appeared, then three `spawn_rejected player_position_unavailable` lines, one for each F6 press.
- **Root cause (static, both executables):** `ProcessOneCommand` (0x469EB0) dispatches through the handler table at 0x8A6168. In handler 0, the jump-table entry for `GET_PLAYER_COORDINATES` (0x0054) points to that handler's default case (0x466C3A). In handler 3, the entry for `GET_PLAYER_HEADING` (0x0170) points to that handler's default case (0x47D0EA). The default case does not read the arguments. The exact-consumption check in `run()` then rejected the command, as designed. `IS_PLAYER_PLAYING` (0x0256) ran successfully earlier in the same attempt, so the script mechanism and the player state were working. The result is identical in 1.0 EU `403EB9EC…` and 1.0 US `F01A00CE…`.
- **Fix:** position and heading now come from the char-based SA commands `GET_PLAYER_CHAR` (0x01F5), `GET_CHAR_COORDINATES` (0x00A0) and `GET_CHAR_HEADING` (0x0172). The ids are from plugin-sdk `eScriptCommands.h`. These three commands and every other command the driver uses resolve to implemented cases in both executables: 0x00A5, 0x0175, 0x01C3, 0x0247, 0x0248, 0x0249, 0x0256 and 0x038B. No new engine addresses or memory access were added.
- **Diagnostics:** `run()` now returns an interface result and logs `spawn_interface_failure command=… reason=… consumed=… expected=…`. That line is separate from the player-state rejections (`spawn_rejected_player_state player_not_playing|player_char_unavailable|player_position_out_of_range`) and the game-state rejection (`spawn_rejected_game_state model_560_not_loaded`). The model request is now released on every exit path after `REQUEST_MODEL`.
- **Repeated F6:** input handling is unchanged. It fires on the key-down edge, and run 2 confirmed one attempt per press. A failed attempt leaves no state behind. After a successful spawn, further presses are refused until F8.
- **Build and tests:** the development, EU-prototype and production builds pass without warnings. CTest passes 16/16, including new encoding tests for the three char-based commands. The production artifact is unchanged (`5DA4C495…`). GTA-Clean is unchanged (416 files, manifest identical). The new ASI is `52F2AD60…E932` and is deployed to GTA-Vehicle. Run 2 logs are archived in `vehicle-evidence\run2-20261224`.
- **Not verified:** runtime behaviour of the new commands. This needs owner run 3.

## 11. Revision 4 (2026-12-24): F7 crash root cause and fix

- **Runtime evidence (owner run 3):** F6 passed. Both F7 attempts logged `prepared`, `gateway_installed_passthrough` and `routing_enabled`, then crashed within about a second. The crashes were `0xc0000005`, with EIP `0x00000100` and module unknown. Windows kept full dumps for both process ids (0x7888 and 0x7C94). They are archived in `vehicle-evidence\run3-20261224-f7crash`.
- **Analysis method:** a documented minidump stream reader (exception, thread, module and memory-list streams), plus `dumpbin /disasm` of the deployed ASI and of `gta_sa.exe`. No debugger attached to the game, and no game files were modified.
- **Confirmed root cause:** `UnityPrototypeInstallGateway` called `gatewayPatch(&hooked)`, relying on the default `entry = drawEntry`, the 1.0 US `RpClumpRender` address `0x749B20`. The bytes were written at the live 1.0 EU entry `0x749B70`, so the `JMP` resolved to `hooked + 0x50` = `asi+0x4E80`. That address is the last byte of `push [ebp+8]`.
  - The bytes there decode to `or al,ch; mov bl,[edx]; add bl,ch; or bh,bh; jne; call edi`.
  - Both dumps match this sequence: `EAX = clump | (ECX & 0xFF00) >> 8` = clump + 6; `EDI = 0x100` (the game's); a return address of `asi+0x4E8D` pushed directly beneath `CEntity::Render`'s `0x5343A1` slot; `activeDraws = 0`; and an intact `gateway` trampoline pointer.
  - The earlier unit test validated the EU encoding only when the entry was passed explicitly. The installer did not pass it.
- **Fix:**
  - `gatewayPatch` now requires an explicit entry.
  - The installer encodes against `liveEntry()`, decodes the result with the new `gatewayTarget` and refuses to install unless the decoded target equals `&hooked`.
  - The check runs before the trampoline is published, so a failure leaves no state behind.
  - Regression tests cover both profiles, the US-on-EU mis-encoding (`hook + 0x50`) and malformed patches.
  - No other hard-coded engine address remains in the F7 path. The trampoline and the stop/restore path already used `liveEntry()`.
- **Build and tests:** the development, EU-prototype and production builds pass without warnings. CTest passes 16/16. The production artifact is unchanged (`5DA4C495…`). GTA-Clean is unchanged (416 files, manifest identical). The new ASI is `BC74AA8E…B9E8` and is deployed to GTA-Vehicle.
- **Not verified:** the routed custom-visual draw path, which never ran before this fix. This needs owner run 4.

## 12. Revision 5 (2026-12-24): functional presentation and repeated activation

**Runtime evidence (owner run 4, logs archived in `vehicle-evidence\run4-20261224-poc`).** F6 and F7 worked, Elegy and Infernus visuals rendered next to the stock Sultan, and F8 stop and release worked. Three gaps remained:
- The custom cars were grey.
- Moving cars reverted to the stock Sultan, as `stationary_only=1` intends.
- F7 after F8 logged `stopped gateway_install_failed`, because the installer refused while the retained trampoline existed.

**Interfaces established before implementation (documented sources, all read-only from the game):**
- plugin-sdk `CAutomobile::m_aCarNodes` (VALIDATE_OFFSET 0x648) and `eCarNodes` (RF 2, RB 4, LF 5, LB 7).
- plugin-sdk `CVehicle::m_nPrimaryColor`/`m_nSecondaryColor` (0x434/0x435) and `CVehicleModelInfo::ms_vehicleColourTable` (0xB4E480). Its six code references sit at identical file offsets in the 1.0 EU and 1.0 US images.
- RenderWare `rwcore.h`/`rwplcore.h`/`rpworld.h` layouts (verbatim):
  - `RwFrame::modelling` at 0x10
  - `RwMatrix` row layout
  - `RpAtomic::geometry` at 0x18 and `inClumpLink` at 0x40
  - `RpGeometry::matList` at 0x20
  - `RpMaterial::color` at 0x04

  These agree with the disassembled `RpClumpRender` (link −0x40, frame at +4, callback at +0x48).
- gta-reversed `CVehicleModelInfo::PreprocessHierarchy` attaches the stock wheel atomic directly to the wheel dummy frame, so the stock dummy matrix carries spin, steering, scale and side. gta-reversed `SetEditableMaterials`/`ResetEditableMaterials` set the four marker colours per render from the colour table and restore them afterwards.

**Implementation:**
- **Per-draw presentation hooks** (`DrawRouter::enable(eligible, present, restore)`): `present` runs after the root transform and before the clone draw; `restore` always runs afterwards. If `present` refuses, the stock clump is drawn. If `restore` fails, routing is disabled. Everything is allocation-free and runs on the owner thread.
- **Paint:** materials still carrying the prepared neutral primary/secondary paint get the vehicle's colour-table entries for that one draw and are restored afterwards (alpha is kept). The same set/reset pattern as the stock path.
- **Wheels:** a clone wheel child frame is identified by the exact matrix written by `vehicle_visual_subset`; its parent dummy is mapped to the stock node by rest-position quadrant. The dummy receives `D = child⁻¹ · M_stock` (RenderWare row-vector convention), so `child · D` equals the stock wheel matrix whatever the composition order inside the game's `UpdateWheelMatrix`. Position is the clone's own wheel position plus the stock suspension travel relative to the stock rest height captured at Prepare. Applied with `RwFrameTransform` and restored after the draw.
- **Driving eligibility:** `stationary_only=0` now selects `eligibleDriving` (finite motion, |move| ≤ 5, |turn| ≤ 1) instead of identity-only. The presenter refuses a moving clone unless at least one wheel is mirrored. `stationary_only=1` is unchanged.
- **Shared textures:**
  - The worker reads `models\generic\vehicle.txd`. The read is off the game thread, limited to 8 MiB and logged.
  - `merge_generic_textures` (new `src/native_vehicle_textures.cpp`, prototype and test targets only) copies the referenced-but-missing textures into the private dictionary, then revalidates the whole result with the existing `validate_native_asset`.
  - Failure leaves the data unchanged and only degrades presentation.
  - Offline run against the real fixture and `vehicle.txd`: Elegy 9/9 and Infernus 10/10 resolved. A second merge adds 0.
- **Repeated activation:** `UnityPrototypeInstallGateway` reuses the retained trampoline only if its 12 bytes still exactly equal the expected trampoline for the live entry. Otherwise it fails closed.

**Tests (offline):**
- Paint marker classification.
- Wheel frame detection: scale, side, translation and rotation rejection.
- Node mapping.
- Wheel pose: `child · D == M_stock`, plus rejection of NaN, degenerate rows, excessive travel and scale mismatch.
- Layout constants.
- Router hook order (present → draw → restore), present refusal (stock drawn, state undone) and restore failure (routing disabled).
- Generic texture merge: unvalidated input, unmatched, malformed and invalid textures, case-insensitive single copy, idempotence, no duplicates, and probe-loadable output.

**Build:** the development, EU-prototype and production builds pass without warnings; CTest 16/16 PASS. The new ASI is `9FFC84F8…6E36`, deployed with `stationary_only=0`.

**Production artifact note:**
- `build/phase3b-production/Release/UnityCore.asi` was relinked during this revision. It now hashes `40C88765…4F5C`, replacing `5DA4C495…`.
- Cause: the merge function was first added to `src/native_assets.cpp`, which the production target also compiles. It was then moved to the prototype-only `src/native_vehicle_textures.cpp`, and `native_assets.cpp` is back to its previous content. The only remaining production-visible source change is one `friend` declaration in `native_assets.h`, which generates no code.
- Production sources therefore match the previous build in content, but the build is not bit-reproducible (no `/Brepro`). No copy of `5DA4C495…` was kept, so byte equivalence cannot be shown.
- No deployed production installation was touched.

**Not verified in game:** paint, textures, wheel mirroring while driving, and repeated activation. These need owner run 5.

## 13. Revision 5.1 (2026-12-24): review remediation

An independent review found three defects and returned NO-GO for run 5. All three are fixed. Nothing else changed.

1. **Partial wheel mirroring for moving cars.**
   - Defect: `presentClone` accepted a moving clone once a single wheel was mirrored.
   - Fix: the presenter now counts every clone wheel frame it finds, including frames whose stock node is missing or out of range, duplicates, and frames beyond the state capacity. The new pure rule `presentationComplete(stationary, wheelFrames, mirrored)` requires `wheelFrames > 0 && mirrored == wheelFrames` for a moving clone. A rejected presentation is undone and the stock clump is drawn.
   - Tests: a table of complete and partial cases. A mutation test with the old "≥1 wheel" rule fails the suite.
2. **Silent restore failure.**
   - Defect: on a failed undo, the router disabled itself while the driver stayed `Active` with no log line.
   - Fix:
     - `DrawRouter` keeps sticky fault bits (`faultRoot`, `faultDictionary`, `faultPresentation`) and refuses any clone draw while one is set; re-enabling cannot clear it.
     - `UnityPrototypeEnable` refuses a faulted router.
     - In the `Active` stage the driver logs `presentation_restore_failed faults=… root=… dictionary=… presentation=…` and runs the normal stop: entry restored, session ended, clone and template destroyed, which discards any un-restored clone state, and cars released. A failed stop still goes to `Faulted` with resources retained, as before.
   - Tests: on a separate router instance, the fault bit is set, stays set after re-enable, the stock clump is drawn, and other router instances are unaffected.
3. **Chunk header underflow** (`src/native_vehicle_textures.cpp`).
   - Defect: `take()` compared `input.size() - 12` after reading only 8 bytes.
   - Fix: it now requires a complete 12-byte header first. The bound rule is the testable `unity::detail::chunk_fits`.
   - Tests: `chunk_fits` rejects 0–11 available bytes at runtime and through `static_assert`; there are end-to-end rejections of truncated top-level and nested headers. A mutation test with the old comparison breaks the test build. The end-to-end cases alone did not detect the mutation in Release, because the undefined path was rejected later by chance, so the deterministic rule test was added.

**Build and verification:**
- The development, EU-prototype and production builds pass without warnings. CTest passes 16/16.
- The real-asset merge is unchanged: Elegy 9, Infernus 10, idempotent.
- The production artifact `build/phase3b-production/Release/UnityCore.asi` is preserved: `40C88765656421B19845C0CAD7EEA422017FC9C1D99866290BD71AFD9BBF4F5C` both before and after the rebuild, because no production source changed.
- GTA-Clean is unchanged (416 files, 0 differences).
- The new ASI is `73F97006…3C1E` and is deployed to GTA-Vehicle. The INI is unchanged (`6FFA0288…`, `stationary_only=0`).

## 14. Revision 5.2 (2026-12-24): wheel discovery completeness

**Remaining review blocker.** In 5.1, `wheelFrames` was incremented only when a wheel child frame was read successfully. An unreadable frame, an atomic without a frame, or a skipped atomic therefore reduced both the found count and the mirrored count, and `mirrored == found` could still pass.

**Fix (presentation completeness only):**
- **Shared scan.** New pure function `scanClone(clump, scale, read, visit, context)` in `native_visuals`. It walks the RpClump atomic list (head 0x08, link 0x40, bounded to 64 atomics) through an injected reader and classifies each atomic frame. It reports:
  - `walked`: the list returned to its head, and every atomic and link was readable.
  - `framesReadable`: every atomic frame and the parent dummy of every wheel frame were read.
  - `found`, and `aborted` (the visitor stopped the scan).
  The prototype presenter now runs paint and wheel mirroring as the scan's visitor.
- **Baseline.** At the owner-thread safe point, outside rendering, `UnityPrototypeEnable` scans each custom clone and stores its wheel frame count. If either scan is not walked and readable, Enable refuses (`enable_failed`). The baseline is cleared at Stop.
- **Rule.** `presentationComplete(stationary, {expected, found, mirrored, incomplete})` accepts a moving clone only if:
  - discovery was complete,
  - `expected > 0`,
  - `found == expected`,
  - `mirrored == expected`.
  If the clone is unknown, there is no baseline and the stock clump is drawn. If the atomic list cannot be walked or a write fails, the stock clump is always drawn, whether moving or stationary (unchanged).

**Regression coverage** (`tests/native_visuals.cpp`). The rule table covers complete, incomplete mirroring, incomplete discovery, unreadable frames, missing baseline and over-count cases. `scanClone` is tested on a synthetic x86 clump with an address-selective failing reader. Covered cases:
- complete scan
- unreadable wheel matrix (3 found and 3 mirrored still renders stock)
- unreadable frame header
- atomic without a frame
- wheel frame without a dummy
- unreadable atomic
- unreadable link
- truncated list
- cyclic list (bound)
- wrong scale
- visitor abort
- null inputs
- an empty clump

A mutation test with the 5.1 rule fails the suite (`FAIL 218`).

**Build and verification:**
- The development, EU-prototype and production builds pass without warnings. CTest passes 16/16.
- The production artifact is preserved: `40C88765656421B19845C0CAD7EEA422017FC9C1D99866290BD71AFD9BBF4F5C` before and after.
- GTA-Clean is unchanged (416 files, 0 differences).
- The new ASI is `6B28D43B…F054` and is deployed. The INI is unchanged (`6FFA0288…`).

The restore-failure handling and the texture header validation from 5.1 are unchanged.

## 15. Owner runtime acceptance and milestone closure (2026-12-24)

The owner ran the isolated runtime acceptance of revision 5.2 (prototype `6B28D43B…F054`, GTA-Vehicle, 1.0 EU). Result: **11/11 checks passed.**

Confirmed:
- Each custom vehicle shows its own visual, independently of the others.
- Paint and textures are correct.
- The custom visual persists while driving.
- Wheels rotate and steer.
- Stock handling and collision are unchanged.
- Restoration and repeated activation work.
- The game shuts down normally, without a crash.

Known limitations, observed and accepted:

| Observation | Cause |
| --- | --- |
| The interior looks incomplete | The private clone shows only the atomics kept by `vehicle_visual_subset`. Interior parts that depend on stock model-info setup are not reproduced |
| Body damage on the custom visual is not synchronized | Only the intact `_ok` parts are kept. Panel and door damage states are not mirrored. Superseded for the models runtime on 2026-12-27, see section 16 |
| Mechanical damage and smoke still work | They are stock gameplay and effects, unaffected by the draw substitution |
| Stock body damage appears after restoration | The stock clump always carried the damage. It becomes visible once the custom visual is withdrawn |

**The basic single-player custom vehicle milestone is closed.** The proposed backlog items below are not implemented:

| Backlog (proposed) | Scope |
| --- | --- |
| VB-1 Interior completeness | Keep and present the interior and dashboard atomics of the custom DFF, with their stock-equivalent material setup |
| VB-2 Body damage synchronization | Mirror panel and door damage state from the stock vehicle onto the clone's `_ok`/`_dam` atomics per draw |
| VB-3 Restoration presentation | Optionally hide stock damage at restoration or document it as expected. Owner decision |

The production artifact and GTA-Clean were not affected by the acceptance run. Development continues with custom weapon support (`docs/weapon-runtime.md`).

## 16. Models runtime: damage and number plates (2026-12-27)

`UnityCoreModels.asi` applies these per draw and undoes them after the draw. Verified offline only; in-game acceptance is pending.

- **Damage (VB-2):** each atomic of a car carries an intact (1) or damaged (2) flag behind its model id in the visibility plugin (`0x732370`). `0x6D2690` makes one of the two looks visible, or neither when the part fell off. The clone keeps its `_dam` atomics and follows the stock car per part: doors, bonnet, boot, bumpers, wings and windscreen. A part without a `_dam` atomic stays intact until it falls off. If the clone would exceed 64 atomics, all `_dam` atomics are left out.
- **Number plate:** the clone materials `carplate` and `carpback` receive the plate texture of the car being drawn and the plate background of the town.
- Broken lamps and flying parts are not mirrored. A part that flies off is still the stock model.
- **Draw order:** glass writes depth, so the left windows, drawn before the right doors, hid the inside of those doors. `vehicle_visual_subset` now puts opaque atomics first, partly translucent ones next and fully translucent ones last. Glass that shares an atomic with opaque parts can still hide what is drawn after it.
- Owner test of catalog revision 9 (2026-12-27): damage, repair, number plates and frame rate accepted. The owner accepted the draw order fix in game the same day.

## 17. Models runtime: custom model per vehicle (2026-12-27)

A stock car and its custom version share one base model and can exist side by side. The gamemode decides which vehicles are custom.

- **Signal:** the server starts the number plate text of a custom vehicle with `{C0DE01}` (`customPlateMark` in `src/model_hosts.h`, `CUSTOM_MODEL_PLATE_MARK` in the gamemode; both must match). SA-MP keeps the raw text and removes colour codes before it draws the plate. No protocol, server plugin or catalog change is needed.
- **Lookup:** `custom_vehicle` finds the game vehicle in the SA-MP vehicle pool and compares the start of its plate text. A vehicle that is not found, has no mark or cannot be read keeps the stock model.
- **samp.dll offsets (both approved 0.3.DL-R1 files):** net game pointer `0x2ACA24`, pools `+0x3DE`, vehicle pool `+0x0C`; pool objects `+0x1134`, used flags `+0x3074`, game vehicles `+0x4FB4`; SA-MP vehicle plate text `+0x93`.
- **Version mix:** an older ASI shows the custom model on every vehicle of the base model. This ASI with an older gamemode shows no custom vehicle.
- Weapons are still replaced for the whole weapon id.
- Verified offline: unit tests, and byte checks of the offsets against both samp.dll files. In-game acceptance is pending.
- **Mixed GTA setups (2026-12-27):** a US executable with the EU `samp.dll`, and an EU executable with the US `samp.dll`, are accepted too. The code of both approved `samp.dll` files is identical, so only the executable selects the game addresses. Dev 1.3.12 checks the live game loop on all four pairs. Missing audio.asi and unrelated mods are fine with stock neighbours. Addon variants must match the exact known jumps, both stubs and return slots in a loaded audio.asi of sufficient size. An unknown layout keeps stock models (samp_or_audio_hook_not_recognised). Installer acceptance alone does not establish runtime compatibility. Offline tests only.
