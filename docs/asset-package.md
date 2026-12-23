# Offline asset package administration

`UnityCoreAssetPackage.exe` is a development-only offline tool built when `UNITYCORE_BUILD_HARNESS=ON`. It verifies signed catalog packages and explicitly records locally accepted releases. It does not sign or modify packages, activate assets, or supply runtime assignment authorization.

## Inputs

Use three separately provisioned, absolute local NTFS directories for the development authority policy, revision state and immutable package staging. Policy and state roots require the same restrictive ownership/write-access conditions as Phase 5A.1. The package root contains the existing schema-1 `manifest.json`, `manifest.sig` and all declared asset files. The unsigned legacy manifest example is a draft, not an accepted package.

The protected policy directory contains `release-policy.json`, maximum 4096 bytes, UTF-8 without BOM. The strict schema has exactly these fields (placeholder values below require independent authorized development evidence):

```json
{
  "schema_version": 1,
  "catalog_id": "<32 lowercase hexadecimal characters>",
  "public_key": "<144 lowercase hexadecimal characters: pinned CNG P-256 public-key blob>",
  "authority_revision": 1,
  "authority_manifest_sha256": "<64 lowercase hexadecimal characters: exact authenticated manifest digest>",
  "authorize_initialize": false,
  "recovery_checkpoint": null
}
```

The catalog identifier is the stable 16-byte stream identity, and the authority checkpoint is a nonzero unsigned 32-bit revision plus exact signed-manifest digest. Policy must originate independently from package contents. The public key is public verification material only. Test fixtures use ephemeral authority keys; production signing key provisioning is outside this tool. The policy uses the existing default manifest and asset limits. Duplicate or unknown fields, malformed values and policy/state/package root overlap are rejected.

## Usage

In these PowerShell examples, the named directories are placeholders for already provisioned isolated development roots; no operation discovers or modifies an application installation.

```powershell
$tool = '.\build\Release\UnityCoreAssetPackage.exe'
$policy = 'D:\OfflineReleaseTest\policy'
$state = 'D:\OfflineReleaseTest\state'
$package = 'D:\OfflineReleaseTest\package'
$next = 'D:\OfflineReleaseTest\next-package'

& $tool $policy $state $package
& $tool inspect $policy $state $package
& $tool list $policy $state $package
& $tool compare $policy $state $package $next
& $tool record $policy $state $next
```

The first form defaults to `inspect`. It is read-only. `inspect` verifies the candidate against the existing accepted record and reports signed metadata. `list` includes declared asset entries. `compare` verifies both packages and reports sorted added, removed and changed IDs based on declared metadata. It rejects same-revision conflicting digests, even when both signatures verify. `record` explicitly advances the local accepted revision following complete package revalidation, or returns `AlreadyRecorded` on an identical accepted release. It cannot modify the signed catalog itself. Catalog content changes must be supplied by the authorized authority as a newly signed release.

### Development enrollment and recovery

Only for a trusted, independently established first enrollment, the authorized development policy owner can explicitly set `authorize_initialize` to `true` and provide the exact independently approved initial checkpoint. `initialize` requires the matching fully verified package and a missing initial state with no interrupted enrollment staging. Ordinary validation never enrolls a missing state. Once enrollment succeeds, the owner should remove the authorization flag by setting it back to `false` in the trusted policy. A flag is not evidence that enrollment has never occurred; the owner independently establishes that fact.

```powershell
& $tool initialize $policy $state $package
```

Recovery is explicit and only for missing or corrupted state. The authorized development owner must preserve corrupt evidence independently, establish the last accepted revision and digest from independent trusted evidence, and supply a policy `recovery_checkpoint` object with exactly `revision` and `manifest_sha256` for that checkpoint. The policy's authority checkpoint must be at least as high and identify the exact recovery package. If independent high-water evidence is unavailable, recovery remains blocked.

```powershell
& $tool recover $policy $state $package
```

These operations are for the standalone synthetic development policy scope. Production enrollment, key provisioning and recovery approval remain separate requirements. Reissuing old contents requires a new higher, validly signed authority revision.

## Result format

The CLI emits a single JSON diagnostic on stdout when output is available. It includes schema version, operation, status, phase, verifier status, exit code and verified revision/inventory information as available. Usage errors also print a short usage line to stderr. The accepted revision/digest describes persisted state; `manifest_revision` and `manifest_sha256` describe an inspected package. Both `Recorded` and `AlreadyRecorded` use the `Commit` phase. An `Ok` verifier status on a state/policy failure does not indicate that package verification occurred. The CLI flushes and checks stdout before returning success. If receipt delivery fails, it returns exit code 5; the diagnostic itself may be absent or incomplete. An explicit recording operation may already have committed, so the operator must retry the same package to obtain the idempotent result.

| Code | Classification |
| --- | --- |
| 0 | Complete success (`Verified`, `Recorded`, `AlreadyRecorded`) |
| 2 | Usage error |
| 3 | Package or revision validation rejection |
| 4 | Policy, state, ownership or recovery rejection |
| 5 | Storage I/O, contention, uncertain commit or diagnostic output failure |

The operator should handle `CommitUncertain` by retrying the same authenticated package under the normal store transaction after resolving the storage condition. If state cannot be established, keep the operation blocked and follow the explicit trusted recovery policy. A validation command cannot repair, reset or advance the revision record. Only declared manifest entries are listed; unrelated files have no verified status. Results are point-in-time package evidence; future consumers must reverify actual bytes. Local state protection remains limited to its trusted environment and requires external authoritative checkpoint evidence for production assurance.
