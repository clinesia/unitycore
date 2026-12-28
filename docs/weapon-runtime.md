# UnityCore V1: custom weapon support (development prototype)

Date: 2026-12-24. Scope: per-ped custom weapon appearance in the isolated single-player prototype. The stock weapon gameplay is unchanged. Builds on the accepted Phase 3B.2 vehicle runtime (`docs/phase3b2-vehicle-runtime.md`, section 15).

## 1. Status

**PASS for offline implementation and regression. Runtime acceptance is pending** and must be run by the owner (`docs/weapon-acceptance-test.md`). GTA was not launched.

## 2. Design (reuse of the accepted vehicle path)

| Concern | Implementation |
| --- | --- |
| Draw substitution | The same retained RpClumpRender gateway, owner thread and safe point. A weapon session configures the router with the two weapon draw call sites only. Every other call site, including the vehicle site 0x5343A1, draws stock |
| Weapon draw site | `CVisibilityPlugins::RenderWeaponPedsForPC` (0x732F30) copies the right-hand bone matrix into the weapon clump frame, then calls `RpClumpRender(ped->m_pWeaponObject)` at 0x733087 (return 0x73308C). For dual-wield it calls again at 0x733119 (return 0x73311E) with the mirrored left-hand matrix. The router copies the stock frame LTM onto the clone root for each call and restores it afterwards (the existing root/fault handling) |
| Entity binding | `LocalResolver` with ped operations. Lookup through `CPools::ms_pPedPool` 0xB74490 and `CPools::GetPed` 0x54FF90. The binding's model is the ped's current weapon model `CPed::m_nWeaponModelId` (+0x740), and its stock clump is `CPed::m_pWeaponObject` (+0x4F4). It is revalidated on every draw. A weapon switch, a deleted ped or a cleared reference falls back to the stock draw. Switching back to the base weapon shows the custom visual again |
| Clones | `FixedCloneSet`. One private clone per custom variant, made at Prepare through the existing `ResidentBackend` (verified read, native preflight, residency, `RpClumpClone`) and released at Stop (clones first, then templates) |
| Visual preparation | `weapon_visual_subset` removes the atomics of the `gunflash` frame. The game sets muzzle-flash alpha only on the stock clump (`CPed::SetGunFlashAlpha` / `ResetGunFlashAlpha`), so the flash would show permanently on a clone. The original DFF/TXD must pass the existing preflight unchanged, and the subset is validated again in full |
| Asset authorization | The production signed manifest authorizes vehicles only (400..611), and production must stay unchanged. Weapons use a separate development manifest, `UnityAssets\weapons.json` + `weapons.sig`, with the same security model: P-256 signature over the exact bytes first, strict schema (exact keys, no duplicate keys, bounded depth and count, weapon models 321..372, safe paths, lowercase SHA-256, unique ids and paths, rollback floor), and files only through `uc::security::LoadVerifiedFile`. Server-controlled authorization remains the production design. Weapon entries in the production schema need an owner-approved change (backlog WB-1) |
| Compatibility | Weapon Prepare additionally requires both call sites to be exactly `mov reg,[ebx+4F4h]; push reg; call <profile RpClumpRender>`. The exact host hash and the live-vs-disk entry checks are unchanged (`GetPed` was added to them). The SA-MP refusal is unchanged |

Address evidence: plugin-sdk (`CPed.h` VALIDATE_OFFSET 0x4F4/0x740, `CVisibilityPlugins.cpp` 0x732F30, `CPools.cpp` 0xB74490/0x54FF90, `eScriptCommands.h`, `eWeaponType.h`), confirmed by read-only static disassembly of the approved 1.0 EU executable:
- 0x732F30 dereferences +0x4F4 twice and makes both RpClumpRender calls.
- 0x54FF90 reads 0xB74490 with entry size 0x7C4.
- `CPed::AddWeaponModel` 0x5E5ED0 stores `CreateInstance()` at +0x4F4, the gunflash frame at +0x4F8 and the model at +0x740.
- The third RpClumpRender caller in CPed (0x5E7919) draws +0x4FC (goggles) and is not routed.

Model and type ids come from the game's `data\default.ide` (355 ak47, 356 m4, 357 cuntgun), `data\weapon.dat` (AK47 model 355) and `data\peds.ide` (7 male01, CIVMALE). No 1.0 US executable is available locally. On 1.0 US, the weapon call sites are therefore accepted only through the runtime byte check above.

## 3. Development test driver

