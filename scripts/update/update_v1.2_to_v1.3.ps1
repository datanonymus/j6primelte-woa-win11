<#
.SYNOPSIS
    Fast TWRP upgrade from v1.2.0 to v1.3.0 on Samsung Galaxy J6+ (SM-J610F / j6primelte, 32 GB & 64 GB).
.DESCRIPTION
    1) Flashes out\Mu-j6primelte.img (v1.3.0 UEFI: 32/64 GB GPT overlay + ADSP PIL live handoff)
       to boot (by-name/boot, fallback mmcblk0p23) with SHA-256 readback verification.
    2) Mounts modem (mmcblk0p44, fallback apnhlos) RO and copies adsp.mdt + adsp.b* directly on-device
       into ESP \EFI\j6p_fw\adsp\ and creates adsp_live.flag (verifies file count & non-zero sizes).
    3) Mounts Windows NTFS RW, stages j6p_cajon_audio.{sys,inf,cat} + WoATestSign.cer into
       C:\J6P_Install\v1.3.0_audio\, and places a UAC-elevating Desktop installer
       Install_J6P_Audio_v1.3.0.cmd (CRLF) on the Public Desktop.
#>
[CmdletBinding()]
param(
    [string]$AdbPath = 'adb',
    [string]$UefiImg = '',
    [string]$DriversDir = '',
    [string]$CertPath = ''
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($UefiImg))    { $UefiImg    = Join-Path $RepoRoot 'out\Mu-j6primelte.img' }
if ([string]::IsNullOrWhiteSpace($DriversDir)) { $DriversDir = Join-Path $RepoRoot 'drivers\out_arm64' }
if ([string]::IsNullOrWhiteSpace($CertPath))   { $CertPath   = Join-Path $DriversDir 'WoATestSign.cer' }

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
    $tmpRemote = '/tmp/j6p_u13_' + [System.IO.Path]::GetFileName($LocalPath)
    & $AdbPath push $LocalPath $tmpRemote
    if ($LASTEXITCODE -ne 0) { throw "adb push failed: $LocalPath" }
    $cpRes = Invoke-AdbShellOptional -Command "cp -f '$tmpRemote' '$RemotePath' && sync && rm -f '$tmpRemote'"
    if ($cpRes.ExitCode -ne 0) { throw "Failed copying to ${RemotePath}: $($cpRes.Output)" }
    $rHash = Get-RemoteSha256 -RemotePath $RemotePath
    if ($rHash -ne $localHash) { throw "SHA-256 mismatch at $RemotePath! Local=$localHash Remote=$rHash" }
    Write-Host ("  OK: {0} ({1} B, {2}...)" -f $RemotePath, $sz, $rHash.Substring(0, 12)) -ForegroundColor Green
}

# --- Validate local inputs & Authenticode signatures ---
$audioDir = Join-Path $DriversDir 'j6p_cajon_audio'
$audioFiles = @(
    (Join-Path $audioDir 'j6p_cajon_audio.sys'),
    (Join-Path $audioDir 'j6p_cajon_audio.inf'),
    (Join-Path $audioDir 'j6p_cajon_audio.cat')
)
foreach ($f in (@($UefiImg, $CertPath) + $audioFiles)) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing required file: $f" }
}

$imgBytes = [System.IO.File]::ReadAllBytes($UefiImg)
if ($imgBytes.Length -lt 16) { throw "UEFI image is unexpectedly small ($($imgBytes.Length) B)." }
$trailer = [System.Text.Encoding]::ASCII.GetString($imgBytes, $imgBytes.Length - 16, 16)
if ($trailer -cne 'SEANDROIDENFORCE') { throw "UEFI image missing SEANDROIDENFORCE trailer (got '$trailer')." }
$uefiHash = (Get-FileHash -LiteralPath $UefiImg -Algorithm SHA256).Hash.ToLowerInvariant()
$uefiSize = $imgBytes.Length

$cerObj = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 $CertPath
$expectedThumb = $cerObj.Thumbprint.ToUpperInvariant()
foreach ($sf in @((Join-Path $audioDir 'j6p_cajon_audio.sys'), (Join-Path $audioDir 'j6p_cajon_audio.cat'))) {
    $sig = Get-AuthenticodeSignature -LiteralPath $sf
    if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint.ToUpperInvariant() -ne $expectedThumb) {
        throw "Authenticode signature mismatch on $sf (expected $expectedThumb)."
    }
}
Write-Host "Local v1.3.0 files and signatures verified (Thumbprint=$expectedThumb)." -ForegroundColor Gray

