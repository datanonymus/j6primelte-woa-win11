<#
.SYNOPSIS
    Full UEFI, firmware, and 7-driver sync/repair tool for Galaxy J6+ (SM-J610F / j6primelte, 32 GB & 64 GB).
.DESCRIPTION
    Designed for upgrading older v1.0.0 / v1.1.0 installs or repairing broken setups:
    1) Flashes out\Mu-j6primelte.img (v1.3.0) to boot (by-name/boot, fallback mmcblk0p23) with SHA-256 readback.
    2) Mounts apnhlos (wcnss.*, fallback modem) and modem (adsp.*, fallback apnhlos) RO and syncs BOTH
       wcnss.* (+ live_handoff.flag) and adsp.* (+ adsp_live.flag) directly onto ESP; fills missing
       WCNSS_qcom_wlan_nv.bin / WCNSS_qcom_cfg.ini from vendor/persist RO without overwriting existing
       WCNSS_mac_cfg.bin.
    3) Mounts Windows NTFS RW, replaces System32\drivers\j6p_gpt_filter.sys (32/64 GB build) with SHA-256
       verification, stages all 6 INF driver packages + j6p_brightness_tray.exe + install_brightness_tray.ps1
       + WoATestSign.cer into C:\J6P_Install\all_v1.3.0\, and places a UAC-elevating Desktop installer
       Install_All_J6P_Drivers_v1.3.0.cmd (CRLF) on the Public Desktop.
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$UefiImg = '',
    [string]$DriversDir = '',
    [string]$CertPath = '',
    [string]$TrayInstaller = ''
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($UefiImg))       { $UefiImg       = Join-Path $RepoRoot 'out\Mu-j6primelte.img' }
if ([string]::IsNullOrWhiteSpace($DriversDir))    { $DriversDir    = Join-Path $RepoRoot 'drivers\out_arm64' }
if ([string]::IsNullOrWhiteSpace($CertPath))      { $CertPath      = Join-Path $DriversDir 'WoATestSign.cer' }
if ([string]::IsNullOrWhiteSpace($TrayInstaller)) { $TrayInstaller = Join-Path $RepoRoot 'scripts\install\install_brightness_tray.ps1' }

if (-not (Test-Path -LiteralPath $AdbPath)) {
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) { $AdbPath = $cmd.Source } else { throw "adb.exe not found at '$AdbPath' or on PATH. Pass -AdbPath explicitly." }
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

function Push-VerifiedFile {
    param([string]$LocalPath, [string]$RemotePath)
    $localHash = (Get-FileHash -LiteralPath $LocalPath -Algorithm SHA256).Hash.ToLowerInvariant()
    $sz = (Get-Item -LiteralPath $LocalPath).Length
    $tmpRemote = '/tmp/j6p_all_' + [System.IO.Path]::GetFileName($LocalPath)
    & $AdbPath push $LocalPath $tmpRemote
    if ($LASTEXITCODE -ne 0) { throw "adb push failed: $LocalPath" }
    $cpRes = Invoke-AdbShellOptional -Command "cp -f '$tmpRemote' '$RemotePath' && sync && rm -f '$tmpRemote'"
    if ($cpRes.ExitCode -ne 0) { throw "Failed copying to ${RemotePath}: $($cpRes.Output)" }
    $rHash = Get-RemoteSha256 -RemotePath $RemotePath
    if ($rHash -ne $localHash) { throw "SHA-256 mismatch at $RemotePath! Local=$localHash Remote=$rHash" }
    Write-Host ("  OK: {0} ({1} B, {2}...)" -f $RemotePath, $sz, $rHash.Substring(0, 12)) -ForegroundColor Green
}

