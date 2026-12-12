# High-FPS verification (docs/HIGH-FPS.md): rides the Snow Jam race on the
# AI pilot with RECOMP_FPS_STATS=1 and the frame-rate target, then reports
# the average of the [FPS] lines over the race (game updates/s must stay
# 60; game frames, presents and new presents per second), and with -Full
# the race result (time: the game-speed check against the 60 baseline).
#   powershell -File tools\hifps_test.ps1 [-Target 60|120|144|240|0] [-Seconds 40] [-Full] [-Env @{...}]
param([int]$Target = 60, [int]$Seconds = 40, [switch]$Full, [string]$Dir = "", [hashtable]$Env = @{})
$root = Split-Path -Parent $PSScriptRoot
if (-not $Dir) { $Dir = Join-Path $root "work\hifps" }
$e = @{ RECOMP_AUTONAV = "race,peak=0,mode=0,event=0"; RECOMP_AI_PILOT = "1"; RECOMP_FPS_STATS = "1"
        RECOMP_AUDIO_STATS = "1"
        RECOMP_FPS = "$Target"; RECOMP_RES = "1080" }
# Above 60 on the test monitor (59.95 Hz): no vsync, each frame presented
# at its own time (the frames of a tick are published together, stamped
# k/K of the tick apart).
if ($Target -ne 60) { $e["RECOMP_VSYNC"] = "0"; $e["RECOMP_PRESENT_TIMING"] = "timed" }
foreach ($k in $Env.Keys) { $e[$k] = $Env[$k] }
& "$PSScriptRoot\live.ps1" start -Dir $Dir -Env $e | Out-Null
$log = Join-Path $Dir "stderr.txt"
$pidFile = Join-Path $Dir "live.pid"
$myPid = if (Test-Path $pidFile) { [int](Get-Content $pidFile) } else { 0 }
$t0 = Get-Date; $raceAt = $null
while (((Get-Date) - $t0).TotalSeconds -lt 600) {
    Start-Sleep -Seconds 2
    $txt = Get-Content $log -Raw -ErrorAction SilentlyContinue
    if (-not $txt) { continue }
    if ($txt -match "\[CRASH\]") { break }
    if (-not $raceAt -and $txt -match "player 1 rides on the computer-rider AI") { $raceAt = Get-Date }
    if ($raceAt -and -not $Full -and ((Get-Date) - $raceAt).TotalSeconds -ge $Seconds + 10) { break }
    if ($Full -and $txt -match "event result:") { break }
    if ($myPid -and -not (Get-Process -Id $myPid -ErrorAction SilentlyContinue)) { break }
}
$txt = Get-Content $log -Raw -ErrorAction SilentlyContinue
# [FPS] lines while racing: skip the first 10 s after the pilot came on
$rows = @()
$on = $false; $skip = 5
foreach ($line in ($txt -split "`n")) {
    if ($line -match "player 1 rides on the computer-rider AI") { $on = $true; continue }
    if ($line -match "AIPILOT\] event done") { $on = $false }
    if ($on -and $line -match "\[FPS\] updates (\d+), game frames (\d+), presented (\d+) \(new (\d+)\)") {
        if ($skip -gt 0) { $skip--; continue }
        $rows += ,@([int]$matches[1], [int]$matches[2], [int]$matches[3], [int]$matches[4])
    }
}
function avg($i) { if ($rows.Count) { "{0:N1}" -f (($rows | ForEach-Object { $_[$i] } | Measure-Object -Average).Average) } else { "-" } }
function mn($i) { if ($rows.Count) { ($rows | ForEach-Object { $_[$i] } | Measure-Object -Minimum).Minimum } else { "-" } }
function mx($i) { if ($rows.Count) { ($rows | ForEach-Object { $_[$i] } | Measure-Object -Maximum).Maximum } else { "-" } }
"target ${Target}: $($rows.Count) s of race measured"
"  game updates/s   avg $(avg 0) (min $(mn 0), max $(mx 0))   <- must stay 60"
"  game frames/s    avg $(avg 1) (min $(mn 1), max $(mx 1))"
"  presented/s      avg $(avg 2) (min $(mn 2), max $(mx 2))"
"  new presented/s  avg $(avg 3) (min $(mn 3), max $(mx 3))"
# Audio: runs on the game's clock and must be unaffected by the frame rate.
$au = [regex]::Matches($txt, "\[AUDIO\] second: (\d+) samples/s, underruns (\d+)") | Select-Object -Skip 15
if ($au.Count) {
    $rates = $au | ForEach-Object { [int]$_.Groups[1].Value }
    $und = ($au | Select-Object -Last 1).Groups[2].Value
    "  audio            avg {0:N0} samples/s (min {1}, max {2}), underruns {3}" -f ($rates | Measure-Object -Average).Average, ($rates | Measure-Object -Minimum).Minimum, ($rates | Measure-Object -Maximum).Maximum, $und
}
if ($txt -match "event result: ([^\r\n]*)") { "  race: $($matches[1])" }
if ($txt -match "\[CRASH\]") { "  CRASH in the log" }
# Displays off (power saving): the compositor runs at ~1 Hz and presents are
# throttled -- the numbers above then say nothing about the game.
$dwm = & "$PSScriptRoot\dwm_rate.ps1"
if ($dwm -match "refreshes/s (\d+)" -and [int]$matches[1] -lt 20) { "  WARNING: $dwm -- the displays are off; these results are not valid" }
$now = if (Test-Path $pidFile) { [int](Get-Content $pidFile) } else { 0 }
if ($myPid -and $now -eq $myPid) { & "$PSScriptRoot\live.ps1" stop -Dir $Dir | Out-Null }
