# UnityCore Phase 3B.1 offline acceptance report

Date: 2026-12-23

## Result

**Phase 3B.1 — PASS for the requested offline integration and mandatory lifecycle/QA acceptance cases.**

**Phase 3B.2 — NO-GO. Production deployment — NO-GO.** Real custom rendering remains disabled.

The integrated implementation compiled with actual MSVC Windows x86 Release builds, both with and without the development harness. All seven CTest suites passed. The reused security suite additionally reported two privilege-dependent symlink cases skipped, with 81 cases passed and zero failed. These skipped security cases remain open for full production security acceptance.

## Checkpoint and integration

- Main repository: `D:\unitycore`, branch `main`, HEAD `f71e232` (Phase 2 completed). Phase 1 checkpoint: `45e4499`.
- The initial uncommitted work was the untracked `PHASE3A_DESIGN.md`. It was read and preserved. The Phase 3A draw-substitution architecture remains the design basis.
- External candidate: `D:\unitycore-claude-handoff`. It was initially absent and became available after the user extracted it. Its handoff, offline report, source, and deterministic/randomized tests were reviewed.
- Selectively adapted the candidate state machine, assignments, template leases, cache, clone ownership, graveyard and tests. Extended the original CMake configuration with new targets and sources. The candidate's standalone CMake configuration was never copied over the original.
- Reused `AssetRegistry`, Phase 2 `prepare_native_asset` / `NativeAssetProbe`, and the existing Security Phase A verifier from `D:\unitycore-security`. The verifier uses the repository's existing JSON dependency and Windows CNG. Its existing signing helpers are confined to the tests directory and are built only into harness-enabled test executables.
- No runtime assignment source or live draw adapter was added. There are no new hooks or offsets, network connections, launcher dependencies, or changes to stock vehicle state.

## Mandatory corrections

| Finding | Integrated correction |
|---|---|
| Stale entity binding | Resolver requires a full session, vehicle ID, and server spawn generation correlation. The first validated local handle/lifetime/model is pinned across server revisions. A newer assignment with the same generation cannot bind a replacement lifetime, including reuse of the same handle/model. Draw and pump revalidate the complete correlated identity. Ambiguous or mismatched states fall back to stock. |
| Asynchronous loading | Replaced callbacks with owner-thread ticket polling and a consume-once result handoff. The backend receives no VisualSystem pointer. Canceled tickets require a synchronous cancellation barrier. Disconnect/reset schedules a session-wide cancel-and-drain barrier at the next safe point. Destruction performs the barrier on the owner thread. Unknown owned results are released, while duplicate/unknown notifications with no owned result are harmless. |
| Resource bounds and timeouts | At most 64 visual assignments, 64 live-plus-retired clones, 32 template cache entries and 8 concurrent pending loads. Vehicle records/tombstones are bounded by the 16-bit vehicle ID domain and cleared on session reset. Asset IDs are size-bounded. Each load times out after 120 owner-thread pump ticks; expiry precedes completion polling at the deadline. |
| Deferred destruction | Fixed-capacity graveyard storage is reserved before clone creation. Clone retirement moves the lease into that storage without allocating. Safe-point drain destroys clones before releasing template leases, templates, and then TXDs. Each pump starts with periodic cleanup. |
| Asset integrity | Visual assignment requires a signed registry entry, matching registered asset ID/base model and exact nonzero version. The existing signed manifest verifier authenticates the exact manifest bytes and supplies its revision as the visual asset version, rejecting revisions outside the 32-bit assignment range. Native preparation consumes the exact DFF/TXD bytes returned by the existing size/hash verifier before existing RenderWare sanitization. No second file read occurs for signed bytes. Legacy Phase 1/2 registry/probe behavior is retained. |

The backend and entity resolver contracts are owner-thread interfaces. A future native backend must copy immutable asset metadata before returning from beginLoad, marshal completions through a bounded owner-thread queue, implement the cancellation barriers, and use the native preparation path. No real worker or RenderWare residency adapter is installed in Phase 3B.1.

## Independent QA addendum

All requested targeted cases ran in the offline suite.

