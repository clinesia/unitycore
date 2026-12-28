param(
    [Parameter(Mandatory)][string]$Run,
    [Parameter(Mandatory)][string]$DevLink,
    [Parameter(Mandatory)][string]$Catalog,
    [Parameter(Mandatory)][string]$SessionKey,
    [Parameter(Mandatory)][string]$WrongPin,
    [Parameter(Mandatory)][string]$OtherCatalog,
    [switch]$Models
)
$ErrorActionPreference = 'Stop'
$Run = (Resolve-Path -LiteralPath $Run).Path
$DevLink = (Resolve-Path -LiteralPath $DevLink).Path
$log = Join-Path $Run 'log.txt'
$request = Join-Path $Run 'scriptfiles/pairing-test-request.txt'
$clients = [System.Collections.Generic.List[object]]::new()
$server = $null
$passed = $false

function Stop-TestProcess([Diagnostics.Process]$Process) {
    if (!$Process.HasExited) {
        try { $Process.Kill() }
        catch { if (!$Process.HasExited) { throw } }
    }
    if (!$Process.WaitForExit(5000)) { throw "Process $($Process.Id) did not exit" }
}

function Clear-PairingCodes([string]$Path) {
    # Start-Process can still be draining redirected output after the child exits.
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
        try {
            $stream = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
            break
        } catch [IO.IOException] {
            if ($deadline.ElapsedMilliseconds -ge 5000) { throw }
            Start-Sleep -Milliseconds 50
        }
    }
    try {
        $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::ASCII, $true, 1024, $true)
        try { $text = $reader.ReadToEnd() } finally { $reader.Dispose() }
        $safe = $text -replace '(?im)^.*pairing_code[^\r\n]*(?:\r?\n|$)', '' -replace '(?i)[a-f0-9]{32}', '[redacted]'
        if ($safe -cne $text) {
            $bytes = [Text.Encoding]::ASCII.GetBytes($safe)
            $stream.Position = 0
            $stream.SetLength(0)
            $stream.Write($bytes, 0, $bytes.Length)
            $stream.Flush()
        }
    } finally { $stream.Dispose() }
}

