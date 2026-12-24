# UnityCore V1: combined vehicle and weapon runtime (development prototype)

## 1. Status

Implementation **PASS (offline)**. Runtime verification is pending the owner's combined acceptance run (section 8). No GTA run was executed for this change.

Scope:
1. The vehicle test-car cleanup defect in `releaseSpawned()` is fixed, with the same ownership model as the test-ped fix.
2. The vehicle and weapon cosmetic sessions can run at the same time, each with its own lifecycle, restoration, ownership and stock fallback.

Out of scope and unchanged:
- multiplayer integration;
- the production manifest;
- cosmetic backlog items VB-1 to VB-3 and WB-1 to WB-3;
- the production artifact.

## 2. Vehicle cleanup fix

`spawned` is now `script::OwnedHandles<3>`, the tracker already used for the test peds.

A vehicle handle is forgotten only in two cases:
- after a successful `MARK_CAR_AS_NO_LONGER_NEEDED`;
- when the handle no longer resolves to a model-560 vehicle (the game deleted it, or the slot holds another vehicle).

When a release fails:
- the handle stays owned and cleanup is marked pending;
- the log shows `test_vehicles_release_incomplete_retained reason=… released=… gone=… failed=…`;
- F8 retries only the retained handles;
- F6 and F7 are refused with `test_vehicle_cleanup_pending_press_F8_to_retry_release` until the cleanup resolves.

A clean release logs `test_vehicles_released reason=… released=… gone=… failed=0`. F6 still refuses while any owned car exists (`spawn_rejected_already_spawned`).

## 3. Combined runtime design

| Element | Vehicle session | Weapon session | Shared |
| --- | --- | --- | --- |
| Context | Registry, backend, resolver, `VisualSystem`, router | Backend, resolver, `FixedCloneSet`, router | none |
| Call sites routed | `0x53439C` (return `drawCaller`) | `0x73308C`, `0x73311E` | none, disjoint by construction |
| Authorization | Signed vehicle manifest | Signed weapon manifest | Same key model, separate fixtures |
| Presentation state | `wheelRest`, `expectedWheels`, wheel mirroring | none | none |
| Test entities | 3 cars (`spawned`) | 2 peds (`armedPeds`) | none |
| Gateway | | | One RpClumpRender entry patch and trampoline |

`SessionDispatch` (in `src/native_visuals.hpp/.cpp`) holds one router per session and one routing flag per session.
- **Draw routing.** A draw goes to the routed session whose router accepts its call site. Any other draw is the stock draw.
- **Disjoint call sites.** `attach` refuses a router whose call sites overlap with another attached session, so a draw can reach at most one session.
- **Detach.** `detach` is refused while the session is still routed.
- **Emergency switch.** `routeNone()` stops all routing.

The exports are now session-scoped: `UnityPrototypePump(session)`, `UnityPrototypeEnable(session, predicate)` and `UnityPrototypeStop(session)`, with 0 = vehicle and 1 = weapon. They are development-only and used only by the in-module driver.
- **Prepare.** `UnityPrototypePrepare` and `UnityPrototypePrepareWeapons` each refuse only their own existing session, and both sessions must use the same owner thread.
- **Gateway install.** `UnityPrototypeInstallGateway` installs the patch for the first session. A second session reuses it only after checking that the live entry still equals the patch (`gateway_shared_with_active_session`).
- **Stop.** `UnityPrototypeStop(session)` disables only that session's routing and releases only its clones and bindings. It clears vehicle presentation state only for the vehicle session. It restores the RpClumpRender entry only when no other session is attached.
- **Pump.** If the shared entry is no longer the patch, every session's routing is disabled.
- **Exception handler.** The game-tick exception handler disables all routing and faults each session that exists.

Driver keys:

| Key | Action |
| --- | --- |
| F6 | Spawn three Sultans (vehicle session idle only) |
| F7 | Arm vehicles. While loading or active: stop the vehicle session only (cars kept). While faulted: retry stop |
| F9 | Spawn the two armed peds (weapon session idle only) |
| F10 | Arm weapons. While active: stop the weapon session only (peds kept). While faulted: retry stop |
| F8 | Stop every non-idle session and release its test entities; release the entities of idle sessions; press again to retry |

At most one key action runs per tick, and both sessions are pumped every tick. A pump failure or presentation fault in one session stops only that session.

