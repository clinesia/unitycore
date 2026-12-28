# UnityCore V1 private Pterodactyl deployment handoff

This handoff targets the authorized `ghcr.io/ptero-eggs/games:samp` development container on Debian 12 Bookworm. The node is x86_64 and open.mp is i386. The inspected runtime includes `libc6:i386 2.36-9+deb12u14`, `libstdc++6:i386 12.2.0-14+deb12u1` with `GLIBCXX_3.4.30`, and `libssl3:i386 3.0.20-1~deb12u2`. Use `linux-i386/UnityCoreServerDev.so` from the updated package. The earlier Ubuntu/WSL binary requires newer GLIBC and GLIBCXX symbols.

## Owner preflight

Run on the Wings node with existing administrative access. Replace the container ID with the one for the authorized development server. These commands only inspect the running container and its files. Use an actual container shell for the shell commands. The Panel game console sends commands to open.mp.

```sh
container='<development-container-id>'
docker inspect --format 'image={{.Config.Image}} image_id={{.Image}} ports={{json .NetworkSettings.Ports}}' "$container"
docker exec -w /home/container "$container" sh -s <<'SH'
set -eu
cat /etc/os-release
uname -m
getconf GNU_LIBC_VERSION
id
test -f ./omp-server
sha256sum ./omp-server
for utility in file readelf ip ss; do command -v "$utility" || true; done
if command -v file >/dev/null; then file ./omp-server; fi
if command -v readelf >/dev/null; then
    readelf -h ./omp-server | grep -E 'Class:|Machine:'
    readelf -l ./omp-server | grep 'program interpreter'
    readelf -d ./omp-server | grep NEEDED || true
fi
if [ -x /lib/ld-linux.so.2 ]; then
    /lib/ld-linux.so.2 --version | sed -n '1p'
    /lib/ld-linux.so.2 --list ./omp-server
fi
if command -v ldconfig >/dev/null; then
    ldconfig -p | grep -E 'libstdc\+\+\.so\.6|libgcc_s\.so\.1|libssl\.so\.3|libcrypto\.so\.3' || true
fi
if command -v ip >/dev/null; then ip -4 -brief address; fi
if command -v ss >/dev/null; then ss -lntup; fi
SH
```

Confirm the open.mp release from the existing startup log and executable hash. A 64-bit shell or kernel can host a 32-bit server. Use the ELF header and the **32-bit** loader output as the ABI evidence. If inspection tools are missing, use a disposable local copy of the pinned image with those tools available. For a verified ELF32 i386 `libstdc++.so.6` selected from the image, check its exported versions with `readelf --version-info /absolute/path/to/libstdc++.so.6 | grep GLIBCXX | sort -Vu`.

## Build for the observed target

Use a disposable Debian 12 builder with GCC 12 multilib and the target i386 libraries. Keep the Wings container image and its system libraries intact. Use the open.mp SDK and Pawn headers pinned to the target server release. The isolated test release was official Linux x86 `v1.6.7.3218`, source `3d20f3dc0e26917264cdc8585c65913e080a143c`, SDK `08cc69a32d96c0eb8fe063d26c78259e54ca853f`, Pawn `5904ab8eac2a24706f303422cf1c307b319f76f0`.

Use the Debian OpenSSL 3 headers and link to the target's i386 `libssl.so.3` and `libcrypto.so.3` from the local build environment. Set `OPENSSL_I386_LIBDIR` to the directory holding the matching libraries or to the directory where the inspected Debian package was extracted.

```sh
# Set these absolute paths in the disposable builder first.
: "${OMP_SOURCE:?set OMP_SOURCE to the release source with SDK and Pawn initialized}"
: "${OPENSSL_I386_LIBDIR:?set OPENSSL_I386_LIBDIR to the directory containing the target OpenSSL .so.3 files}"
cmake -S tools/server_dev/linux -B out/linux-x86 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_SKIP_RPATH=TRUE -DUNITYCORE_OPENMP_SOURCE="$OMP_SOURCE" \
  -DOPENSSL_INCLUDE_DIR=/usr/include \
  -DOPENSSL_SSL_LIBRARY="$OPENSSL_I386_LIBDIR/libssl.so.3" \
  -DOPENSSL_CRYPTO_LIBRARY="$OPENSSL_I386_LIBDIR/libcrypto.so.3"
cmake --build out/linux-x86 --target UnityCoreServerDev -j2
component=out/linux-x86/UnityCoreServerDev.so
file "$component"
readelf -d "$component" | grep NEEDED
readelf --version-info "$component"
sha256sum "$component"
```

