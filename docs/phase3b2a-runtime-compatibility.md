# UnityCore — Phase 3B.2A runtime compatibility assessment

Assessment date: 2026-12-23. Repository: `D:\unitycore`.

## 1. Decision

**NO-GO for resuming independent Phase 3B.2 runtime acceptance. BLOCKED.** Two independent prerequisites remain unmet: the supplied isolated executable fails the existing exact-fingerprint compatibility requirement, and a supported, documented runtime lifecycle interface for that executable has not been established.

Production readiness remains **NO-GO**. The accepted offline implementation, security controls, compatibility profiles and lifecycle remediation remain unchanged. Runtime activation remains disabled. This is an assessment only. No application was launched, no installation was modified and no production connection was made.

## 2. Evidence reviewed

- [Phase 3B.2 independent acceptance report](phase3b2-runtime-acceptance.md) and [runtime readiness handover](runtime-readiness-handover.md).
- Existing CMake host-profile configuration and both generated build caches.
- Read-only SHA-256, version metadata and PE-header inspection of the owner's isolated test executable.
- Official publisher product requirements, version-specific support information, mod policy and related documented creator platform scope, cited below.

The prior acceptance report records development and production builds passing, the lifecycle test passing 20 consecutive offline runs, full CTest passing 11/11 and all 83 security checks passing without skips. These are retained as previously verified results. No new build or test execution was needed for this assessment.

## 3. Root cause 1 — exact host fingerprint mismatch

The current executable was inspected at `D:\UnityClientTesting\GTA-Clean\gta_sa.exe`.

| Property | Observed result |
| --- | --- |
| SHA-256 | `403EB9EC0BE348615697363033C1166BBA8220A720D71A87576A6B2737A9B765` |
| Size | 14,386,176 bytes |
| PE architecture | x86, PE32 |
| Windows file version | Unavailable in inspected metadata |
| Windows product version | Unavailable in inspected metadata |
| Matches owner's supplied fingerprint | YES |
| Matches configured development profile | NO |
| Matches configured production profile | NO |

Both existing build caches specify the same exact SHA-256:

`F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC`

The configured profile is identified by that fingerprint in the repository and previous phase reports. There is no independently established retail/distribution version label in the reviewed evidence that conclusively maps to either fingerprint. The isolated binary's x86 architecture is consistent with UnityCore's Win32 build requirement, but the exact executable compatibility criterion fails. This demonstrates a different binary identity. The reason for the binary difference, distribution provenance and any patch-level differences remain unverified.