Log format change: stop lines carry the session, for example `stopped session=vehicle reason=user_stop`, `stopped session=weapon reason=user_toggle` and `stop_failed_routing_disabled_resources_retained session=… reason=…`.

Gameplay, physics, weapon behaviour, the compatibility checks (host profile, SA-MP rejection, weapon call-site byte check, gateway entry check) and manifest verification are unchanged.

## 4. Files changed

| File | Change |
| --- | --- |
| `src/native_visuals.hpp/.cpp` | `DrawRouter::accepts/callers`; `Session`, `SessionDispatch` |
| `src/native_prototype.cpp` | Per-session contexts, shared gateway, session-scoped exports, `releaseSpawned` on `OwnedHandles<3>`, per-session driver stages and keys |
| `tests/native_visuals.cpp` | Combined dispatch tests; vehicle ownership tests |
| `docs/combined-runtime.md` | This report and the acceptance procedure |
| `docs/weapon-runtime.md` | Section 10: owner acceptance and milestone closure |

Production-compiled files are not touched. `git diff --quiet HEAD` passes for every production source and header.

## 5. Regression (executed)

The dev, vehicle-eu10 (prototype) and phase3b-production build trees built with no errors or warnings. CTest passed 16/16, and `UnityCoreNativeVisualTests` was run directly (exit 0).

New coverage:
- **Dispatch:**
  - no routing without attachment;
  - duplicate attach refused;
  - attach refused for overlapping call sites;
  - stock draws while attached but not routed;
  - vehicle-only routing;
  - both sessions routed, each draw reaching only its own session, including the left-hand weapon site;
  - stock for the stock ped, the stock car, cross-site clumps and other call sites.
- **Lifecycle:**
  - weapon detach refused while routed;
  - weapon stop leaves the vehicle session routed and its visual states active;
  - the last session is reported as the gateway owner;
  - repeated weapon activation next to the running vehicle session;
  - vehicle stop first, with the weapon session still routed and the gateway still needed;
  - the `routeNone` emergency switch;
  - a null original render.
- **Vehicle ownership:**
  - owned cars block duplicate spawns;
  - partial release failure;
  - failing retry that does not touch released cars;
  - successful retry;
  - a reused handle with another model counts as gone and is never released;
  - a failed car destroyed by the game is pruned and spawning is allowed again.

Not executed: any GTA run.

## 6. Artifacts and isolated test configuration

| Item | SHA-256 |
| --- | --- |
| Prototype `UnityCoreNativePrototype.asi` (294,912 bytes, final remediation build, section 12), deployed to GTA-Vehicle | `B70AC2117BCC386C4A9C80A62060983483B0ECDA1F02E1BAE944A077DEC5DDD1` |
| `GTA-Vehicle\UnityPrototype.ini` (key comments updated; values unchanged) | `B6A1653D92381EBEEECE0D5AB54DDB4CE3E831FA9F37B9DAC0E93E41083894A9` |
| Production `build/phase3b-production/Release/UnityCore.asi` (not relinked, 02:07:41) | `CBB6C76E6F8248CA58BDF5412D073972D2216FCD91C31125DA74BB308020F2D4` |
| Archive `D:\UnityCoreArchive\production-CBB6C76E\UnityCore.asi` | `CBB6C76E…F2D4`, equal |
| GTA-Clean | 416 files, 0 differences from the baseline |

INI values: `enabled=1`, `fixture=D:\UnityClientTesting\vehicle-fixture`, `weapon_fixture=D:\UnityClientTesting\weapon-fixture`, `stationary_only=0`.

GTA-Vehicle code modules, recorded as found:

| File | Role | SHA-256 |
| --- | --- | --- |
| `gta_sa.exe` | 1.0 EU (approved) | `403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765` |
| `dinput8.dll` (2,938,088 bytes) | ASI loader. `dinput8.ini`: `DontLoadFromDllMain=1`, `DebugLog=1` | `018BBFB42FEBA335DDA89A8AC2F733BEAB22B7F2E3A0CACCE31053D50A258108` |
| `mousefix.asi` (48,128 bytes, 2013) | Third-party mouse fix, **present** and loaded by the ASI loader | `AA320C6E934CC1719FBC229C9EACD3BF61B32226D4B20225A3327FE12D6AD72E` |
| `UnityCoreNativePrototype.asi` | This prototype | see above |
| `vorbisFile.dll` | Stock game DLL | `A08923479000CEC366967FB8259E0920B7AA18859722C7DDA1415726BED4774F` |

