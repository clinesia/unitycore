# UnityCore — Phase 3B.2 custom vehicle runtime acceptance test

Prepared 2026-12-24 as revision 5.2: functional presentation (driving, paint, textures, wheels) and repeated activation, with the review remediation from section 2a (revision 5.1) and the wheel-discovery fix (revision 5.2). Scope is custom vehicle acceptance only. The developer launched nothing; the project owner starts the game manually.

## 1. Prepared environment

| Item | Location | SHA-256 / evidence |
| --- | --- | --- |
| Reference installation (unchanged) | `D:\UnityClientTesting\GTA-Clean` | 416 files; the path/size/timestamp manifest matches the pre-preparation record. `gta_sa.exe` `403EB9EC…A9B765` |
| Test installation | `D:\UnityClientTesting\GTA-Vehicle` | Verified copy of GTA-Clean, plus the files below |
| `gta_sa.exe` (1.0 EU) | GTA-Vehicle | `403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765` (approved `eu10` profile) |
| ASI loader `dinput8.dll` + `dinput8.ini` | GTA-Vehicle | Ultimate ASI Loader 10.1.3 (ThirteenAG, MIT), unchanged. `018BBFB4…258108` |
| `UnityCoreNativePrototype.asi` (revision 5.2) | GTA-Vehicle | `6B28D43BBBA544DEF55DEB1C8D240C65BFA8B62E43043CFA3C21DC9E93E6F054` (`build/vehicle-eu10`). Replaces 5.1 `73F97006…` and 5 `9FFC84F8…` (neither run) and revision 4 `BC74AA8E…` |
| `UnityPrototype.ini` | GTA-Vehicle | `enabled=1`, `fixture=D:\UnityClientTesting\vehicle-fixture`, **`stationary_only=0`** (driving presentation). The run 4 INI is archived |
| Shared textures (read only) | `GTA-Vehicle\models\generic\vehicle.txd` | `71F6557A…E951F`, identical to GTA-Clean. Read by the prototype; never modified |
| Signed fixture | `D:\UnityClientTesting\vehicle-fixture` | variant_a = stock **Elegy**, variant_b = stock **Infernus**, `base_model` 560 |
| Fallback fixture | `D:\UnityClientTesting\vehicle-fixture-markers` | Synthetic markers |
| Evidence archive | `D:\UnityClientTesting\vehicle-evidence\run1…run4` | Run 1–4 logs, run 3 crash dumps, and the run 4 INI |

Not present by design: the production `UnityCore.asi`, SA-MP, and any other ASI. The prototype still refuses to run with SA-MP: both F6 and Prepare check for `samp.dll`.

## 2. What changed in revision 5

Run 4 (owner) confirmed:
- F6 spawning works.
- F7 works without the earlier crash.
- Elegy and Infernus appear next to the stock Sultan.
- F8 stops and releases the cars.

Revision 5 addresses what run 4 left open:

| Area | Change |
| --- | --- |
| Paint | Each custom car is painted with its own primary and secondary colour from the game colour table (`CVehicle::m_nPrimaryColor/m_nSecondaryColor`, `ms_vehicleColourTable`). The paint is set just before the custom draw and restored just after it, the same way the game's own `SetEditableMaterials`/`ResetEditableMaterials` works |
| Textures | Run 4's flat look came mainly from shared textures. Vehicle DFFs take tyres, lights, dash, plates, scratches and generic detail from `models\generic\vehicle.txd`. These are now copied into the private dictionary, after the same native texture validation as fixture textures. Offline check with the real files: Elegy 9/9 and Infernus 10/10 missing textures resolved |
| Wheels | Every frame, each custom wheel takes the stock wheel's spin, steering, scale and side, plus the stock suspension travel. The wheel stays at the custom body's own wheel position. Restored after each draw |
| Driving | With `stationary_only=0`, a **moving** car shows the custom visual only while its wheels follow the stock wheels. Otherwise it shows the stock Sultan. Motion values must also be finite and plausible. `stationary_only=1` keeps the previous stationary-only behaviour |
| Repeated activation | F7 after F8 now reuses the retained, verified gateway trampoline. Run 4's `gateway_install_failed` is fixed |

Physics, collision, handling, damage and sound remain the stock Sultan's: only the drawing of the two custom cars is substituted.

New log lines:
- `generic_textures_loaded <bytes>` (once at start)
- `generic_textures_merged <count>` (after F7; expected `19`)
- `routing_enabled driving_wheels_mirrored`

History: revision 2 added F6; revision 3 fixed the F6 player position (char-based script commands); revision 4 fixed the F7 crash (gateway jump encoded for the wrong executable). Details are in `docs/phase3b2-vehicle-runtime.md` sections 9–12.

## 2a. Revision 5.1: review remediation

An independent review returned NO-GO for revision 5. Revision 5.1 resolves its three findings:

| Finding | Resolution |
| --- | --- |
| Partial wheel mirroring was accepted for moving cars | A moving custom car is drawn only if **every** custom wheel follows its stock wheel. Otherwise that frame shows the stock Sultan |
| (5.2) Incomplete wheel discovery could still pass the check | Completeness is no longer inferred from the frames that happen to be found. When F7 activates, a complete scan records each custom car's wheel count; F7 fails (`enable_failed`) if that scan is incomplete. While moving, every frame must walk the whole atomic list, read every frame, find exactly that many wheels and mirror all of them. Otherwise that frame shows the stock Sultan |
| A failed restore after a draw was silent | The failure is now recorded permanently for the session, and no custom draw happens again. The driver logs `presentation_restore_failed faults=0x… root=… dictionary=… presentation=…` and then stops the session (`stopped presentation_restore_failed`, cars released) |
| The texture chunk reader underflowed on 8–11 byte truncated headers | A complete 12-byte header is now required before the size check. Deterministic regression tests cover it |

