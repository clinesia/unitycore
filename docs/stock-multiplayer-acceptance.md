# UnityCore stock multiplayer acceptance

**Clean-stock multiplayer acceptance closed.** The owner reported 10/10 PASS on 2026-12-24 for stock SA-MP `0.3.DL-R1` with GTA SA `1.0 US`. Enhanced multiplayer remains **BLOCKED** pending a supported client identity and lifecycle interface for this pair.

The Windows x86 server is staged under `D:\unitycore\build\server-dev\openmp\Server`. Its browser information query responds on UDP `127.0.0.1:17777`, with listing announcements, remote console, artwork and legacy plug-ins disabled.

The clean test client is `D:\unitycore\build\server-dev\GTA-Clean-Stock-US`. Its data and stock GTA support DLLs come from `GTA-Clean`. The verified US executable comes from the local original installation. The SA-MP DLL, browser, runtime files and license come from the existing `GTA-Standard` stock reference. The stock DLL's non-system static imports are the staged `d3dx9_25.dll` (valid Microsoft signature) and `bass.dll` (unsigned local reference copy). The copy excludes `sampar.dll`, Addon modules, ASI loaders, and UnityCore. All 433 file hashes are recorded in `build/server-dev/clean-stock-client-sha256.txt`. The prior Run 1 client remains in `GTA-Stock-US` and the accepted single-player client remains in `D:\UnityClientTesting\GTA-Vehicle`.

| Clean acceptance binary | SHA-256 |
| --- | --- |
| `gta_sa.exe` (1.0 US) | `F01A00CE950FA40CA1ED59DF0E789848C6EDCF6405456274965885D0929343AC` |
| `samp.dll` (stock DL-R1 reference) | `BCCDB297464BD382625635BE25585DF07A8FA6668BC0015650708E3EB4FFCD4B` |
| `samp.exe` (stock-reference browser) | `B21351FBCD10FFA0F47A453BC2D193CC820919DBA7240CDDA7A32C21BB21FB14` |

## Clean-stock Run 1 evidence

The clean-stock evidence is archived separately in `D:\UnityCoreArchive\runtime-evidence\clean-stock-multiplayer-run1`. The archive includes the complete server log, client chat log, server configuration, Pawn source, compiled gamemode, clean-client file manifest and verification notes. The complete server log includes earlier runs. The clean-stock run begins at `12:13:16 +07:00`. The server configuration and compiled gamemode match the earlier archive.

| Check | Independent evidence on 2026-12-24 (+07:00) |
| --- | --- |
| Startup and join | The server logged its loopback listener at `127.0.0.1:17777` at `12:13:16` and accepted a `0.3.DL-R1` client at `12:14:29`. The SA-MP chat log records the connection to the same address. |
| Spawn and stock vehicles | Player 0 spawned at `12:14:32`. All three model-560 Sultans streamed in, and driver-to-on-foot transitions were logged for each. |
| Disconnect | The server logged `reason=1` at `12:15:38`. |
| Client files and modules | All 433 staged files matched the manifest, including the three binaries above. The inventory contained no Addon companion, ASI, `dinput8.dll` or UnityCore files. The SA-MP browser ran from the clean folder. No saved GTA loaded-module listing was available. |

The owner reported stock visuals, normal driving and handling, vehicle stream-out and return, and clean shutdown. The clean-run server log contains no vehicle stream-out, repeat stream-in or shutdown callback. The server process from the clean-run startup was still listening during evidence collection. Player-to-player streaming remains unexercised.

## Earlier Addon Run 1 evidence

The original server log, server config, Pawn source, compiled AMX and client file inventory were copied to `D:\UnityCoreArchive\runtime-evidence\stock-multiplayer-run1`. `SHA256SUMS.txt` verifies all five files. The complete log includes earlier server-only starts. Run 1 begins at `11:38:18 +07:00`.

| Evidence | Log observation on 2026-12-24 (+07:00) |
| --- | --- |
| Startup | `11:38:18`, listener on `127.0.0.1:17777`, three model-560 vehicles created |
| Stock join and spawn | `11:39:38` and `11:39:42`, player 0, `0.3.DL-R1` |
| Vehicle streaming and use | Vehicles 1, 2 and 3 streamed to viewer 0. All three were entered as driver and the player returned to on-foot state. |
| Stream-out and stream-in | Vehicle 3, viewer 0, `11:41:20`; the log records both events within the same second. |
| Disconnect | `11:41:41`, player 0, `reason=1` |
| Shutdown | `11:42:40`, the gamemode logged its shutdown callback. Clean process exit is owner-reported. The archived log has no process exit status. |

Scope of acceptance is stock client interoperability on the isolated server. Enhanced asset sessions, player-to-player streaming and native multiplayer rendering remain unverified.

## Owner-operated run

1. Close any GTA and SA-MP windows. Temporarily disconnect external network access while keeping Windows loopback available. Use a throwaway nickname such as `UCStockA`. The SA-MP browser can share its settings and favorites with the original installation.
2. In a PowerShell window, start the isolated server with a fresh log. Keep the window open.

   ```powershell
   Set-Location -LiteralPath 'D:\unitycore\build\server-dev\openmp\Server'
   if (Test-Path -LiteralPath '.\log.txt') {
       Move-Item -LiteralPath '.\log.txt' -Destination ('log-before-clean-stock-{0}.txt' -f (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
   }
   .\omp-server.exe
   ```

