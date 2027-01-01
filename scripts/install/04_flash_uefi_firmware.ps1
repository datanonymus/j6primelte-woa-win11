<#
.SYNOPSIS
    TWRP UEFI and firmware deployer for Samsung Galaxy J6+ (SM-J610F / j6primelte, 32 GB & 64 GB).
    1) Mounts ESP (by-name/cache, fallback mmcblk0p50), copies WCNSS blobs + NV + WCNSS_mac_cfg.bin
       + live_handoff.flag into \EFI\j6p_fw\wcnss\, and copies ADSP blobs + adsp_live.flag into
       \EFI\j6p_fw\adsp\, clearing any stale \mu_uefi.log.
    2) Flashes Mu-j6primelte.img (v1.3.0 UEFI: 32/64 GB GPT overlay, Wi-Fi, SDCC2, USB HS OTG,
       ADSP PIL live handoff) to boot (by-name/boot, fallback mmcblk0p23) ONLY with SHA-256 readback.
    3) Mounts Windows NTFS (by-name/userdata, fallback mmcblk0p53), stages signed ARM64
       j6p_wcnss_wifi.{sys,inf,cat} + NV/cfg/mac into C:\J6P_Stage\wifi\, stages
       j6p_brightness_tray.exe + install_brightness_tray.ps1 into C:\J6P_Install\post_install\,
       and places 1-click Install_WiFi_And_RDP.cmd on Desktop.
    NEVER touches recovery (p24), dtbo (p25), modem (p44), or apnhlos (p45).
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$UefiImg = '.\out\Mu-j6primelte.img',
    [string]$FwDir   = '.\firmware\wcnss_j6p',
    [string]$AdspFwDir = '.\firmware\adsp_j6p',
    [string]$DrvDir  = '.\drivers\out_arm64\j6p_wcnss_wifi',
    [string]$CmdPath = '.\scripts\install\Install_WiFi_And_RDP.cmd',
    [string]$TrayExe = '',
    [string]$TrayInstaller = '',
    [switch]$StageOnly
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($TrayExe))       { $TrayExe       = Join-Path $RepoRoot 'drivers\out_arm64\j6p_backlight\j6p_brightness_tray.exe' }
if ([string]::IsNullOrWhiteSpace($TrayInstaller)) { $TrayInstaller = Join-Path $RepoRoot 'scripts\install\install_brightness_tray.ps1' }
if (-not (Test-Path -LiteralPath $UefiImg) -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'out\Mu-j6primelte.img'))) { $UefiImg = Join-Path $RepoRoot 'out\Mu-j6primelte.img' }
if (-not (Test-Path -LiteralPath $FwDir) -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'firmware\wcnss_j6p'))) { $FwDir = Join-Path $RepoRoot 'firmware\wcnss_j6p' }
if (-not (Test-Path -LiteralPath $AdspFwDir) -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'firmware\adsp_j6p'))) { $AdspFwDir = Join-Path $RepoRoot 'firmware\adsp_j6p' }
if (-not (Test-Path -LiteralPath $DrvDir) -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'drivers\out_arm64\j6p_wcnss_wifi'))) { $DrvDir = Join-Path $RepoRoot 'drivers\out_arm64\j6p_wcnss_wifi' }
if (-not (Test-Path -LiteralPath $CmdPath) -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'scripts\install\Install_WiFi_And_RDP.cmd'))) { $CmdPath = Join-Path $RepoRoot 'scripts\install\Install_WiFi_And_RDP.cmd' }

