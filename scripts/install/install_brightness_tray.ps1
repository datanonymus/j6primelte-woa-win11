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

$LocalAppData = if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
    $env:LOCALAPPDATA
} else {
    Join-Path $env:USERPROFILE 'AppData\Local'
}
$InstallDir  = Join-Path $LocalAppData 'J6P'
$ExeName     = 'j6p_brightness_tray.exe'
$TargetExe   = Join-Path $InstallDir $ExeName
$RunKeyPath  = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$RunValName  = 'J6pBrightnessTray'

function Resolve-SourceExe {
    $candidates = @((Join-Path $PSScriptRoot $ExeName))
    $parent1 = Split-Path -Parent $PSScriptRoot
    $parent2 = if ($parent1) { Split-Path -Parent $parent1 } else { '' }
    if ($parent2) {
        $candidates += Join-Path $parent2 "drivers\out_arm64\j6p_backlight\$ExeName"
    }
    $candidates += Join-Path $PWD.ProviderPath "drivers\out_arm64\j6p_backlight\$ExeName"
    foreach ($c in $candidates) {
        if ($c -and (Test-Path -LiteralPath $c)) {
            return $c
        }
    }
    return $candidates[0]
}

$SourceExe = Resolve-SourceExe

function Stop-TrayProcess {
    $procs = Get-Process -Name 'j6p_brightness_tray' -ErrorAction SilentlyContinue
    if ($procs) {
        $procs | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 300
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

if (-not (Test-Path -LiteralPath $SourceExe)) {
    throw "Source binary not found: $SourceExe"
}

Write-Host 'Installing J6+ Brightness Tray...'
Stop-TrayProcess

if (-not (Test-Path $InstallDir)) {
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
}

$copied = $false
for ($attempt = 1; $attempt -le 5; $attempt++) {
    try {
        Copy-Item -LiteralPath $SourceExe -Destination $TargetExe -Force
        $copied = $true
        break
    } catch {
        if ($attempt -eq 5) { throw }
        Stop-TrayProcess
        Start-Sleep -Milliseconds 200
    }
}
if ($copied) {
    Write-Host "Copied: $TargetExe"
}

if (-not (Test-Path $RunKeyPath)) {
    New-Item -Path $RunKeyPath -Force | Out-Null
}
Set-ItemProperty -Path $RunKeyPath -Name $RunValName -Value ('"' + $TargetExe + '"')
Write-Host "Registered autostart: $RunKeyPath\$RunValName"

try {
    Start-Process -FilePath $TargetExe -WorkingDirectory $InstallDir
    Write-Host 'Started J6+ Brightness Tray.'
} catch {
    Write-Warning "Autostart is registered, but immediate launch failed: $($_.Exception.Message)"
}
