# UnityCore — Phase 3B.2B host environment and lifecycle readiness

Date: 2026-12-23. Repository: `D:\unitycore`.

## Decision

**NO-GO for resuming independent Phase 3B.2 runtime acceptance. BLOCKED on owner-supplied evidence and supported-interface documentation.** Phase 3B.2A is accepted as the completed compatibility assessment. Production readiness remains NO-GO and runtime activation remains disabled.

This document converts the accepted findings into an owner action checklist. The [Phase 3B.2 acceptance report](phase3b2-runtime-acceptance.md), [Phase 3B.2A compatibility assessment](phase3b2a-runtime-compatibility.md) and [runtime readiness handover](runtime-readiness-handover.md) provide the supporting evidence. No implementation, compatibility profile or security control was changed, and previously accepted offline tests were not repeated.

## 1. Confirmed requirements and evidence

| Requirement | Evidence and status |
| --- | --- |
| Exact executable identity | Both build caches were rechecked and still specify the same existing approved-profile fingerprint, `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC`. The Phase 3B.2A read-only inspection measured the supplied isolated executable as `403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765`. **Mismatch confirmed by the accepted assessment.** |
| Host platform | UnityCore requires Windows x86, Win32 Release. Phase 3B.2A verified the supplied executable is PE32 x86 on a 64-bit Windows NT environment. Architecture alone establishes no runtime interface compatibility. |
| Offline build prerequisites | Accepted configuration is MSVC Visual Studio 2022, v143 toolset, compiler 19.44.35230.0, Windows SDK 10.0.26100.0, CMake minimum 3.21 and C++20. Observed build system was CMake 3.31.6-msvc6 and MSBuild 17.14.60. The repository includes nlohmann JSON 3.12.0 and uses standard Windows/MSVC runtime libraries and CNG. |
| Development/production separation | Rechecked build cache configuration: development harness ON, production harness OFF, both Win32. Prior production artifact isolation verified. The development lifecycle controller's live integration constant remains false. |
| Standalone lifecycle readiness | Prior accepted initialization remediation and F01–F08 mock-host regression evidence. Latest recorded verification was 20/20 targeted lifecycle runs, 11/11 CTest cases, 83/83 security cases, zero skipped. |
| Actual runtime host version | **Unverified.** Neither the configured fingerprint nor the inspected executable has an independently established vendor distribution/version mapping in the accepted evidence. The isolated binary's file and product version fields were empty. |

### Documented product prerequisites

Rockstar's published PC specifications include 64-bit Windows 10, a 1 GHz-class minimum processor, 256 MB RAM, a DirectX 9-compatible graphics and audio environment and 4.7 GB storage. Distribution-specific launcher, runtime and legitimate entitlement requirements also apply. These are publisher product requirements and are separate from UnityCore's exact-host and extension-interface requirements. The actual test machine's full workload and vendor-supported configuration inventory remains outstanding. [Rockstar Games — PC system requirements](https://support.rockstargames.com/articles/5Tp0lg9AU5dQZO3M9Tp9vr/grand-theft-auto-san-andreas-pc-system-requirements).

The publisher's support policy excludes virtual or emulated environments. A supported acceptance environment should account for that restriction. [Rockstar Games — publisher support for virtual and emulated environments](https://support.rockstargames.com/articles/4aEF0id7CG8qitxtqRi2MG/attempting-to-run-rockstar-games-titles-under-emulation-or-virtual-machines).

## 2. Host environment readiness checklist

| Item | Status | Closure evidence |
| --- | --- | --- |
| Legitimate, isolated non-personal test installation | PARTIAL | Owner supplied the `GTA-Clean` directory and reported an unmodified single-player PASS. Distribution provenance, permission and precise version record are still required. |
| Exact configured host identity | BLOCKED | Existing profile must be independently established for a legitimate, supported host. The supplied fingerprint fails the current exact-host gate. |
| Platform and architecture | PARTIAL | PE32/x86 verified previously. Complete supported Windows, graphics, audio, distribution and dependency inventory needed. |
| Vendor-supported extension interface | BLOCKED | Authoritative, applicable lifecycle documentation or an explicitly supported provider contract for the exact host version. |
| Initialization, callback and lifecycle ownership | OFFLINE PASS / RUNTIME OPEN | Documented supported owner, readiness, callback lifetime, retry, recovery and shutdown guarantees with independent runtime evidence. |
| Stable reference baseline | OWNER-REPORTED PASS | Record the reference application's precise version/configuration, approved environment and reproducible baseline results. |
| Controlled test assets and diagnostics | UNVERIFIED | Confirm isolated test-only fixtures, ephemeral test credentials, logs, resource accounting, approved cleanup and stop criteria. |
| Production safety and isolation | PRIOR PASS | Retain existing fingerprint checks, offline security verification, disabled activation and separate build artifacts. |
| Independent runtime acceptance authorization | PENDING | Owner and qualified developer must establish both blocking requirements and approve an independent review of the existing Phase 3B.2 criteria. |

