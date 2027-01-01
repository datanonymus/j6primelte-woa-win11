<#
.SYNOPSIS
    Pre-partition safety backup script for Samsung Galaxy J6+ (SM-J610F / j6primelte).
    Run while the device is booted into TWRP recovery with USB connected.
    DOES NOT modify any partition on the device.

.PARAMETER AdbPath
    Path to adb.exe. Defaults to the platform-tools path observed in this workspace,
    falling back to `adb` on PATH.

.PARAMETER OutputRoot
    Root directory where timestamped backups will be stored.
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$OutputRoot = '.\backups'
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $AdbPath)) {
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) {
        $AdbPath = $cmd.Source
    } else {
        throw "adb.exe not found at '$AdbPath' or on PATH."
    }
}

Write-Host "Using ADB: $AdbPath" -ForegroundColor Cyan

function Invoke-AdbShellOptional {
    param([string]$Command)
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & $AdbPath shell $Command 2>$null
        $code = $LASTEXITCODE
        return [PSCustomObject]@{ Output = $out; ExitCode = $code }
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Test-RemoteTool {
    param([string]$ToolName)
    $res = Invoke-AdbShellOptional -Command "command -v $ToolName >/dev/null 2>&1 && echo YES || echo NO"
    return ($res.Output -join ' ') -match 'YES'
}

# Confirm device is connected and shell runs as root (TWRP)
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0) {
    throw "ADB device not ready or failed 'id': $($idRes.Output)"
}
$idOut = ($idRes.Output -join ' ').Trim()
Write-Host "Device identity: $idOut" -ForegroundColor Gray
if ($idOut -notmatch 'uid=0\(root\)') {
    throw "ADB shell is not running as root. Boot into TWRP recovery first."
}

# Detect remote SHA-256 helper (optional)
$RemoteSha256 = $null
if (Test-RemoteTool 'sha256sum') {
    $RemoteSha256 = 'sha256sum'
} else {
    $bb = Invoke-AdbShellOptional -Command "busybox sha256sum /dev/null >/dev/null 2>&1 && echo YES || echo NO"
    if (($bb.Output -join ' ') -match 'YES') {
        $RemoteSha256 = 'busybox sha256sum'
    } else {
        $tb = Invoke-AdbShellOptional -Command "toybox sha256sum /dev/null >/dev/null 2>&1 && echo YES || echo NO"
        if (($tb.Output -join ' ') -match 'YES') {
            $RemoteSha256 = 'toybox sha256sum'
        }
    }
}
if ($RemoteSha256) {
    Write-Host "Remote hash tool: $RemoteSha256" -ForegroundColor Gray
} else {
    Write-Host "Remote sha256sum not found in TWRP; will verify by byte size and record local SHA-256." -ForegroundColor Yellow
}

$timestamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$backupDir = Join-Path $OutputRoot "j6primelte_$timestamp"
New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
Write-Host "Backup destination: $backupDir" -ForegroundColor Cyan

# 1. Capture partition layout metadata (never abort if optional tools like parted are missing)
Write-Host "`n[1/3] Capturing partition table metadata..." -ForegroundColor Yellow

if (Test-RemoteTool 'parted') {
    $partedRes = Invoke-AdbShellOptional -Command 'parted -s /dev/block/mmcblk0 unit s print'
    if ($partedRes.ExitCode -eq 0 -and $partedRes.Output) {
        $partedRes.Output | Out-File -FilePath (Join-Path $backupDir 'parted_unit_s.txt') -Encoding utf8
        Write-Host "  Saved parted_unit_s.txt" -ForegroundColor Green
    } else {
        Write-Host "  WARN: parted failed (exit $($partedRes.ExitCode)); skipping parted_unit_s.txt" -ForegroundColor Yellow
    }
} else {
    Write-Host "  INFO: 'parted' not present in TWRP; skipping parted_unit_s.txt" -ForegroundColor Yellow
}

