param(
    [Parameter(Mandatory)][string]$Run,
    [Parameter(Mandatory)][string]$DevLink,
    [Parameter(Mandatory)][string]$Catalog,
    [Parameter(Mandatory)][string]$SessionKey,
    [Parameter(Mandatory)][string]$WrongPin,
    [Parameter(Mandatory)][string]$OtherCatalog
)
$ErrorActionPreference = 'Stop'
$Run = (Resolve-Path -LiteralPath $Run).Path
$DevLink = (Resolve-Path -LiteralPath $DevLink).Path
$log = Join-Path $Run 'log.txt'
$request = Join-Path $Run 'scriptfiles/pairing-test-request.txt'
$clients = [System.Collections.Generic.List[object]]::new()
$server = $null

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
    $process = Start-Process -FilePath $DevLink -ArgumentList @('pair', ('"{0}"' -f $Root)) -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $client = [pscustomobject]@{ Process = $process; Output = $out; ErrorLog = $err }
    $clients.Add($client)
    return $client
}

function Get-Code($Client) {
    $line = Wait-Match $Client.Output '^pairing_code [a-fA-F0-9]{32}$'
    return $line.Substring(13)
}

if (netstat -ano -p UDP | Select-String ':17777\s') { throw 'Port 17777 is already in use' }
if (Test-Path -LiteralPath $request) { throw 'The test request path must be empty' }
$before = if (Test-Path -LiteralPath $log) { @(Get-Content -LiteralPath $log).Count } else { 0 }
$env:UNITYCORE_DEV_CATALOG = (Resolve-Path -LiteralPath $Catalog).Path
$env:UNITYCORE_DEV_SESSION_KEY = (Resolve-Path -LiteralPath $SessionKey).Path
try {
    $first = Start-Consumer 'first' $Catalog
    Start-Sleep -Milliseconds 600
    if ($first.Process.HasExited) { throw 'Consumer failed before the server could start' }
    $server = Start-Process -FilePath (Join-Path $Run 'omp-server.exe') -WorkingDirectory $Run -WindowStyle Hidden -PassThru
    Wait-Match $log 'Legacy Network started on 127\.0\.0\.1:17777' $before
    Wait-Match $log 'unitycore_pairing ready schema=2' $before
    $listeners = @(netstat -ano -p UDP | Select-String "\s$($server.Id)\s*$")
    if ($listeners.Count -ne 1 -or $listeners[0] -notmatch '127\.0\.0\.1:17777\s') { throw 'Unexpected game listener' }

    foreach ($badCatalog in @($WrongPin, $OtherCatalog)) {
        $bad = Start-Consumer ("rejected-"+(Split-Path -Leaf $badCatalog)) $badCatalog
        Wait-Match $bad.ErrorLog 'pairing server proof rejected'
        if (@(Get-Content -LiteralPath $bad.Output) -match '^pairing_code ') { throw 'Wrong trust received a usable code' }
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
    Stop-Process -Id $closed.Process.Id
    Start-Sleep -Milliseconds 500
    Send-Request 'S' 'status paired=0 control=0'
    Wait-Match $expiry.Output '^stock_fallback$' 0 68
    if (@(Get-Content -LiteralPath $expiry.Output) -match '^snapshot ') { throw 'Unpaired consumer received assignments' }
    Send-Request ('P'+$expiredCode) 'pair begin=1 accept=0'
    Send-Request 'X' ''
    if (!$server.WaitForExit(10000) -or $server.ExitCode -ne 0) { throw 'Test server did not shut down cleanly' }
    $missing = Start-Consumer 'missing-pipe' $Catalog
    Wait-Match $missing.ErrorLog 'timed out waiting for the development pairing pipe'
    'PASS isolated open.mp pairing and assignment integration'
} finally {
    foreach ($client in $clients) {
        if (!$client.Process.HasExited) { Stop-Process -Id $client.Process.Id }
        $safe = @(Get-Content -LiteralPath $client.Output -ErrorAction SilentlyContinue | Where-Object { $_ -notmatch '^pairing_code ' })
        Set-Content -LiteralPath $client.Output -Value $safe -Encoding Ascii
    }
    if ($server -and !$server.HasExited) {
        if (!(Test-Path -LiteralPath $request)) {
            try { Send-Request 'X' '' } catch { Write-Warning $_ }
        }
        if (!$server.WaitForExit(3000)) { Stop-Process -Id $server.Id }
    }
}