# --- TWRP root & j6primelte pre-flight check ---
$idRes = Invoke-AdbShellOptional -Command 'id'
if ($idRes.ExitCode -ne 0 -or $idRes.Output -notmatch 'uid=0\(root\)') {
    throw "Device not ready in TWRP root shell. Output: $($idRes.Output)"
}

$devProps = Invoke-AdbShellOptional -Command 'getprop ro.product.device; getprop ro.build.product; getprop ro.product.name'
$bootNode  = Resolve-BlockNode -Name 'boot'     -Fallback '/dev/block/mmcblk0p23'
$modemNode = Resolve-BlockNode -Name 'modem'    -Fallback '/dev/block/mmcblk0p44'
$apnNode   = Resolve-BlockNode -Name 'apnhlos'  -Fallback '/dev/block/mmcblk0p45'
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
    & $AdbPath push $UefiImg /tmp/j6p_u13_boot.img
    if ($LASTEXITCODE -ne 0) { throw "adb push Mu-j6primelte.img failed" }
    $ddRes = Invoke-AdbShellOptional -Command "dd if=/tmp/j6p_u13_boot.img of='$bootNode' bs=1048576 && sync"
    if ($ddRes.ExitCode -ne 0) { throw "dd $bootNode failed: $($ddRes.Output)" }
    $rb = Invoke-AdbShellOptional -Command "dd if='$bootNode' bs=$uefiSize count=1 2>/dev/null | sha256sum"
    if ($rb.Output -notmatch '^([0-9a-fA-F]{64})\b') { throw "Readback hash failed on ${bootNode}: $($rb.Output)" }
    $bootHash = $Matches[1].ToLowerInvariant()
    if ($bootHash -ne $uefiHash) { throw "SHA-256 mismatch on $bootNode! Expected=$uefiHash Got=$bootHash" }
    Write-Host "  OK: $bootNode SHA-256 verified ($bootHash)" -ForegroundColor Green
} finally {
    $null = Invoke-AdbShellOptional -Command 'rm -f /tmp/j6p_u13_boot.img'
}