# --- Validate all 7 drivers, tray app, cert, and UEFI image ---
$gptSys = Join-Path $DriversDir 'j6p_gpt_filter\j6p_gpt_filter.sys'
$trayExe = Join-Path $DriversDir 'j6p_backlight\j6p_brightness_tray.exe'
$infPackages = @(
    @{ Dir = 'sec_ts_touch';    Files = @('sec_ts_touch.sys', 'sec_ts_touch.inf', 'sec_ts_touch.cat') },
    @{ Dir = 'j6p_buttons';     Files = @('j6p_buttons.sys', 'j6p_buttons.inf', 'j6p_buttons.cat') },
    @{ Dir = 'j6p_wcnss_wifi';  Files = @('j6p_wcnss_wifi.sys', 'j6p_wcnss_wifi.inf', 'j6p_wcnss_wifi.cat') },
    @{ Dir = 'j6p_battery';     Files = @('j6p_battery.sys', 'j6p_battery.inf', 'j6p_battery.cat') },
    @{ Dir = 'j6p_backlight';   Files = @('j6p_backlight.sys', 'j6p_backlight.inf', 'j6p_backlight.cat') },
    @{ Dir = 'j6p_cajon_audio'; Files = @('j6p_cajon_audio.sys', 'j6p_cajon_audio.inf', 'j6p_cajon_audio.cat') }
)

foreach ($req in @($UefiImg, $CertPath, $gptSys, $trayExe, $TrayInstaller)) {
    if (-not (Test-Path -LiteralPath $req)) { throw "Missing required file: $req" }
}
if ((Get-Item -LiteralPath $gptSys).Length -lt 10900) {
    throw "REFUSING legacy 32GB-only j6p_gpt_filter.sys ($((Get-Item -LiteralPath $gptSys).Length) B < 10900 B)."
}

$imgBytes = [System.IO.File]::ReadAllBytes($UefiImg)
if ($imgBytes.Length -lt 16) { throw "UEFI image is unexpectedly small ($($imgBytes.Length) B)." }
$trailer = [System.Text.Encoding]::ASCII.GetString($imgBytes, $imgBytes.Length - 16, 16)
if ($trailer -cne 'SEANDROIDENFORCE') { throw "UEFI image missing SEANDROIDENFORCE trailer (got '$trailer')." }
$uefiHash = (Get-FileHash -LiteralPath $UefiImg -Algorithm SHA256).Hash.ToLowerInvariant()
$uefiSize = $imgBytes.Length

$cerObj = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 $CertPath
$expectedThumb = $cerObj.Thumbprint.ToUpperInvariant()

$signedToVerify = New-Object System.Collections.Generic.List[string]
$signedToVerify.Add($gptSys)
$signedToVerify.Add($trayExe)
foreach ($pkg in $infPackages) {
    foreach ($fn in $pkg.Files) {
        $fp = Join-Path (Join-Path $DriversDir $pkg.Dir) $fn
        if (-not (Test-Path -LiteralPath $fp)) { throw "Missing required driver file: $fp" }
        if ($fn -match '\.(sys|cat)$') { $signedToVerify.Add($fp) }
    }
}
foreach ($sf in $signedToVerify) {
    $sig = Get-AuthenticodeSignature -LiteralPath $sf
    if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint.ToUpperInvariant() -ne $expectedThumb) {
        throw "Authenticode signature mismatch on $sf (expected $expectedThumb)."
    }
}
Write-Host "All 7 drivers, tray app, UEFI trailer, and signatures verified ($expectedThumb)." -ForegroundColor Gray

# --- TWRP root & j6primelte pre-flight check ---
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}

$devProps = Invoke-AdbShellOptional -Command 'getprop ro.product.device; getprop ro.build.product; getprop ro.product.name'
$bootNode  = Resolve-BlockNode -Name 'boot'     -Fallback '/dev/block/mmcblk0p23'
$modemNode = Resolve-BlockNode -Name 'modem'    -Fallback '/dev/block/mmcblk0p44'
$apnNode   = Resolve-BlockNode -Name 'apnhlos'  -Fallback '/dev/block/mmcblk0p45'
$venNode   = Resolve-BlockNode -Name 'vendor'   -Fallback '/dev/block/mmcblk0p48'
$perNode   = Resolve-BlockNode -Name 'persist'  -Fallback '/dev/block/mmcblk0p31'
$espNode   = Resolve-BlockNode -Name 'cache'    -Fallback '/dev/block/mmcblk0p50'
$winNode   = Resolve-BlockNode -Name 'userdata' -Fallback '/dev/block/mmcblk0p53'