if (Test-RemoteTool 'sgdisk') {
    $sgpRes = Invoke-AdbShellOptional -Command 'sgdisk -p /dev/block/mmcblk0'
    if ($sgpRes.ExitCode -eq 0 -and $sgpRes.Output) {
        $sgpRes.Output | Out-File -FilePath (Join-Path $backupDir 'sgdisk_print.txt') -Encoding utf8
        Write-Host "  Saved sgdisk_print.txt" -ForegroundColor Green
    }
    $sgbRes = Invoke-AdbShellOptional -Command 'sgdisk --backup=/tmp/j6plus_gpt.bak /dev/block/mmcblk0'
    if ($sgbRes.ExitCode -eq 0) {
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        & $AdbPath pull /tmp/j6plus_gpt.bak (Join-Path $backupDir 'j6plus_gpt.bak') 2>$null | Out-Null
        $pullOk = ($LASTEXITCODE -eq 0)
        $ErrorActionPreference = $prev
        Invoke-AdbShellOptional -Command 'rm -f /tmp/j6plus_gpt.bak' | Out-Null
        if ($pullOk) {
            Write-Host "  Saved sgdisk backup: j6plus_gpt.bak" -ForegroundColor Green
        }
    }
} else {
    Write-Host "  INFO: 'sgdisk' not present in TWRP; skipping sgdisk backup" -ForegroundColor Yellow
}

# Always save kernel-provided partition layout (works on every Android/TWRP build)
$byNameRes = Invoke-AdbShellOptional -Command 'ls -la /dev/block/bootdevice/by-name/'
$byNameRes.Output | Out-File -FilePath (Join-Path $backupDir 'by_name.txt') -Encoding utf8

$procPartsRes = Invoke-AdbShellOptional -Command 'cat /proc/partitions'
$procPartsRes.Output | Out-File -FilePath (Join-Path $backupDir 'proc_partitions.txt') -Encoding utf8

$sysfsRes = Invoke-AdbShellOptional -Command 'for p in /sys/block/mmcblk0/mmcblk0p*; do echo "$(basename $p) start=$(cat $p/start) size=$(cat $p/size)"; done'
$sysfsRes.Output | Out-File -FilePath (Join-Path $backupDir 'sysfs_sectors.txt') -Encoding utf8
Write-Host "  Saved by_name.txt, proc_partitions.txt, and sysfs_sectors.txt" -ForegroundColor Green