- **F9** gives the player an AK-47 (type 30, 120 rounds). It then creates two `male01` peds 4 m ahead, 2.5 m to the left and right, facing the player, each holding an AK-47. Only stock script commands are used: `CREATE_CHAR` 0x009A, `SET_CHAR_HEADING` 0x0173, `GIVE_WEAPON_TO_CHAR` 0x01B2, `SET_CURRENT_CHAR_WEAPON` 0x01B9 and the existing model commands. A failed spawn releases what it created.
- **F10** binds player = custom A, left ped = custom B and right ped = stock. It prepares, installs the gateway and enables routing in one safe-point tick.
- **F8** stops the session and releases the test peds with `MARK_CHAR_AS_NO_LONGER_NEEDED` 0x01C2. In Idle it releases test peds and test vehicles. A ped whose release fails stays owned and tracked (`test_peds_release_incomplete_retained`); F8 retries the release, and F9 and F10 are refused (`test_ped_cleanup_pending_press_F8_to_retry_release`) until it resolves. See section 9.
- Vehicle and weapon sessions are mutually exclusive, and F6/F7/F9/F10 are ignored while a session is active. The vehicle keys and behaviour are unchanged.
- `weapon_fixture=` in `UnityPrototype.ini` enables F10. The INI gate (`enabled=1`) is unchanged.

## 4. Changed files

| File | Change |
| --- | --- |
| `src/native_weapon_assets.h/.cpp` (new, prototype/test only) | Weapon manifest verification and loading, gunflash subset, public-API preparation |
| `src/native_visuals.hpp/.cpp` | `LocalResolver` model parameter (default 560), `DrawRouter::configure` (call sites plus clone selector), `CloneSelector`, `FixedCloneSet`, weapon call site constants |
| `src/native_prototype.cpp` | Ped lookup and weapon entity ops, session kind, `UnityPrototypePrepareWeapons`, call-site byte check, weapon branches in Pump/Enable/Stop, F9/F10 driver, `weapon_fixture` setting |
| `src/native_host_profiles.h` | Ped pool, `GetPed`, ped weapon offsets, weapon render addresses |
| `src/native_script.hpp` | Five char and weapon opcodes |
| `tests/native_fixture.h`, `tests/create_native_fixture.cpp` | `--weapons` signed fixture mode |
| `tests/native_assets.cpp`, `tests/native_visuals.cpp` | Weapon regression tests (section 5) |
| `CMakeLists.txt` | `native_weapon_assets.cpp` in the prototype, fixture tool and native asset tests only |
| `docs/phase3b2-vehicle-runtime.md` | Section 15: vehicle acceptance, limitations and backlog |
| `docs/weapon-runtime.md`, `docs/weapon-acceptance-test.md` | This report and the manual procedure |

`src/native_assets.h` was changed once and then restored to its previous content (see section 6). No production source is changed.

## 5. Build and regression (executed)

| Verification | Result |
| --- | --- |
| Development build `build`, EU prototype `build/vehicle-eu10`, production `build/phase3b-production` | PASS, no errors or warnings |
| Full CTest | **16/16 PASS** |
| Weapon subset tests | Flash removal (case-insensitive, exact frame name), idempotence, flash-only rejection, malformed input, out-of-range frame, trailing padding, failing original rejected, revalidated output loadable by the native probe |
| Weapon manifest tests | Valid manifest, foreign key, tampered bytes, short signature, vehicle/out-of-range models, vehicle layout, empty list, traversal and rooted paths, wrong extension, uppercase hash, zero and oversized files, unknown and duplicate keys, duplicate id and path, invalid id, schema version, rollback, entry count, nesting. End to end: signed fixture → records → `LoadVerifiedFile` → preflight, tampered file (HashMismatch), missing signature, missing root |
| Weapon router tests | Clone at both weapon call sites (right and left hand matrices), stock at the vehicle and other call sites, the vehicle router ignores weapon draws, stock weapon for the unbound ped, weapon switch away and back, deleted ped, disable, release to an empty backend, load rejection and duplicate or invalid ids |
| Real game assets (extracted read-only from GTA-Clean `gta3.img`) | `ak47`, `m4`, `cuntgun`: preflight PASS, 1 gunflash atomic removed each, subset revalidated |
| Deployed fixture `D:\UnityClientTesting\weapon-fixture` (A = m4 visual, B = cuntgun visual, base 355) | Verified through the runtime path: manifest PASS, both records prepared |

Not executed: any GTA run. Live drawing, animation alignment and gameplay are runtime evidence for the acceptance procedure.