3. In another PowerShell window, check the server process and listener. Match the PID shown by both commands. Its game listener must be `127.0.0.1:17777`. The server console must show three `unitycore_dev vehicle=… model=560` lines.

   ```powershell
   Get-Process omp-server | Select-Object Id, Path
   netstat -ano -p UDP | Select-String ':17777\s'
   ```

4. Start the SA-MP browser from the isolated copy. In **Tools → Settings**, record the previous **San Andreas Installation Location** and select `D:\unitycore\build\server-dev\GTA-Clean-Stock-US`. In **Favorites**, add `127.0.0.1:17777`. Select **UnityCore isolated development** at that exact address and click **Connect**. The server password is blank. Stay on the Favorites tab. If the browser points to another GTA directory or the entry does not show the expected server, stop before connecting. [SA-MP browser walkthrough](https://wiki.sa-mp.cc/wiki/Getting_Started.html)

   ```powershell
   Set-Location -LiteralPath 'D:\unitycore\build\server-dev\GTA-Clean-Stock-US'
   .\samp.exe
   ```

5. After joining, verify the game executable path with `Get-Process gta_sa | Select-Object Id, Path`. It must be the copy in `GTA-Clean-Stock-US`. Verify that the loaded `samp.dll` is from the same folder using the command below. If the path or module check disagrees, stop and save the evidence. Spawn at the class screen. Check that the three Sultans look stock. Enter one, drive briefly, park and exit. Walk more than 250 metres away from the parked cars, wait a few seconds, and return to exercise stream-out and stream-in.

   ```powershell
   Get-Process gta_sa -Module |
       Where-Object { $_.ModuleName -match '^(samp\.dll|samparc?\.dll|dinput8\.dll|.*\.asi)$' } |
       Select-Object ModuleName, FileName
   ```

   The only expected match is the clean copy's `samp.dll`. Run the module check from a 64-bit PowerShell if Windows cannot enumerate the modules from the current shell.

   | Expected evidence | What it verifies |
   | --- | --- |
   | `incoming`, `connect` with a client version, then `spawn` | Candidate connection and class spawn |
   | `vehicle_in` for the stock cars and `vehicle_state` entering driver state and returning to on-foot | Vehicle visibility and ordinary driving |
   | `vehicle_out`, then another `vehicle_in` for the same viewer as they leave and return | Vehicle stream transitions |
   | `player_in` and `player_out` with distinct player and viewer IDs | Player-to-player stream transitions. Exercise this only if a second independently runnable stock client is available on the same host. Have both players approach, then separate by more than 250 metres. With one client, record this row as unexercised. |
   | `disconnect player=… reason=1` | Clean client quit |

   ```powershell
   Get-Content -LiteralPath 'D:\unitycore\build\server-dev\openmp\Server\log.txt' |
       Select-String 'unitycore_dev (incoming|connect|spawn|vehicle_|player_|disconnect|shutdown)'
   ```

6. Quit the client with `/q` and wait for the disconnect line. In the server console, type `exit`; expect `unitycore_dev shutdown` and the return of the PowerShell prompt. Restore the browser's previous installation location and remove only the test favorite if you added it. Close the browser before reconnecting external networking. Preserve the new `log.txt`, the loaded-module output, and the clean client manifest as separate clean-stock evidence. The earlier Run 1 archive belongs to the Addon-associated pair.

An `incoming` line without a `connect` line does not establish client compatibility. Capture the server log and on-screen rejection if the candidate cannot join. Keep the binaries and compatibility gates intact.

## Supported interfaces and remaining gates

- **Game connection to asset session.** A supported server-side design is an expiring, single-use pairing challenge entered through a Pawn dialog or command on the current in-game connection. A server component would match it to the protected asset session and the game's connection generation, consume it once, and revoke it on disconnect. For a future deployment with an existing trusted login issuer, a short-lived assertion shared by both services could serve the same purpose. Nicknames, player-slot numbers supplied by the client, and the loopback IP cannot authenticate a game connection. Pairing is outside this stock test. [OnDialogResponse](https://open.mp/docs/scripting/callbacks/OnDialogResponse) · [OnPlayerCommandText](https://open.mp/docs/scripting/callbacks/OnPlayerCommandText) · [open.mp server C API](https://github.com/openmultiplayer/open.mp-capi)
- **Server entity to local handle.** Pawn and the server SDK expose server-side IDs and per-viewer stream events. I found no supported interface for the candidate SA-MP client that returns the associated GTA handle and its lifetime. Pairing a player does not resolve the mapping. Viable paths are a versioned bridge supplied by the client maintainer or an explicitly supported client with equivalent bind, stream-out and replacement callbacks, subject to separate compatibility approval. For the current candidate, the supported fallback is stock rendering. Server observations cannot safely infer handles from model, position or stream order. [Vehicle stream-in](https://open.mp/docs/scripting/callbacks/OnVehicleStreamIn) · [Player stream-out](https://open.mp/docs/scripting/callbacks/OnPlayerStreamOut)

Enhanced acceptance remains gated on the protected assignment carrier, verified schema-2 session enrollment, game-session binding, client entity mapping and an approved multiplayer host profile. This stock run collects interoperability and server event evidence only.
