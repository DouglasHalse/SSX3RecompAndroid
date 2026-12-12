# The end-to-end test: Conquer the Mountain's All Peak Race, Peak 3's summit
# to the bottom of Peak 1 (25:00 to beat), ridden by the autopilot with the
# boost meter kept full. Needs a save that has the race unlocked: the
# fixture work\saves\allpeak (not in git; a copy of a game\UDATA in which
# the rider below has Peak 3's races done -- the owner's Elise). The route:
# main menu -> Conquer The Mountain -> rider -> free ride -> Start ->
# Transport -> Peak 3 -> Race -> All Peak Race -> "Transport now?" Yes ->
# load -> skip the fly-over -> the rival briefing (A) -> race.
#   powershell -File tools\allpeak.ps1 [-Rider 5] [-Minutes 35] [-Dir work\allpeak]
# -Pilot ai (default): the game's own computer-rider AI rides player 1
# (src/ai_rider.c); -Pilot autopilot: the line-following autopilot with the
# boost meter kept full (src/autopilot.c).
param([int]$Rider = 5, [int]$Minutes = 35, [string]$Dir = "", [hashtable]$Env = @{},
      [ValidateSet("ai", "autopilot")][string]$Pilot = "ai")
$root = Split-Path -Parent $PSScriptRoot
if (-not $Dir) { $Dir = Join-Path $root "work\allpeak" }
$rights = (@("right") * $Rider) -join ","
# Waits after every menu press (the MCOMM screens slide in and drop early
# presses); Transport's peak list is Peak 3, 2, 1, All Mountain with the
# cursor on All Mountain, and it wraps: exactly 3 ups is Peak 3. The
# autopilot goes on only at the race: in free ride it would hold the pad
# while the menus are driven.
$route = "down,a,$rights,a,ingame,w8000,start,w2500,down,w1000,a,w3000," +
         "up,w1000,up,w1000,up,w1000,a,w3000,a,w3000," +
         "down,w1000,down,w1000,a,w3000,a,w6000,ingame,w3000,a,brief,w1500,"
$route += $(if ($Pilot -eq "ai") { "aipilot" } else { "autopilot" })
# The meter kept full (RECOMP_AUTOPILOT_BOOST): CTM races have no
# Unlimited boost rule, and without boost the rider falls short of the gaps.
$e = @{ RECOMP_RES = "1080"; RECOMP_AUTONAV = "keys:$route"
        RECOMP_LOG_LEVEL = "debug" }
if ($Pilot -eq "autopilot") { $e["RECOMP_AUTOPILOT_BOOST"] = "1" }
# The AI's normal pace does not make the 25:00: ride at a far-behind
# computer rider's catch-up speed (rubber band, src/ai_rider.c).
if ($Pilot -eq "ai") { $e["RECOMP_AI_PILOT_CATCHUP"] = "1.3" }
foreach ($k in $Env.Keys) { $e[$k] = $Env[$k] }
& "$PSScriptRoot\live.ps1" start -Dir $Dir -Save allpeak -Env $e
$log = Join-Path $Dir "stderr.txt"
$pidFile = Join-Path $Dir "live.pid"
$myPid = if (Test-Path $pidFile) { [int](Get-Content $pidFile) } else { 0 }
$t0 = Get-Date
while (((Get-Date) - $t0).TotalMinutes -lt $Minutes) {
    Start-Sleep -Seconds 15
    # Our game gone (stopped by hand, or another run took the folder): done.
    if (-not $myPid -or -not (Get-Process -Id $myPid -ErrorAction SilentlyContinue)) { "game exited"; break }
    $txt = Get-Content $log -Raw -ErrorAction SilentlyContinue
    if ($txt -match "over the finish line" -or $txt -match "AIPILOT\] event done" -or
        $txt -match "\[CRASH\] Access") { break }
}
$txt = Get-Content $log -Raw -ErrorAction SilentlyContinue
$fin = [regex]::Matches($txt, "over the finish line|AIPILOT\] event done, r0").Count
$crash = [regex]::Matches($txt, "\[CRASH\] Access").Count
$perf = [regex]::Matches($txt, "\[PERF\] last minute: ([^\r\n]*)") | ForEach-Object { $_.Groups[1].Value }
$sect = [regex]::Matches($txt, "autopilot: next section").Count
"All Peak Race: finished $fin, crashes $crash, sections after the first $sect, $([int]((Get-Date) - $t0).TotalSeconds) s"
$perf | ForEach-Object { "  $_" }
# Stop only the game this run started, never a newer run's in the same folder.
$now = if (Test-Path $pidFile) { [int](Get-Content $pidFile) } else { 0 }
if ($myPid -and $now -eq $myPid) { & "$PSScriptRoot\live.ps1" stop -Dir $Dir }
