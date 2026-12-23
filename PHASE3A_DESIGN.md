# UnityCore Phase 3A — Per-instance vehicle visual architecture

**GO for a gated local Phase 3B prototype, after approval.** Active replacement is NO-GO until the live renderer, ownership and shutdown gates pass. Phase 3A is an audit only.

## Recommended approach

Keep each GTA vehicle's model ID (560), original clump, component cache, streaming references, handling, collision and gameplay state. Maintain a private RenderWare visual clump for an assigned instance. Substitute only the clump submitted to the normal draw call. Vehicle A draws its stock Sultan. Vehicle B draws `custom_sultan` at its stock clump's live transform. GTA's setup, effects, lighting teardown and streaming bookkeeping continue normally.

A game-thread binding table links validated vehicle identity, current stock clump and private visual. Require a matching live identity, model, session, asset revision, caller and supported render state at every draw. Fall back to stock on failure. Future server assignments are independent of normal vehicle synchronization; standard clients continue receiving model 560.

## Verified integration points

The installed `gta_sa.exe` SHA-256 matches the Phase 2B profile (`F01A00CE…9343AC`). The following addresses are supported by SDK/reversed source and read-only disassembly of that exact EXE. New render/lifecycle hooks have yet to be live-validated alongside the installed ASIs.

