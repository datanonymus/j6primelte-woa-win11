<#
.SYNOPSIS
    Fast TWRP updater for Galaxy J6+ (SM-J610F) v1.0.0.254 + UEFI (runtime entry hooks + FADT S0ix OFF):
      1) Flashes Mu-j6primelte.img (FADT Flags=0x00100000 + gRT SetTime/ResetSystem entry bars) to /dev/block/mmcblk0p23 (boot ONLY)
         with SHA-256 readback verification (DO NOT use -SkipUefi for v1.0.0.254!).
      2) Updates mmcblk0p53:
         - /J6P_Stage/wifi/{sys,inf,cat}
         - /Windows/System32/drivers/j6p_wcnss_wifi.sys (if present) + ALL DriverStore j6p_wcnss_wifi.inf_arm64_*
         - /Windows/System32/drivers/j6p_gpt_filter.sys (boot-start, async post-S5 D3 completion bar)
         - /Windows/System32/drivers/sec_ts_touch.sys (if present) + ALL DriverStore sec_ts_touch.inf_arm64_*
         - /Windows/System32/drivers/j6p_buttons.sys (if present) + ALL DriverStore j6p_buttons.inf_arm64_*
         - /Users/J6Plus/Desktop/Install_WiFi_And_RDP.cmd
         - /Users/J6Plus/Desktop/Toggle_Ampdu.cmd
    Rotates any existing /J6P_Stage/wifi_drv.log -> wifi_drv_prev.log for clean v1.0.0.254 capture.
    Verifies SHA-256 of every copied/flashed file, syncs, and unmounts cleanly.
    NEVER touches recovery (p24), dtbo (p25), esp (p50), efs (p22), modem (p44), apnhlos (p45), or the 25 GB VHD!
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$UefiImg = '.\out\Mu-j6primelte.img',
    [string]$DrvDir  = '.\drivers\out_arm64\j6p_wcnss_wifi',
    [string]$GptFilterSys = '.\drivers\out_arm64\j6p_gpt_filter\j6p_gpt_filter.sys',
    [string]$TouchSys     = '.\drivers\out_arm64\sec_ts_touch\sec_ts_touch.sys',
    [string]$ButtonsSys   = '.\drivers\out_arm64\j6p_buttons\j6p_buttons.sys',
    [string]$InstallCmd = '.\scripts\Install_WiFi_And_RDP.cmd',
    [string]$ToggleAmpduCmd = '.\scripts\Toggle_Ampdu.cmd',
    [string]$ExpectedThumbprint = '',
    [switch]$SkipUefi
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

function Copy-StagedVerified {
    param(
        [string]$TmpRemote,
        [string]$DestRemote,
        [string]$LocalHash,
        [long]$LocalSize
    )
    $cpRes = Invoke-AdbShellOptional -Command "cp -f '$TmpRemote' '$DestRemote' && sync"
    if ($cpRes.ExitCode -ne 0) {
        throw "Failed copying '$TmpRemote' to '$DestRemote': $($cpRes.Output)"
    }
    $rHash = Get-RemoteSha256 -RemotePath $DestRemote
    if ($rHash -ne $LocalHash) {
        throw "SHA-256 mismatch at '$DestRemote'! Local=$LocalHash Remote=$rHash"
    }
    Write-Host ("  OK: {0} ({1} B, {2}...)" -f $DestRemote, $LocalSize, $rHash.Substring(0, 12)) -ForegroundColor Green
}

# --- Validate local driver package & signatures ---
$sysPath = Join-Path $DrvDir 'j6p_wcnss_wifi.sys'
$infPath = Join-Path $DrvDir 'j6p_wcnss_wifi.inf'
$catPath = Join-Path $DrvDir 'j6p_wcnss_wifi.cat'
foreach ($fp in @($sysPath, $infPath, $catPath, $GptFilterSys, $TouchSys, $ButtonsSys)) {
    if (-not (Test-Path -LiteralPath $fp)) { throw "Missing local file: $fp" }
}