## 3. Test steps

| Step | Action | Expected result |
| --- | --- | --- |
| 1 | Start `D:\UnityClientTesting\GTA-Vehicle\gta_sa.exe` manually and load single-player | Log: `generic_textures_loaded 1360296`, then `driver_ready_F6_spawn_F7_arm_F8_stop gta_sa 1.0 EU` |
| 2 | On foot, go to an open, flat area with about 15 m free in front of you, and face it | — |
| 3 | Press **F6** | Three Sultans appear side by side about 8 m ahead. Log: `test_vehicles_spawned …` |
| 4 | Screenshot, then press **F7** | Log: `prepared source=spawned …`, `gateway_installed_passthrough …`, `generic_textures_merged 19`, `routing_enabled driving_wheels_mirrored` |
| 5 | Screenshot | See section 4: paint, textures, wheels |
| 6 | Get into the **left** (Elegy-look) car and drive normally: straight, turns, braking, a few bumps or kerbs, then stop | The custom look **stays while driving**. Wheels spin with speed, front wheels steer, and wheels move with the suspension. Handling, speed, sound and collision are the Sultan's |
| 7 | Repeat step 6 with the **middle** (Infernus-look) car | Same as step 6 |
| 8 | Briefly drive the **right** car | Always the stock Sultan |
| 9 | Push a custom car into a wall at low speed | Sultan collision. Nothing passes through |
| 10 | Get out, screenshot, press **F8** | Log: `stopped user_stop`, `test_vehicles_released user_stop`. All cars immediately show the stock Sultan |
| 11 | **Repeated activation:** press **F6**, then **F7** | A new set spawns and is activated again: `gateway_installed_passthrough` and `routing_enabled …`, with **no** `gateway_install_failed`. The custom looks return |
| 12 | Press **F8**, then exit through the menu | Clean exit, no crash or hang |
| 13 (optional) | Set `stationary_only=1` and repeat steps 1–6 | Previous behaviour: moving cars show the stock Sultan |

Notes:
- After F8, released cars stay in the world until the game removes them.
- F7 without a live spawned set scans the pool and needs exactly three Sultans. Use F6 first.

## 4. Expected visual result

| Car | Appearance |
| --- | --- |
| Left | **Custom A** (Elegy body and wheels), painted in this car's own colours, with textured tyres, lights, dash and details |
| Middle | **Custom B** (Infernus body and wheels), with the same presentation |
| Right | Stock Sultan, unchanged |

Known and accepted for this revision (not failures):
- Doors, bonnet and boot always look closed and intact. Damage is not shown on the custom body.
- Lights use fixed neutral colours; they do not switch on or off.
- Plates come from the generic texture set, not the stock car's generated plate text.
- The custom body keeps its own proportions, so it may sit slightly differently from the Sultan collision box.
- A car with an unconventional wheel setup shows the stock Sultan while moving. The Elegy and Infernus fixtures are conventional.

These are failures:
- Grey custom cars.
- Untextured black or white tyres.
- Wheels that do not spin or steer while driving.
- A wheel floating away from the body.
- A custom car turning stock while driving normally with `stationary_only=0`.
- A custom look on the right car.
- A custom look after F8.
- `gateway_install_failed` in step 11.
- Any handling or collision change.

## 5. Stop criteria

Stop, record what happened, and send the evidence if any of these occur:
- A crash, freeze, exit hang, or graphical corruption.
- A log line containing `driver_disabled`, `_failed`, `load_timeout`, `spawn_interface_failure`, `presentation_restore_failed` or `stop_failed_routing_disabled_resources_retained`.
- `generic_textures_unavailable`. Not fatal, but report it.
- No `driver_ready…` line within about two minutes.
- Cars spawning inside buildings or falling through the ground. Press F8 and move to open ground; stop if it repeats.
- Any failure listed in section 4.

If a problem is visual and the game still runs, press **F8**, then exit normally.

If the game crashes, do not retry more than once. Send the newest `%LOCALAPPDATA%\CrashDumps\gta_sa.exe.<pid>.dmp`, `UnityPrototype.log` and `DINPUT8.log`.

## 6. Optional: your own custom DFF/TXD

```powershell
D:\unitycore\build\vehicle-eu10\Release\UnityCoreNativeFixture.exe D:\UnityClientTesting\vehicle-fixture-custom A.dff A.txd B.dff B.txd
```

Then set `fixture=D:\UnityClientTesting\vehicle-fixture-custom`.

## 7. Evidence to send back

1. `GTA-Vehicle\UnityPrototype.log` and `GTA-Vehicle\DINPUT8.log`.
2. Screenshots from steps 4, 5 and 10, at least one taken while driving each custom car (steps 6 and 7) with the front wheels turned, and one after step 11.
3. Pass or fail for each step, plus any observations.

## 8. Rollback

| Goal | Action |
| --- | --- |
| Return to stationary-only presentation | Set `stationary_only=1` in `GTA-Vehicle\UnityPrototype.ini` |
| Disable the prototype | Set `enabled=0` in `GTA-Vehicle\UnityPrototype.ini`, or delete that file. The ASI then stays fully dormant |
| Remove UnityCore from GTA-Vehicle | Delete `UnityCoreNativePrototype.asi`, `UnityPrototype.ini` and `UnityPrototype.log` |
| Remove the loader as well | Also delete `dinput8.dll`, `dinput8.ini` and `DINPUT8.log` |
| Full rollback | Delete `D:\UnityClientTesting\GTA-Vehicle`, `vehicle-fixture`, `vehicle-fixture-markers` and `vehicle-evidence` |

GTA-Clean was never modified. `vehicle.txd` is only read. Do not save the game while test cars exist.