if (-not (Test-Path -LiteralPath $AdbPath)) {
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) { $AdbPath = $cmd.Source } else { throw "adb.exe not found at '$AdbPath' or on PATH." }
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
    param(
        [string]$LocalPath,
        [string]$RemotePath
    )
    $localHash = (Get-FileHash -LiteralPath $LocalPath -Algorithm SHA256).Hash.ToLowerInvariant()
    $sz = (Get-Item -LiteralPath $LocalPath).Length
    $tmpRemote = "/tmp/j6p_fw_" + [System.IO.Path]::GetFileName($LocalPath)
    & $AdbPath push $LocalPath $tmpRemote
    if ($LASTEXITCODE -ne 0) { throw "adb push $LocalPath failed" }
    $cpRes = Invoke-AdbShellOptional -Command "cp -f '$tmpRemote' '$RemotePath' && sync && rm -f '$tmpRemote'"
    if ($cpRes.ExitCode -ne 0) { throw "Failed copying to ${RemotePath}: $($cpRes.Output)" }
    $rHash = Get-RemoteSha256 -RemotePath $RemotePath
    if ($rHash -ne $localHash) {
        throw "SHA-256 mismatch at $RemotePath! Local=$localHash Remote=$rHash"
    }
    Write-Host ("  OK: {0} ({1} B, {2}...)" -f $RemotePath, $sz, $rHash.Substring(0, 12)) -ForegroundColor Green
}

# --- Validate local inputs ---
if (-not (Test-Path -LiteralPath $UefiImg)) { throw "Missing UEFI image: $UefiImg" }
$imgBytes = [System.IO.File]::ReadAllBytes($UefiImg)
$trailer = [System.Text.Encoding]::ASCII.GetString($imgBytes, $imgBytes.Length - 16, 16)
if ($trailer -cne 'SEANDROIDENFORCE') { throw "UEFI image missing SEANDROIDENFORCE trailer!" }
$uefiLocalHash = (Get-FileHash -LiteralPath $UefiImg -Algorithm SHA256).Hash.ToLowerInvariant()
$uefiSize = $imgBytes.Length

$espWcnssFiles = @(
    (Join-Path $FwDir 'wcnss.mdt'),
    (Join-Path $FwDir 'wcnss.b00'), (Join-Path $FwDir 'wcnss.b01'), (Join-Path $FwDir 'wcnss.b02'),
    (Join-Path $FwDir 'wcnss.b04'), (Join-Path $FwDir 'wcnss.b06'), (Join-Path $FwDir 'wcnss.b09'),
    (Join-Path $FwDir 'wcnss.b10'), (Join-Path $FwDir 'wcnss.b11'), (Join-Path $FwDir 'wcnss.b12'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_wlan_nv.bin'),
    (Join-Path $FwDir 'WCNSS_mac_cfg.bin')
)
$espAdspFiles = @()
if (Test-Path -LiteralPath $AdspFwDir) {
    $espAdspFiles = @(Get-ChildItem -LiteralPath $AdspFwDir -File | Where-Object { $_.Name -match '^adsp\.(mdt|b\d+)$' } | Sort-Object Name | ForEach-Object { $_.FullName })
}
$stageFiles = @(
    (Join-Path $DrvDir 'j6p_wcnss_wifi.sys'),
    (Join-Path $DrvDir 'j6p_wcnss_wifi.inf'),
    (Join-Path $DrvDir 'j6p_wcnss_wifi.cat'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_wlan_nv.bin'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_cfg.ini'),
    (Join-Path $FwDir 'nv\mac.info')
)
$checkList = if ($StageOnly) { $stageFiles + @($CmdPath, $TrayExe, $TrayInstaller) } else { $espWcnssFiles + $stageFiles + @($CmdPath, $TrayExe, $TrayInstaller) }
foreach ($f in $checkList) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing required local file: $f" }
}
if (-not $StageOnly -and $espAdspFiles.Count -lt 2) {
    throw "Missing ADSP firmware blobs in '$AdspFwDir'. Run scripts\install\02_extract_firmware.ps1 first."
}

# --- Confirm TWRP root ---
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}
Write-Host "TWRP root confirmed." -ForegroundColor Gray