function Wait-Match($Path, [string]$Pattern, [int]$After = 0, [int]$Timeout = 8) {
    $deadline = [DateTime]::UtcNow.AddSeconds($Timeout)
    do {
        if (Test-Path -LiteralPath $Path) {
            $lines = @(Get-Content -LiteralPath $Path)
            foreach ($line in ($lines | Select-Object -Skip $After)) {
                if ($line -match $Pattern) { return $line }
            }
        }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Expected '$Pattern' in $(Split-Path -Leaf $Path)"
}

function Send-Request([string]$Text, [string]$Pattern) {
    $after = @(Get-Content -LiteralPath $log).Count
    $staging = "$request.new"
    [IO.File]::WriteAllText($staging, $Text)
    Move-Item -LiteralPath $staging -Destination $request
    if ($Pattern) { Wait-Match $log $Pattern $after }
}

function Start-Consumer([string]$Name, [string]$Root) {
    $out = Join-Path $Run "$Name.out"
    $err = Join-Path $Run "$Name.err"
    $mode = if ($Models) { 'pair-models' } else { 'pair' }
    $process = Start-Process -FilePath $DevLink -ArgumentList @($mode, ('"{0}"' -f $Root)) -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $client = [pscustomobject]@{ Process = $process; Output = $out; ErrorLog = $err }
    $clients.Add($client)
    return $client
}

function Get-Code($Client) {
    $line = Wait-Match $Client.Output '^pairing_code [a-fA-F0-9]{32}$'
    return $line.Substring(13)
}

if (netstat -ano -p UDP | Select-String ':17777\s') { throw 'Port 17777 is already in use' }
if ((Test-Path -LiteralPath $request) -or (Test-Path -LiteralPath "$request.new")) { throw 'The test request path must be empty' }
$before = if (Test-Path -LiteralPath $log) { @(Get-Content -LiteralPath $log).Count } else { 0 }
$env:UNITYCORE_DEV_CATALOG = (Resolve-Path -LiteralPath $Catalog).Path
$env:UNITYCORE_DEV_SESSION_KEY = (Resolve-Path -LiteralPath $SessionKey).Path
if ($Models) {
    $env:UNITYCORE_DEV_SULTAN_ASSET = 'variant_a'
    $env:UNITYCORE_DEV_AK47_ASSET = 'weapon_a'
    $pins = New-Item -ItemType Directory -Path (Join-Path $Run ("pins-" + [guid]::NewGuid()))
    Copy-Item -LiteralPath "$env:UNITYCORE_DEV_CATALOG/catalog.public","$env:UNITYCORE_DEV_CATALOG/session.public" -Destination $pins
    $Catalog = $pins.FullName
}
try {
    $first = Start-Consumer 'first' $Catalog
    Start-Sleep -Milliseconds 600
    if ($first.Process.HasExited) { throw 'Consumer failed before the server could start' }
    $server = Start-Process -FilePath (Join-Path $Run 'omp-server.exe') -WorkingDirectory $Run -WindowStyle Hidden -PassThru
    Wait-Match $log 'Legacy Network started on 127\.0\.0\.1:17777' $before
    Wait-Match $log 'unitycore_pairing ready schema=2' $before
    $listeners = @(netstat -ano -p UDP | Select-String "\s$($server.Id)\s*$")
    if ($listeners.Count -ne 1 -or $listeners[0] -notmatch '127\.0\.0\.1:17777\s') { throw 'Unexpected game listener' }

    $badCatalogs = if ($Models) { @($WrongPin) } else { @($WrongPin, $OtherCatalog) }
    foreach ($badCatalog in $badCatalogs) {
        $bad = Start-Consumer ("rejected-"+(Split-Path -Leaf $badCatalog)) $badCatalog
        Wait-Match $bad.ErrorLog 'pairing server proof rejected'
        if (@(Get-Content -LiteralPath $bad.Output) -match '^pairing_code ') { throw 'Wrong trust received a usable code' }
    }

    if ($Models) {
        $unpaired = Start-Consumer 'unpaired' $Catalog
        Wait-Match $unpaired.Output '^pending$' | Out-Null
        $code = Get-Code $first
        Wait-Match $first.Output '^pending$' | Out-Null
        if (Test-Path -LiteralPath "$Catalog/model-cache") { throw 'Cache populated before pairing' }
        Send-Request ('P'+$code) 'pair begin=1 accept=1' | Out-Null
        Wait-Match $first.Output '^model_cache catalog=downloaded downloads=4 hits=0$'
        Wait-Match $first.Output '^models 1 1 variant_a weapon_a$'
        Send-Request 'D' 'destroy old=' | Out-Null
        Send-Request 'C' 'reconnect old=\d+ new=\d+ paired=0' | Out-Null
        Wait-Match $first.Output '^stock_fallback$'
        $second = Start-Consumer 'cached' $Catalog
        Send-Request ('P'+(Get-Code $second)) 'pair begin=1 accept=1' | Out-Null
        Wait-Match $second.Output '^model_cache catalog=cached downloads=0 hits=4$'
        Send-Request 'C' 'reconnect old=\d+ new=\d+ paired=0' | Out-Null
        Wait-Match $second.Output '^stock_fallback$'
        $damaged = Get-ChildItem "$Catalog/model-cache" -Filter '*.txd' | Select-Object -First 1
        $bytes = [IO.File]::ReadAllBytes($damaged.FullName)
        $bytes[0] = $bytes[0] -bxor 1
        [IO.File]::WriteAllBytes($damaged.FullName, $bytes)
        $repair = Start-Consumer 'repair' $Catalog
        Send-Request ('P'+(Get-Code $repair)) 'pair begin=1 accept=1' | Out-Null
        Wait-Match $repair.Output '^model_cache catalog=cached downloads=1 hits=3$'
        if ((Get-FileHash -LiteralPath $damaged.FullName).Hash -ne $damaged.BaseName) { throw 'Cache repair hash mismatch' }
        if (@(Get-Content -LiteralPath $unpaired.Output) -match '^models ') { throw 'Unpaired consumer received models' }
        Send-Request 'X' ''
        if (!$server.WaitForExit(10000) -or $server.ExitCode -ne 0) { throw 'Test server did not shut down cleanly' }
        $passed = $true
        return
    }
    $expiry = Start-Consumer 'expiry' $Catalog
    $expiredCode = Get-Code $expiry
    $firstCode = Get-Code $first
    Wait-Match $first.Output '^pending$'
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=0 weapon=0'
    Send-Request ('P'+$firstCode) 'pair begin=1 accept=1'
    Wait-Match $first.Output '^snapshot 1 0$'
    Send-Request ('P'+$firstCode) 'pair begin=1 accept=0'
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1 armed=30'
    $initialVehicle = Wait-Match $first.Output '^vehicle \d+ \d+ \d+ 1 variant_a$'
    $initialWeapon = Wait-Match $first.Output '^weapon \d+ \d+ \d+ 1 weapon_a$'
    $offset = @(Get-Content -LiteralPath $first.Output).Count
    $logOffset = @(Get-Content -LiteralPath $log).Count
    Send-Request 'V' 'respawn requested=1'
    $vehicleId = ($initialVehicle -split ' ')[1]
    Wait-Match $log "respawned vehicle=$vehicleId$" $logOffset
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=0 weapon=0'
    Start-Sleep -Milliseconds 300
    if (@(Get-Content -LiteralPath $first.Output).Count -ne $offset) {
        throw 'Same-vehicle respawn changed the assignment snapshot'
    }
    $offset = @(Get-Content -LiteralPath $first.Output).Count
    Send-Request 'R' 'remove vehicle=1 weapon=1'
    Wait-Match $first.Output '^snapshot 1 0$' $offset
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1 armed=30'
    Wait-Match $first.Output '^snapshot 1 2$' $offset
    $offset = @(Get-Content -LiteralPath $first.Output).Count
    $destroy = Send-Request 'D' 'destroy old=\d+ new=\d+'
    if ($destroy -notmatch 'old=(\d+) new=\1$') { throw 'Vehicle ID reuse was not exercised' }
    Wait-Match $first.Output '^snapshot 1 0$' $offset
    Send-Request 'W' 'pairing_test equipped'
    Start-Sleep -Milliseconds 200
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1 armed=30'
    $newVehicle = Wait-Match $first.Output '^vehicle \d+ \d+ \d+ 1 variant_a$' $offset
    $newWeapon = Wait-Match $first.Output '^weapon \d+ \d+ \d+ 1 weapon_a$' $offset
    if ((($initialVehicle -split ' ')[2] -eq ($newVehicle -split ' ')[2]) -or
        (($initialWeapon -split ' ')[2] -eq ($newWeapon -split ' ')[2])) { throw 'Entity generation did not advance' }

    $replacement = Start-Consumer 'replacement' $Catalog
    $replacementCode = Get-Code $replacement
    Send-Request ('P'+$replacementCode) 'pair begin=1 accept=1'
    Wait-Match $first.Output '^stock_fallback$'
    Wait-Match $replacement.Output '^snapshot 2 0$'
    Send-Request 'A' 'stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1 armed=30'
    Wait-Match $replacement.Output '^snapshot 2 2$'
    $reconnect = Send-Request 'C' 'reconnect old=\d+ new=\d+ paired=0'
    if ($reconnect -notmatch 'old=(\d+) new=\1 paired=0$') { throw 'Player ID reuse was not exercised' }
    Wait-Match $replacement.Output '^stock_fallback$'

    $closed = Start-Consumer 'carrier-close' $Catalog
    $closedCode = Get-Code $closed
    Send-Request ('P'+$closedCode) 'pair begin=1 accept=1'
    Wait-Match $closed.Output '^snapshot 3 0$'
    Stop-TestProcess $closed.Process
    Start-Sleep -Milliseconds 500
    Send-Request 'S' 'status paired=0 control=0'
    Wait-Match $expiry.Output '^stock_fallback$' 0 68
    if (@(Get-Content -LiteralPath $expiry.Output) -match '^snapshot ') { throw 'Unpaired consumer received assignments' }
    Send-Request ('P'+$expiredCode) 'pair begin=1 accept=0'
    Send-Request 'X' ''
    if (!$server.WaitForExit(10000) -or $server.ExitCode -ne 0) { throw 'Test server did not shut down cleanly' }
    $missing = Start-Consumer 'missing-pipe' $Catalog
    Wait-Match $missing.ErrorLog 'timed out waiting for the development pairing pipe'
    $passed = $true
} finally {
    $failures = [Collections.Generic.List[string]]::new()
    foreach ($client in $clients) {
        try { Stop-TestProcess $client.Process }
        catch { $failures.Add("Consumer $($client.Process.Id) did not stop") }
    }
    if ($server) {
        try {
            if (!$server.HasExited -and !(Test-Path -LiteralPath $request)) {
                try { Send-Request 'X' '' } catch { Write-Warning 'Graceful shutdown request failed' }
            }
            if (!$server.WaitForExit(3000)) { Stop-TestProcess $server }
        } catch { $failures.Add('Server did not stop') }
    }
    foreach ($client in $clients) {
        foreach ($path in @($client.Output, $client.ErrorLog)) {
            try { Clear-PairingCodes $path }
            catch { $failures.Add("Redaction failed for $(Split-Path -Leaf $path)") }
        }
    }
    foreach ($path in @($request, "$request.new")) {
        try {
            if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        } catch { $failures.Add("Cannot remove $(Split-Path -Leaf $path)") }
    }
    if ($failures.Count) { throw ($failures -join ', ') }
    if ($passed) {
        if ($Models) { 'PASS isolated open.mp global model selection' }
        else { 'PASS isolated open.mp pairing and assignment integration' }
    }
}