| Case | Result and coverage |
|---|---|
| Failed cache recovery | PASS. Failed entries are released once their leases drain. A transient load failure gets one retry per assignment after a 30-tick cooldown (two total attempts); retries use fresh tickets and never persist in Loading. Capacity and clone failures are terminal for that assignment. A successful clone resets the failure budget. |
| Periodic cleanup and limits | PASS. Every pump drains retired clones and collects unreferenced cache entries. Tests fill the pending, template, instance and graveyard bounds. |
| Synchronous beginLoad completion | PASS. A completion queued during beginLoad is consumed on the next pump, with valid ownership and one load. |
| Invalid generation removal | PASS. Generation zero rejected. |
| Wrong session removal | PASS. Foreign session rejected. |
| Stale generation removal | PASS. Older generation rejected. |
| Duplicate removal and tombstones | PASS. Duplicate removals and assignments at or below the removed generation rejected. |
| Fallback recovery after stream-out/in | PASS. Recovery is allowed when the resolver attests the original pinned local lifetime, model, and server spawn. A replacement lifetime requires a fresh correlated server generation; same-model reuse and delayed/reordered old assignments remain stock. |
| AssetCache::Lease move-assignment | PASS. Moving over a populated lease releases the old reference, transfers exactly one reference, and balances both templates. |
| Rapid variant churn | PASS. 2,000 alternating revisions with periodic safe-point cleanup, bounded cache and clone resources. |
| Transient loading failure and bounded recovery | PASS. Refused loads, failed completions, timeout and clone failures tested; a transient first refusal recovers after the exact cooldown and permanent errors stop at the configured attempt limit. |
| Destruction during pending loads | PASS. Pending work, undelivered completion resources, and an unknown owned result are abandoned and released by cancellation barriers; backend counts return to zero. |

Other targeted cases cover session changes while loading, wrong-session assignments, reordered completions, stale/duplicate/unknown tickets, unsigned registry rejection, invalid identifiers and asset versions, model mismatch and same-lifetime model changes.

## Actual Windows x86 Release builds

The independent QA Windows assessment was static review. Verification here ran the real installed Visual Studio 2022 Build Tools with MSVC 19.44.35230 (v143), MSBuild 17.14.60+43b635718 and Windows SDK 10.0.26100.0. Generator platform: Win32.

| Configuration | Result | Output |
|---|---|---|
| Harness enabled, `build`, Release | PASS, exit 0 | `build/Release/UnityCore.asi`, development ASI and test executables |
| Harness disabled, `build/phase3b-production`, Release | PASS, exit 0 | `build/phase3b-production/Release/UnityCore.asi` |

Each ASI is 213,504 bytes. Direct PE header inspection confirmed machine `0x014C` (Intel x86) and optional header `0x010B` (PE32). The harness-disabled build generated only UnityCore, the asset security library and CMake utility projects. Development signing/test/assignment fixtures are excluded.

Commands (using the Visual Studio-installed CMake and CTest executables):

```powershell
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release --output-on-failure
cmake -S . -B build/phase3b-production -G "Visual Studio 17 2022" -A Win32 -DUNITYCORE_BUILD_HARNESS=OFF -DUNITYCORE_GTA_SHA256=<existing approved hash>
cmake --build build/phase3b-production --config Release --parallel 2
```

The Phase 2 checkpoint was also clean-built and tested before integration (5/5 tests passed).

## Actual automated test results

Final CTest run: exit 0, 7/7 passed, zero failed, total 0.91 seconds.

| Test | Result | Time |
|---|---|---:|
| UnityCoreLifecycle | PASS | 0.08 s |
| UnityCoreRejectsUnsupportedHost | PASS | 0.09 s |
| UnityCoreStandalone | PASS | 0.19 s |
| UnityCoreAssetRegistry | PASS | 0.10 s |
| UnityCoreNativeAssets | PASS | 0.09 s |
| UnityCoreOfflineVisuals | PASS | 0.17 s |
| UnityCoreAssetSecurity | PASS | 0.17 s |

The candidate randomized lifecycle test retained five deterministic seeds of 20,000 operations each (100,000 total), with strengthened correlation, ownership, and capacity assertions.

| Seed | State transitions |
|---:|---:|
| 1 | 5,571 |
| 2 | 5,671 |
| 3 | 5,469 |
| 4 | 5,874 |
| 5 | 5,683 |

Every seed exceeded the candidate's original 2,000-transition minimum. A direct run printed `all tests passed; resource counters zero`.

The reused Security Phase A tampering suite reported **81 passed, 0 failed, 2 skipped**. The skipped cases require creating a file symlink with matching hash and a directory symlink escaping the root. The environment lacked the symlink creation privilege/developer mode. No OS setting was changed. All required signed registry, asset ID/version, verified-byte and hash-tamper regressions ran and passed.