No other `.asi` files and no `scripts` folder. `mousefix.asi` was present during the vehicle and weapon acceptance runs.

## 7. Known limitations

- All documented cosmetic limitations of the vehicle (VB-1 to VB-3) and weapon (section 7 of `weapon-runtime.md`) milestones remain.
- Bindings stay fixed: cars A/B/stock, player A / left ped B / right ped stock.
- Combined operation is verified offline only; the runtime run is pending.
- A failed `MARK_CAR/CHAR_AS_NO_LONGER_NEEDED` retry assumes that repeating the command on a still-existing entity is safe; this is not verified at runtime.
- 1.0 US is not verified locally.
- Multiplayer is not started.

## 8. Combined runtime acceptance procedure

Preconditions: use GTA-Vehicle only, with a throwaway single-player save, no SA-MP, and the hashes from section 6. Before starting, delete or rename the old `UnityPrototype.log` so the new log contains only this run.

| # | Check | Steps and expected result |
| --- | --- | --- |
| C1 | Startup | Start `gta_sa.exe`, load the save. The log shows `driver_ready_F6_spawn_F7_arm_F8_stop`, `weapon_keys_F9_spawn_F10_arm_F8_stop` and `combined_sessions_F7_toggle_vehicle_F10_toggle_weapon_F8_stop_all`, all with `gta_sa 1.0 EU` |
| C2 | Vehicles first | F6, then F7. The log shows `test_vehicles_spawned`, `prepared`, `gateway_installed_passthrough`, `routing_enabled`. Left car A, middle car B, right car stock |
| C3 | Weapons next to vehicles | F9, then F10. The log shows `test_peds_spawned`, `weapons_prepared`, `gateway_shared_with_active_session`, `weapon_routing_enabled`. Player A, left ped B, right ped stock; the three cars keep their visuals |
| C4 | Coexistence in play | Fire the weapon, switch weapons and back, enter custom car A, drive, exit. Vehicle visuals and wheels behave as in the accepted vehicle test; weapon visuals return after exiting the car; handling, firing and damage are stock |
| C5 | Weapon session stop only | F10. The log shows `stopped session=weapon reason=user_toggle`. All weapons look stock; the cars stay custom; the peds stay |
| C6 | Weapon re-arm | F10. The log shows `gateway_shared_with_active_session` and `weapon_routing_enabled`. Custom weapons return |
| C7 | Vehicle session stop only | F7. The log shows `stopped session=vehicle reason=user_toggle`. All cars look stock; the weapons stay custom |
| C8 | Vehicle re-arm | F7. The log shows `prepared`, `gateway_shared_with_active_session`, `routing_enabled`. Custom cars return |
| C9 | Stop all | F8. The log shows `stopped session=vehicle reason=user_stop`, `test_vehicles_released reason=user_stop released=3 gone=0 failed=0 uncertain=0`, `stopped session=weapon reason=user_stop`, `test_peds_released reason=user_stop released=2 gone=0 failed=0 uncertain=0`. Everything looks stock |
| C10 | Reverse order | F9, F10 (`gateway_installed_passthrough`), then F6, F7 (`gateway_shared_with_active_session`). All visuals as in C2 and C3. Then F7 (vehicle stop only; weapons stay custom), then F8 |
| C11 | Duplicate protection | F6, then F6 again: `spawn_rejected_already_spawned`. F9, then F9 again: `weapon_spawn_rejected_already_spawned`. F8 releases both groups |
| C12 | Shutdown | With everything stopped, exit the game normally. No crash, no hang |

Failure indicators (record the log and stop the test):
- any `*_release_incomplete_retained`, `*_ownership_unresolved_*`, `shared_render_state_fault`, `stop_failed_routing_disabled_resources_retained`, `presentation_restore_failed`, `*_interface_failure` or `driver_disabled` line;
- a custom visual on a stock entity;
- a stock visual on a bound entity while its session is active;
- a crash or a freeze.

On a retained release, press F8 once more and record whether it resolves.

Evidence to return: `UnityPrototype.log`, `DINPUT8.log`, and screenshots for C3, C5, C7 and C9.

