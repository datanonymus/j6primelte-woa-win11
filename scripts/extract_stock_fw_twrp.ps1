<#
.SYNOPSIS
    Read-only TWRP extractor for Samsung Galaxy J6+ (SM-J610F / j6primelte).
    Pulls proprietary Qualcomm/Samsung WCNSS firmware blobs, WLAN NV/config files,
    and Wi-Fi MAC address directly from the user's OWN device, then generates
    WCNSS_mac_cfg.bin (2,108 bytes) locally from drivers\j6p_wcnss_wifi\core\wcnss_expected_config.h.
    NEVER writes to any partition on the phone!
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$OutDir = '',
    [string]$ExpectedConfigHeader = '',
    [string]$MacAddress = ''
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $repoRoot 'firmware\wcnss_j6p'
}
if ([string]::IsNullOrWhiteSpace($ExpectedConfigHeader)) {
    $ExpectedConfigHeader = Join-Path $repoRoot 'drivers\j6p_wcnss_wifi\core\wcnss_expected_config.h'
}

if (-not (Test-Path -LiteralPath $AdbPath)) {
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) { $AdbPath = $cmd.Source } else { throw "adb.exe not found at '$AdbPath' or on PATH. Pass -AdbPath explicitly." }
}
if (-not (Test-Path -LiteralPath $ExpectedConfigHeader)) {
    throw "Missing template header: $ExpectedConfigHeader"
}
Write-Host "Using ADB: $AdbPath" -ForegroundColor Cyan

function Invoke-AdbShellOptional {
    param([string]$Command)
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & $AdbPath shell $Command 2>&1
        $code = $LASTEXITCODE
        return [PSCustomObject]@{ Output = ($out -join "`n").Trim(); ExitCode = $code }
    } finally {
        $ErrorActionPreference = $prev
    }
}

function Get-RemoteSha256 {
    param([string]$RemotePath)
    $res = Invoke-AdbShellOptional -Command "sha256sum '$RemotePath'"
    if ($res.ExitCode -ne 0 -or $res.Output -notmatch '^([0-9a-fA-F]{64})\b') {
        throw "Failed to hash remote file '$RemotePath': $($res.Output)"
    }
    return $Matches[1].ToLowerInvariant()
}

function Pull-VerifiedFile {
    param([string]$RemotePath, [string]$LocalPath)
    $rh = Get-RemoteSha256 -RemotePath $RemotePath
    & $AdbPath pull $RemotePath $LocalPath
    if ($LASTEXITCODE -ne 0) { throw "adb pull failed: $RemotePath" }
    $lh = (Get-FileHash -LiteralPath $LocalPath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($lh -ne $rh) { throw "SHA-256 mismatch for ${RemotePath}: Remote=$rh Local=$lh" }
    $sz = (Get-Item -LiteralPath $LocalPath).Length
    Write-Host ("  OK: {0} ({1} B, {2}...)" -f (Split-Path -Leaf $LocalPath), $sz, $lh.Substring(0, 12)) -ForegroundColor Green
    return [PSCustomObject]@{ Name = (Split-Path -Leaf $LocalPath); Size = $sz; SHA256 = $lh.ToUpperInvariant() }
}

$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}
Write-Host "TWRP root confirmed." -ForegroundColor Gray

$nvDir = Join-Path $OutDir 'nv'
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
New-Item -ItemType Directory -Path $nvDir -Force | Out-Null

# [1/3] Pull 10 wcnss.* PIL blobs from apnhlos (mmcblk0p45) RO
Write-Host "`n=== [1/3] Pulling WCNSS PIL blobs from apnhlos (mmcblk0p45, RO) ===" -ForegroundColor Cyan
$apnMnt = '/tmp/apnhlos_ro'
$apnMounted = $false
$blobNames = @('wcnss.mdt', 'wcnss.b00', 'wcnss.b01', 'wcnss.b02', 'wcnss.b04', 'wcnss.b06', 'wcnss.b09', 'wcnss.b10', 'wcnss.b11', 'wcnss.b12')
try {
    $null = Invoke-AdbShellOptional -Command "umount $apnMnt 2>/dev/null; mkdir -p $apnMnt"
    $m = Invoke-AdbShellOptional -Command "mount -t vfat -o ro /dev/block/mmcblk0p45 $apnMnt"
    if ($m.ExitCode -ne 0) {
        $m = Invoke-AdbShellOptional -Command "mount -o ro /dev/block/mmcblk0p45 $apnMnt"
    }
    if ($m.ExitCode -ne 0) { throw "Failed to mount apnhlos (p45) RO: $($m.Output)" }
    $apnMounted = $true

    $imgBase = "$apnMnt/image"
    $chk = Invoke-AdbShellOptional -Command "test -f '$imgBase/wcnss.mdt' && echo YES || echo NO"
    if ($chk.Output -notmatch 'YES') {
        $imgBase = $apnMnt
    }
    foreach ($bn in $blobNames) {
        $null = Pull-VerifiedFile -RemotePath "$imgBase/$bn" -LocalPath (Join-Path $OutDir $bn)
    }
} finally {
    if ($apnMounted) {
        $null = Invoke-AdbShellOptional -Command "umount $apnMnt 2>/dev/null"
    }
}