Verify with the i386 loader and matching runtime libraries. Require ELF32 i386, GLIBC at most 2.36, GLIBCXX at most 3.4.30, and all dependencies and symbol versions resolved. Verify that the component imports the OpenSSL 3 SONAMEs and has no builder RPATH or RUNPATH. Smoke-load it in the verified open.mp release and run the packaged loopback regression with the existing NPC regression gamemode and disposable development trust. Compare the deployed file to the package SHA-256.

The rebuilt module imports at most `GLIBC_2.33` and `GLIBCXX_3.4.29`. The Debian 12 GCC 12 builder used Bookworm OpenSSL 3 headers and linked to the exact target OpenSSL 3.0.20 shared libraries. The isolated loader check used the exact target glibc patch and GCC 12 libstdc++ package. See `linux-i386/build-and-abi.txt` in the updated package for the ELF and dependency evidence.

## Private routes and development trust

- The inspected game port is UDP `8888`. Artwork port `8889` is separate and is not the assignment listener. Use a separately approved TCP allocation for assignments. Carry game UDP over an encrypted private route, such as the development VPN. The stock dialog sends the one-time pairing code over the game connection. Mutual TLS on assignment TCP does not protect the game dialog. Block both pairing-enabled game and assignment allocations from public and unauthorized peers.
- The Wings node's private host allocation and the container's bind IP can differ. Bind each listener to an address actually present inside the container. Use the egg's effective `network.bind` and game port after configuration rewriting for `UNITYCORE_DEV_GAME_BIND` and `UNITYCORE_DEV_GAME_PORT`. Set `UNITYCORE_DEV_REMOTE_BIND` to the explicit container IPv4 address reached by the private TCP mapping and `UNITYCORE_DEV_REMOTE_PORT` to its container port. Check the actual host IP and protocol mappings in Docker. Do not assume a private or protocol-specific mapping from the Panel label. [Wings allocations](https://docs.pterodactyl.io/v2/wings/installing) · [Egg configuration rewriting](https://docs.pterodactyl.io/v2/guides/egg-creation/egg-config-parser)
- Use a dedicated development catalog signer, session-proof key, server TLS CA and client TLS CA. Keep the catalog signer and CA private keys off the server. Give each authorized consumer its own short-lived client certificate and key, the server CA, and a separately verified catalog signer pin and session pin. Use a server certificate with the exact development DNS SAN and server authentication purpose. Issue client leaves for client authentication.
- Supply the server with the signed schema-2 catalog and verified assets, its session-proof private key, the TLS certificate chain and key, and the dedicated client CA. Set `UNITYCORE_DEV_CATALOG`, `UNITYCORE_DEV_SESSION_KEY`, `UNITYCORE_DEV_TLS_CERT`, `UNITYCORE_DEV_TLS_KEY`, and `UNITYCORE_DEV_TLS_CLIENT_CA` to absolute container paths. Grant key access only to the service account. Store only paths in startup variables. Keep key contents out of Panel variables, command output, deployment archives and logs. [Pterodactyl egg variables](https://docs.pterodactyl.io/v2/guides/egg-creation/egg-variables)

## Authorized deployment and rollback

1. Obtain explicit owner authorization. Record the original image ID, allocations, startup settings, component list, and stock configuration and gamemode hashes. Back up the files that will be replaced. Verify the private routing and that public and unauthorized clients cannot reach either allocation before enabling pairing.
2. Stop this development instance through the Panel. Stage only the verified x86 component, approved development trust, and reviewed Pawn gamemode using the existing pairing natives. Keep existing production files and the original open.mp executable out of this change. Load only reviewed scripts. Restart and require component load, the expected private listeners and `unitycore_pairing ready schema=2`. Abort on an ABI error, missing ready message, or incorrect listener.
3. Join with the isolated stock client on the private route. Run `UnityCoreDevLink.exe remote <catalog-dir> <private-ipv4> <tls-port> <server-dns-san> <server-ca.pem> <client-cert.pem> <client-key.pem>`. Pair through `/ucpair` and confirm an empty scoped snapshot. Use trusted Pawn calls to assign one signed vehicle and one held-weapon asset and confirm only the paired consumer receives them. Check stock gameplay with an unpaired control. Interrupt TLS and confirm fallback and revocation, then re-pair with a fresh code and confirm no inherited assignments. Check replay rejection and game-disconnect revocation. Retain redacted evidence.
4. To roll back, stop the development instance and withdraw its assignment TCP allocation. Restore the saved stock gamemode, configuration, startup settings, and component list as a set. Remove the pairing-enabled Pawn script from the loaded script list before restarting without the component. Restore approved stock allocations and verify a stock join and absence of the assignment listener. Revoke or withdraw the deployment-specific development credentials if they may have been exposed.

## Owner procedure for the verified tailnet

The owner confirmed SA-MP 0.3.DL-R1 login and artwork download through Tailscale. Retain the exact-match static open.mp server. Keep native multiplayer rendering disabled.

### 1. Reserve and verify access

Keep the game on `100.85.43.51:8888/udp` and preserve the verified artwork mapping and protocol on `8889`. Reserve `100.85.43.51:17879/tcp` for assignments if free and approved. Use `8888` as the primary allocation. Merge the following grant with the existing tailnet policy. Review overlapping grants and ACLs because they add permissions. Retain the existing authorized artwork access. [Tailscale grants syntax](https://tailscale.com/docs/reference/syntax/grants)

```json
{
  "src": ["100.108.222.74/32"],
  "dst": ["100.85.43.51/32"],
  "ip": ["udp:8888", "tcp:17879"]
}
```

Verify the actual host IP and protocol mappings with `docker inspect` as shown in preflight. Block public, wildcard and unintended IPv6 exposure on both pairing-enabled routes. If Wings also publishes UDP on `17879`, block that unused protocol. Check effective Docker forwarding and firewall rules alongside tailnet policy. Inside the container use the IPv4 address reached by the verified TLS mapping for the component's bind address. Use the actual egg game bind for the game guard. The node's Tailscale IP belongs in a container bind setting only if that address exists inside the container. If the game remains reachable publicly, keep the pairing gamemode disabled.

After the listeners are up, run these from the authorized PC. Confirm the source IP and TCP success. Repeat the TCP check from an unauthorized tailnet device and from off-tailnet against any public node address. Both must fail. Also verify that the pairing-enabled game cannot be reached from those paths using an SA-MP browser query or join attempt. A TCP check does not verify game UDP.

```powershell
tailscale ip -4
Test-NetConnection 100.85.43.51 -Port 17879 -InformationLevel Detailed
```

### 2. Provision development credentials

From the extracted package, sign the bundled test catalog with fresh development keys. These paths are outside the repository and GTA. Transfer the public pins through a trusted channel and compare the hashes on both endpoints. Keep `catalog.key` on the signing workstation.

```powershell
$keys = 'D:\UnityCoreDevTrust\tailscale-development-v1'
$catalog = 'D:\UnityCoreDevTrust\tailscale-development-catalog-v1'
if ((Test-Path -LiteralPath $keys) -or (Test-Path -LiteralPath $catalog)) { throw 'Choose fresh output directories' }
& .\windows-x86\UnityCoreDevTrust.exe keygen $keys
if ($LASTEXITCODE -ne 0) { throw 'Development key generation failed' }
Copy-Item -LiteralPath .\catalog-seed -Destination $catalog -Recurse
Copy-Item -LiteralPath "$keys\catalog.public","$keys\session.public" -Destination $catalog
& .\windows-x86\UnityCoreDevTrust.exe sign "$keys\catalog.key" "$catalog\catalog.json" "$catalog\catalog.sig"
if ($LASTEXITCODE -ne 0) { throw 'Catalog signing failed' }
& .\windows-x86\UnityCoreDevTrust.exe verify "$catalog\catalog.public" "$catalog\catalog.json" "$catalog\catalog.sig"
if ($LASTEXITCODE -ne 0) { throw 'Catalog verification failed' }
Get-FileHash -LiteralPath "$catalog\catalog.public","$catalog\session.public"
```

Provision distinct development server and client CAs using your existing PKI tooling. Issue short-lived PEM leaves with `serverAuth` and the exact DNS SAN `unitycore-dev.test` for the server, and `clientAuth` for the authorized PC. The consumer uses the explicit IPv4 address and validates the certificate against this DNS name. Keep the CA private keys off the server. Protect the leaf and session keys, and put only file paths in startup variables.

| Destination | Required files |
| --- | --- |
| Server `/home/container/components` | Packaged `linux-i386/UnityCoreServerDev.so` |
| Server `/home/container/gamemodes` | Reviewed development AMX compiled with the existing pairing dialog and natives |
| Server `/home/container/uc-dev/catalog` | `catalog.json`, `catalog.sig`, `catalog.public`, `session.public` and all eight referenced DFF/TXD files |
| Server `/home/container/uc-dev/trust` | `session.key`, `client-ca.pem`, `server-chain.pem`, `server.key` |
| Authorized PC | `UnityCoreDevLink.exe`, the same signed catalog directory, `server-ca.pem`, `client.pem`, `client.key` |

### 3. Stage, accept and roll back

Back up the current development gamemode, configuration, startup settings and allocations. Merge the dialog from the packaged `unitycore_dev.pwn` using `unitycore_pairing.inc` and an unused dialog ID. Keep the existing login and artwork behavior, and use the player ID from the actual dialog callback. Use trusted Pawn calls for assignment tests. Keep the NPC regression gamemode outside the server.

With the development instance stopped, stage the required files and set these startup environment values. Replace the two bind placeholders with the inspected values before starting.

```text
UNITYCORE_DEV_GAME_BIND=<effective network.bind from config.json>
UNITYCORE_DEV_GAME_PORT=8888
UNITYCORE_DEV_REMOTE_BIND=<container IPv4 reached by the private TCP allocation>
UNITYCORE_DEV_REMOTE_PORT=17879
UNITYCORE_DEV_CATALOG=/home/container/uc-dev/catalog
UNITYCORE_DEV_SESSION_KEY=/home/container/uc-dev/trust/session.key
UNITYCORE_DEV_TLS_CLIENT_CA=/home/container/uc-dev/trust/client-ca.pem
UNITYCORE_DEV_TLS_CERT=/home/container/uc-dev/trust/server-chain.pem
UNITYCORE_DEV_TLS_KEY=/home/container/uc-dev/trust/server.key
```

Verify package and component hashes, component load, the expected TCP listener and `unitycore_pairing ready schema=2`. Complete the reachability checks before entering a code. Join `100.85.43.51:8888` from the clean stock client. From the extracted package on the authorized PC run:

```powershell
& .\windows-x86\UnityCoreDevLink.exe remote 'D:\UnityCoreDevTrust\tailscale-development-catalog-v1' 100.85.43.51 17879 unitycore-dev.test 'D:\UnityCoreDevTrust\tailscale-client\server-ca.pem' 'D:\UnityCoreDevTrust\tailscale-client\client.pem' 'D:\UnityCoreDevTrust\tailscale-client\client.key'
```

Enter the displayed code in `/ucpair` within 60 seconds. Expect an empty initial snapshot. Via trusted Pawn, assign `variant_a` to a stock Sultan (model 560) and `weapon_a` to a subject holding an AK-47 (weapon 30). Confirm both rows arrive for the paired consumer. Interrupt TLS and verify fallback and revocation, re-pair with a fresh code and verify an empty replacement snapshot, reject replay, and verify revocation on game disconnect. Keep pairing codes out of captured evidence.

To roll back, stop the development instance, withdraw the assignment TCP allocation and related grant, and restore the saved gamemode, config and startup settings together. Remove the development component and trust paths from the active instance. Restore the prior approved game and artwork mapping, then verify stock login, artwork and absence of the assignment listener. Withdraw or rotate deployment credentials if exposure is suspected.

### Outstanding deployment checks independent of rendering

Remote Pairing Run 1 is closed. The following checks can be recorded separately on the authorized private development instance. Reuse any existing evidence that covers the exact deployment. Keep native rendering disabled and omit credentials, pairing codes and private keys from evidence.

- [ ] **Private reachability.** Confirm that the current Docker bridge IPv4 matches the resolved game and TLS binds, that the host publishes only the approved Tailscale routes, and that an unauthorized tailnet peer and an off-tailnet client cannot reach game UDP or assignment TCP. Use the [access checks above](#1-reserve-and-verify-access). Verify the existing artwork route remains usable.
- [ ] **Staff restrictions.** Confirm that a logged-in ordinary account, an off-duty admin and an admin outside the allowlist cannot pair or issue test assignments. With an approved account, verify that withdrawing authorization before dialog submission rejects the response. Keep the active script and staff file under operator control.
- [ ] **Active assignment revocation.** In a separate owner-operated check, use `/ucvehicle <vehicleid>` and `/ucweapon` to obtain a two-row snapshot. Capture the redacted snapshot immediately before disconnect, with neither assignment removed. Quit the game and record the disconnect and consumer fallback. Rejoin and pair afresh, then verify an empty snapshot and no inherited rows. Record the session transition and whether the same slot was reused. This evidence belongs to the new observation only.
- [ ] **Stock controls.** Record ordinary PC and supported Android build identifiers, join, login, artwork where supported, gameplay and disconnect on the development deployment without pairing. A stock-only observation establishes deployment compatibility for those builds. Visual coexistence still requires the enhanced acceptance.

Use the existing provisioned development trust. Check certificate validity before any new connection and confirm the server and consumer pin the approved catalog and session keys. Follow the rollback instructions above on a failed deployment check.