## 9. Recommendation

**GO for the combined isolated runtime test in GTA-Vehicle. NO-GO for production and multiplayer.**

## 10. Remediation: independent review NO-GO findings

**Finding 1: vehicle ownership uncertainty.**
- `script::EntityState` now has three values: `Present`, `Removed` and `Unknown`.
- The prototype's `probeIn` returns `Removed` only when readable pool data proves the slot is free, out of range or reused. A test vehicle is also `Removed` when its readable model is no longer 560.
- Any unreadable data returns `Unknown`: pool pointer, pool header, flag byte, the getter returning null, or the model field.
- `OwnedHandles` keeps an `Unknown` handle and never releases it blind. It counts the handle as `uncertain`, keeps cleanup pending, and `prune` reports it.
- F6/F7 are refused with `test_vehicle_ownership_unresolved_press_F8_to_retry_release`, and F8 retries.
- Release logs now include `uncertain=…`.
- The test peds use the same probe (`test_ped_ownership_unresolved_…`), because they share the tracker and the pool reader.

**Finding 2: shared rendering-state restoration failure.**
- The engine's current texture dictionary is shared by both sessions. When any routed draw ends with `faultDictionary`, `SessionDispatch` sets a sticky `sharedFault` and switches every session's routing off.
- After that, `route(on)` and `SessionLifecycle::enable` are refused for the rest of the process.
- On the next tick the driver logs `shared_render_state_fault` and stops both sessions.
- The backend still refuses to destroy a dictionary that is current, so a session that cannot be released safely stays Faulted with its resources retained.
- New F7/F10 arming is refused with `shared_render_state_fault_restart_game`.
- Root and presentation faults remain session-local, because they touch only that session's private clone.

**Finding 3: combined lifecycle regression.**
- The gateway orchestration now lives in `SessionLifecycle` (`src/native_visuals.hpp`), with injected `GatewayOps` (install, restore, intact). It covers:
  - acquire: install for the first session, intact-verified reuse for the next;
  - enable;
  - stop: routing off, entry restored only by the last attached session, session teardown, detach.
- The prototype exports `UnityPrototypeInstallGateway`, `UnityPrototypeEnable` and `UnityPrototypeStop` use it. The engine operations are the previous entry patch, restore and verification code, unchanged.

**Regression added (`tests/native_visuals.cpp`).**
- **Lifecycle:** vehicle-first and weapon-first activation, each with both shutdown orders, using real routers, the weapon clone set and resolver teardown over a simulated entry. Each order checks:
  - one install, and a shared reuse by the second session;
  - the entry stays patched until the last stop, then exactly one restore;
  - the remaining session stays unaffected;
  - stock fallback after shutdown;
  - re-activation installs a fresh patch.
- **Restore failure:** a last-session restore failure keeps the session attached, unrouted and retryable.
- **Gateway refusals:** install failure, and a foreign entry change refused for both acquire and enable.
- **Shared dictionary fault** with both sessions active:
  - a vehicle clone draw whose dictionary cannot be restored switches both sessions to stock and sets the sticky fault;
  - re-enable is refused even after the engine state recovers;
  - both sessions still stop safely, with exactly one restore.
- **Uncertain entity state:** prune keeps and reports the handle; release never touches it; retry while unreadable; retry after it becomes readable and present; confirmed removal; a mixed failed and uncertain state.
- A mutation check, with the shared-fault branch disabled, made the suite fail at the shared-fault assertion. The branch was then restored.

Results: three build trees built with no errors or warnings, CTest 16/16 passed, and `UnityCoreNativeVisualTests` was run directly (exit 0). The production artifact was not relinked (`CBB6C76E…`, equal to the archive). GTA-Clean shows 416 files and 0 differences. `mousefix.asi`, `dinput8.dll/.ini` and `UnityPrototype.ini` are unchanged. Not executed: any GTA run.

## 11. Combined Runtime Run 1 failure and remediation

**Evidence.** The owner's run was archived before the update at `D:\UnityCoreArchive\runtime-evidence\combined-run1\`:

| File | SHA-256 |
| --- | --- |
| `UnityPrototype.log` (142 lines) | `73133D93FB6F97C59C1AAA7C403261E02C5CE5EBEBDFCB1C4392761318C733B6` |
| `DINPUT8.log` | `3FF38E7A…A87E` |
| `UnityPrototype.ini` | `B6A1653D…94A9` |
| Prototype under test | `9CC19E80…3932` |