if (-not $StageOnly) {
    $espNode  = Resolve-BlockNode -Name 'cache' -Fallback '/dev/block/mmcblk0p50'
    $bootNode = Resolve-BlockNode -Name 'boot'  -Fallback '/dev/block/mmcblk0p23'

    # --- [1/3] ESP: WCNSS + ADSP firmware + live flags ---
    Write-Host "`n=== [1/3] Updating ESP ($espNode) WCNSS & ADSP firmware + flags ===" -ForegroundColor Cyan
    $espMnt = '/tmp/esp_fw'
    $espMounted = $false
    try {
        $null = Invoke-AdbShellOptional -Command "umount /cache 2>/dev/null; umount $espMnt 2>/dev/null; mkdir -p $espMnt"
        $mRes = Invoke-AdbShellOptional -Command "mount -t vfat '$espNode' $espMnt"
        if ($mRes.ExitCode -ne 0) { throw "mount $espNode failed: $($mRes.Output)" }
        $espMounted = $true

        $remoteWcnssDir = "$espMnt/EFI/j6p_fw/wcnss"
        $remoteAdspDir  = "$espMnt/EFI/j6p_fw/adsp"
        $null = Invoke-AdbShellOptional -Command "mkdir -p '$remoteWcnssDir' '$remoteAdspDir'"

        foreach ($fp in $espWcnssFiles) {
            $name = [System.IO.Path]::GetFileName($fp)
            Push-VerifiedFile -LocalPath $fp -RemotePath "$remoteWcnssDir/$name"
        }
        foreach ($fp in $espAdspFiles) {
            $name = [System.IO.Path]::GetFileName($fp)
            Push-VerifiedFile -LocalPath $fp -RemotePath "$remoteAdspDir/$name"
        }
        $flagRes = Invoke-AdbShellOptional -Command "echo J6P-REV7-LIVE > '$remoteWcnssDir/live_handoff.flag' && echo J6P-ADSP-LIVE > '$remoteAdspDir/adsp_live.flag' && rm -f '$espMnt/mu_uefi.log' && sync"
        if ($flagRes.ExitCode -ne 0) { throw "Failed writing handoff flags: $($flagRes.Output)" }
        Write-Host "  OK: Created live_handoff.flag & adsp_live.flag and cleared old \mu_uefi.log" -ForegroundColor Green
    } finally {
        if ($espMounted) {
            $null = Invoke-AdbShellOptional -Command "sync && umount $espMnt"
            Write-Host "  Synced and unmounted $espMnt cleanly." -ForegroundColor Gray
        }
    }

    # --- [2/3] Flash boot ONLY ---
    Write-Host "`n=== [2/3] Flashing Mu-j6primelte.img ($uefiSize B) to $bootNode (boot ONLY) ===" -ForegroundColor Cyan
    try {
        & $AdbPath push $UefiImg /tmp/Mu-j6primelte.img
        if ($LASTEXITCODE -ne 0) { throw "adb push Mu-j6primelte.img failed" }
        $ddRes = Invoke-AdbShellOptional -Command "dd if=/tmp/Mu-j6primelte.img of='$bootNode' bs=1048576 && sync"
        if ($ddRes.ExitCode -ne 0) { throw "dd $bootNode failed: $($ddRes.Output)" }

        $rb = Invoke-AdbShellOptional -Command "dd if='$bootNode' bs=$uefiSize count=1 2>/dev/null | sha256sum"
        if ($rb.Output -notmatch '^([0-9a-fA-F]{64})\b') { throw "Readback hash failed: $($rb.Output)" }
        $bootHash = $Matches[1].ToLowerInvariant()
        if ($bootHash -ne $uefiLocalHash) { throw "$bootNode SHA-256 mismatch! Local=$uefiLocalHash Device=$bootHash" }
        Write-Host "  OK: $bootNode SHA-256 verified ($bootHash)!" -ForegroundColor Green
    } finally {
        $null = Invoke-AdbShellOptional -Command "rm -f /tmp/Mu-j6primelte.img"
    }
} else {
    Write-Host "`n=== -StageOnly: skipping [1/3] ESP and [2/3] boot flash ===" -ForegroundColor Yellow
}

