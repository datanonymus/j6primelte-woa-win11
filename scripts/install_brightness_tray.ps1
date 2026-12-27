<#
.SYNOPSIS
    Install or uninstall the Samsung Galaxy J6+ Fluent Brightness Tray (j6p_brightness_tray.exe).
.DESCRIPTION
    No administrator privileges required. Installs per-user under %LOCALAPPDATA%\J6P\
    and manages autostart under HKCU\Software\Microsoft\Windows\CurrentVersion\Run.
#>
[CmdletBinding()]
param(
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'

$InstallDir  = Join-Path $env:LOCALAPPDATA 'J6P'
$ExeName     = 'j6p_brightness_tray.exe'
$TargetExe   = Join-Path $InstallDir $ExeName
$RunKeyPath  = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$RunValName  = 'J6pBrightnessTray'
$SourceExe   = Join-Path $PSScriptRoot $ExeName

function Stop-TrayProcess {
    $procs = Get-Process -Name 'j6p_brightness_tray' -ErrorAction SilentlyContinue
    if ($procs) {
        $procs | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 250
    }
}

if ($Uninstall) {
    Write-Host 'Uninstalling J6+ Brightness Tray...'
    Stop-TrayProcess

    if (Test-Path $RunKeyPath) {
        $existing = Get-ItemProperty -Path $RunKeyPath -Name $RunValName -ErrorAction SilentlyContinue
        if ($null -ne $existing) {
            Remove-ItemProperty -Path $RunKeyPath -Name $RunValName -ErrorAction SilentlyContinue
            Write-Host "Removed autostart entry: $RunValName"
        }
    }

    if (Test-Path $TargetExe) {
        Remove-Item -Path $TargetExe -Force
        Write-Host "Deleted: $TargetExe"
    }

    if ((Test-Path $InstallDir) -and ((Get-ChildItem -Path $InstallDir -Force | Measure-Object).Count -eq 0)) {
        Remove-Item -Path $InstallDir -Force
        Write-Host "Removed empty directory: $InstallDir"
    }

    Write-Host 'Uninstall complete.'
    exit 0
}

if (-not (Test-Path $SourceExe)) {
    throw "Source binary not found: $SourceExe"
}

Write-Host 'Installing J6+ Brightness Tray...'
Stop-TrayProcess

if (-not (Test-Path $InstallDir)) {
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
}

Copy-Item -Path $SourceExe -Destination $TargetExe -Force
Write-Host "Copied: $TargetExe"

if (-not (Test-Path $RunKeyPath)) {
    New-Item -Path $RunKeyPath -Force | Out-Null
}
Set-ItemProperty -Path $RunKeyPath -Name $RunValName -Value ('"' + $TargetExe + '"')
Write-Host "Registered autostart: $RunKeyPath\$RunValName"

Start-Process -FilePath $TargetExe
Write-Host 'Started J6+ Brightness Tray.'