The publisher acknowledges distinct historical PC editions in its version-specific support documentation, including a Steam v3.0 release and a subsequent patch. That information supplies product history; it provides no mapping of either fingerprint to a supported UnityCore host. [Rockstar Games — San Andreas v3.0 support article](https://support.rockstargames.com/articles/39gL5eZhSqQfyY7FszBsUC/lack-of-widescreen-support-for-san-andreas-v3-0).

### Host compatibility matrix

| Host or configuration | Exact identity evidence | Compatibility decision |
| --- | --- | --- |
| Existing development build | Configured exact fingerprint, harness enabled, Win32 Release | Configured profile only. Live compatibility remains unaccepted. The supplied executable mismatches. |
| Existing production build | Same configured fingerprint, harness disabled, Win32 Release | The supplied executable mismatches. Production artifact isolation remains previously verified. |
| Owner's isolated GTA-Clean installation | Verified supplied fingerprint, x86 PE32, version metadata empty | FAIL exact profile match. Unsupported for the current UnityCore acceptance configuration. |
| Publisher-documented GTA: San Andreas PC releases | Product requirements and historical version-specific support documentation | Official product support information available. No specific build-to-fingerprint mapping or supported UnityCore lifecycle interface identified. |
| Existing synthetic development host | Accepted mock contracts and regression evidence | GO for offline verification only. Actual host runtime acceptance remains open. |

The only configured UnityCore host identity is the exact fingerprint above. The evidence establishes no fully accepted supported runtime host version for Phase 3B.2. Marketing version, executable filename, architecture and the reported successful baseline are insufficient for exact compatibility acceptance.

## 4. Root cause 2 — missing supported lifecycle interface

The repository contains an existing development-only mock-host lifecycle contract and accepted synthetic tests. A documented provider for the corresponding functions in the supplied application is still missing. The prior Phase 3B.2 report correctly leaves these runtime observations blocked.

### Official documentation availability

| Source | What the source establishes | Relevance to Phase 3B.2 |
| --- | --- | --- |
| [Rockstar Games — GTA: San Andreas PC system requirements](https://support.rockstargames.com/articles/5Tp0lg9AU5dQZO3M9Tp9vr/grand-theft-auto-san-andreas-pc-system-requirements) | Product-level platform and dependency requirements. | No supported application extension lifecycle contract or exact binary identity mapping was identified. |
| [Rockstar Games — single-player mod policy](https://support.rockstargames.com/articles/5NVOAYjcTomO8v6SX2k76k/pc-single-player-mods) | References publisher policies and terms for single-player modifications. | No executable-specific SDK, lifecycle callbacks or resource ownership guarantees were identified. |
| [Rockstar Games — historical v3.0 support article](https://support.rockstargames.com/articles/39gL5eZhSqQfyY7FszBsUC/lack-of-widescreen-support-for-san-andreas-v3-0) | Describes a version-specific display issue and patch. | No supported lifecycle interface or fingerprint mapping was identified. |
| [Cfx.re — documented game scope](https://docs.fivem.net/docs/server-manual/server-commands/) | The documented supported game platforms are GTA V and Red Dead Redemption 2. | Outside the scope of the supplied San Andreas executable. |
| [Rockstar Games — virtual and emulated environments](https://support.rockstargames.com/articles/4aEF0id7CG8qitxtqRi2MG/attempting-to-run-rockstar-games-titles-under-emulation-or-virtual-machines) | The publisher excludes virtual and emulated environments from its title support. | A vendor-supported acceptance environment must account for this limitation. |

No applicable publisher-supported runtime extension SDK or equivalent lifecycle contract was found in those official sources. This finding concerns the documentation reviewed and is subject to further authoritative compatibility evidence from the responsible developer or vendor.

The missing provider must establish the following supported contracts for the exact approved host version before runtime acceptance can resume:

- Initialization readiness and ownership, including initialization retry and exclusive owner-thread semantics.
- Callback lifetime and coherent eligibility observations with conservative default behavior for uncertain application state.
- Resource lifetime, cancellation completion and ownership during normal operation and recovery.
- Device interruption/recovery and normal shutdown, including proof of quiescence and balanced resource release.

The existing synthetic host exercises these contracts offline. It does not provide the missing application-specific supported implementation or independent runtime evidence.

## 5. Current test environment assessment

| Existing acceptance prerequisite | Current status | Evidence or missing item |
| --- | --- | --- |
| Isolated test client | AVAILABLE | Directory and supplied executable are accessible. Owner reports baseline single-player PASS. |
| Host architecture | PASS, static | PE32 x86, consistent with the existing Win32 configuration. |
| Windows platform | OBSERVED | 64-bit Windows NT, OS API version 10.0.26300.0. Official product requirements list Windows 10 64-bit, and this kernel version alone does not establish the marketed OS edition or publisher support for the exact installed configuration. |
| Legitimate exact version and provenance | UNVERIFIED | File and product version fields empty. Obtain distribution/version information and entitlement confirmation from the authorized owner. |
| Exact host compatibility gate | FAIL | Isolated executable SHA-256 differs from both configured caches. |
| Supported runtime lifecycle provider | UNAVAILABLE / UNVERIFIED | No applicable documented provider found in reviewed sources. |
| Platform and graphics prerequisites | UNVERIFIED FOR RUNTIME | Application/display/audio and dependency versions require an approved environment inventory. Published product requirements include DirectX 9 compatibility and applicable distribution dependencies. [Publisher requirements](https://support.rockstargames.com/articles/5Tp0lg9AU5dQZO3M9Tp9vr/grand-theft-auto-san-andreas-pc-system-requirements). |
| Prior unmodified baseline | REPORTED PASS | Owner-reported single-player result, with independent runtime baseline evidence and exact version metadata pending. |
| Build and offline regression | PRIOR PASS | Accepted 11/11 CTest, 83/83 security and 20/20 repeated lifecycle checks. |
| Approved independent runtime test | BLOCKED | Exact compatibility and supported-interface prerequisites remain unresolved. |

## 6. Recommended remediation and environment requirements

| Order | Responsibility | Evidence needed before resuming |
| --- | --- | --- |
| 1 | Application owner | Document legitimate distribution, exact application version, provenance, entitlement and isolated test environment inventory. Obtain authoritative supported-version requirements. |
| 2 | Qualified developer | Establish a documented vendor-supported interface for the required lifecycle operations and exact test-host version. Submit the supported compatibility evidence for independent review. |
| 3 | Release and security owners | Confirm the candidate environment satisfies the existing exact-fingerprint validation, supported platform requirements, trust and isolation policies. Preserve current compatibility validation and security controls. An unresolved mismatch stays blocked. |
| 4 | Independent reviewer | Approve the evidence, licensed non-personal environment, test scope, baseline documentation, ownership contracts, stop criteria and cleanup arrangements. Establish that the existing Phase 3B.2 checklist can be exercised through the approved supported interfaces. |
| 5 | Project owner | Explicitly authorize resumption of Phase 3B.2 only after the preceding compatibility and interface gates are independently satisfied. |

If a supported host/interface cannot be established, keep the standalone lifecycle and assignment components in their accepted offline scope. Record the missing official dependency and keep runtime acceptance blocked. Do not substitute a different, unofficial or unverified executable, relax the compatibility check, or infer interface compatibility from matching hardware or a successful unmodified baseline.

## 7. Conclusion and files changed

**NO-GO to resume Phase 3B.2 runtime acceptance.** The available test environment fails the exact identity requirement and lacks a verified supported lifecycle provider. Production readiness remains NO-GO. The required next evidence is legitimate host identity and an authoritative supported-interface contract, independently accepted for a controlled test environment.

Created `docs/phase3b2a-runtime-compatibility.md` only. Accepted implementation files, compatibility configuration, security controls and runtime settings were preserved. The assessment ends here pending approval.