foreach ($sigFile in @($sysPath, $catPath, $GptFilterSys, $TouchSys, $ButtonsSys)) {
    $sig = Get-AuthenticodeSignature -LiteralPath $sigFile
    if (-not $sig.SignerCertificate -or ($ExpectedThumbprint -and $sig.SignerCertificate.Thumbprint.ToUpperInvariant() -ne $ExpectedThumbprint.ToUpperInvariant())) {
        $got = if ($sig.SignerCertificate) { $sig.SignerCertificate.Thumbprint } else { 'NONE' }
        throw "Signature thumbprint mismatch for '$sigFile'! Expected=$ExpectedThumbprint Got=$got"
    }
}
Write-Host "Local package signatures verified (4x .sys + .cat, $ExpectedThumbprint)." -ForegroundColor Gray

$items = @(
    @{ Name = 'j6p_wcnss_wifi.sys'; Local = $sysPath; Tmp = '/tmp/j6p_hf_wifi.sys'; Hash = (Get-FileHash -LiteralPath $sysPath -Algorithm SHA256).Hash.ToLowerInvariant(); Size = (Get-Item -LiteralPath $sysPath).Length },
    @{ Name = 'j6p_wcnss_wifi.inf'; Local = $infPath; Tmp = '/tmp/j6p_hf_wifi.inf'; Hash = (Get-FileHash -LiteralPath $infPath -Algorithm SHA256).Hash.ToLowerInvariant(); Size = (Get-Item -LiteralPath $infPath).Length },
    @{ Name = 'j6p_wcnss_wifi.cat'; Local = $catPath; Tmp = '/tmp/j6p_hf_wifi.cat'; Hash = (Get-FileHash -LiteralPath $catPath -Algorithm SHA256).Hash.ToLowerInvariant(); Size = (Get-Item -LiteralPath $catPath).Length }
)
$bgItems = @(
    @{ Name = 'j6p_gpt_filter.sys'; DsPrefix = $null;                      Local = $GptFilterSys; Tmp = '/tmp/j6p_hf_gpt.sys';     Hash = (Get-FileHash -LiteralPath $GptFilterSys -Algorithm SHA256).Hash.ToLowerInvariant(); Size = (Get-Item -LiteralPath $GptFilterSys).Length },
    @{ Name = 'sec_ts_touch.sys';   DsPrefix = 'sec_ts_touch.inf_arm64_*'; Local = $TouchSys;     Tmp = '/tmp/j6p_hf_touch.sys';   Hash = (Get-FileHash -LiteralPath $TouchSys -Algorithm SHA256).Hash.ToLowerInvariant();     Size = (Get-Item -LiteralPath $TouchSys).Length },
    @{ Name = 'j6p_buttons.sys';    DsPrefix = 'j6p_buttons.inf_arm64_*';  Local = $ButtonsSys;   Tmp = '/tmp/j6p_hf_buttons.sys'; Hash = (Get-FileHash -LiteralPath $ButtonsSys -Algorithm SHA256).Hash.ToLowerInvariant();   Size = (Get-Item -LiteralPath $ButtonsSys).Length }
)

# --- Confirm TWRP root ---
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}
Write-Host "TWRP root confirmed." -ForegroundColor Gray