# --- [3/3] Windows NTFS: stage Wi-Fi driver + Desktop 1-click installer ---
$winNode = Resolve-BlockNode -Name 'userdata' -Fallback '/dev/block/mmcblk0p53'
Write-Host "`n=== [3/3] Staging Wi-Fi driver and Install_WiFi_And_RDP.cmd onto $winNode ===" -ForegroundColor Cyan
$winMnt = '/tmp/win_fw'
$winMounted = $false
try {
    $null = Invoke-AdbShellOptional -Command "umount /data 2>/dev/null; umount $winMnt 2>/dev/null; mkdir -p $winMnt"
    $mRes = Invoke-AdbShellOptional -Command "mount.ntfs -o rw '$winNode' $winMnt"
    if ($mRes.ExitCode -ne 0) { $mRes = Invoke-AdbShellOptional -Command "ntfs-3g -o rw '$winNode' $winMnt" }
    if ($mRes.ExitCode -ne 0) { $mRes = Invoke-AdbShellOptional -Command "mount -t ntfs -o rw '$winNode' $winMnt" }
    if ($mRes.ExitCode -ne 0) {
        throw "Failed to mount Windows NTFS partition ($winNode) read-write (tried mount.ntfs, ntfs-3g, mount -t ntfs). If Windows Fast Startup/hibernation locked NTFS, boot into Windows and use Restart (not Shutdown) to enter TWRP. Details: $($mRes.Output)"
    }
    $winMounted = $true

    $rwTest = Invoke-AdbShellOptional -Command "touch '$winMnt/.j6p_rw_test' && rm -f '$winMnt/.j6p_rw_test' && echo RW_OK || echo RO"
    if ($rwTest.Output -notmatch 'RW_OK') {
        throw "Windows NTFS partition ($winNode) mounted read-only (likely locked by Fast Startup/hibernation). Boot Windows and use Restart (not Shutdown) to re-enter TWRP."
    }

    $remoteStage = "$winMnt/J6P_Stage/wifi"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$remoteStage'"
    foreach ($fp in $stageFiles) {
        $name = [System.IO.Path]::GetFileName($fp)
        Push-VerifiedFile -LocalPath $fp -RemotePath "$remoteStage/$name"
    }

    Push-VerifiedFile -LocalPath $CmdPath -RemotePath "$remoteStage/Install_WiFi_And_RDP.cmd"

    $remotePostDir = "$winMnt/J6P_Install/post_install"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$remotePostDir'"
    Push-VerifiedFile -LocalPath $TrayExe       -RemotePath "$remotePostDir/j6p_brightness_tray.exe"
    Push-VerifiedFile -LocalPath $TrayInstaller -RemotePath "$remotePostDir/install_brightness_tray.ps1"

    $pubDesk = "$winMnt/Users/Public/Desktop"
    $null = Invoke-AdbShellOptional -Command "mkdir -p $pubDesk"
    Push-VerifiedFile -LocalPath $CmdPath -RemotePath "$pubDesk/Install_WiFi_And_RDP.cmd"

    $j6DeskChk = Invoke-AdbShellOptional -Command "test -d $winMnt/Users/J6Plus/Desktop && echo YES"
    if ($j6DeskChk.Output -eq 'YES') {
        Push-VerifiedFile -LocalPath $CmdPath -RemotePath "$winMnt/Users/J6Plus/Desktop/Install_WiFi_And_RDP.cmd"
    }
} finally {
    if ($winMounted) {
        $null = Invoke-AdbShellOptional -Command "sync && umount $winMnt"
        Write-Host "  Synced and unmounted $winMnt cleanly." -ForegroundColor Gray
    }
}

Write-Host "`n=== UEFI & FIRMWARE DEPLOYMENT COMPLETE ===" -ForegroundColor Green
Write-Host "1. In TWRP, tap Reboot -> System (do NOT run 'adb reboot')." -ForegroundColor Yellow
Write-Host "2. On the Windows 11 Desktop, double-click Install_WiFi_And_RDP.cmd (sets up Wi-Fi, RDP, and Brightness Tray in one click)." -ForegroundColor Yellow
Write-Host "3. Diagnostic log will be saved at C:\J6P_Stage\wifi_diag.txt." -ForegroundColor Yellow
Write-Host "4. All 7 kernel drivers (Touch, Buttons, GPT Filter, Wi-Fi, Battery, Backlight, Speaker Audio) were already injected offline." -ForegroundColor Yellow