## 6. Artifacts and production isolation

| Artifact | SHA-256 |
| --- | --- |
| Prototype `build/vehicle-eu10/Release/UnityCoreNativePrototype.asi` (289,792 bytes), deployed to GTA-Vehicle (remediation build, section 9) | `B8AAE28ACEA0CB82EE9B2C2FA437278CEDD2C5084167B4994F93B52BAF4632DE` |
| `GTA-Vehicle\UnityPrototype.ini` (adds `weapon_fixture`; other values unchanged) | `A45179BD11EE9A115804104BA410D7CE27861787FE1CB0FD1808EF72CEB593D8` |
| Production `build/phase3b-production/Release/UnityCore.asi` | `CBB6C76E6F8248CA58BDF5412D073972D2216FCD91C31125DA74BB308020F2D4` (see incident) |
| Production archive `D:\UnityCoreArchive\production-CBB6C76E\UnityCore.asi` with `PROVENANCE.txt` (commit, configuration, toolchain) | `CBB6C76E6F8248CA58BDF5412D073972D2216FCD91C31125DA74BB308020F2D4`, unchanged after the remediation builds |
| GTA-Clean | 416 files, 0 differences from the baseline manifest |

**Production artifact incident.** During implementation, a `friend` declaration was added to `src/native_assets.h`, which is shared with the production target. The next build relinked production, and the build has no `/Brepro`, so it got a new link timestamp: `0C528BDA…` replaced the preserved `40C88765…`. No copy of `40C88765…` existed, so those exact bytes cannot be recovered.

Remediation:
- The declaration was removed. Weapon preparation now uses only the public native asset interface.
- The production sources are again identical to the inputs of the `40C88765…` build. The production-compiled headers are `events.h`, `assets.h`, `native_assets.h`, `gta_native_profile.h`, `offline_visuals.hpp`, `asset_security.h` and `asset_id.h`. Of these, only `native_assets.h` was touched, and it has been restored.
- `0C528BDA…` (built with the declaration) and `CBB6C76E…` (built without it) differ in exactly 2 bytes, both link timestamps (COFF header and debug directory). The declaration therefore changed no code, and the production code is unchanged.
- `CBB6C76E…` contains no prototype strings.
- `git diff --quiet HEAD` passes for every production-compiled source and header (`core.cpp`, `gta_native.cpp`, `native_assets.cpp/.h`, `offline_visuals.cpp/.hpp`, `assets.cpp/.h`, `asset_security.cpp/.h`, `asset_id.h`, `events.h`, `gta_native_profile.h`, `exports.def`, `version.rc.in`) against the owner's commit `d08a572`, which holds the revision 5.2 state. The production target definition in `CMakeLists.txt` is unchanged; only prototype and test target lines changed.

Recommendation: keep a copy of each accepted production artifact outside `build/`, or enable `/Brepro`. Either needs owner approval.

## 7. Known limitations

| Item | Detail |
| --- | --- |
| Muzzle flash | Not shown on custom weapons: the flash atomic is removed and the stock clump is not drawn while it is substituted (backlog WB-2) |
| Base weapon and bindings | Fixed to the AK-47 (355). Player = A, left ped = B, right ped = stock. Other weapons and peds draw stock |
| Grip alignment | The custom DFF is drawn at the stock hand matrix with its own model origin, so a different model can sit offset in the hand. Animations, aiming and reload are the AK-47's |
| Other draw paths | Weapons drawn by any other call site, for example world pickups and dropped weapons (entity path), stay stock |
| Dual-wield | Left-hand path verified statically and by unit test only. The AK-47 is not dual-wield |
| Authorization | Development weapon manifest only. A production schema extension needs owner approval (WB-1) |
| 1.0 US | No local executable. Weapon call sites are accepted only through the runtime byte check |
| F9 side effect | Puts an AK-47 with 120 rounds in the player's inventory. Use a throwaway save |
| Sessions | Vehicle and weapon sessions cannot run at the same time |

Proposed backlog (not implemented): WB-1 production manifest weapon entries (server-authorized), WB-2 muzzle flash on custom weapons (mirror the stock flash alpha onto a kept clone flash atomic), WB-3 configurable base weapons and bindings driven by server assignments, WB-4 simultaneous vehicle and weapon sessions.

## 8. Remaining blockers and recommendation

No implementation blocker. Pending: the owner's runtime acceptance (`docs/weapon-acceptance-test.md`) and owner acknowledgement of the production artifact incident.

**GO for isolated runtime testing in GTA-Vehicle. NO-GO for production.**

