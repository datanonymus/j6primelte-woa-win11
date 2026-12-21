<#
.SYNOPSIS
    Chặng B2 TWRP deployer for Galaxy J6+ (SM-J610F / j6primelte).
    1) Mounts ESP (p50), copies all 10 stock J6+ wcnss.* + WCNSS_qcom_wlan_nv.bin +
       WCNSS_mac_cfg.bin + creates live_handoff.flag in \EFI\j6p_fw\wcnss\, clears old \mu_uefi.log.
    2) Flashes Mu-j6primelte.img (Rev-7 live handoff + ACPI J6PW0001) to boot (p23) ONLY.
    3) Mounts WIN (p53), stages signed ARM64 j6p_wcnss_wifi.{sys,inf} + NV/cfg/mac into
       C:\J6P_Stage\wifi\ and puts Install_WiFi_And_RDP.cmd on Desktop (auto-detected user).
    NEVER touches the 25 GB VHD, recovery (p24), dtbo (p25), modem (p44), or apnhlos (p45)!
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$UefiImg = '.\out\Mu-j6primelte.img',
    [string]$FwDir   = '.\firmware\wcnss_j6p',
    [string]$DrvDir  = '.\drivers\out_arm64\j6p_wcnss_wifi',
    [string]$CmdPath = '.\scripts\Install_WiFi_And_RDP.cmd',
    [switch]$StageOnly
)

$ErrorActionPreference = 'Stop'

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
    $tmpRemote = "/tmp/j6p_b2_" + [System.IO.Path]::GetFileName($LocalPath)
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

$espFiles = @(
    (Join-Path $FwDir 'wcnss.mdt'),
    (Join-Path $FwDir 'wcnss.b00'), (Join-Path $FwDir 'wcnss.b01'), (Join-Path $FwDir 'wcnss.b02'),
    (Join-Path $FwDir 'wcnss.b04'), (Join-Path $FwDir 'wcnss.b06'), (Join-Path $FwDir 'wcnss.b09'),
    (Join-Path $FwDir 'wcnss.b10'), (Join-Path $FwDir 'wcnss.b11'), (Join-Path $FwDir 'wcnss.b12'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_wlan_nv.bin'),
    (Join-Path $FwDir 'WCNSS_mac_cfg.bin')
)
$stageFiles = @(
    (Join-Path $DrvDir 'j6p_wcnss_wifi.sys'),
    (Join-Path $DrvDir 'j6p_wcnss_wifi.inf'),
    (Join-Path $DrvDir 'j6p_wcnss_wifi.cat'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_wlan_nv.bin'),
    (Join-Path $FwDir 'nv\WCNSS_qcom_cfg.ini'),
    (Join-Path $FwDir 'nv\mac.info')
)
$checkList = if ($StageOnly) { $stageFiles + @($CmdPath) } else { $espFiles + $stageFiles + @($CmdPath) }
foreach ($f in $checkList) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing required local file: $f" }
}

# --- Confirm TWRP root ---
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}
Write-Host "TWRP root confirmed." -ForegroundColor Gray