# --- [2/3] Copy ADSP firmware directly from modem (RO, fallback apnhlos) to ESP ---
Write-Host "`n=== [2/3] Copying ADSP firmware from modem ($modemNode, RO) to ESP ($espNode) ===" -ForegroundColor Cyan
$mdmMnt = '/tmp/j6p_mdm_ro'
$apnMnt = '/tmp/j6p_apn_ro'
$espMnt = '/tmp/j6p_esp_rw'
$mdmMounted = $false
$apnMounted = $false
$espMounted = $false
try {
    $null = Invoke-AdbShellOptional -Command "umount /cache 2>/dev/null; umount $mdmMnt 2>/dev/null; umount $apnMnt 2>/dev/null; umount $espMnt 2>/dev/null; mkdir -p $mdmMnt $apnMnt $espMnt"
    $adspBase = ''
    $mMdm = Invoke-AdbShellOptional -Command "mount -t vfat -o ro '$modemNode' $mdmMnt"
    if ($mMdm.ExitCode -ne 0) { $mMdm = Invoke-AdbShellOptional -Command "mount -o ro '$modemNode' $mdmMnt" }
    if ($mMdm.ExitCode -eq 0) {
        $mdmMounted = $true
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$mdmMnt/image/adsp.mdt' ]; then echo '$mdmMnt/image'; elif [ -f '$mdmMnt/adsp.mdt' ]; then echo '$mdmMnt'; else echo ''; fi"
        $found = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
        if (-not [string]::IsNullOrWhiteSpace($found)) {
            $adspBase = $found
            Write-Host "  Found ADSP firmware on modem: $adspBase" -ForegroundColor Gray
        }
    } else {
        Write-Warning "Could not mount modem ($modemNode) RO: $($mMdm.Output)"
    }

    if ([string]::IsNullOrWhiteSpace($adspBase)) {
        Write-Host "  adsp.mdt not found on modem; falling back to apnhlos ($apnNode, RO)..." -ForegroundColor Yellow
        $mApn = Invoke-AdbShellOptional -Command "mount -t vfat -o ro '$apnNode' $apnMnt"
        if ($mApn.ExitCode -ne 0) { $mApn = Invoke-AdbShellOptional -Command "mount -o ro '$apnNode' $apnMnt" }
        if ($mApn.ExitCode -ne 0) { throw "Failed to mount apnhlos ($apnNode) RO: $($mApn.Output)" }
        $apnMounted = $true
        $chk = Invoke-AdbShellOptional -Command "if [ -f '$apnMnt/image/adsp.mdt' ]; then echo '$apnMnt/image'; elif [ -f '$apnMnt/adsp.mdt' ]; then echo '$apnMnt'; else echo ''; fi"
        $found = (($chk.Output -split "`r?`n") | Select-Object -First 1).Trim()
        if ([string]::IsNullOrWhiteSpace($found)) {
            throw "Could not locate adsp.mdt on modem ($modemNode) or apnhlos ($apnNode)."
        }
        $adspBase = $found
        Write-Host "  Found ADSP firmware on apnhlos: $adspBase" -ForegroundColor Gray
    }

    $mEsp = Invoke-AdbShellOptional -Command "mount -t vfat '$espNode' $espMnt"
    if ($mEsp.ExitCode -ne 0) { throw "Failed to mount ESP ($espNode) RW: $($mEsp.Output)" }
    $espMounted = $true

    $dstAdsp = "$espMnt/EFI/j6p_fw/adsp"
    $copyRes = Invoke-AdbShellOptional -Command "mkdir -p '$dstAdsp' && rm -f '$dstAdsp'/adsp.mdt '$dstAdsp'/adsp.b* && cp -f '$adspBase'/adsp.mdt '$adspBase'/adsp.b* '$dstAdsp/' && echo J6P-ADSP-LIVE > '$dstAdsp/adsp_live.flag' && rm -f '$espMnt/mu_uefi.log' && sync"
    if ($copyRes.ExitCode -ne 0) { throw "Failed copying ADSP blobs to ESP: $($copyRes.Output)" }

    $verifyRes = Invoke-AdbShellOptional -Command "srcN=`$(ls -1 '$adspBase'/adsp.mdt '$adspBase'/adsp.b* 2>/dev/null | wc -l); dstN=`$(ls -1 '$dstAdsp'/adsp.mdt '$dstAdsp'/adsp.b* 2>/dev/null | wc -l); zeroN=`$(find '$dstAdsp' -maxdepth 1 \( -name 'adsp.mdt' -o -name 'adsp.b*' \) -size 0 2>/dev/null | wc -l); echo SRC=`$srcN DST=`$dstN ZERO=`$zeroN"
    if ($verifyRes.Output -notmatch 'SRC=(\d+)\s+DST=(\d+)\s+ZERO=(\d+)') {
        throw "Could not verify ADSP copy on ESP: $($verifyRes.Output)"
    }
    $srcN = [int]$Matches[1]; $dstN = [int]$Matches[2]; $zeroN = [int]$Matches[3]
    if ($srcN -lt 2 -or $dstN -ne $srcN -or $zeroN -ne 0) {
        throw "ADSP firmware verification failed on ESP (SRC=$srcN DST=$dstN ZERO=$zeroN)."
    }
    Write-Host "  OK: Verified $dstN ADSP firmware files (> 0 B) + adsp_live.flag on ESP." -ForegroundColor Green
} finally {
    if ($espMounted) { $null = Invoke-AdbShellOptional -Command "sync && umount $espMnt" }
    if ($apnMounted) { $null = Invoke-AdbShellOptional -Command "umount $apnMnt" }
    if ($mdmMounted) { $null = Invoke-AdbShellOptional -Command "umount $mdmMnt" }
}

