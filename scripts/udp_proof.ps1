# Plays rollback matches between two latency_peer processes over real UDP on
# this machine, compares their hash files, and writes what each player
# measured as one CSV. Each match lasts about a minute.
#
#   powershell -ExecutionPolicy Bypass -File scripts/udp_proof.ps1 -Out udp.csv
#   powershell -ExecutionPolicy Bypass -File scripts/udp_proof.ps1 -Network "--spike-every 5000 --spike-length 300"
#
# Runs: seeds 1 to 4 at the target conditions; then player 2's clock 1% fast,
# with and without the players waiting for each other. -Network adds network
# options to every run, for both players.

param(
    [string]$Peer = "build/msvc/src/tools/Release/latency_peer.exe",
    [string]$Out = "udp-proof.csv",
    [string]$Work = "$env:TEMP\latency-udp-proof",
    [string]$Network = ""
)

$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force $Work | Out-Null

$runs = @(
    @{ Name = "seed1"; Seed = 1; Rate = "1.0"; Sync = "on" },
    @{ Name = "seed2"; Seed = 2; Rate = "1.0"; Sync = "on" },
    @{ Name = "seed3"; Seed = 3; Rate = "1.0"; Sync = "on" },
    @{ Name = "seed4"; Seed = 4; Rate = "1.0"; Sync = "on" },
    @{ Name = "fast-sync"; Seed = 1; Rate = "1.01"; Sync = "on" },
    @{ Name = "fast-nosync"; Seed = 1; Rate = "1.01"; Sync = "off" }
)

$lines = @()
$failed = 0
foreach ($run in $runs) {
    $processes = @()
    foreach ($player in 0, 1) {
        $rate = if ($player -eq 1) { $run.Rate } else { "1.0" }
        $arguments = "--player $player --clock-rate $rate --hashes $Work\$($run.Name)-$player.csv " +
                     "--seed $($run.Seed) --sync $($run.Sync) $Network"
        $processes += Start-Process -FilePath $Peer -ArgumentList $arguments -NoNewWindow -PassThru `
            -RedirectStandardOutput "$Work\$($run.Name)-$player.out" `
            -RedirectStandardError "$Work\$($run.Name)-$player.err"
    }
    $processes | Wait-Process
    $verdict = & $Peer --compare "$Work\$($run.Name)-0.csv" "$Work\$($run.Name)-1.csv"
    if ($LASTEXITCODE -ne 0) { $failed++ }
    Write-Host "$($run.Name): $verdict"
    foreach ($player in 0, 1) {
        $output = Get-Content "$Work\$($run.Name)-$player.out"
        if ($lines.Count -eq 0) { $lines += "run,hashes," + $output[0] }
        $lines += "$($run.Name),$($verdict -replace ',', ';')," + $output[1]
        $errors = Get-Content "$Work\$($run.Name)-$player.err"
        if ($errors) { Write-Host "  player $player : $errors" }
    }
}
$lines | Set-Content -Encoding ascii $Out
Write-Host "$failed run(s) with different hashes; results in $Out"
exit $failed
