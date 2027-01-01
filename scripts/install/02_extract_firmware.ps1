<#
.SYNOPSIS
    Read-only TWRP firmware extractor for Samsung Galaxy J6+ (SM-J610F / j6primelte).
    Pulls Qualcomm/Samsung WCNSS and ADSP firmware blobs, WLAN NV/config files,
    and Wi-Fi MAC address directly from the user's OWN device, then generates
    WCNSS_mac_cfg.bin (2,108 bytes) locally from drivers\j6p_wcnss_wifi\core\wcnss_expected_config.h.
    NEVER writes to any partition on the phone!
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$OutDir = '',
    [string]$AdspOutDir = '',
    [string]$ExpectedConfigHeader = '',
    [string]$MacAddress = ''
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $repoRoot 'firmware\wcnss_j6p'
}
if ([string]::IsNullOrWhiteSpace($AdspOutDir)) {
    $AdspOutDir = Join-Path $repoRoot 'firmware\adsp_j6p'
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

function Resolve-BlockNode {
    param([string]$Name, [string]$Fallback)
    $byName = "/dev/block/bootdevice/by-name/$Name"
    $res = Invoke-AdbShellOptional -Command "if [ -b '$byName' ]; then readlink -f '$byName'; elif [ -b '$Fallback' ]; then echo '$Fallback'; else echo ''; fi"
    $node = (($res.Output -split "`r?`n") | Select-Object -First 1).Trim()
    if ([string]::IsNullOrWhiteSpace($node)) {
        throw "Could not resolve block device for '$Name' (tried $byName and $Fallback)."
    }
    return $node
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
New-Item -ItemType Directory -Path $AdspOutDir -Force | Out-Null

# [1/4] Pull WCNSS PIL blobs from apnhlos (RO, fallback modem)
$apnNode   = Resolve-BlockNode -Name 'apnhlos' -Fallback '/dev/block/mmcblk0p45'
$modemNode = Resolve-BlockNode -Name 'modem'   -Fallback '/dev/block/mmcblk0p44'
Write-Host "`n=== [1/4] Pulling WCNSS PIL blobs from apnhlos ($apnNode, RO) ===" -ForegroundColor Cyan
$apnMnt = '/tmp/apnhlos_ro'
$mdmMnt = '/tmp/modem_ro'
$apnMounted = $false
$mdmMounted = $false
$wcnssBlobs = @('wcnss.mdt', 'wcnss.b00', 'wcnss.b01', 'wcnss.b02', 'wcnss.b04', 'wcnss.b06', 'wcnss.b09', 'wcnss.b10', 'wcnss.b11', 'wcnss.b12')
try {
    $null = Invoke-AdbShellOptional -Command "umount $apnMnt 2>/dev/null; umount $mdmMnt 2>/dev/null; mkdir -p $apnMnt $mdmMnt"
    $mApn = Invoke-AdbShellOptional -Command "mount -t vfat -o ro '$apnNode' $apnMnt"
    if ($mApn.ExitCode -ne 0) { $mApn = Invoke-AdbShellOptional -Command "mount -o ro '$apnNode' $apnMnt" }
    if ($mApn.ExitCode -eq 0) { $apnMounted = $true } else { Write-Warning "Could not mount apnhlos ($apnNode) RO: $($mApn.Output)" }

    $mMdm = Invoke-AdbShellOptional -Command "mount -t vfat -o ro '$modemNode' $mdmMnt"
    if ($mMdm.ExitCode -ne 0) { $mMdm = Invoke-AdbShellOptional -Command "mount -o ro '$modemNode' $mdmMnt" }
    if ($mMdm.ExitCode -eq 0) { $mdmMounted = $true } else { Write-Warning "Could not mount modem ($modemNode) RO: $($mMdm.Output)" }

    if (-not $apnMounted -and -not $mdmMounted) {
        throw "Failed to mount both apnhlos ($apnNode) and modem ($modemNode) RO."
    }

    $wcnssBase = ''
    if ($apnMounted) {
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$apnMnt/image/wcnss.mdt' ]; then echo '$apnMnt/image'; elif [ -f '$apnMnt/wcnss.mdt' ]; then echo '$apnMnt'; else echo ''; fi"
        $wcnssBase = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
    }
    if ([string]::IsNullOrWhiteSpace($wcnssBase) -and $mdmMounted) {
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$mdmMnt/image/wcnss.mdt' ]; then echo '$mdmMnt/image'; elif [ -f '$mdmMnt/wcnss.mdt' ]; then echo '$mdmMnt'; else echo ''; fi"
        $wcnssBase = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
        if (-not [string]::IsNullOrWhiteSpace($wcnssBase)) { Write-Host "  Fallback: found wcnss.* on modem: $wcnssBase" -ForegroundColor Yellow }
    }
    if ([string]::IsNullOrWhiteSpace($wcnssBase)) {
        throw "Failed to locate wcnss.mdt on apnhlos ($apnNode) or modem ($modemNode)."
    }

    Write-Host "  -- WCNSS blobs ($wcnssBase) -> $OutDir --" -ForegroundColor Gray
    foreach ($bn in $wcnssBlobs) {
        $null = Pull-VerifiedFile -RemotePath "$wcnssBase/$bn" -LocalPath (Join-Path $OutDir $bn)
    }

    # [2/4] Pull ADSP PIL blobs from modem (RO, fallback apnhlos)
    Write-Host "`n=== [2/4] Pulling ADSP PIL blobs from modem ($modemNode, RO) ===" -ForegroundColor Cyan
    $adspBase = ''
    if ($mdmMounted) {
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$mdmMnt/image/adsp.mdt' ]; then echo '$mdmMnt/image'; elif [ -f '$mdmMnt/adsp.mdt' ]; then echo '$mdmMnt'; else echo ''; fi"
        $adspBase = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
    }
    if ([string]::IsNullOrWhiteSpace($adspBase) -and $apnMounted) {
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$apnMnt/image/adsp.mdt' ]; then echo '$apnMnt/image'; elif [ -f '$apnMnt/adsp.mdt' ]; then echo '$apnMnt'; else echo ''; fi"
        $adspBase = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
        if (-not [string]::IsNullOrWhiteSpace($adspBase)) { Write-Host "  Fallback: found adsp.* on apnhlos: $adspBase" -ForegroundColor Yellow }
    }
    if ([string]::IsNullOrWhiteSpace($adspBase)) {
        throw "Failed to locate adsp.mdt on modem ($modemNode) or apnhlos ($apnNode)."
    }

    Write-Host "  -- ADSP blobs ($adspBase) -> $AdspOutDir --" -ForegroundColor Gray
    $adspListRes = Invoke-AdbShellOptional -Command "ls -1 '$adspBase'/adsp.mdt '$adspBase'/adsp.b* 2>/dev/null"
    $adspFiles = @($adspListRes.Output -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '/adsp\.(mdt|b\d+)$' })
    if ($adspFiles.Count -lt 2) {
        throw "Failed to locate adsp.mdt and adsp.b* under '$adspBase'."
    }
    foreach ($rp in $adspFiles) {
        $bn = [System.IO.Path]::GetFileName($rp)
        $null = Pull-VerifiedFile -RemotePath $rp -LocalPath (Join-Path $AdspOutDir $bn)
    }
} finally {
    if ($apnMounted) { $null = Invoke-AdbShellOptional -Command "umount $apnMnt 2>/dev/null" }
    if ($mdmMounted) { $null = Invoke-AdbShellOptional -Command "umount $mdmMnt 2>/dev/null" }
}

# [3/4] Pull WLAN NV/config files from vendor (RO)
$venNode = Resolve-BlockNode -Name 'vendor' -Fallback '/dev/block/mmcblk0p48'
Write-Host "`n=== [3/4] Pulling WLAN NV/config files from vendor ($venNode, RO) ===" -ForegroundColor Cyan
$venMnt = '/tmp/vendor_ro'
$venMounted = $false
$nvNames = @('WCNSS_qcom_wlan_nv.bin', 'WCNSS_qcom_cfg.ini', 'WCNSS_wlan_dictionary.dat', 'WCNSS_cfg.dat')
try {
    $null = Invoke-AdbShellOptional -Command "umount $venMnt 2>/dev/null; mkdir -p $venMnt"
    $m = Invoke-AdbShellOptional -Command "mount -o ro '$venNode' $venMnt"
    if ($m.ExitCode -ne 0) { throw "Failed to mount vendor ($venNode) RO: $($m.Output)" }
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

# [4/4] Pull MAC from efs (RO) and generate WCNSS_mac_cfg.bin (2108 B)
$efsNode = Resolve-BlockNode -Name 'efs' -Fallback '/dev/block/mmcblk0p22'
Write-Host "`n=== [4/4] Reading Wi-Fi MAC from efs ($efsNode, RO) and generating WCNSS_mac_cfg.bin ===" -ForegroundColor Cyan
$macLocal = Join-Path $nvDir 'mac.info'
$detectedMac = ''
if (-not [string]::IsNullOrWhiteSpace($MacAddress)) {
    $detectedMac = $MacAddress.Trim()
} else {
    $efsMnt = '/tmp/efs_ro'
    $efsMounted = $false
    try {
        $null = Invoke-AdbShellOptional -Command "umount $efsMnt 2>/dev/null; mkdir -p $efsMnt"
        $m = Invoke-AdbShellOptional -Command "mount -o ro '$efsNode' $efsMnt"
        if ($m.ExitCode -eq 0) {
            $efsMounted = $true
            $chk = Invoke-AdbShellOptional -Command "test -f '$efsMnt/wifi/.mac.info' && cat '$efsMnt/wifi/.mac.info' || echo MISSING"
            if ($chk.Output -and $chk.Output -ne 'MISSING') {
                $detectedMac = ($chk.Output -split "`r?`n")[0].Trim()
                Write-Host "  Read MAC from /efs/wifi/.mac.info: $detectedMac" -ForegroundColor Green
            }
        } else {
            Write-Warning "Could not mount efs ($efsNode) RO: $($m.Output)"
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

Write-Host "`nExtraction complete!" -ForegroundColor Green
Write-Host "  WCNSS firmware: $OutDir" -ForegroundColor Green
Write-Host "  ADSP  firmware: $AdspOutDir" -ForegroundColor Green
Write-Host "DO NOT commit firmware directories to Git (they are excluded by .gitignore)." -ForegroundColor Yellow