$espLeaf = Split-Path -Leaf $espNode
$espGeom = Invoke-AdbShellOptional -Command "cat /sys/block/mmcblk0/$espLeaf/start /sys/block/mmcblk0/$espLeaf/size 2>/dev/null"
$geomVals = @($espGeom.Output -split '\s+' | Where-Object { $_ -match '^\d+$' })
$isJ6pProp = ($devProps.Output -imatch 'j6prime')
$isJ6pGeom = ($geomVals.Count -eq 2 -and [int64]$geomVals[0] -eq 8814592 -and [int64]$geomVals[1] -eq 614400)
if (-not $isJ6pProp -and -not $isJ6pGeom) {
    throw "SAFETY ABORT: Device does not look like Samsung Galaxy J6+ (j6primelte). props='$($devProps.Output)' espGeom='$($espGeom.Output)'"
}

$espBlk = Invoke-AdbShellOptional -Command "blkid '$espNode' 2>/dev/null"
$winBlk = Invoke-AdbShellOptional -Command "blkid '$winNode' 2>/dev/null"
if ($espBlk.Output -and $espBlk.Output -notmatch 'vfat') {
    throw "SAFETY ABORT: ESP partition ($espNode) is not VFAT: $($espBlk.Output)"
}
if ($winBlk.Output -and $winBlk.Output -notmatch 'ntfs') {
    throw "SAFETY ABORT: Windows partition ($winNode) is not NTFS: $($winBlk.Output)"
}
Write-Host "Pre-flight PASSED: j6primelte confirmed (boot=$bootNode, modem=$modemNode, apnhlos=$apnNode, esp=$espNode, win=$winNode)." -ForegroundColor Green

# --- [1/3] Flash UEFI v1.3.0 to boot ---
Write-Host "`n=== [1/3] Flashing Mu-j6primelte.img ($uefiSize B) to $bootNode ===" -ForegroundColor Cyan
try {
    & $AdbPath push $UefiImg /tmp/j6p_all_boot.img
    if ($LASTEXITCODE -ne 0) { throw "adb push Mu-j6primelte.img failed" }
    $ddRes = Invoke-AdbShellOptional -Command "dd if=/tmp/j6p_all_boot.img of='$bootNode' bs=1048576 && sync"
    if ($ddRes.ExitCode -ne 0) { throw "dd $bootNode failed: $($ddRes.Output)" }
    $rb = Invoke-AdbShellOptional -Command "dd if='$bootNode' bs=$uefiSize count=1 2>/dev/null | sha256sum"
    if ($rb.Output -notmatch '^([0-9a-fA-F]{64})\b') { throw "Readback hash failed on ${bootNode}: $($rb.Output)" }
    $bootHash = $Matches[1].ToLowerInvariant()
    if ($bootHash -ne $uefiHash) { throw "SHA-256 mismatch on $bootNode! Expected=$uefiHash Got=$bootHash" }
    Write-Host "  OK: $bootNode SHA-256 verified ($bootHash)" -ForegroundColor Green
} finally {
    $null = Invoke-AdbShellOptional -Command 'rm -f /tmp/j6p_all_boot.img'
}

