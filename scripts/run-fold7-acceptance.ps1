# run-fold7-acceptance.ps1 - story 19 A1-A7 acceptance over adb on the Fold7.
#
# The in-app acceptance leg (--es acceptance_leg run) builds a deterministic
# 8-track scenario, plays it 120 s and logs A1-A4 verdicts. This script drives
# the OS-level rows around it - A5 (a display/configuration change simulating a
# fold), A6 (screen off / wake), A7 (save -> relaunch -> restore) - then prints a
# PASS/FAIL table.
#
# The physical hinge fold cannot be automated; A5 exercises the same display-
# settle code path via `wm size`. Pass the device PIN with -UnlockPin to clear a
# secure keyguard on wake (otherwise A6 reports PARTIAL).

param(
    [string]$Serial = "RFCY71NTX8Y",
    [string]$UnlockPin = "",
    [switch]$SkipInstall
)

$ErrorActionPreference = "Stop"
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$pkg = "uk.steveveitch.gridcontroller"
$activity = "$pkg/.MainActivity"

function Sh([string]$cmd) { & $adb -s $Serial shell $cmd | Out-Null }
function LogDump { return ((& $adb -s $Serial logcat -d -s GridController -s GcAcceptance 2>$null) -join "`n") }
function PollLog([string]$pattern, [int]$timeoutSec) {
    $deadline = (Get-Date).AddSeconds($timeoutSec)
    while ((Get-Date) -lt $deadline) {
        $out = LogDump
        if ($out -match $pattern) { return $out }
        Start-Sleep -Seconds 1
    }
    return (LogDump)
}

Write-Host "[acceptance] checking device..."
$deviceText = (& $adb devices | Out-String)
if ($deviceText -notmatch [regex]::Escape($Serial)) { throw "device $Serial not connected/authorised" }

if (-not $SkipInstall) {
    Write-Host "[acceptance] building + installing..."
    & cmd /c "$PSScriptRoot\..\build-fold7.bat" install
    if ($LASTEXITCODE -ne 0) { throw "build-fold7.bat install failed" }
}

Write-Host "[acceptance] waking the device + keeping it awake for the run..."
# The transport pauses on audio-focus loss with no auto-resume (AD-25). A
# sleeping screen or a notification shade steals focus and freezes the playhead
# at bar 0 (false "later regions idle"). Wake + stay-on + dismiss the shade so
# the run gets focus.
Sh "input keyevent 224"
Sh "cmd statusbar collapse"
Sh "wm dismiss-keyguard"
Sh "svc power stayon true"

Write-Host "[acceptance] launching the run leg..."
Sh "am force-stop $pkg"
& $adb -s $Serial logcat -c | Out-Null
Sh "am start -n $activity --es acceptance_leg run"

$log = PollLog "acceptance: A1 playing from bar 0" 90
if ($log -match "acceptance: build FAIL") {
    Write-Host "[acceptance] build FAILED; skipping A5/A6"
} elseif ($log -notmatch "acceptance: A1 playing from bar 0") {
    Write-Host "[acceptance] WARNING: run start not observed; skipping A5/A6"
} else {
    Write-Host "[acceptance] run started; injecting A5 (display change) and A6 (screen off/wake)..."
    Start-Sleep -Seconds 55
    Sh "log -t GcAcceptance 'A5 begin'"
    Sh "wm size 1968x1800"
    Start-Sleep -Seconds 4
    Sh "log -t GcAcceptance 'A5 end'"

    Start-Sleep -Seconds 16
    Sh "log -t GcAcceptance 'A6 begin'"
    Sh "input keyevent 26"
    Start-Sleep -Seconds 20
    Sh "input keyevent 224"
    if ($UnlockPin -ne "") {
        Start-Sleep -Milliseconds 800
        Sh "input swipe 990 1900 990 700"
        Sh "input text $UnlockPin"
        Sh "input keyevent 66"
    }
    Start-Sleep -Seconds 3
    Sh "log -t GcAcceptance 'A6 end'"
}

Write-Host "[acceptance] waiting for the leg to complete..."
$log = PollLog "acceptance: complete" 130

Write-Host "[acceptance] A7: relaunch in verify mode..."
Sh "am force-stop $pkg"
Start-Sleep -Seconds 2
Sh "am start -n $activity --es acceptance_leg verify"
$log = PollLog "acceptance: restore (PASS|FAIL)" 60

Sh "wm size reset"
Sh "input keyevent 224"
Sh "svc power stayon false"

$log = LogDump

function Verdict([string]$row) {
    $m = [regex]::Match($log, "acceptance: $row (PASS|FAIL)")
    if ($m.Success) { return $m.Groups[1].Value }
    return "MISSING"
}

$rows = [ordered]@{}
$rows["A1 continuity"]  = Verdict "A1"
$rows["A2 chrome"]      = Verdict "A2"
$rows["A3 mix mid-run"] = Verdict "A3"
$rows["A4 undo/redo"]   = Verdict "A4"

$a5 = "NOT EXERCISED"
if ($log -match "GcAcceptance: A5 begin" -and $log -match "GcAcceptance: A5 end") {
    $slice = (($log -split "GcAcceptance: A5 begin")[1] -split "GcAcceptance: A5 end")[0]
    $settle = ([regex]::Matches($slice, "display settle: window re-attached")).Count
    $config = ([regex]::Matches($slice, "activity onConfigurationChanged")).Count
    $onCreate = ([regex]::Matches($log, "activity lifecycle: onCreate")).Count
    if ($config -ge 1 -and $settle -ge 1 -and $onCreate -le 2) { $a5 = "PASS" } else { $a5 = "FAIL" }
    Write-Host ("[acceptance] A5: configChanges=$config settles=$settle onCreateTotal=$onCreate")
}
$rows["A5 fold/display"] = $a5

$a6 = "NOT EXERCISED"
if ($log -match "GcAcceptance: A6 end") {
    $after = ($log -split "GcAcceptance: A6 end")[1]
    if ($after -match "acceptance: heartbeat .*playing=1") { $a6 = "PASS" }
    if ($UnlockPin -eq "" -and $a6 -eq "PASS") { $a6 = "PARTIAL (keyguard)" }
}
$rows["A6 lock/unlock"] = $a6

$a7 = "MISSING"
$m = [regex]::Match($log, "acceptance: restore (PASS|FAIL)")
if ($m.Success) { $a7 = $m.Groups[1].Value }
$rows["A7 save/relaunch"] = $a7

Write-Host ""
Write-Host "================ Fold7 story-19 acceptance ================"
foreach ($k in $rows.Keys) { Write-Host ("  {0,-20} {1}" -f $k, $rows[$k]) }
Write-Host "========================================================="

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$logPath = Join-Path $PSScriptRoot "..\_bmad-output\routines\logs\fold7-acceptance-$stamp.log"
New-Item -ItemType Directory -Force -Path (Split-Path $logPath) | Out-Null
Set-Content -Path $logPath -Value $log
Write-Host "[acceptance] full log: $logPath"

$fail = @($rows.Values | Where-Object { $_ -eq "FAIL" -or $_ -eq "MISSING" }).Count
$partial = @($rows.Values | Where-Object { $_ -like "PARTIAL*" -or $_ -eq "NOT EXERCISED" }).Count
if ($fail -gt 0) { exit 1 }
if ($partial -gt 0) { exit 2 }
exit 0