`SHA256SUMS.txt` lists the full hashes. The log was then removed from GTA-Vehicle so that the next run starts with an empty log; the archived copy was verified byte-identical with `cmp`.

**Observed.**
- With the vehicle session routing, every F10 logged `weapon_prepare_failed reason=host_not_approved`.
- After `stopped session=vehicle reason=user_toggle`, the weapon session prepared and enabled.
- With the weapon session active, F7 logged `prepare_failed`.
- After `stopped session=weapon`, the vehicle session prepared again.

**Confirmed root cause.**
1. Both Prepare exports call `compatible()`.
2. `compatible()` compares 16 live bytes at every bound engine entry with the approved on-disk PE bytes, and that includes `clumpRender`, the RpClumpRender entry.
3. The first session's gateway writes an 8-byte JMP at that entry, so the live span no longer equals the disk bytes.
4. `compatible()` therefore returns null. The weapon Prepare reports this as `host_not_approved`; the vehicle Prepare returns false before any logging reason.
5. When the first session stops as the last attached session, the entry is restored and validation passes again, which matches the log.

The combined design shared the gateway for installation and enabling, but host validation in Prepare still required a pristine entry. The offline tests did not catch this because they did not model `compatible()` with an installed gateway.

**Correction.**
- New function `entrySpanApproved(live, disk, entry, hook)` in `src/native_visuals.hpp/.cpp`. A span is approved when it equals the disk bytes. Only while this module's own gateway is installed (`SessionLifecycle::installed()`), it is also approved when all of these hold:
  - the first 8 live bytes are exactly `gatewayPatch(&hooked, entry)`, encoded for this entry and targeting this module's hook;
  - the on-disk bytes begin with `originalEntry`;
  - bytes 8–15 still equal the disk.
- `compatible()` applies this only to the `clumpRender` span. All other spans, the executable SHA-256 and its approval, the image base, the PE checks, the memory protection checks and the engine-instance check are unchanged.
- After the final restore, the own patch is no longer accepted.

**Regression.**
- A new test runs for both activation orders, vehicle first and weapon first. It uses `SessionLifecycle` over a simulated 16-byte entry that the gateway really patches and restores. It verifies that:
  - the first Prepare is approved;
  - once the gateway is installed, the previous exact-disk comparison refuses (the observed failure) and the corrected check approves the second Prepare;
  - the second session shares the gateway;
  - shutdown in reverse order keeps the entry approved until the last stop, then restores the disk bytes;
  - the own patch is refused after the restore.
- These variants are rejected while the gateway is installed: a JMP to another target, altered padding byte 6, altered byte 7, altered code after the patch, a patch encoded for another entry (the US/EU offset), and unexpected on-disk code.
- Mutation check: restoring the exact-disk behaviour in `entrySpanApproved` made the suite fail at the second-Prepare assertion. The code was then restored.

Results: three build trees built with no errors or warnings, CTest 16/16 passed, and `UnityCoreNativeVisualTests` was run directly (exit 0). Production was not relinked (`CBB6C76E…`, equal to the archive). GTA-Clean shows 416 files and 0 differences. `mousefix.asi`, `dinput8.dll/.ini` and `UnityPrototype.ini` are unchanged. Not executed: any GTA run.

**Revised manual acceptance (Run 2).** Repeat checks C1–C12 from section 8 with this prototype. The log now starts empty.

The checks Run 1 could not pass:
- **C3:** with vehicles routing, F9 then F10 must log `weapons_prepared`, `gateway_shared_with_active_session` and `weapon_routing_enabled`. No `host_not_approved` may appear.
- **C8:** with weapons active, F7 must log `prepared`, `gateway_shared_with_active_session` and `routing_enabled`.
- **C10:** in the reverse order, weapons first, F7 must prepare the vehicles with `gateway_shared_with_active_session`.

`weapon_prepare_failed` or `prepare_failed` while the other session is active is a failure: record the log and stop the test.

## 12. Final remediation: fail closed on uncertain gateway integrity