## 3. Supported lifecycle integration options

| Interface or evidence | Assessment |
| --- | --- |
| Existing `LifecycleController` and mock-host interface | Available and accepted for standalone development verification. It supplies the existing synthetic lifecycle contract and test coverage. No new mock layer is required. |
| Publisher-supported extension interface for the supplied San Andreas executable | **UNVERIFIED / UNAVAILABLE in the reviewed documentation.** Phase 3B.2A checked official product requirements, mod policy and version support documentation. None established the necessary exact-host lifecycle provider. [Rockstar Games — single-player mod policy](https://support.rockstargames.com/articles/5NVOAYjcTomO8v6SX2k76k/pc-single-player-mods). |
| Other documented creator platforms | Phase 3B.2A established that the documented Cfx.re game scope covers GTA V and Red Dead Redemption 2. It is outside the current San Andreas target. |
| Authoritative supported provider supplied by the vendor or qualified developer | Conditional option requiring version-specific documentation, explicit support and independent compatibility evidence. No such provider has been supplied. |

The application runtime owner must establish a supported interface covering initialization readiness and exclusive ownership, callback lifetime, consistent eligibility, resource/cancellation ownership, device recovery and shutdown completion. The accepted offline controller can retain its existing contracts. Runtime implementation and acceptance require the missing host provider first.

## 4. Manual actions required from the project owner

Only the following evidence is needed to reopen the blocked decision. Do not begin another assessment cycle while either blocking item is unavailable.

| Item | Required owner response | Completion condition |
| --- | --- | --- |
| Host provenance | Provide the distribution or product edition, documented exact build/version, legitimate entitlement confirmation and isolated installation inventory. Include the existing approved-profile provenance if available. | The qualified developer can independently establish a supported exact host identity and the existing compatibility requirement is satisfied. If the identity cannot be established, report that fact. |
| Supported lifecycle documentation | Supply an authoritative vendor document or written support confirmation identifying the supported interface, its version and applicable host build. Assign a qualified native integration developer to validate the documented contracts. | An independent reviewer can verify supported initialization, callback lifetime, eligibility, device recovery, resource ownership and shutdown interfaces. If no supported interface exists or can be documented, report it as unavailable. |
| Controlled environment inventory | Confirm licensed isolated test environment, supported OS and dependencies, graphics/audio configuration, baseline version record, test-only data and diagnostic workspace. | Vendor product prerequisites and project isolation requirements are demonstrably met. |
| Approval and reviewer | Identify the responsible qualified developer and independent reviewer, then approve the documented prerequisites and acceptance scope once both blocking items have closed. | Explicit project owner approval to resume the existing Phase 3B.2 acceptance criteria. |

Do not submit account credentials, license keys or production signing material as part of this evidence. A version label alone is insufficient for the exact-host criterion. A general mod policy or unrelated creator-platform SDK is insufficient for the lifecycle criterion.

## 5. Confirmed findings versus unresolved assumptions

**Confirmed:** existing build profiles are unchanged, the accepted assessment established a fingerprint mismatch, the current lifecycle implementation remains development-only, offline regression baseline passed, and official product-level documentation is available.

**Unresolved:** the precise legitimate distribution/version associated with either executable fingerprint, actual support status of the test machine's exact application configuration, availability of an authoritative supported lifecycle interface, and real application behavior under the Phase 3B.2 runtime acceptance criteria. No affirmative claim about these outcomes is supported by the evidence to date.

## 6. Remaining blockers and stopping point

1. Exact host compatibility remains unmet for the supplied test executable.
2. Applicable supported lifecycle interface documentation and provider evidence remain unavailable.
3. Independent runtime acceptance remains pending both prerequisites and owner approval. Production trust, authorized provenance, rollback, workload and release requirements remain as documented in the handover.

**NO-GO to resume runtime acceptance.** Continue only after the owner supplies the identity and supported-interface evidence above. If either cannot be supplied, Phase 3B.2 remains BLOCKED and the accepted offline components remain available within their current scope.

Created `docs/phase3b2b-host-readiness.md` only. Work stops at this manual dependency boundary awaiting project owner approval.