# --- [2/3] Sync WCNSS (apnhlos, fallback modem) & ADSP (modem, fallback apnhlos) to ESP ---
Write-Host "`n=== [2/3] Syncing WCNSS (apnhlos) and ADSP (modem) firmware to ESP ($espNode) ===" -ForegroundColor Cyan
$apnMnt = '/tmp/j6p_apn_ro'
$mdmMnt = '/tmp/j6p_mdm_ro'
$venMnt = '/tmp/j6p_ven_ro'
$perMnt = '/tmp/j6p_per_ro'
$espMnt = '/tmp/j6p_esp_rw'
$apnMounted = $false; $mdmMounted = $false; $venMounted = $false; $perMounted = $false; $espMounted = $false
try {
    $null = Invoke-AdbShellOptional -Command "umount /cache 2>/dev/null; umount $apnMnt 2>/dev/null; umount $mdmMnt 2>/dev/null; umount $venMnt 2>/dev/null; umount $perMnt 2>/dev/null; umount $espMnt 2>/dev/null; mkdir -p $apnMnt $mdmMnt $venMnt $perMnt $espMnt"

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
        throw "Could not locate wcnss.mdt on apnhlos ($apnNode) or modem ($modemNode)."
    }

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
        throw "Could not locate adsp.mdt on modem ($modemNode) or apnhlos ($apnNode)."
    }

    Write-Host "  WCNSS source: $wcnssBase" -ForegroundColor Gray
    Write-Host "  ADSP  source: $adspBase" -ForegroundColor Gray

    $mEsp = Invoke-AdbShellOptional -Command "mount -t vfat '$espNode' $espMnt"
    if ($mEsp.ExitCode -ne 0) { throw "Failed to mount ESP ($espNode) RW: $($mEsp.Output)" }
    $espMounted = $true

    $dstWcnss = "$espMnt/EFI/j6p_fw/wcnss"
    $dstAdsp  = "$espMnt/EFI/j6p_fw/adsp"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$dstWcnss' '$dstAdsp'"

    # Sync wcnss.* (preserving existing WCNSS_mac_cfg.bin / NV if present)
    $cpWcnss = Invoke-AdbShellOptional -Command "cp -f '$wcnssBase'/wcnss.mdt '$wcnssBase'/wcnss.b* '$dstWcnss/' && echo J6P-REV7-LIVE > '$dstWcnss/live_handoff.flag' && sync"
    if ($cpWcnss.ExitCode -ne 0) { throw "Failed syncing WCNSS blobs to ESP: $($cpWcnss.Output)" }

    # Sync adsp.*
    $cpAdsp = Invoke-AdbShellOptional -Command "rm -f '$dstAdsp'/adsp.mdt '$dstAdsp'/adsp.b* && cp -f '$adspBase'/adsp.mdt '$adspBase'/adsp.b* '$dstAdsp/' && echo J6P-ADSP-LIVE > '$dstAdsp/adsp_live.flag' && rm -f '$espMnt/mu_uefi.log' && sync"
    if ($cpAdsp.ExitCode -ne 0) { throw "Failed syncing ADSP blobs to ESP: $($cpAdsp.Output)" }

    # Fill missing WCNSS NV/cfg from vendor or persist RO
    $nvChk = Invoke-AdbShellOptional -Command "if [ ! -s '$dstWcnss/WCNSS_qcom_wlan_nv.bin' ] || [ ! -s '$dstWcnss/WCNSS_qcom_cfg.ini' ]; then echo NEED_NV; else echo OK; fi"
    if ($nvChk.Output -match 'NEED_NV') {
        $mVen = Invoke-AdbShellOptional -Command "mount -o ro '$venNode' $venMnt"
        if ($mVen.ExitCode -eq 0) {
            $venMounted = $true
            $null = Invoke-AdbShellOptional -Command "for f in WCNSS_qcom_wlan_nv.bin WCNSS_qcom_cfg.ini; do if [ ! -s '$dstWcnss/'`$f ]; then if [ -s '$venMnt/firmware/wlan/prima/'`$f ]; then cp -f '$venMnt/firmware/wlan/prima/'`$f '$dstWcnss/'`$f; elif [ -s '$venMnt/etc/wifi/'`$f ]; then cp -f '$venMnt/etc/wifi/'`$f '$dstWcnss/'`$f; fi; fi; done; sync"
        }
        $mPer = Invoke-AdbShellOptional -Command "mount -o ro '$perNode' $perMnt"
        if ($mPer.ExitCode -eq 0) {
            $perMounted = $true
            $null = Invoke-AdbShellOptional -Command "for f in WCNSS_qcom_wlan_nv.bin WCNSS_qcom_cfg.ini; do if [ ! -s '$dstWcnss/'`$f ] && [ -s '$perMnt/'`$f ]; then cp -f '$perMnt/'`$f '$dstWcnss/'`$f; fi; done; sync"
        }
    }

    foreach ($fwSpec in @(@{ Name = 'wcnss'; Src = $wcnssBase; Dst = $dstWcnss }, @{ Name = 'adsp'; Src = $adspBase; Dst = $dstAdsp })) {
        $fwName = $fwSpec.Name; $srcDir = $fwSpec.Src; $dstDir = $fwSpec.Dst
        $vRes = Invoke-AdbShellOptional -Command "srcN=`$(ls -1 '$srcDir'/${fwName}.mdt '$srcDir'/${fwName}.b* 2>/dev/null | wc -l); dstN=`$(ls -1 '$dstDir'/${fwName}.mdt '$dstDir'/${fwName}.b* 2>/dev/null | wc -l); zeroN=`$(find '$dstDir' -maxdepth 1 \( -name '${fwName}.mdt' -o -name '${fwName}.b*' \) -size 0 2>/dev/null | wc -l); echo SRC=`$srcN DST=`$dstN ZERO=`$zeroN"
        if ($vRes.Output -notmatch 'SRC=(\d+)\s+DST=(\d+)\s+ZERO=(\d+)') {
            throw "Could not verify $fwName firmware on ESP: $($vRes.Output)"
        }
        $srcN = [int]$Matches[1]; $dstN = [int]$Matches[2]; $zeroN = [int]$Matches[3]
        if ($srcN -lt 2 -or $dstN -ne $srcN -or $zeroN -ne 0) {
            throw "$fwName firmware verification failed on ESP (SRC=$srcN DST=$dstN ZERO=$zeroN)."
        }
        Write-Host "  OK: Verified $dstN $fwName firmware files (> 0 B) on ESP." -ForegroundColor Green
    }
    $macChk = Invoke-AdbShellOptional -Command "test -s '$dstWcnss/WCNSS_mac_cfg.bin' && echo YES || echo NO"
    if ($macChk.Output -notmatch 'YES') {
        Write-Warning "WCNSS_mac_cfg.bin is missing on ESP. Run scripts\install\02_extract_firmware.ps1 + 04_flash_uefi_firmware.ps1 if Wi-Fi fails to initialize."
    }
} finally {
    if ($espMounted) { $null = Invoke-AdbShellOptional -Command "sync && umount $espMnt" }
    if ($venMounted) { $null = Invoke-AdbShellOptional -Command "umount $venMnt" }
    if ($perMounted) { $null = Invoke-AdbShellOptional -Command "umount $perMnt" }
    if ($apnMounted) { $null = Invoke-AdbShellOptional -Command "umount $apnMnt" }
    if ($mdmMounted) { $null = Invoke-AdbShellOptional -Command "umount $mdmMnt" }
}