| Point | Evidence / purpose |
|---|---|
| `CAutomobile::Render` `0x6A2B10`; `CVehicle::Render` `0x6D0E60` | Normal path CALL `0x6A2C24` invokes CVehicle rendering and dirt setup; tail JMP `0x6D0E89` enters `CEntity::Render`. Alternate automobile render branches exist. [Vehicle](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Vehicle/Vehicle.cpp), [automobile](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Vehicle/Automobile.cpp). |
| `CEntity::Render` `0x534310` | Pushes the stock object at `0x534394`; CALL `0x53439C` (`E8 7F 57 21 00`) invokes `RpClumpRender`; return `0x5343A1` continues streaming/effects and render-flag cleanup. Preferred semantic substitution boundary. [Entity](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Entity.cpp). |
| `RpClumpRender` `0x749B20` (cdecl) | Iterates enabled atomics and their render callbacks. Aligned entry word `8B 44 24 04 53 55 56 8B`; first seven bytes are complete non-relative instructions, continuation `0x749B27`. Candidate caller-filtered entry gateway. [RW SDK](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/RenderWare.cpp). |
| `RpClumpClone` `0x749F70`, `RpAtomicClone` `0x749E60`, `RpClumpDestroy` `0x74A310` | EXE calls frame clone `0x7EFFB0`; atomic clone increments geometry ref via `0x74CCB0` and retains the same geometry pointer. Independent frames; potentially shared geometry/materials. [RW SDK](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/RenderWare.cpp). |
| `RwFrameGetLTM` `0x7F0990`, `RwFrameTransform` `0x7F0F70`, `RwFrameUpdateObjects` `0x7F0910`, `RwFrameForAllChildren` `0x7F0DC0`, `RpClumpForAllAtomics` `0x749B70` | Verified entry bytes and SDK signatures. Use ABI-checked `RpClumpGetFrame` and root world transform. Frame-name accessor `0x72FB30` is a thunk to `0x405AC5`, returning to `0x72FB35`; verify the thunk and initialized plugin live. [RW SDK](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/RenderWare.cpp), [frame names](https://github.com/multitheftauto/mtasa-blue/blob/master/Client/game_sa/CFileLoaderSA.cpp). |
| `CPools::GetVehicleRef` `0x54FFC0`, `GetVehicle` `0x54FFF0`, `GetVehiclePool` `0x404560` | Actual pool pointer at `0xB74494`. Handle includes a slot and 7-bit generation plus occupied/free flag. Actual `GetVehicle` lacks a slot bounds check; validate live pool size, slot, occupancy and generation first. SDK and render disassembly agree on `CEntity::m_pRwClump` `0x18` and model index `0x22`. [Pools](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Pools.cpp), [pool layout](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CPool.h), [entity layout](https://github.com/DK22Pac/plugin-sdk/blob/master/plugin_sa/game_sa/CEntity.h). |
| `RegisterReference` `0x571B70`, `CleanUpOldReference` `0x571A00`, `ResolveReferences` `0x571A40`, `CreateRwObject` `0x533D30`, `DeleteRwObject` `0x534030` | Verified entry bytes and source. Registered pointers clear during entity destruction; registration can silently fail when references are exhausted. RW creation/deletion also controls streaming/model refs and effects. [Entity](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Entity.cpp). |
| Existing CALL `0x53E981` to `CGame::Process` or approved `samp.dll+0xA23D0` | Phase 2B verified game-thread execution, paired audio.asi trampolines, neighbor-preserving CAS and restoration. Reuse this profile for the game-thread pump. Renderer shutdown candidate CALL `0x53D910` to `0x53BB80` confirmed on disk (`E8 6B E2 FF FF`); live verification required. [SDK events](https://github.com/DK22Pac/plugin-sdk/blob/master/shared/Events.h). |

### Hook strategy

The narrow draw CALL crosses two aligned 64-bit words; Phase 2B's single-word CAS cannot safely patch it. Prefer evaluating one aligned `RpClumpRender` entry gateway using the exact seven-byte trampoline and unchanged eighth byte. Filter by return address `0x5343A1` and matching validated stock-clump binding. Forward every other invocation through the original gateway. Return the original stock pointer on successful substitution; the selected caller ignores the return value. Avoid recursive routing.

Entry rewriting changes instruction boundaries, so atomic exchange alone does not establish safety. Phase 3B must prove render-thread ownership and quiescent installation/removal, verify live caller/entry signatures, ABI and mod ownership, then demonstrate original passthrough before enabling replacement. Preserve exact CAS, instruction-cache/protection restoration and module/trampoline lifetime. If the live profile or quiescence cannot be established, stop at diagnostics. Unknown detours remain rejected.

## Asset and component feasibility

- Existing `NativeAssetProbe` proves DFF/TXD load/release, with no residency. Preflight strips collision and most extensions, retaining bounded frame names and validated bin meshes. Phase 3B must extend the verified visual subset before rendering.
- Own a private TXD and template clump; restore prior current TXD immediately after loading. Give each binding an independent clone hierarchy. Verify distinct frame/atomic ownership; shared geometry/materials/textures are immutable. For mutable per-instance materials, re-stream isolated geometry from validated bytes until deep-copy semantics are verified. Keep TXD alive for all dependent clumps. Audit missing texture references and fallback bindings. Destroy clones, then template, then TXD using engine APIs.
- `CVehicleModelInfo::SetClump` (`0x4C95C0`) sets frame IDs, pipelines, atomic callbacks, hierarchy and material preprocessing. `CAutomobile::SetupModelNodes` (`0x6A0770`) stores stock component frames; stock damage and door/wheel logic use them. Keep the stock model and caches intact. [Preprocessing](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Models/VehicleModelInfo.cpp), [components](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Vehicle/Automobile.cpp).
- Installed `custom_sultan.dff` has 59 named frames, root `BMW E34`, four wheel dummies, a `wheel` mesh, `_ok` and windscreen `_dam`, `chassis_vlo`, upgrades/extras and duplicate `torpedo`. Validate required unique name/hierarchy mappings, prepare clone-only wheel atomics and intact visibility, exclude alternate LOD/damage/extras. Verify actual stock/custom rest pivots, scale, orientation, wheels and seats. Mirror stock component motion/visibility read-only after testing matrix conventions. Preserve Sultan collision, wheel physics and interactions.
- Initial smoke scope is intact stationary cars and supported normal draw/material passes. Fall back to stock for damaged, moving, open or unmapped components until their clone visuals pass. `SetupRender`/`ResetAfterRender` (`0x6D64F0`/`0x6D0E20`) handle stock shared editable materials, colors, plates, lights and remaps. Preserve the original pair; custom materials start immutable. Verify glass/alpha, lighting, shadows, alternate cameras and deferred draw lifetime before expanding support. [Vehicle render setup](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Entity/Vehicle/Vehicle.cpp), [materials](https://github.com/gta-reversed/gta-reversed/blob/master/source/game_sa/Models/VehicleModelInfo.cpp).

## Ownership and lifecycle

| Event | Required handling |
|---|---|
| Prepare / cache | Worker validates bounded immutable bytes; verified game thread loads transactionally. Key by asset ID and content revision/digest. Cache owns template/TXD, each binding holds a lease. |
| Create / assign | Resolve occupied bounded pool slot, generation, entity type/model and stock clump. Register stable heap-backed entity reference and verify registration succeeded (bounded membership check or verified lifetime observer). Reject exhaustion/ambiguous identity. |
| Tick / draw | Game-thread pump reconciles bindings; immediately revalidate ref, handle, epoch, stock clump and unique mapping at submission. Copy root transform live. No file I/O, allocation or parsing in the render hook. |
| Stream out/in | Retire old clump mapping before reuse. Destroy private clone after draws drain. Rebind same explicitly assigned live spawn identity only after a valid stock clump reappears. |
| Destroy / pool reuse | Invalidate reference and binding even when addresses recur. Seven-bit generation can wrap; combine registered reference, bounded handle and session/spawn epoch. Unregister before freeing reference storage. |
| Disconnect / reset | Cancel requests, invalidate session epoch, clear assignments and leases. Local prototype uses explicit reset and observed pool lifetime. Future approved SA-MP ID resolver and disconnect/stream events require verification. |
| Shutdown / device loss | Disable routing, drain draws, unregister references while pools valid, destroy clones→template→dictionary and restore owned hooks at quiescence. Suspend during device loss; prove recovery and cleanup before engine teardown. No engine operations inside DllMain or after shutdown. |

Release last lease on game thread; log failures and retain uncertain ownership safely. Phase 2B's existing smoke path stays available; a persistent pump must retain the verified GTA/SA-MP/audio chain and restore it only when owned.

## Alternatives and trade-offs

| Approach | Assessment |
|---|---|
| Draw-argument substitution | Recommended. Stock model internals stay intact; requires verified gateway and clone/pass preparation. |
| Persistent or scoped `m_pRwClump` pointer replacement | Reject due to component caches, effects, material restoration and other hooks observing inconsistent objects. |
| Per-atomic stock callback/visibility interception | Consider later; multiple callbacks and deferred alpha introduce restoration and duplicate-submission risks. |
| Extra model ID, shared model-info swap, `SetModelIndex`, global TXD replacement | Outside scope and conflicts with stock identity/gameplay requirements. |

## Proposed files and interfaces (Phase 3B)

- `native_assets.h/.cpp` — `ResidentVehicleAsset`, game-thread load/clone/release and existing opt-in load/release probe. Preserve manifest and `AssetRegistry`.
- `gta_native.cpp`, `gta_native_profile.h`, proposed `vehicle_render_profile.h` — game-thread pump, verified caller-filtered gateway, shutdown boundary and atomic restoration.
- `vehicle_visuals.h/.cpp` — `AssetLease`, `VehicleKey{sessionEpoch, spawnEpoch, poolRef}`, `assign(key, asset_id)`, `unassign`, `tick`, `substitute_draw(stock_clump, caller)`, `clear`. Stable reference and clone lifetime management.
- `tests/vehicle_visuals.cpp` — fake resource ownership, stream recreation, reuse/generation wrap, fallback, wrong thread, CAS conflict and teardown tests.

**Future security integration seam** is after canonical bounded file read and before sanitization/native preparation. A separate security module authorizes immutable original bytes, asset ID/base model and revision/digest, returning a verified lease or rejection. Avoid path-hash/reopen races. Existing executable/path/parser checks remain mandatory. Remote assignments later resolve capable-client session/spawn-scoped network vehicle IDs to authorized local keys/revisions; stock clients receive model 560. Local development smoke stays explicitly opt-in. Security and network integration remain separate.

## Phase 3B plan and runtime acceptance

1. After approval, verify live renderer/caller, ABI, quiescence, pools/references, frame-name thunk, mod ownership and pre-shutdown/device lifecycle. Demonstrate original rendering passthrough before enabling a custom draw; fail closed on unknown hooks.
2. Implement resident ownership and clone preparation, then run Release Win32 with existing and targeted tests. Verify repeated load/clone/destroy, wrong-thread rejection and rollback with mocked engine APIs.
3. Offline play or authorized test server: spawn two intact stock 560 vehicles using existing tooling; park side by side. Explicitly select B by validated local identity and assign `custom_sultan`. A stays stock. Confirm two distinct visuals, original model IDs, original entity/clump pointers, one eligible draw and correct root alignment/wheels. Log identity, asset, draw decisions and resource balances.
4. Clear/reassign B, destroy and reuse its slot, stream out/in and reset. Verify immediate stock fallback, no stale inheritance and balanced releases. Drive/test collisions, doors, occupants and damage; game behavior remains Sultan and unsupported visual states fall back. Repeat with existing ASIs enabled. Standard clients still see original cars.
5. Accept the local prototype only with clean lifecycle, no duplicate geometry, no wrong-instance rendering, no gameplay/physics changes and exact owned hook restoration. Motion, damage, complex materials, alpha/deferred passes and device recovery require their own validation before broader use.

## GO / NO-GO

**GO — gated Phase 3B local prototype after explicit approval.** Verified disk evidence identifies a feasible draw seam and independent clump mechanics. **NO-GO — active replacement until live gateway/ABI/quiescence, identity registration, render-safe clone preparation and pre-shutdown/device lifecycle are demonstrated.** Actual render hooks and shared-geometry behavior in the running mod stack, full visual fidelity, SA-MP identity/disconnect mapping and future security authorization remain blockers. No signature relaxation or global model mutation is justified.