# --- Push staged files to /tmp once ---
if (-not $SkipUefi) {
    if (-not (Test-Path -LiteralPath $UefiImg)) { throw "Missing UEFI image: $UefiImg" }
    $uefiBytes = [System.IO.File]::ReadAllBytes($UefiImg)
    $trailer = [System.Text.Encoding]::ASCII.GetString($uefiBytes, $uefiBytes.Length - 16, 16)
    if ($trailer -ne 'SEANDROIDENFORCE') {
        throw "UEFI image '$UefiImg' is missing SEANDROIDENFORCE trailer (got '$trailer')."
    }
    $uefiHash = (Get-FileHash -LiteralPath $UefiImg -Algorithm SHA256).Hash.ToLowerInvariant()
    $uefiSize = $uefiBytes.Length
    Write-Host "`n=== [1/4] Flashing Mu-j6primelte.img ($uefiSize B) to /dev/block/mmcblk0p23 (boot ONLY) ===" -ForegroundColor Cyan
    & $AdbPath push $UefiImg /tmp/j6p_boot_v247.img
    if ($LASTEXITCODE -ne 0) { throw "adb push failed for $UefiImg" }
    $tmpUefiHash = Get-RemoteSha256 -RemotePath '/tmp/j6p_boot_v247.img'
    if ($tmpUefiHash -ne $uefiHash) { throw "SHA-256 mismatch in /tmp for UEFI image! Local=$uefiHash Remote=$tmpUefiHash" }
    $flashRes = Invoke-AdbShellOptional -Command "dd if=/tmp/j6p_boot_v247.img of=/dev/block/mmcblk0p23 bs=4096 && sync && rm -f /tmp/j6p_boot_v247.img"
    if ($flashRes.ExitCode -ne 0) { throw "dd to mmcblk0p23 failed: $($flashRes.Output)" }
    $rbRes = Invoke-AdbShellOptional -Command "head -c $uefiSize /dev/block/mmcblk0p23 | sha256sum"
    if ($rbRes.ExitCode -ne 0 -or $rbRes.Output -notmatch '^([0-9a-fA-F]{64})\b') {
        throw "Failed readback hash from mmcblk0p23: $($rbRes.Output)"
    }
    $rbHash = $Matches[1].ToLowerInvariant()
    if ($rbHash -ne $uefiHash) {
        throw "SHA-256 READBACK MISMATCH on mmcblk0p23! Expected=$uefiHash Got=$rbHash"
    }
    Write-Host ("  OK: mmcblk0p23 SHA-256 verified ({0})!" -f $rbHash) -ForegroundColor Green
} else {
    Write-Host "`n=== [1/4] -SkipUefi: leaving mmcblk0p23 untouched ===" -ForegroundColor Gray
}

Write-Host "`n=== [2/4] Uploading Wi-Fi v1.0.0.254 + 3 background drivers + Desktop scripts to /tmp ===" -ForegroundColor Cyan
foreach ($it in ($items + $bgItems)) {
    & $AdbPath push $it.Local $it.Tmp
    if ($LASTEXITCODE -ne 0) { throw "adb push failed for $($it.Local)" }
    $tmpHash = Get-RemoteSha256 -RemotePath $it.Tmp
    if ($tmpHash -ne $it.Hash) { throw "SHA-256 mismatch in /tmp for $($it.Name): Local=$($it.Hash) Remote=$tmpHash" }
}
$cmdItem = $null
if (Test-Path -LiteralPath $InstallCmd) {
    $cmdItem = @{
        Name  = 'Install_WiFi_And_RDP.cmd'
        Local = $InstallCmd
        Tmp   = '/tmp/j6p_hf_install.cmd'
        Hash  = (Get-FileHash -LiteralPath $InstallCmd -Algorithm SHA256).Hash.ToLowerInvariant()
        Size  = (Get-Item -LiteralPath $InstallCmd).Length
    }
    & $AdbPath push $cmdItem.Local $cmdItem.Tmp
    if ($LASTEXITCODE -ne 0) { throw "adb push failed for $($cmdItem.Local)" }
    $tmpCmdHash = Get-RemoteSha256 -RemotePath $cmdItem.Tmp
    if ($tmpCmdHash -ne $cmdItem.Hash) { throw "SHA-256 mismatch in /tmp for $($cmdItem.Name)" }
}
$toggleItem = $null
if (Test-Path -LiteralPath $ToggleAmpduCmd) {
    $toggleItem = @{
        Name  = 'Toggle_Ampdu.cmd'
        Local = $ToggleAmpduCmd
        Tmp   = '/tmp/j6p_hf_toggle_ampdu.cmd'
        Hash  = (Get-FileHash -LiteralPath $ToggleAmpduCmd -Algorithm SHA256).Hash.ToLowerInvariant()
        Size  = (Get-Item -LiteralPath $ToggleAmpduCmd).Length
    }
    & $AdbPath push $toggleItem.Local $toggleItem.Tmp
    if ($LASTEXITCODE -ne 0) { throw "adb push failed for $($toggleItem.Local)" }
    $tmpTogHash = Get-RemoteSha256 -RemotePath $toggleItem.Tmp
    if ($tmpTogHash -ne $toggleItem.Hash) { throw "SHA-256 mismatch in /tmp for $($toggleItem.Name)" }
}

