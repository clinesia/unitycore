# UnityCore custom weapon acceptance test (isolated GTA-Vehicle)

Prepared 2026-12-24. Owner-performed. Run it only in `D:\UnityClientTesting\GTA-Vehicle`, never in GTA-Clean and never with a production server or SA-MP.

## 1. Prepared environment

| Item | Value |
| --- | --- |
| Prototype | `GTA-Vehicle\UnityCoreNativePrototype.asi`, SHA-256 `B8AAE28ACEA0CB82EE9B2C2FA437278CEDD2C5084167B4994F93B52BAF4632DE` |
| INI | `GTA-Vehicle\UnityPrototype.ini`: `enabled=1`, the existing vehicle `fixture`, `weapon_fixture=D:\UnityClientTesting\weapon-fixture`, `stationary_only=0` |
| Weapon fixture | Signed with an ephemeral key; only `fixture.public` is kept. `weapon_a` = M4 visual, `weapon_b` = Country Rifle visual, both on base weapon AK-47 (model 355). Gunflash removed from the clones |
| Log | `GTA-Vehicle\UnityPrototype.log` |

**Use a throwaway save.** F9 puts an AK-47 with 120 rounds into the player's inventory. Do not save the game after the test.

## 2. Procedure

1. Start `GTA-Vehicle\gta_sa.exe` and load a single-player game. The log must show `driver_ready_F6_spawn_F7_arm_F8_stop gta_sa 1.0 EU` and `weapon_keys_F9_spawn_F10_arm_F8_stop gta_sa 1.0 EU`. Any `driver_disabled` line means the test stops here.
2. On foot, in a quiet open area, press **F9**. The log must show `test_peds_spawned player=… left=… right=… weapon_model=355`. Expected: the player holds an AK-47, and two peds stand about 4 m ahead (left and right) facing you, each holding an AK-47. All three still look stock.
3. Press **F10**. The log must show `weapons_prepared`, `gunflash_atomics_removed 2`, `gateway_installed_passthrough gta_sa 1.0 EU` and `weapon_routing_enabled`. Take a screenshot.

Then check, without aiming at or shooting the peds (civilians may flee):

| # | Check | Expected |
| --- | --- | --- |
| W1 | Independent appearances | Player: M4 visual (A). Left ped: Country Rifle visual (B). Right ped: stock AK-47. Exactly one weapon model per hand, with no stock AK overlapping a custom one |
| W2 | Hand attachment | Walk, run, crouch, turn: each custom weapon stays in the hand and follows the animation. Note any constant offset or rotation (expected from a different model origin) |
| W3 | Gameplay unchanged | Fire at an empty wall or the ground. Fire rate, sound, impact, clip of 30, ammo count and reload are those of the AK-47. Aiming works as stock |
| W4 | Muzzle flash | No muzzle flash on the custom weapon (known limitation). The right ped's stock weapon still shows its flash if it fires |
| W5 | Weapon switch | Switch the player to fists and back to the AK-47. The custom visual disappears with the switch and returns when the AK-47 is selected again. No crash and no stale model |
| W6 | Vehicle entry | Enter and leave a nearby car. The weapon is hidden in the car, and the custom visual returns on foot |
| W7 | Stop and restore | Press **F8**. The log shows `stopped user_stop` and `test_peds_released reason=user_stop released=2 gone=0 failed=0`. A `test_peds_release_incomplete_retained` line is a failure: record it, press **F8** again to retry the release, and stop the test. All weapons, including the player's, now look like the stock AK-47 |
| W8 | Repeated activation | Press **F9**, then **F10** again. Custom visuals return (log as in steps 2 and 3). Press **F8** |
| W9 | Vehicle regression | F6, F7, short drive, F8 behave as in the accepted vehicle test (custom A/B Sultans, stock third, restoration) |
| W10 | Shutdown | With the session stopped (F8), exit the game normally. No crash and no hang |

## 3. Stop criteria

Stop and report on any of these:
- a crash or hang;
- a `*_failed` line, `weapon_prepare_failed reason=…`, `presentation_restore_failed` or `stop_failed_routing_disabled_resources_retained`;
- `driver_disabled`;
- a custom weapon on the wrong ped;
- two weapon models in one hand;
- any change in ammo, damage or fire rate.

A ped that walks away, dies or despawns showing a stock weapon is expected (identity fallback). Press F8 and repeat.

## 4. Evidence to return

- `UnityPrototype.log`.
- Screenshots of step 3 (W1), W5 and W7.
- A pass/fail note per check W1 to W10.