# [2/3] Pull WLAN NV/config files from vendor (mmcblk0p48) RO
Write-Host "`n=== [2/3] Pulling WLAN NV/config files from vendor (mmcblk0p48, RO) ===" -ForegroundColor Cyan
$venMnt = '/tmp/vendor_ro'
$venMounted = $false
$nvNames = @('WCNSS_qcom_wlan_nv.bin', 'WCNSS_qcom_cfg.ini', 'WCNSS_wlan_dictionary.dat', 'WCNSS_cfg.dat')
try {
    $null = Invoke-AdbShellOptional -Command "umount $venMnt 2>/dev/null; mkdir -p $venMnt"
    $m = Invoke-AdbShellOptional -Command "mount -o ro /dev/block/mmcblk0p48 $venMnt"
    if ($m.ExitCode -ne 0) { throw "Failed to mount vendor (p48) RO: $($m.Output)" }
    $venMounted = $true

    foreach ($nn in $nvNames) {
        $rp = "$venMnt/firmware/wlan/prima/$nn"
        $chk = Invoke-AdbShellOptional -Command "test -f '$rp' && echo YES || echo NO"
        if ($chk.Output -match 'YES') {
            $null = Pull-VerifiedFile -RemotePath $rp -LocalPath (Join-Path $nvDir $nn)
        } else {
            Write-Warning "Optional file missing on vendor: $rp"
        }
    }
} finally {
    if ($venMounted) {
        $null = Invoke-AdbShellOptional -Command "umount $venMnt 2>/dev/null"
    }
}

# [3/3] Pull MAC from efs (mmcblk0p22) RO and generate WCNSS_mac_cfg.bin (2108 B)
Write-Host "`n=== [3/3] Reading Wi-Fi MAC from efs (mmcblk0p22, RO) & generating WCNSS_mac_cfg.bin ===" -ForegroundColor Cyan
$macLocal = Join-Path $nvDir 'mac.info'
$detectedMac = ''
if (-not [string]::IsNullOrWhiteSpace($MacAddress)) {
    $detectedMac = $MacAddress.Trim()
} else {
    $efsMnt = '/tmp/efs_ro'
    $efsMounted = $false
    try {
        $null = Invoke-AdbShellOptional -Command "umount $efsMnt 2>/dev/null; mkdir -p $efsMnt"
        $m = Invoke-AdbShellOptional -Command "mount -o ro /dev/block/mmcblk0p22 $efsMnt"
        if ($m.ExitCode -eq 0) {
            $efsMounted = $true
            $chk = Invoke-AdbShellOptional -Command "test -f '$efsMnt/wifi/.mac.info' && cat '$efsMnt/wifi/.mac.info' || echo MISSING"
            if ($chk.Output -and $chk.Output -ne 'MISSING') {
                $detectedMac = ($chk.Output -split "`r?`n")[0].Trim()
                Write-Host "  Read MAC from /efs/wifi/.mac.info: $detectedMac" -ForegroundColor Green
            }
        } else {
            Write-Warning "Could not mount efs (p22) RO: $($m.Output)"
        }
    } finally {
        if ($efsMounted) {
            $null = Invoke-AdbShellOptional -Command "umount $efsMnt 2>/dev/null"
        }
    }
}

$macHex = ($detectedMac -replace '[^0-9A-Fa-f]', '').ToUpperInvariant()
if ($macHex.Length -ne 12) {
    $macHex = '020000000001'
    Write-Warning "Valid 6-byte MAC not found; using locally-administered placeholder 02:00:00:00:00:01. Override with -MacAddress."
}
$macColon = "{0}:{1}:{2}:{3}:{4}:{5}" -f $macHex.Substring(0,2), $macHex.Substring(2,2), $macHex.Substring(4,2), $macHex.Substring(6,2), $macHex.Substring(8,2), $macHex.Substring(10,2)
Set-Content -LiteralPath $macLocal -Value $macColon -NoNewline -Encoding ASCII

# Parse expected_config[2108] bytes directly from header and stamp user MAC at bytes 8..13
$hdrText = Get-Content -LiteralPath $ExpectedConfigHeader -Raw
$hexMatches = [regex]::Matches($hdrText, '0x([0-9A-Fa-f]{2})')
if ($hexMatches.Count -ne 2108) {
    throw "Expected 2108 bytes in $ExpectedConfigHeader, parsed $($hexMatches.Count)."
}
$cfgBytes = New-Object byte[] 2108
for ($i = 0; $i -lt 2108; $i++) {
    $cfgBytes[$i] = [Convert]::ToByte($hexMatches[$i].Groups[1].Value, 16)
}
for ($b = 0; $b -lt 6; $b++) {
    $cfgBytes[8 + $b] = [Convert]::ToByte($macHex.Substring($b * 2, 2), 16)
}
$macCfgOut = Join-Path $OutDir 'WCNSS_mac_cfg.bin'
[System.IO.File]::WriteAllBytes($macCfgOut, $cfgBytes)
$macCfgHash = (Get-FileHash -LiteralPath $macCfgOut -Algorithm SHA256).Hash.ToUpperInvariant()
Write-Host ("  OK: Generated WCNSS_mac_cfg.bin (2108 B, MAC={0}, SHA256={1}...)" -f $macColon, $macCfgHash.Substring(0, 12)) -ForegroundColor Green

Write-Host "`nExtraction complete! Proprietary files saved locally in: $OutDir" -ForegroundColor Green
Write-Host "DO NOT commit $OutDir to Git (it is excluded by .gitignore)." -ForegroundColor Yellow