# --- [3/3] Mount Windows NTFS RW, update j6p_gpt_filter.sys, stage all 6 INF packages + tray ---
Write-Host "`n=== [3/3] Updating j6p_gpt_filter.sys and staging all drivers onto Windows ($winNode) ===" -ForegroundColor Cyan
$winMnt = '/tmp/j6p_win_all'
$winMounted = $false
$tmpCmdLocal = [System.IO.Path]::GetTempFileName()
try {
    $null = Invoke-AdbShellOptional -Command "umount /data 2>/dev/null; umount $winMnt 2>/dev/null; mkdir -p $winMnt"
    $mWin = Invoke-AdbShellOptional -Command "mount.ntfs -o rw '$winNode' $winMnt"
    if ($mWin.ExitCode -ne 0) { $mWin = Invoke-AdbShellOptional -Command "ntfs-3g -o rw '$winNode' $winMnt" }
    if ($mWin.ExitCode -ne 0) { $mWin = Invoke-AdbShellOptional -Command "mount -t ntfs -o rw '$winNode' $winMnt" }
    if ($mWin.ExitCode -ne 0) {
        throw "Failed to mount Windows NTFS ($winNode) read-write (tried mount.ntfs, ntfs-3g, mount -t ntfs). Windows Fast Startup or hibernation may have locked the volume. Boot into Windows and choose Restart (NOT Shutdown) to return to TWRP. Details: $($mWin.Output)"
    }
    $winMounted = $true

    $rwTest = Invoke-AdbShellOptional -Command "touch '$winMnt/.j6p_rw_test' && rm -f '$winMnt/.j6p_rw_test' && echo RW_OK || echo RO"
    if ($rwTest.Output -notmatch 'RW_OK') {
        throw "Windows NTFS ($winNode) is read-only (likely locked by Fast Startup or hibernation). Boot into Windows and choose Restart (NOT Shutdown) to return to TWRP."
    }

    # Update boot-start 32/64 GB GPT overlay filter directly
    Push-VerifiedFile -LocalPath $gptSys -RemotePath "$winMnt/Windows/System32/drivers/j6p_gpt_filter.sys"

    $stageRoot = "$winMnt/J6P_Install/all_v1.3.0"
    $pubDesk   = "$winMnt/Users/Public/Desktop"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$stageRoot' '$pubDesk'"

    Push-VerifiedFile -LocalPath $CertPath      -RemotePath "$stageRoot/WoATestSign.cer"
    Push-VerifiedFile -LocalPath $trayExe       -RemotePath "$stageRoot/j6p_brightness_tray.exe"
    Push-VerifiedFile -LocalPath $TrayInstaller -RemotePath "$stageRoot/install_brightness_tray.ps1"

    foreach ($pkg in $infPackages) {
        $pkgRemote = "$stageRoot/$($pkg.Dir)"
        $null = Invoke-AdbShellOptional -Command "mkdir -p '$pkgRemote'"
        foreach ($fn in $pkg.Files) {
            $localFp = Join-Path (Join-Path $DriversDir $pkg.Dir) $fn
            Push-VerifiedFile -LocalPath $localFp -RemotePath "$pkgRemote/$fn"
        }
    }

    $cmdLines = @(
        '@echo off',
        'setlocal EnableExtensions',
        'title Galaxy J6+ Full Driver Suite v1.3.0 Installer',
        '',
        ':: Auto-elevate to Administrator',
        'net session >nul 2>&1',
        'if %errorlevel% neq 0 (',
        '    echo Requesting Administrator privileges...',
        '    powershell -NoProfile -Command "Start-Process -FilePath ''%~f0'' -Verb RunAs"',
        '    exit /b',
        ')',
        '',
        'set "PKG=C:\J6P_Install\all_v1.3.0"',
        'set "LOG=%PKG%\install.log"',
        'set "FAILED=0"',
        '',
        'echo ================================================================ > "%LOG%"',
        'echo  Galaxy J6+ All Drivers v1.3.0 Install (%DATE% %TIME%) >> "%LOG%"',
        'echo ================================================================ >> "%LOG%"',
        '',
        'echo [1/4] Importing WoATestSign.cer into Root and TrustedPublisher...',
        'certutil -addstore -f Root "%PKG%\WoATestSign.cer" >> "%LOG%" 2>&1',
        'if errorlevel 1 set "FAILED=1"',
        'certutil -addstore -f TrustedPublisher "%PKG%\WoATestSign.cer" >> "%LOG%" 2>&1',
        'if errorlevel 1 set "FAILED=1"',
        '',
        'echo [2/4] Installing all 6 INF driver packages via pnputil...',
        'for %%D in (sec_ts_touch j6p_buttons j6p_wcnss_wifi j6p_battery j6p_backlight j6p_cajon_audio) do call :InstallPkg "%%D"',
        'pnputil /scan-devices >> "%LOG%" 2>&1',
        '',
        'echo [3/4] Installing J6+ Brightness Tray utility...',
        'powershell -NoProfile -ExecutionPolicy Bypass -File "%PKG%\install_brightness_tray.ps1" >> "%LOG%" 2>&1',
        'set "TRAY_RC=%ERRORLEVEL%"',
        'echo install_brightness_tray.ps1 exit code: %TRAY_RC% >> "%LOG%"',
        'if "%TRAY_RC%"=="0" (',
        '    echo   OK: Brightness tray installed ^(RC=%TRAY_RC%^)',
        ') else (',
        '    echo   ERROR: Brightness tray install failed ^(RC=%TRAY_RC%^)',
        '    set "FAILED=1"',
        ')',
        '',
        'if "%FAILED%"=="0" (',
        '    echo.',
        '    echo [4/4] SUCCESS! All Galaxy J6+ v1.3.0 drivers and brightness tray installed.',
        '    echo Log saved to: %LOG%',
        '    echo Please REBOOT Windows to activate all updated drivers cleanly.',
        '    pause',
        '    (goto) 2>nul & del "%~f0"',
        ') else (',
        '    echo.',
        '    echo [4/4] WARNING: One or more steps reported an error. Check %LOG%.',
        '    start "" notepad.exe "%LOG%"',
        '    pause',
        '    exit /b 1',
        ')',
        'exit /b 0',
        '',
        ':InstallPkg',
        'set "DRV=%~1"',
        'echo   Installing %DRV%.inf...',
        'echo === %DRV%.inf === >> "%LOG%"',
        'pnputil /add-driver "%PKG%\%DRV%\%DRV%.inf" /install >> "%LOG%" 2>&1',
        'set "RC=%ERRORLEVEL%"',
        'echo pnputil exit code: %RC% >> "%LOG%"',
        'if "%RC%"=="0" (',
        '    echo     OK: %DRV%.inf installed ^(RC=%RC%^)',
        ') else if "%RC%"=="3010" (',
        '    echo     OK: %DRV%.inf installed; reboot required ^(RC=%RC%^)',
        ') else if "%RC%"=="259" (',
        '    echo     OK: %DRV%.inf already up to date ^(RC=%RC%^)',
        ') else (',
        '    echo     ERROR: %DRV%.inf failed ^(RC=%RC%^)',
        '    set "FAILED=1"',
        ')',
        'exit /b 0'
    )
    [System.IO.File]::WriteAllText($tmpCmdLocal, ($cmdLines -join "`r`n") + "`r`n", [System.Text.Encoding]::ASCII)
    Push-VerifiedFile -LocalPath $tmpCmdLocal -RemotePath "$pubDesk/Install_All_J6P_Drivers_v1.3.0.cmd"
} finally {
    Remove-Item -LiteralPath $tmpCmdLocal -Force -ErrorAction SilentlyContinue
    if ($winMounted) {
        $null = Invoke-AdbShellOptional -Command "sync && umount $winMnt"
        Write-Host "  Synced and unmounted $winMnt cleanly." -ForegroundColor Gray
    }
}

Write-Host "`n=== FULL v1.3.0 REPAIR/SYNC STAGED CLEANLY ===" -ForegroundColor Green
Write-Host "1. In TWRP, tap Reboot -> System (do NOT run 'adb reboot')." -ForegroundColor Yellow
Write-Host "2. On the Windows Desktop, run Install_All_J6P_Drivers_v1.3.0.cmd (it auto-elevates)." -ForegroundColor Yellow
Write-Host "3. Reboot Windows once after installation finishes." -ForegroundColor Yellow