The Phase 2 native test now additionally creates an ephemeral signed test fixture, loads its signed registry revision, prepares and executes the verified bytes using its fake native engine, then modifies the DFF at the same size. It asserts a hash mismatch and zero engine opens for the tampered data. Existing native parser, path, thread, failure and cleanup regression coverage still passes.

## Resource ownership verification

- Fake visual backend counters track pending loads, queued notifications, unclaimed results, templates, texture dictionaries, and clones. All were empty at teardown in the deterministic, limit, shutdown, churn, and five randomized test cases.
- Each fake template release asserts that no clone still refers to it and that each template and associated texture dictionary are released once.
- Completion processing transfers ownership using consume-once tickets. Canceled, abandoned and stale results are released via the cancellation or polling path. No callback holds an address of the visual system.
- Fixed graveyard storage holds the clone's template lease until clone destruction. Destruction of an instance or lease does not allocate; engine releases occur only at safe points.
- Existing Phase 2 fake native engine checks confirm balanced opened streams, restoration of the previous TXD, clump-before-TXD cleanup and injected failure handling.

## Changed files

| File | Change |
|---|---|
| `CMakeLists.txt` | Incremental integration into original build, security library, offline and security harness-only test targets. |
| `src/offline_visuals.hpp`, `src/offline_visuals.cpp` | Adapted candidate lifecycle, cache, lease, correlation, cancellation, retry, and safe-point ownership system. |
| `src/assets.h`, `src/assets.cpp` | Existing registry extended to load signed manifest entries and revision/verified file references. |
| `src/native_assets.cpp` | Existing native preparation consumes verified signed bytes, retains legacy probe route. |
| `src/asset_security.h`, `src/asset_security.cpp` | Reused existing Security Phase A verification implementation. |
| `tests/offline_visuals.cpp` | Adapted deterministic and randomized candidate tests plus mandatory and QA regressions. |
| `tests/native_assets.cpp` | Integrated signed-registry/verified-byte/tamper rejection regression. |
| `tests/asset_security.cpp`, `tests/uc_signing.h` | Existing Security Phase A test suite and test-only signing helper. |
| `PHASE3B_OFFLINE_REPORT.md` | This consolidated report. |

Original uncommitted `PHASE3A_DESIGN.md` preserved. No Git commit was created. Builds reside under the ignored `build/` directory.

## Remaining blockers

- Real RenderWare resident template/TXD/clone adapter and verified local entity/server-spawn resolver still require Phase 3B.2 implementation and runtime acceptance. The current fake backend proves offline ownership transitions; the actual game-thread worker/engine and safe-point boundaries remain to be verified.
- Production needs an approved pinned verification key, authenticated server assignment source, immutable manifest snapshot policy, and persisted rollback floor. Two privilege-dependent symlink security cases remain open for production security acceptance.
- The live renderer ABI, supported caller, pool lifetime registration, device loss and shutdown quiescence, mod-stack compatibility, clone/component transforms, and material ownership have not been runtime-tested.

## Phase 3B.2 runtime acceptance checklist (pending)

- [x] Actual Win32 Release compilation and Phase 3B.1 mandatory offline lifecycle/QA acceptance.
- [ ] Verify live GTA/SA-MP module signatures, renderer caller/gateway ABI, ownership and quiescent installation/removal. Prove exact owned hook restoration.
- [ ] Verify entity lifetime registration and bounded pool resolution. Correlate authenticated server session/spawn generation with local lifetime, including ambiguous stream-in and disconnect.
- [ ] Validate production key/manifest revision policy, immutable verified bytes, persisted rollback floor and remaining security cases.
- [ ] Verify owner-thread native resident loading, independent clone frame ownership, shared immutable materials, cancellation barriers, draw quiescence, and clone-before-template-before-TXD cleanup.
- [ ] Demonstrate stock render passthrough before enabling any custom draw. Exercise invalid state/asset/identity and foreign hook fallback.
- [ ] In a separately authorized runtime test, demonstrate two same-model vehicles with distinct visuals, stock identity and clump pointers preserved, correct alignment, unchanged physics, collision and handling.
- [ ] Exercise clear/reassign, stream out/in, reused vehicle IDs, disconnect, device loss and shutdown. Verify zero stale bindings and balanced resource ownership.
- [ ] Validate wheel/component motion, damage, lighting, glass/alpha, deferred passes, alternate cameras, existing ASIs and standard-client behavior before broadening support.

No GTA or SA-MP launch, native rendering hook installation, interactive login, production connection, or modifications to `D:\unityclient`, the production gamemode, or database occurred.