Finding (independent review, `native_prototype.cpp` `gatewayOwned()`): host validation accepted this module's own gateway patch whenever the lifecycle said it was installed. A second session's Prepare also ran on and allocated native resources (context, registry, backend) even when an earlier patch or restore had left the entry state unproven (`patchUncertain`) or the live entry was no longer exactly our patch.

Correction (no new runtime mechanism, host validation not weakened):
- `GatewayOps` gains an optional `uncertain` operation. `SessionLifecycle::prepareAllowed()` is false when it reports uncertainty, or when our gateway is installed but the live entry is not intact.
- Both Prepare exports (`UnityPrototypePrepare`, `UnityPrototypePrepareWeapons`) call this gate first, before `compatible()` and before any context or native resource is created. The weapon export reports `reason=gateway_state_uncertain`.
- `gatewayOwned()`, which lets `compatible()` accept the own patch (section 11), now also requires `!patchUncertain`, so an uncertain patch is never approved.
- Cleanup, restore and stop paths are unchanged, so an uncertain session can still be stopped and restored.

Regression (`tests/native_visuals.cpp`), through the isolated lifecycle interfaces and the Prepare pattern (gate first, allocate only if allowed), in both activation orders:
- a pristine entry and an intact shared gateway are allowed (normal coexistence);
- a foreign change to the entry is refused with no allocation;
- an uncertain entry is refused with no allocation, and allowed again once proven;
- uncertainty after the final restore is also refused;
- an install that itself leaves the patch uncertain is recorded as installed, enable is refused, a later Prepare is refused, and the stop still restores;
- with no uncertainty callback, behaviour is unchanged.
- Mutation check: removing the uncertainty term from the gate made the suite fail at the no-allocation assertion. The code was then restored.

Results: three build trees built with no errors or warnings, CTest 16/16 passed, and `UnityCoreNativeVisualTests` was run directly (exit 0). Production was not relinked (`CBB6C76E…`, equal to the archive). GTA-Clean shows 416 files and 0 differences. The Run 1 evidence archive still verifies with `sha256sum -c`. `mousefix.asi`, `dinput8.dll/.ini` and `UnityPrototype.ini` are unchanged. Not executed: any GTA run.

Acceptance: repeat C1–C12 (sections 8 and 11) with this prototype; `weapon_prepare_failed reason=gateway_state_uncertain` is a failure to report.

## 13. Combined Runtime Run 2: owner acceptance and milestone closure

Owner-reported result (2026-12-24): **12/12 acceptance checks passed** in GTA-Vehicle with prototype `B70AC2117BCC386C4A9C80A62060983483B0ECDA1F02E1BAE944A077DEC5DDD1`.

Evidence archived at `D:\UnityCoreArchive\runtime-evidence\combined-run2\` (`SHA256SUMS.txt`):

| File | SHA-256 |
| --- | --- |
| `UnityPrototype.log` (2,789 bytes) | `3006B2CEC1CF76BBB90806E96DDCEC651B27568C3FF035E1CFD24607AC99F16F` |
| `DINPUT8.log` | `D9EC87C1BA082F3F2DC4742EB651349858632EB49D05B14875545FEAB8EB9936` |
| `UnityCoreNativePrototype.asi` (accepted prototype) | `B70AC2117BCC386C4A9C80A62060983483B0ECDA1F02E1BAE944A077DEC5DDD1` |
| `UnityPrototype.ini` | `B6A1653D92381EBEEECE0D5AB54DDB4CE3E831FA9F37B9DAC0E93E41083894A9` |
| `mousefix.asi` | `AA320C6E934CC1719FBC229C9EACD3BF61B32226D4B20225A3327FE12D6AD72E` |
| `dinput8.ini` | `B4FFC24F1735624B948C17D9FCA3096C5F40D994CAD21BF4076417B045AC4EC5` |

The log confirms:
- vehicle-first activation (`gateway_installed_passthrough`), then weapons with `gateway_shared_with_active_session`;
- independent stop and re-arm of each session;
- weapon-first activation followed by vehicles with a shared gateway;
- both F8 cleanups with `released=3 … failed=0 uncertain=0` and `released=2 … failed=0 uncertain=0`;
- no `host_not_approved`, `gateway_state_uncertain`, `*_incomplete_retained`, `shared_render_state_fault` or interface failure.

The **single-player combined vehicle and weapon runtime milestone is closed.** Documented cosmetic limitations (VB-1 to VB-3, weapon section 7) remain as backlog.