## 9. Remediation: test-ped cleanup ownership

Finding (independent review, blocking): when `MARK_CHAR_AS_NO_LONGER_NEEDED` failed, `releasePeds` still cleared the handle and logged `test_peds_released`. Ownership was lost, the release could not be retried, and F9 could create more peds.

Fix (prototype only):
- `script::OwnedHandles<N>` in `src/native_script.hpp` tracks script-created handles. A handle is forgotten only after a successful release, or when it no longer resolves in the ped pool (the game deleted it). A failed release keeps the handle and sets `cleanupPending`.
- `releasePeds` in `src/native_prototype.cpp` uses it. It logs `test_peds_released reason=… released=… gone=… failed=0` only when nothing failed; otherwise it logs `test_peds_release_incomplete_retained` with the counts, and returns false.
- F8 (Idle, or after Stop) retries the release of the retained handles only. F9 and F10 check `cleanupPending` first and are refused with `test_ped_cleanup_pending_press_F8_to_retry_release`.
- The vehicle test-car release (`releaseSpawned`) was not changed (outside this finding).

Regression (`tests/native_visuals.cpp`): empty release, partial failure (failed handle retained, released handle cleared, pending set), prune keeps a live failed handle, failing retry (no repeat call for already released handles), successful retry clears pending, a failed handle deleted by the game is pruned, a gone handle is not released, and a clean release of both peds.

Results: three build trees built, CTest 16/16 passed, `UnityCoreNativeVisualTests` run directly (exit 0). The production artifact was not relinked (timestamp 02:07, hash `CBB6C76E…`, equal to the archive). GTA-Clean 416 files, 0 differences. Not executed: any GTA run.

## 10. Runtime acceptance and milestone closure

Owner-reported result (2026-12-24): isolated Custom Weapon Runtime Run 1 in GTA-Vehicle with prototype `B8AAE28A…32DE`, **12/12 acceptance checks passed** (count as reported by the owner; the written procedure lists W1–W10). No defects were reported.

The basic single-player custom weapon milestone is **closed**. The cosmetic limitations in section 7 stay as documented (muzzle flash, fixed base weapon and bindings, grip offset, other draw paths stock), and backlog WB-1 to WB-3 is unchanged. WB-4 (simultaneous vehicle and weapon sessions) is implemented by the combined runtime, see `docs/combined-runtime.md`.

Note: since the combined runtime, the stop log lines carry the session, for example `stopped session=weapon reason=user_stop`, and F10 pressed during an active weapon session stops that session only.

## 11. UnityCoreModels.asi (Phase 5, 2026-12-27)

A separate ASI (`src/model_runtime.cpp`, targets in `cmake/models.cmake`) shows server-listed custom models inside SA-MP. The prototype and its guards are unchanged.

- It reads the signed catalog once at start from `%LOCALAPPDATA%\Unity Launcher\models\active` and writes `models\status.json`.
- Vehicles use draw routing with one shared clone per base model. Weapons, held or attached as objects, use a geometry swap on the game tick.
- It runs only on the exact file hashes in `src/model_hosts.cpp`. Any other host stays stock with state `host_unsupported`.
- A model that fails to load stays stock and is named in the status reason. An engine fault switches every custom model off for the session.

### Accepted hosts

| Host | gta_sa.exe | samp.dll | audio.asi |
| --- | --- | --- | --- |
| H1 | 1.0 EU `403EB9EC…B765` | `BCCDB297…CD4B` | none |
| H2 | 1.0 US `F01A00CE…43AC` | Addon `10D12316…2880` | `ED09D9F9…12C1` |

### Geometry functions

US addresses are 0x749D40, 0x74CCB0 and 0x74CCC0. The EU functions are byte-identical at +0x50: 0x749D90, 0x74CD00 and 0x74CD10. Pool getters 0x54FFF0, 0x54FF90 and 0x550050 are the same in both files.

### Vehicle colours above 127

The stock table at 0xB4E480 has 128 entries. SA-MP copies 0x100 colours to `samp+0x2A8E70` (code at samp RVA 0xAA980 to 0xAAA43: `mov ebx,102A8E70h; mov ecx,100h; rep movsd`) and patches the colour operands at 0x4C8390, 0x4C8399 (+1) and 0x4C83A3 (+2). The runtime accepts indexes 0 to 255 only when those operands point at the SA-MP table. Otherwise the limit stays 0 to 127.

This is static evidence plus unit tests. Colours of 128 and above have not been seen in the game yet.
