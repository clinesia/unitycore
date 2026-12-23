# UnityCore Phase 3B.2 native prototype report

Date: 2026-12-23

## Status

**Phase 3B.2 — OPEN.** Development-only native residency, entity correlation, draw routing and an explicitly gated gateway are implemented and compiled. Offline adapter tests passed. Live runtime correctness is unverified. The prototype remains dormant on load, and a verified owner-thread runtime driver and pass-eligibility predicate are still required before the gateway may be used.

**Production deployment — NO-GO.** Phase 3B.1 remains closed and accepted.

## Implementation

- A separate harness-enabled `UnityCoreNativePrototype.asi` reuses the Phase 3B.1 `VisualSystem`, cache, tickets, leases, limits and safe-point retirement. Production `UnityCore.asi` has no prototype entry gateway, fixture assignments or test signer.
- The existing Phase 2 native loader now supports transferring a validated resident clump and private TXD to an owner. The original load/release probe retains its behavior. Signed DFF/TXD preparation uses the existing registry and exact verified bytes. Prototype loads are synchronous at an explicit owner-thread safe point, and completions use the existing consume-once polling contract.
- `ResidentBackend` keeps bounded template and private clone ownership. It restores the previously selected TXD immediately after loading, checks distinct clone/root ownership, destroys clones before templates and dictionaries, and disables routing while retaining uncertain resources on native cleanup failure.
- `LocalResolver` tracks three explicitly chosen Sultan pool handles. Bounds, occupied flag, pool generation, registered reference/list membership and model 560 are revalidated. Reference storage remains stable; an entity destroyed and replaced at the same address cannot inherit an old assignment. Ambiguous stock-clump matches fall back.
- A and B receive independent signed variants; C is observed for identity/ambiguity checks and has no visual assignment. The router filters the verified normal-draw caller, owner thread, validated stock clump, active clone and externally validated pass eligibility. It copies the stock root world transform onto the private clone, submits through the original draw function, restores the clone root and prior TXD, and returns the original stock pointer. It does not change the stock clump pointer, model, component caches, handling, physics or collision.
- The dev-only gateway code checks the approved executable, image base, live native entry spans, caller and exact render-entry bytes. It builds the Phase 3A seven-byte gateway and uses an exact aligned compare/exchange for install/restoration, preserving the eighth byte. It remains in original-render passthrough after explicit installation. A separate enable call requires active assets and a validated pass predicate. Module/trampoline storage is retained for process lifetime after publication. Conflict or cleanup uncertainty fails closed; no automatic hook is installed.
- The safe-point driver is an explicit integration contract. There is no live game-thread/renderer shutdown driver implementation or automatic unsupported-motion/damage/material/deferred-pass predicate in this checkpoint. These cannot be established from the accepted offline evidence alone. Do not call activation exports until those live boundaries have been established. The supplied fixture uses simple opaque markers to minimize visual-state assumptions.

## Verified native interfaces

All executable addresses below are from the accepted Phase 3A/2 profile for SHA-256 `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC`. The development compatibility gate verifies exact host hash, fixed image base, executable PE section ownership and matching 16-byte live entry spans before binding native functions. This is an implemented compatibility check; it has not been executed in GTA during this task.

| Interface | Evidence and use |
|---|---|
| Phase 2 RenderWare stream/TXD/clump load and destroy | Existing verified `RenderWareApi`: reused for private residency, transactional restoration and cleanup. |
| `RpClumpClone` 0x749F70, `RpClumpDestroy` 0x74A310 | Phase 3A verified profile, independent frame hierarchy and shared immutable geometry. Actual clone ABI/ownership remains a runtime gate. |
| `RwFrameGetLTM` 0x7F0990, `RwFrameTransform` 0x7F0F70, `RwFrameUpdateObjects` 0x7F0910 | Phase 3A verified profile; 64-byte, 16-byte-aligned SDK matrix, replace mode for the private root. |
| `CPools::GetVehicle` 0x54FFF0, pool pointer 0xB74494 | Verified Phase 3A profile and SDK CPool prefix/flag layout. Handle slot and generation are checked before lookup. |
| CEntity model and clump fields, CReference | SDK validates CEntity clump/model/reference offsets 0x18/0x22/0x24. CReference has next/member-pointer fields and size 8. Registration 0x571B70 and cleanup 0x571A00 are Phase 3A verified addresses; bounded membership scan detects silent registration failure. |
| `RpClumpRender` 0x749B20, caller return 0x5343A1 | Phase 3A verified caller and exact entry bytes. Gateway code implemented, installation/ABI/pass-through/quiescence pending live proof. |

