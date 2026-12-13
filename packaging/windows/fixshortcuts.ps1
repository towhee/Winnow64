<#
  Run by the Winnow installer (winnow.iss, FixShortcuts) after installing, as a 64-bit
  process. Inno Setup itself is 32-bit, and a 32-bit process sees a shortcut to
  "C:\Program Files\..." as "C:\Program Files (x86)\..." -- on read AND on save -- so
  the shortcuts are checked here instead.

  A shortcut to a Winnow.exe that no longer exists (an old version's folder):
    -Retarget folders (taskbar pins, desktops): pointed at the new Winnow.exe
    -Delete folders (Start Menu, one level deep): deleted; the installer makes the
      current entry. An old version's Start Menu folder left empty is removed.
  A shortcut to another Winnow.exe that still exists is left alone. Writes one line per
  change to -LogFile, which the installer copies into its own log.
#>
param(
    [Parameter(Mandatory)] [string] $NewExe,
    [string] $Retarget = '',     # folders separated by |  (powershell -File passes no
    [string] $Delete = '',       # arrays)
    [Parameter(Mandatory)] [string] $LogFile
)

$shell = New-Object -ComObject WScript.Shell
$lines = New-Object System.Collections.Generic.List[string]

function Test-Shortcut([string] $path, [bool] $retarget) {
    try {
        $lnk = $shell.CreateShortcut($path)
        $target = $lnk.TargetPath
        if ([IO.Path]::GetFileName($target) -ne 'Winnow.exe') { return }
        if ($target -ieq $NewExe -or (Test-Path -LiteralPath $target)) { return }
        if ($retarget) {
            $lnk.TargetPath = $NewExe
            $lnk.WorkingDirectory = [IO.Path]::GetDirectoryName($NewExe)
            $lnk.IconLocation = "$NewExe,0"
            $lnk.Save()
            $lines.Add("Shortcut re-pointed: $path (was $target)")
        }
        else {
            Remove-Item -LiteralPath $path -Force
            $lines.Add("Shortcut removed: $path (was $target)")
        }
    }
    catch { $lines.Add("Shortcut not checked: ${path}: $($_.Exception.Message)") }
}

foreach ($dir in ($Retarget -split '\|' | Where-Object { $_ })) {
    if (-not (Test-Path -LiteralPath $dir)) { continue }
    Get-ChildItem -LiteralPath $dir -Filter *.lnk -File -EA SilentlyContinue |
        ForEach-Object { Test-Shortcut $_.FullName $true }
}
foreach ($dir in ($Delete -split '\|' | Where-Object { $_ })) {
    if (-not (Test-Path -LiteralPath $dir)) { continue }
    Get-ChildItem -LiteralPath $dir -Filter *.lnk -File -EA SilentlyContinue |
        ForEach-Object { Test-Shortcut $_.FullName $false }
    Get-ChildItem -LiteralPath $dir -Directory -EA SilentlyContinue | ForEach-Object {
        Get-ChildItem -LiteralPath $_.FullName -Filter *.lnk -File -EA SilentlyContinue |
            ForEach-Object { Test-Shortcut $_.FullName $false }
        if ($_.Name -like 'Winnow*' -and
            -not (Get-ChildItem -LiteralPath $_.FullName -Force -EA SilentlyContinue)) {
            Remove-Item -LiteralPath $_.FullName -Force
            $lines.Add("Removed empty Start Menu folder: $($_.FullName)")
        }
    }
}
$lines | Set-Content -LiteralPath $LogFile -Encoding UTF8