# Helper to dump a block device or slice via adb exec-out and verify size (+ SHA-256 when available)
function Dump-Verified {
    param(
        [string]$RemotePath,
        [string]$LocalFile,
        [string]$DdExtraArgs = '',
        [long]$ExpectedBytes = 0
    )

    Write-Host "  Dumping $RemotePath -> $(Split-Path -Leaf $LocalFile)..." -NoNewline

    $ddCmd = "dd if=$RemotePath bs=1048576 $DdExtraArgs 2>/dev/null"
    $quotedAdb = "`"$AdbPath`""
    $quotedOut = "`"$LocalFile`""
    $cmdLine = "$quotedAdb exec-out `"$ddCmd`" > $quotedOut"
    cmd.exe /c $cmdLine
    if ($LASTEXITCODE -ne 0) {
        Write-Host " FAILED (adb exec-out exit $LASTEXITCODE)" -ForegroundColor Red
        throw "Failed to dump $RemotePath"
    }

    if (-not (Test-Path -LiteralPath $LocalFile) -or (Get-Item -LiteralPath $LocalFile).Length -eq 0) {
        Write-Host " FAILED (empty output file)" -ForegroundColor Red
        throw "Empty output for $RemotePath"
    }

    $sizeBytes = (Get-Item -LiteralPath $LocalFile).Length

    # Check expected byte size when known (e.g., 2 MB slice or sysfs sector size * 512)
    if ($ExpectedBytes -gt 0 -and $sizeBytes -ne $ExpectedBytes) {
        Write-Host " SIZE MISMATCH (expected=$ExpectedBytes, got=$sizeBytes)" -ForegroundColor Red
        throw "Byte size mismatch for $RemotePath"
    }

    $localHash = (Get-FileHash -LiteralPath $LocalFile -Algorithm SHA256).Hash.ToUpperInvariant()

    if ($RemoteSha256) {
        $hashCmd = if ($DdExtraArgs) {
            "dd if=$RemotePath bs=1048576 $DdExtraArgs 2>/dev/null | $RemoteSha256"
        } else {
            "$RemoteSha256 $RemotePath"
        }
        $remoteRes = Invoke-AdbShellOptional -Command $hashCmd
        $remoteHashLine = ($remoteRes.Output | Select-Object -First 1)
        $remoteHash = (($remoteHashLine -split '\s+')[0]).Trim().ToUpperInvariant()

        if ($remoteHash.Length -ne 64) {
            Write-Host (" OK ({0:N2} MB, size ok; remote sha256 unavailable)" -f ($sizeBytes / 1MB)) -ForegroundColor Yellow
        } elseif ($remoteHash -ne $localHash) {
            Write-Host " HASH MISMATCH!" -ForegroundColor Red
            throw "SHA-256 mismatch for $RemotePath (remote=$remoteHash, local=$localHash)"
        } else {
            Write-Host (" OK ({0:N2} MB, SHA256 verified)" -f ($sizeBytes / 1MB)) -ForegroundColor Green
        }
    } else {
        Write-Host (" OK ({0:N2} MB, size ok)" -f ($sizeBytes / 1MB)) -ForegroundColor Green
    }

    return [PSCustomObject]@{
        File   = (Split-Path -Leaf $LocalFile)
        Source = $RemotePath
        Bytes  = $sizeBytes
        SHA256 = $localHash
    }
}

$manifest = @()

# 2. First 2 MB of raw eMMC (protective MBR + primary GPT header & entries)
Write-Host "`n[2/3] Backing up first 2 MB of /dev/block/mmcblk0 (raw GPT)..." -ForegroundColor Yellow
$manifest += Dump-Verified -RemotePath '/dev/block/mmcblk0' -LocalFile (Join-Path $backupDir 'gpt_first_2mb.bin') -DdExtraArgs 'count=2' -ExpectedBytes 2097152

# 3. Critical partitions (dynamic by-name/* with stock mmcblk0p* fallback)
Write-Host "`n[3/3] Backing up 13 critical partitions..." -ForegroundColor Yellow
$partitions = @(
    @{ Name = 'fsg';      Fallback = '/dev/block/mmcblk0p10' },
    @{ Name = 'modemst1'; Fallback = '/dev/block/mmcblk0p19' },
    @{ Name = 'modemst2'; Fallback = '/dev/block/mmcblk0p20' },
    @{ Name = 'param';    Fallback = '/dev/block/mmcblk0p21' },
    @{ Name = 'efs';      Fallback = '/dev/block/mmcblk0p22' },
    @{ Name = 'boot';     Fallback = '/dev/block/mmcblk0p23' },
    @{ Name = 'recovery'; Fallback = '/dev/block/mmcblk0p24' },
    @{ Name = 'dtbo';     Fallback = '/dev/block/mmcblk0p25' },
    @{ Name = 'fsc';      Fallback = '/dev/block/mmcblk0p29' },
    @{ Name = 'persist';  Fallback = '/dev/block/mmcblk0p31' },
    @{ Name = 'dsp';      Fallback = '/dev/block/mmcblk0p43' },
    @{ Name = 'modem';    Fallback = '/dev/block/mmcblk0p44' },
    @{ Name = 'apnhlos';  Fallback = '/dev/block/mmcblk0p45' }
)

foreach ($p in $partitions) {
    $byName = "/dev/block/bootdevice/by-name/$($p.Name)"
    $resNode = Invoke-AdbShellOptional -Command "if [ -b '$byName' ]; then readlink -f '$byName'; else echo '$($p.Fallback)'; fi"
    $realNode = (($resNode.Output | Select-Object -First 1) -as [string]).Trim()
    if ([string]::IsNullOrWhiteSpace($realNode)) { $realNode = $p.Fallback }
    $leaf = Split-Path -Leaf $realNode
    $szRes = Invoke-AdbShellOptional -Command "cat /sys/block/mmcblk0/$leaf/size"
    $expected = 0
    $sectorsStr = ($szRes.Output | Select-Object -First 1)
    if ($sectorsStr -match '^\d+$') {
        $expected = [long]$sectorsStr * 512L
    }
    $outFile = Join-Path $backupDir ("{0}_{1}.img" -f $p.Name, $leaf)
    $manifest += Dump-Verified -RemotePath $realNode -LocalFile $outFile -ExpectedBytes $expected
}

$manifestPath = Join-Path $backupDir 'manifest_sha256.txt'
$manifest | Format-Table -AutoSize | Out-String -Width 200 | Out-File -FilePath $manifestPath -Encoding utf8
Write-Host "`nBackup complete and verified! Manifest saved to: $manifestPath" -ForegroundColor Green