SDK sources checked for ABI projections: [CPool](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CPool.h), [CPools](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CPools.h), [CEntity](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CEntity.h), [CReference](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CReference.h), [RenderWare frame API](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/rw/rwcore.h), [RenderWare object/matrix ABI](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/rw/rwplcore.h). The Phase 3A report contains the original on-disk disassembly and compatibility evidence.

## Changed files

| File | Change |
|---|---|
| `CMakeLists.txt` | Harness-only prototype ASI, native adapter test and fixture generator targets. Original production configuration preserved. |
| `src/native_assets.h`, `src/native_assets.cpp` | Shared transactional loader supports resident resource ownership while preserving probe behavior. |
| `src/native_visuals.hpp`, `src/native_visuals.cpp` | Bounded native backend, stable resolver, gated draw router and gateway entry encoding. |
| `src/native_prototype.cpp` | Development-only native compatibility checks, explicit lifecycle exports, gateway installation/restoration and local assignment source. |
| `tests/native_visuals.cpp` | Native adapter, distinct draw, wrong-thread/pass/caller, reference invalidation, transform/TXD restoration, cancellation and ownership assertions using fake engine functions and actual signed fixtures. |
| `tests/native_fixture.h`, `tests/create_native_fixture.cpp` | Isolated synthetic DFF/TXD generation and ephemeral development signing. |
| `PHASE3B_NATIVE_REPORT.md` | This report. |

Existing uncommitted Phase 3A and 3B.1 work was preserved. No commit or personal game installation change was made.

## Actual Windows x86 Release verification

MSVC Visual Studio 2022 Build Tools, Win32 Release. Full harness-enabled build and harness-disabled production build both exited 0. Following final development-source changes, only the two affected dev targets were rebuilt successfully. The consolidated CTest run then passed.

| Build output | Result |
|---|---|
| `build/Release/UnityCoreNativePrototype.asi` (204,800 bytes) | PASS |
| `build/Release/UnityCoreNativeVisualTests.exe` | PASS |
| `build/Release/UnityCoreNativeFixture.exe` | PASS |
| `build/phase3b-production/Release/UnityCore.asi` (213,504 bytes) | PASS |

Direct PE inspection confirmed x86 machine 0x014C and PE32 optional header 0x010B for both ASIs. The production-only project list contains only UnityCore, UnityCoreAssetSecurity and CMake utility projects.

Final CTest exit 0, **8/8 passed, zero failed**, 0.92 seconds.

| Suite | Result | Time |
|---|---|---:|
| UnityCoreNativeVisuals | PASS | 0.12 s |
| UnityCoreLifecycle | PASS | 0.07 s |
| UnityCoreRejectsUnsupportedHost | PASS | 0.09 s |
| UnityCoreStandalone | PASS | 0.21 s |
| UnityCoreAssetRegistry | PASS | 0.05 s |
| UnityCoreNativeAssets | PASS | 0.10 s |
| UnityCoreOfflineVisuals | PASS | 0.09 s |
| UnityCoreAssetSecurity | PASS | 0.18 s |

The native adapter test loads signed fixture data through the real registry and native byte preparation, with fake RenderWare functions. It verifies two independent clone submissions, C stock passthrough, caller and thread rejection, disabled/unsupported-pass fallback, root transform during draw and restoration after draw, prior TXD restoration, invalidated references, queued-load cancellation, gateway byte encoding and zero live fake clump/dictionary counters at teardown. Existing Phase 3B.1 randomized tests and Phase 1/2 regressions ran in the same pass. The two previously deferred privilege-dependent security symlink cases remain outside this task and mandatory before production acceptance.

## Isolated runtime fixture and instructions

The fixture has already been generated under `D:\unitycore\build\phase3b-native-fixture`:

- `UnityAssets/a.dff`, `a.txd`: short orange opaque marker (vehicle A).
- `UnityAssets/b.dff`, `b.txd`: taller cyan opaque marker (vehicle B).
- Signed `manifest.json`, `manifest.sig`, and `fixture.public` (ephemeral development public key). No private key is written.
- Vehicle C has no custom asset.

The markers are deliberately simple routing diagnostics, with prelit opaque geometry. Actual RenderWare visual fidelity is unverified. To recreate a fresh fixture, run `build\Release\UnityCoreNativeFixture.exe <new-isolated-directory>`; it refuses an existing directory.

The following is the manual acceptance procedure after separate runtime authorization. The dev ASI is not yet a self-starting runtime test: it requires a verified SDK test driver or equivalent owner-thread debugger harness, including lifecycle and draw eligibility checks.

1. Use an isolated, approved single-player GTA copy with the exact profile hash and compatible mod stack. Do not copy anything into a personal installation. Load only the dev prototype ASI through the authorized test environment. Confirm loading alone changes no native entry and no vehicle visuals.
2. Spawn three intact stationary Sultan 560 vehicles, parked side by side. Identify their distinct live vehicle pool handles through verified SDK operations. C stays stock.
3. Establish the game/render owner thread, quiescent entry modification point, and pre-renderer-shutdown cleanup point. The driver must prove the supported normal opaque draw pass, stationary intact vehicles and no deferred rendering; its eligibility predicate must remain valid for the full enabled interval, be read-only and allocation-free, and return false for every unsupported state.
4. On that owner thread at a verified safe point call `UnityPrototypePrepare(fixturePath, handleA, handleB, handleC)` and `UnityPrototypePump()` until both variants have loaded. Check every return value and stop on failure. The prototype rejects SA-MP and unsupported executables.
5. Only after quiescence has been proven, call `UnityPrototypeInstallGateway()`. Validate stock passthrough first. Then call `UnityPrototypeEnable(eligiblePredicate)` from the validated test driver. Verify A short orange, B tall cyan, C stock, unchanged stock model/clump identities, correct transforms and no duplicate submission. Continue safe-point pumping.
6. Exercise destroyed/reused handles, model/stock clump changes, unsupported states and disabling. Confirm stock fallback. Call `UnityPrototypeDisable()`, then `UnityPrototypeStop()` at the verified pre-shutdown safe point. Check owned entry restoration and resource balance. A failed stop is a blocker; do not tear down RenderWare or unload the driver with uncertain native ownership.

Export interfaces (cdecl, x86): Prepare returns BOOL and takes a wide fixture directory and three uint32 handles; Pump, InstallGateway and Stop return BOOL; Enable returns BOOL and takes a `bool (__cdecl*)(void* entity, void* stock) noexcept` predicate; Disable returns void. No development assignment is accepted through production UnityCore.

## Remaining runtime acceptance gates

- [x] Development-only native adapter/gateway implementation compiled.
- [x] Signed isolated fixture generated; adapter ownership and regression suite passed offline.
- [ ] Establish and implement the verified runtime owner-thread driver, live pass eligibility predicate, render quiescence and pre-shutdown/device-loss boundary. This is the immediate blocker.
- [ ] Validate live entry signatures, exact gateway ABI, stock passthrough, conflicts, and exact restoration in the authorized runtime environment.
- [ ] Validate registration membership and lifetime invalidation on live GTA, including same-model pool reuse.
- [ ] Validate resident DFF/TXD native compatibility, independent root and child hierarchy ownership, and correct material/texture behavior.
- [ ] Confirm the three-vehicle visual distinction and stock model IDs, handling, collision and physics.
- [ ] Validate rendering state restoration beyond root/TXD (lighting, material/pipeline state, alpha and deferred passes), unsupported-motion/damage/door fallback, device recovery and shutdown. No broad rendering-state guarantees are made by the offline code.
- [ ] Verify live cleanup counters and absence of leaks or uncertain ownership during reset and exit.
- [ ] Complete deferred symlink security tests and separate production requirements before any production acceptance.

No game process was launched, no live hook was installed, no game installation or external repository was modified, and no production networking or deployment occurred.