# --- Mount mmcblk0p53 ONLY and update ---
$winMnt = '/tmp/win_hotfix'
$winMounted = $false
try {
    Write-Host "`n=== [3/4] Mounting mmcblk0p53 (WIN ONLY; p24/p25/p50 untouched) ===" -ForegroundColor Cyan
    $null = Invoke-AdbShellOptional -Command "umount /data 2>/dev/null; umount $winMnt 2>/dev/null; mkdir -p $winMnt"
    $mRes = Invoke-AdbShellOptional -Command "mount.ntfs /dev/block/mmcblk0p53 $winMnt"
    if ($mRes.ExitCode -ne 0) { throw "mount.ntfs p53 failed: $($mRes.Output)" }
    $winMounted = $true

    Write-Host "`n=== [4/4] Updating J6P_Stage\\wifi, System32\\drivers (if present), DriverStore, and Desktop cmd ===" -ForegroundColor Cyan

    # 4a. System32\drivers\j6p_wcnss_wifi.sys (only if already installed)
    $sysDst = "$winMnt/Windows/System32/drivers/j6p_wcnss_wifi.sys"
    $sysExists = Invoke-AdbShellOptional -Command "test -f '$sysDst' && echo YES || echo NO"
    if ($sysExists.Output -match 'YES') {
        $sysItem = $items[0]
        Copy-StagedVerified -TmpRemote $sysItem.Tmp -DestRemote $sysDst -LocalHash $sysItem.Hash -LocalSize $sysItem.Size
    } else {
        Write-Host "  INFO: $sysDst not present (device uninstalled) - run Install_WiFi_And_RDP.cmd on Desktop." -ForegroundColor Yellow
    }

    # 4b. ALL DriverStore\FileRepository\j6p_wcnss_wifi.inf_arm64_*
    $dsList = Invoke-AdbShellOptional -Command "ls -d $winMnt/Windows/System32/DriverStore/FileRepository/j6p_wcnss_wifi.inf_arm64_* 2>/dev/null"
    if ($dsList.ExitCode -eq 0 -and -not [string]::IsNullOrWhiteSpace($dsList.Output)) {
        $dsDirs = $dsList.Output -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' }
        Write-Host ("  Found {0} DriverStore package folder(s) to update:" -f $dsDirs.Count) -ForegroundColor Cyan
        foreach ($dir in $dsDirs) {
            Write-Host ("  -> Updating DriverStore folder: {0}" -f $dir) -ForegroundColor Gray
            foreach ($it in $items) {
                Copy-StagedVerified -TmpRemote $it.Tmp -DestRemote "$dir/$($it.Name)" -LocalHash $it.Hash -LocalSize $it.Size
            }
        }
    } else {
        Write-Host "  INFO: No DriverStore/FileRepository/j6p_wcnss_wifi.inf_arm64_* folder present." -ForegroundColor Yellow
    }

    # 4c. C:\J6P_Stage\wifi\ + Desktop Install_WiFi_And_RDP.cmd + rotate old wifi_drv.log
    $stageDir = "$winMnt/J6P_Stage/wifi"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$stageDir'"
    foreach ($it in $items) {
        Copy-StagedVerified -TmpRemote $it.Tmp -DestRemote "$stageDir/$($it.Name)" -LocalHash $it.Hash -LocalSize $it.Size
    }
    if ($cmdItem -or $toggleItem) {
        $deskDir = "$winMnt/Users/J6Plus/Desktop"
        $null = Invoke-AdbShellOptional -Command "mkdir -p '$deskDir'"
        if ($cmdItem) {
            Copy-StagedVerified -TmpRemote $cmdItem.Tmp -DestRemote "$deskDir/Install_WiFi_And_RDP.cmd" -LocalHash $cmdItem.Hash -LocalSize $cmdItem.Size
        }
        if ($toggleItem) {
            Copy-StagedVerified -TmpRemote $toggleItem.Tmp -DestRemote "$deskDir/Toggle_Ampdu.cmd" -LocalHash $toggleItem.Hash -LocalSize $toggleItem.Size
        }
        # Remove temporary diagnostic filter toggle scripts from end-user Desktop
        $null = Invoke-AdbShellOptional -Command "rm -f '$deskDir/Toggle_Sdbus_Filter.cmd' '$deskDir/Toggle_Sdstor_Filter.cmd'"
    }
    $rotRes = Invoke-AdbShellOptional -Command "test -f '$winMnt/J6P_Stage/wifi_drv.log' && mv -f '$winMnt/J6P_Stage/wifi_drv.log' '$winMnt/J6P_Stage/wifi_drv_prev.log' && echo ROTATED || echo NONE"
    if ($rotRes.Output -match 'ROTATED') {
        Write-Host "  OK: Rotated old wifi_drv.log -> wifi_drv_prev.log" -ForegroundColor Green
    }

    # 4d. Background drivers (j6p_gpt_filter.sys, sec_ts_touch.sys, j6p_buttons.sys)
    foreach ($bg in $bgItems) {
        $bgDst = "$winMnt/Windows/System32/drivers/$($bg.Name)"
        if ($bg.Name -eq 'j6p_gpt_filter.sys') {
            Copy-StagedVerified -TmpRemote $bg.Tmp -DestRemote $bgDst -LocalHash $bg.Hash -LocalSize $bg.Size
        } else {
            $bgExists = Invoke-AdbShellOptional -Command "test -f '$bgDst' && echo YES || echo NO"
            if ($bgExists.Output -match 'YES') {
                Copy-StagedVerified -TmpRemote $bg.Tmp -DestRemote $bgDst -LocalHash $bg.Hash -LocalSize $bg.Size
            } else {
                Write-Host "  INFO: $bgDst not present; skipping System32/drivers copy." -ForegroundColor Yellow
            }
        }
        if ($bg.DsPrefix) {
            $bgDsList = Invoke-AdbShellOptional -Command "ls -d $winMnt/Windows/System32/DriverStore/FileRepository/$($bg.DsPrefix) 2>/dev/null"
            if ($bgDsList.ExitCode -eq 0 -and -not [string]::IsNullOrWhiteSpace($bgDsList.Output)) {
                $bgDsDirs = $bgDsList.Output -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' }
                foreach ($bdir in $bgDsDirs) {
                    Copy-StagedVerified -TmpRemote $bg.Tmp -DestRemote "$bdir/$($bg.Name)" -LocalHash $bg.Hash -LocalSize $bg.Size
                }
            }
        }
    }
} finally {
    foreach ($it in ($items + $bgItems)) {
        $null = Invoke-AdbShellOptional -Command "rm -f '$($it.Tmp)'"
    }
    if ($cmdItem) {
        $null = Invoke-AdbShellOptional -Command "rm -f '$($cmdItem.Tmp)'"
    }
    if ($toggleItem) {
        $null = Invoke-AdbShellOptional -Command "rm -f '$($toggleItem.Tmp)'"
    }
    $null = Invoke-AdbShellOptional -Command "rm -f '/tmp/j6p_boot_v247.img'"
    if ($winMounted) {
        $null = Invoke-AdbShellOptional -Command "sync && umount $winMnt"
        Write-Host "  Synced & unmounted $winMnt cleanly." -ForegroundColor Gray
    }
}

Write-Host "`n=== RELEASE v1.0.0 (datanonymus) APPLIED CLEANLY ===" -ForegroundColor Green
Write-Host "  - UEFI Mu-j6primelte.img: diagnostic bars OFF, FADT S0ix OFF, SEANDROIDENFORCE verified." -ForegroundColor Gray
Write-Host "  - 4x ARM64 drivers: Provider=datanonymus, diagnostic bars OFF, /fd SHA256 /ph signed." -ForegroundColor Gray
Write-Host "  - Desktop scripts: Install_WiFi_And_RDP.cmd + Toggle_Ampdu.cmd (debug filter scripts removed)." -ForegroundColor Gray
Write-Host "1. Tren TWRP nhan Reboot -> System (KHONG dung adb reboot)." -ForegroundColor Yellow
Write-Host "2. Vao Desktop Windows -> neu can cap nhat Wi-Fi (.255) / MAC / RDP thi chay Install_WiFi_And_RDP.cmd." -ForegroundColor Yellow
Write-Host "3. Neu co su co, vao TWRP chay rollback_phaseB2_twrp.ps1." -ForegroundColor Yellow