if (-not $StageOnly) {
    # --- [1/3] ESP (p50): firmware + NV + mac_cfg + live_handoff.flag ---
    Write-Host "`n=== [1/3] Updating ESP (p50) \EFI\j6p_fw\wcnss\ + live_handoff.flag ===" -ForegroundColor Cyan
    $espMnt = '/tmp/esp_b2'
    $espMounted = $false
    try {
        $null = Invoke-AdbShellOptional -Command "umount /cache 2>/dev/null; umount $espMnt 2>/dev/null; mkdir -p $espMnt"
        $mRes = Invoke-AdbShellOptional -Command "mount -t vfat /dev/block/mmcblk0p50 $espMnt"
        if ($mRes.ExitCode -ne 0) { throw "mount p50 failed: $($mRes.Output)" }
        $espMounted = $true

        $remoteFwDir = "$espMnt/EFI/j6p_fw/wcnss"
        $null = Invoke-AdbShellOptional -Command "mkdir -p '$remoteFwDir'"

        foreach ($fp in $espFiles) {
            $name = [System.IO.Path]::GetFileName($fp)
            Push-VerifiedFile -LocalPath $fp -RemotePath "$remoteFwDir/$name"
        }
        $flagRes = Invoke-AdbShellOptional -Command "echo J6P-REV7-LIVE > '$remoteFwDir/live_handoff.flag' && rm -f '$espMnt/mu_uefi.log' && sync"
        if ($flagRes.ExitCode -ne 0) { throw "Failed writing live_handoff.flag: $($flagRes.Output)" }
        Write-Host "  OK: Created live_handoff.flag and cleared old \mu_uefi.log" -ForegroundColor Green
    } finally {
        if ($espMounted) {
            $null = Invoke-AdbShellOptional -Command "sync && umount $espMnt"
            Write-Host "  Synced & unmounted $espMnt cleanly." -ForegroundColor Gray
        }
    }

    # --- [2/3] Flash boot (p23) ONLY ---
    Write-Host "`n=== [2/3] Flashing Mu-j6primelte.img ($uefiSize B) to /dev/block/mmcblk0p23 (boot ONLY) ===" -ForegroundColor Cyan
    try {
        & $AdbPath push $UefiImg /tmp/Mu-j6primelte.img
        if ($LASTEXITCODE -ne 0) { throw "adb push Mu-j6primelte.img failed" }
        $ddRes = Invoke-AdbShellOptional -Command "dd if=/tmp/Mu-j6primelte.img of=/dev/block/mmcblk0p23 bs=1048576 && sync"
        if ($ddRes.ExitCode -ne 0) { throw "dd p23 failed: $($ddRes.Output)" }

        $rb = Invoke-AdbShellOptional -Command "dd if=/dev/block/mmcblk0p23 bs=$uefiSize count=1 2>/dev/null | sha256sum"
        if ($rb.Output -notmatch '^([0-9a-fA-F]{64})\b') { throw "Readback hash failed: $($rb.Output)" }
        $p23Hash = $Matches[1].ToLowerInvariant()
        if ($p23Hash -ne $uefiLocalHash) { throw "boot (p23) SHA-256 mismatch! Local=$uefiLocalHash Device=$p23Hash" }
        Write-Host "  OK: mmcblk0p23 SHA-256 verified ($p23Hash)!" -ForegroundColor Green
    } finally {
        $null = Invoke-AdbShellOptional -Command "rm -f /tmp/Mu-j6primelte.img"
    }
} else {
    Write-Host "`n=== -StageOnly: skipping [1/3] ESP (p50) and [2/3] boot (p23) ===" -ForegroundColor Yellow
}

# --- [3/3] WIN (p53): stage driver + Desktop 1-tap installer ---
Write-Host "`n=== [3/3] Staging Wi-Fi driver & Install_WiFi_And_RDP.cmd onto mmcblk0p53 ===" -ForegroundColor Cyan
$winMnt = '/tmp/win_b2'
$winMounted = $false
try {
    $null = Invoke-AdbShellOptional -Command "umount /data 2>/dev/null; umount $winMnt 2>/dev/null; mkdir -p $winMnt"
    $mRes = Invoke-AdbShellOptional -Command "mount.ntfs /dev/block/mmcblk0p53 $winMnt"
    if ($mRes.ExitCode -ne 0) { throw "mount.ntfs p53 failed: $($mRes.Output)" }
    $winMounted = $true

    $remoteStage = "$winMnt/J6P_Stage/wifi"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$remoteStage'"
    foreach ($fp in $stageFiles) {
        $name = [System.IO.Path]::GetFileName($fp)
        Push-VerifiedFile -LocalPath $fp -RemotePath "$remoteStage/$name"
    }

    # Copy Install_WiFi_And_RDP.cmd to C:\J6P_Stage\wifi\, Public Desktop, and J6Plus Desktop (if present)
    Push-VerifiedFile -LocalPath $CmdPath -RemotePath "$remoteStage/Install_WiFi_And_RDP.cmd"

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
        Write-Host "  Synced & unmounted $winMnt cleanly." -ForegroundColor Gray
    }
}

Write-Host "`n=== CHANG B2 DEPLOYED CLEANLY ===" -ForegroundColor Green
Write-Host "1. Tren TWRP nhan Reboot -> System (KHONG dung adb reboot)." -ForegroundColor Yellow
Write-Host "2. Vao Desktop Windows 11, cham mo file Install_WiFi_And_RDP.cmd ngay tren man hinh." -ForegroundColor Yellow
Write-Host "3. Ket qua se luu tai C:\J6P_Stage\wifi_diag.txt (neu can keo ve PC qua TWRP)." -ForegroundColor Yellow
Write-Host "4. Neu co BSOD/boot-loop, vao TWRP chay rollback_phaseB2_twrp.ps1 de ve Giai doan A trong 5 giay!" -ForegroundColor Yellow
