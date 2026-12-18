<#
    How long Winnow takes to put its window on screen, on Windows.

    Launches Winnow in the logged-in DESKTOP session (an ssh session has no visible
    desktop, so windows never paint there) through a scheduled task with an Interactive
    principal, with WINNOW_STARTUP_TRACE set (Utilities/startuptrace.h). Winnow quits
    itself QuitMs after its first paint; the trace is printed for each run.

        powershell -ExecutionPolicy Bypass -File tools\startuptime.ps1 [-Runs 3]
            [-Exe build\win-release\app\Winnow.exe] [-QuitMs 4000]

    Needs the user logged in at the console. Times are ms since the OS created the
    process, so DLL loading before main() is included.
#>
param(
    [int]$Runs = 3,
    [string]$Exe = "build\win-release\app\Winnow.exe",
    [int]$QuitMs = 4000,
    [int]$TimeoutSec = 120
)

$exePath = (Resolve-Path $Exe).Path
$outDir = Join-Path $env:TEMP "winnow-startup"
New-Item -ItemType Directory -Force $outDir | Out-Null
$taskName = "WinnowStartupTime"
$user = $env:USERNAME

for ($i = 1; $i -le $Runs; $i++) {
    Get-Process Winnow -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 500
    $trace = Join-Path $outDir "trace$i.txt"
    Remove-Item $trace -ErrorAction SilentlyContinue
    $cmd = Join-Path $outDir "run.cmd"
    @"
@echo off
set WINNOW_STARTUP_TRACE=$trace
set WINNOW_STARTUP_TRACE_QUIT=$QuitMs
"$exePath"
"@ | Set-Content -Encoding ASCII $cmd

    $action = New-ScheduledTaskAction -Execute "cmd.exe" -Argument "/c `"$cmd`""
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force -ErrorAction Stop | Out-Null
    Start-ScheduledTask -TaskName $taskName

    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $done = $false
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 500
        if ((Test-Path $trace) -and (Select-String -Path $trace -Pattern "quit \(" -Quiet)) {
            $done = $true; break
        }
    }
    Start-Sleep -Seconds 2
    Get-Process Winnow -ErrorAction SilentlyContinue | Stop-Process -Force
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false

    Write-Output "=== run $i $(if (-not $done) { '(TIMED OUT)' }) ==="
    if (Test-Path $trace) { Get-Content $trace } else { Write-Output "(no trace written)" }
}