# --- [3/3] Mount Windows NTFS RW & stage Audio driver + Desktop installer ---
Write-Host "`n=== [3/3] Staging j6p_cajon_audio v1.3.0.0 onto Windows ($winNode) ===" -ForegroundColor Cyan
$winMnt = '/tmp/j6p_win_u13'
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

    $stageDir = "$winMnt/J6P_Install/v1.3.0_audio"
    $pubDesk  = "$winMnt/Users/Public/Desktop"
    $null = Invoke-AdbShellOptional -Command "mkdir -p '$stageDir' '$pubDesk'"

    foreach ($fp in $audioFiles) {
        Push-VerifiedFile -LocalPath $fp -RemotePath "$stageDir/$([System.IO.Path]::GetFileName($fp))"
    }
    Push-VerifiedFile -LocalPath $CertPath -RemotePath "$stageDir/WoATestSign.cer"

    $cmdLines = @(
        '@echo off',
        'setlocal EnableExtensions',
        'title Galaxy J6+ Speaker Audio v1.3.0 Installer',
        '',
        ':: Auto-elevate to Administrator',
        'net session >nul 2>&1',
        'if %errorlevel% neq 0 (',
        '    echo Requesting Administrator privileges...',
        '    powershell -NoProfile -Command "Start-Process -FilePath ''%~f0'' -Verb RunAs"',
        '    exit /b',
        ')',
        '',
        'set "PKG=C:\J6P_Install\v1.3.0_audio"',
        'set "LOG=%PKG%\install.log"',
        'set "FAILED=0"',
        '',
        'echo ================================================================ > "%LOG%"',
        'echo  Galaxy J6+ Cajon Speaker Audio v1.3.0 Install (%DATE% %TIME%) >> "%LOG%"',
        'echo ================================================================ >> "%LOG%"',
        '',
        'echo [1/4] Importing WoATestSign.cer into Root and TrustedPublisher...',
        'certutil -addstore -f Root "%PKG%\WoATestSign.cer" >> "%LOG%" 2>&1',
        'if errorlevel 1 set "FAILED=1"',
        'certutil -addstore -f TrustedPublisher "%PKG%\WoATestSign.cer" >> "%LOG%" 2>&1',
        'if errorlevel 1 set "FAILED=1"',
        '',
        'echo [2/4] Installing j6p_cajon_audio.inf via pnputil...',
        'pnputil /add-driver "%PKG%\j6p_cajon_audio.inf" /install >> "%LOG%" 2>&1',
        'set "RC=%ERRORLEVEL%"',
        'echo pnputil exit code: %RC% >> "%LOG%"',
        'if "%RC%"=="0" (',
        '    echo   OK: j6p_cajon_audio.inf installed ^(RC=%RC%^)',
        ') else if "%RC%"=="3010" (',
        '    echo   OK: j6p_cajon_audio.inf installed; reboot required ^(RC=%RC%^)',
        ') else if "%RC%"=="259" (',
        '    echo   OK: j6p_cajon_audio.inf already up to date ^(RC=%RC%^)',
        ') else (',
        '    echo   ERROR: pnputil returned RC=%RC%',
        '    set "FAILED=1"',
        ')',
        'pnputil /scan-devices >> "%LOG%" 2>&1',
        'timeout /t 2 /nobreak >nul',
        '',
        'echo [3/4] Checking ACPI\J6PA0001\0 status...',
        'pnputil /enum-devices /instanceid "ACPI\J6PA0001\0" /properties >> "%LOG%" 2>&1',
        'pnputil /enum-devices /instanceid "ACPI\J6PA0001\0"',
        '',
        'if "%FAILED%"=="0" (',
        '    echo.',
        '    echo [4/4] SUCCESS! Galaxy J6+ Speaker Audio v1.3.0 installed.',
        '    echo Log saved to: %LOG%',
        '    echo Please REBOOT Windows to ensure audio services initialize cleanly.',
        '    pause',
        '    (goto) 2>nul & del "%~f0"',
        ') else (',
        '    echo.',
        '    echo [4/4] WARNING: One or more steps reported an error. Check %LOG%.',
        '    start "" notepad.exe "%LOG%"',
        '    pause',
        '    exit /b 1',
        ')'
    )
    [System.IO.File]::WriteAllText($tmpCmdLocal, ($cmdLines -join "`r`n") + "`r`n", [System.Text.Encoding]::ASCII)
    Push-VerifiedFile -LocalPath $tmpCmdLocal -RemotePath "$pubDesk/Install_J6P_Audio_v1.3.0.cmd"
} finally {
    Remove-Item -LiteralPath $tmpCmdLocal -Force -ErrorAction SilentlyContinue
    if ($winMounted) {
        $null = Invoke-AdbShellOptional -Command "sync && umount $winMnt"
        Write-Host "  Synced and unmounted $winMnt cleanly." -ForegroundColor Gray
    }
}

Write-Host "`n=== v1.2.0 -> v1.3.0 UPGRADE STAGED CLEANLY ===" -ForegroundColor Green
Write-Host "1. In TWRP, tap Reboot -> System (do NOT run 'adb reboot')." -ForegroundColor Yellow
Write-Host "2. On the Windows Desktop, run Install_J6P_Audio_v1.3.0.cmd (it auto-elevates)." -ForegroundColor Yellow
Write-Host "3. Reboot Windows once after installation finishes." -ForegroundColor Yellow
