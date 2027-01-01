#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Deploys Windows 11 ARM64 (21H2-23H2, <= 22631.x, Pro Index 6; NO 24H2) offline to Galaxy J6+
    (SM-J610F / j6primelte, 3/32 GB & 4/64 GB) with all 7 signed ARM64 drivers,
    unattend.xml, test-signing cert in ROOT + TrustedPublisher, Pagefile,
    Minidump, and native GPT BCD flags.

.DESCRIPTION
    Supports two modes (because user has NO USB OTG cable):
      -Mode VHD (default, recommended):
          Builds a fixed VHD on PC, stamps the EXACT Disk GUID + ESP/WIN
          Partition GUIDs from j6plus_guids.txt (both primary & backup GPT
          headers + CRC32) to prevent BCD error 0xc000000e, runs DISM + offline
          registry + bcdboot on PC, then streams GZip-compressed raw slices to
          /dev/block/mmcblk0p50 (ESP) and p53 (WIN) via adb forward + nc + gunzip + dd.
      -Mode UMS:
          Targets already-mounted TWRP USB Mass Storage drive letters directly.
#>
[CmdletBinding()]
param(
    [ValidateSet("VHD", "UMS")]
    [string]$Mode = "VHD",

    [string]$EsdPath = ".\22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd",
    [int]$ImageIndex = 6,
    [string]$GuidsFile = ".\out\j6plus_guids.txt",
    [string]$VhdPath = ".\out\j6plus_deploy.vhd",
    [string]$DriversDir = ".\drivers\out_arm64",
    [string]$CertPath = ".\drivers\out_arm64\WoATestSign.cer",
    [string]$UnattendPath = ".\windows\unattend.xml",
    [string]$PatchScript = ".\scripts\install\patch_vhd_guids.py",
    [string]$AdbPath = "",
    [string]$EspLetter = "S",
    [string]$WinLetter = "W",
    [switch]$ResumeVhd,
    [switch]$SkipFlash,
    [switch]$FlashOnly
)

$ErrorActionPreference = 'Stop'

function Resolve-FullPath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return $Path }
    if ([System.IO.Path]::IsPathRooted($Path)) { return [System.IO.Path]::GetFullPath($Path) }
    return [System.IO.Path]::GetFullPath((Join-Path $PWD.ProviderPath $Path))
}

$EsdPath      = Resolve-FullPath $EsdPath
$GuidsFile    = Resolve-FullPath $GuidsFile
$VhdPath      = Resolve-FullPath $VhdPath
$DriversDir   = Resolve-FullPath $DriversDir
$CertPath     = Resolve-FullPath $CertPath
$UnattendPath = Resolve-FullPath $UnattendPath
$PatchScript  = Resolve-FullPath $PatchScript

# Ensure single bare drive letter (e.g. "S", "W")
$EspLetter = $EspLetter.TrimEnd(':', '\').ToUpperInvariant()
$WinLetter = $WinLetter.TrimEnd(':', '\').ToUpperInvariant()

function Resolve-Adb {
    param([string]$Hint)
    if ($Hint -and (Test-Path $Hint)) { return $Hint }
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $candidates = @(
        "adb",
        "D:\platform-tools\adb.exe",
        "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
    )
    foreach ($c in $candidates) { if (Test-Path $c) { return $c } }
    throw "adb.exe not found. Pass -AdbPath explicitly."
}

function Resolve-Python {
    foreach ($c in @("python", "python3", "py")) {
        $cmd = Get-Command $c -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
    }
    throw "Python 3 not found in PATH (needed for patch_vhd_guids.py)."
}

function Unload-OfflineHive {
    param([string]$HiveName)
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & reg query $HiveName 2>$null | Out-Null
    $loaded = ($LASTEXITCODE -eq 0)
    $ErrorActionPreference = $prev
    if (-not $loaded) { return }

    for ($i = 1; $i -le 5; $i++) {
        [gc]::Collect()
        [gc]::WaitForPendingFinalizers()
        Start-Sleep -Milliseconds 400
        $ErrorActionPreference = 'Continue'
        $out = & reg unload $HiveName 2>&1
        $code = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($code -eq 0) {
            Write-Host "  Unloaded $HiveName cleanly."
            return
        }
        Write-Host "  Retry $i/5 unloading $HiveName ($($out -join ' '))..." -ForegroundColor Yellow
        Start-Sleep -Milliseconds 600
    }
    throw "Failed to unload offline hive $HiveName after 5 attempts. Close any tools inspecting $HiveName and re-run."
}

function Set-OfflineRegValue {
    param(
        [string]$SubKeyPath,
        [string]$Name,
        [object]$Value,
        [Microsoft.Win32.RegistryValueKind]$Kind
    )
    $key = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey($SubKeyPath, $true)
    try {
        if (-not $key) { throw "Could not open/create HKLM\$SubKeyPath" }
        $key.SetValue($Name, $Value, $Kind)
        $key.Flush()
    } finally {
        if ($key) {
            $key.Close()
            $key.Dispose()
        }
    }
}

function Get-OfflineRegValue {
    param([string]$SubKeyPath, [string]$Name)
    $key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($SubKeyPath, $false)
    try {
        if (-not $key) { return $null }
        return $key.GetValue($Name, $null)
    } finally {
        if ($key) {
            $key.Close()
            $key.Dispose()
        }
    }
}

function Read-KvFile {
    param([string]$Path)
    if (-not (Test-Path $Path)) { throw "File not found: $Path" }
    $map = @{}
    foreach ($line in Get-Content $Path) {
        if ($line -match "^\s*([A-Z0-9_]+)\s*=\s*(.+?)\s*$") {
            $map[$Matches[1]] = $Matches[2]
        }
    }
    return $map
}

function Ensure-GuidsFile {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path) { return }
    $dir = Split-Path -Parent $Path
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $defaults = @(
        "DISK_GUID=98101B32-BBE2-4BF2-A06E-2BB33D000C20"
        "ESP_PART=mmcblk0p50"
        "ESP_GUID=00000032-0000-0000-0000-000000000000"
        "ESP_START_LBA=8814592"
        "ESP_END_LBA=9428991"
        "WIN_PART=mmcblk0p53"
        "WIN_GUID=00000035-0000-0000-0000-000000000000"
        "WIN_START_LBA=9674752"
        "WIN_END_LBA=61071319"
    )
    $defaults | Set-Content -LiteralPath $Path -Encoding ASCII
    Write-Host "  Created default stock J6+ GUIDs file: $Path" -ForegroundColor Yellow
}

function Invoke-Diskpart {
    param([string[]]$Lines)
    $tmp = [System.IO.Path]::GetTempFileName()
    try {
        $Lines | Set-Content -Path $tmp -Encoding ASCII
        $out = & diskpart /s $tmp 2>&1
        $code = $LASTEXITCODE
        $out | ForEach-Object { Write-Host "  $_" }
        if ($code -ne 0) { throw "diskpart failed with exit code $code" }
    } finally {
        Remove-Item -Path $tmp -Force -ErrorAction SilentlyContinue
    }
}

function Build-CertRegistryBlob {
    <#
      Builds a Windows CryptoAPI serialized certificate store Blob containing:
        - CERT_SHA1_HASH_PROP_ID (3)
        - CERT_MD5_HASH_PROP_ID  (4)
        - CERT_CERT_PROP_ID      (32)
      Each entry format: [uint32 PropId][uint32 Reserved=1][uint32 DataLen][byte[] Data]
    #>
    param([string]$CerFile)
    $derBytes = [System.IO.File]::ReadAllBytes($CerFile)
    $sha1Alg = [System.Security.Cryptography.SHA1]::Create()
    $md5Alg  = [System.Security.Cryptography.MD5]::Create()
    try {
        $sha1 = $sha1Alg.ComputeHash($derBytes)
        $md5  = $md5Alg.ComputeHash($derBytes)
    } finally {
        $sha1Alg.Dispose()
        $md5Alg.Dispose()
    }
    $thumbprint = ([System.BitConverter]::ToString($sha1)).Replace("-", "").ToUpperInvariant()

    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter($ms)
    try {
        foreach ($entry in @(
            @{ Id = [uint32]3;  Data = $sha1 },
            @{ Id = [uint32]4;  Data = $md5 },
            @{ Id = [uint32]32; Data = $derBytes }
        )) {
            $bw.Write([uint32]$entry.Id)
            $bw.Write([uint32]1)
            $bw.Write([uint32]$entry.Data.Length)
            $bw.Write([byte[]]$entry.Data)
        }
        $bw.Flush()
        return [pscustomobject]@{
            Thumbprint = $thumbprint
            Blob       = $ms.ToArray()
        }
    } finally {
        $bw.Dispose()
        $ms.Dispose()
    }
}

function Get-TwrpDdWritePos {
    param(
        [string]$Adb,
        [string]$TargetBlockDev
    )
    $probe = "exec 2>/dev/null; for d in /proc/[0-9]*; do [ -r `$d/cmdline ] || continue; case `$(tr '\0' ' ' < `$d/cmdline) in *of=${TargetBlockDev}*) for f in `$d/fd/*; do case `$(readlink `$f) in ${TargetBlockDev}) grep '^pos:' `$d/fdinfo/`${f##*/}; exit 0;; esac; done;; esac; done; true"
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = (& $Adb shell $probe 2>&1) -join "`n"
    } finally {
        $ErrorActionPreference = $prevEap
    }
    if ($out -match 'pos:\s*(\d+)') {
        return [int64]$Matches[1]
    }
    return [int64]-1
}

function Stream-SliceToDevice {
    param(
        [string]$Adb,
        [string]$SourceFile,
        [int64]$ByteOffset,
        [int64]$ByteLength,
        [string]$TargetBlockDev,
        [int]$Port = 5555
    )
    Write-Host "`nStreaming $TargetBlockDev ($([math]::Round($ByteLength / 1MB, 1)) MiB raw, gzip compressed)..." -ForegroundColor Cyan
    & $Adb forward "tcp:$Port" "tcp:$Port" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "adb forward failed" }

    & $Adb shell "killall nc 2>/dev/null; true" | Out-Null
    $remoteCmd = "nc -l -p $Port -s 127.0.0.1 sh -c 'gunzip | dd of=$TargetBlockDev bs=1048576 && sync' 2>&1"
    $job = Start-Job -ScriptBlock {
        param($adbExe, $cmd)
        $out = & $adbExe shell $cmd 2>&1
        return [pscustomobject]@{ Code = $LASTEXITCODE; Out = ($out -join "`n") }
    } -ArgumentList $Adb, $remoteCmd

    Start-Sleep -Seconds 2
    $client = $null
    $netStream = $null
    $fs = $null
    $gz = $null
    try {
        $client = New-Object System.Net.Sockets.TcpClient
        $client.NoDelay = $true
        $client.SendBufferSize = 65536
        $connected = $false
        for ($i = 0; $i -lt 10; $i++) {
            try {
                $client.Connect("127.0.0.1", $Port)
                $connected = $true
                break
            } catch {
                Start-Sleep -Milliseconds 500
            }
        }
        if (-not $connected) { throw "Could not connect to TWRP nc listener on 127.0.0.1:$Port" }

        $netStream = $client.GetStream()
        $gz = New-Object System.IO.Compression.GZipStream($netStream, [System.IO.Compression.CompressionLevel]::Fastest, $true)
        $fs = [System.IO.File]::Open($SourceFile, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::Read)
        [void]$fs.Seek($ByteOffset, [System.IO.SeekOrigin]::Begin)

        $buf = New-Object byte[] (1MB)
        [int64]$remaining = $ByteLength
        [int64]$sentRaw = 0
        $lastPct = -1

        while ($remaining -gt 0) {
            $toRead = [int][Math]::Min([int64]$buf.Length, [int64]$remaining)
            $read = $fs.Read($buf, 0, $toRead)
            if ($read -le 0) { throw "Unexpected EOF reading $SourceFile" }
            $gz.Write($buf, 0, $read)
            $remaining -= $read
            $sentRaw += $read
            $pct = [int](($sentRaw * 100) / $ByteLength)
            if ($pct -ge $lastPct + 5 -or $remaining -eq 0) {
                Write-Host ("  {0,3}% ({1:N1} / {2:N1} MiB)" -f $pct, ($sentRaw / 1MB), ($ByteLength / 1MB))
                $lastPct = $pct
            }
        }
        $gz.Flush()
        $gz.Dispose()
        $gz = $null
        $netStream.Flush()

        # Drain-before-FIN: wait until TWRP dd actually writes queued compressed bytes
        # (prevents adb forward A_CLSE from truncating the gzip trailer under eMMC backpressure).
        [int64]$nearEndThreshold = [Math]::Max([int64]0, $ByteLength - 4MB)
        [int64]$lastPos = -1
        [int64]$lastLogPos = -64MB
        $stablePolls = 0
        $missPolls = 0
        $drainDeadline = (Get-Date).AddSeconds(900)
        while ((Get-Date) -lt $drainDeadline) {
            if ($job.State -ne 'Running') { break }
            $pos = Get-TwrpDdWritePos -Adb $Adb -TargetBlockDev $TargetBlockDev
            if ($pos -ge 0) {
                $missPolls = 0
                if ($pos -ge $ByteLength) {
                    Write-Host ("  Draining eMMC write buffer: {0:N1} / {1:N1} MiB" -f ($pos / 1MB), ($ByteLength / 1MB))
                    break
                }
                if ($pos -eq $lastPos) {
                    $stablePolls++
                } else {
                    $stablePolls = 0
                    $lastPos = $pos
                }
                if (($pos - $lastLogPos) -ge 64MB -or $lastLogPos -lt 0) {
                    Write-Host ("  Draining eMMC write buffer: {0:N1} / {1:N1} MiB..." -f ($pos / 1MB), ($ByteLength / 1MB))
                    $lastLogPos = $pos
                }
                if ($pos -ge $nearEndThreshold -and $stablePolls -ge 3) {
                    Write-Host ("  Draining eMMC write buffer: {0:N1} / {1:N1} MiB (awaiting gunzip EOF)" -f ($pos / 1MB), ($ByteLength / 1MB))
                    break
                }
            } else {
                $missPolls++
                if ($missPolls -ge 3) { break }
            }
            Start-Sleep -Seconds 1
        }

        # Half-close (TCP FIN) cleanly only after the queue has drained, then wait for TWRP to finish
        $client.Client.Shutdown([System.Net.Sockets.SocketShutdown]::Send)
        $res = Wait-Job -Job $job -Timeout 1800 | Receive-Job
        $netStream.Close()
        $netStream = $null
        $client.Close()
        $client = $null
        if (-not $res) { throw "Timed out waiting for TWRP dd receiver on $TargetBlockDev" }
        Write-Host "  TWRP receiver output: $($res.Out)"
        if ($res.Code -ne 0) { throw "TWRP receiver failed (exit $($res.Code)): $($res.Out)" }
        if ($res.Out -match 'gunzip:|Illegal seek') {
            throw "gunzip reported an error on ${TargetBlockDev}: $($res.Out)"
        }
        if ($res.Out -notmatch "$ByteLength bytes transferred") {
            throw "Byte count mismatch on $TargetBlockDev! Expected '$ByteLength bytes transferred', got: $($res.Out)"
        }
        Write-Host "  EXACT BYTE COUNT VERIFIED ($ByteLength bytes written to $TargetBlockDev)!" -ForegroundColor Green
    } finally {
        if ($gz)        { try { $gz.Dispose() }        catch {} }
        if ($fs)        { try { $fs.Dispose() }        catch {} }
        if ($netStream) { try { $netStream.Dispose() } catch {} }
        if ($client)    { try { $client.Dispose() }    catch {} }
        Remove-Job -Job $job -Force -ErrorAction SilentlyContinue
        & $Adb forward --remove "tcp:$Port" 2>$null | Out-Null
    }
}

function Test-TwrpDevicePreflight {
    param(
        [string]$Adb,
        [string]$Python,
        [string]$EspPartName,
        [string]$WinPartName,
        [hashtable]$DeviceGuids,
        [string]$GuidsFile
    )
    $EspBlockDev = "/dev/block/$EspPartName"
    $WinBlockDev = "/dev/block/$WinPartName"
    $nodeCheck = (& $Adb shell "test -b $EspBlockDev && test -b $WinBlockDev && echo OK || echo MISSING" 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0 -or $nodeCheck -notmatch "OK") {
        throw "Pre-flight check failed: $EspBlockDev or $WinBlockDev not visible in TWRP ($($nodeCheck.Trim()))."
    }

    # Verify real eMMC geometry via sysfs (supports both J6+ 3/32 GB and 4/64 GB)
    $geomCmd = "cat /sys/block/mmcblk0/$EspPartName/start /sys/block/mmcblk0/$EspPartName/size /sys/block/mmcblk0/$WinPartName/start /sys/block/mmcblk0/$WinPartName/size"
    $geomRaw = (& $Adb shell $geomCmd 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        throw "Pre-flight geometry check failed reading /sys/block/mmcblk0/{$EspPartName,$WinPartName}: $($geomRaw.Trim())"
    }
    $vals = @($geomRaw -split '\s+' | Where-Object { $_ -match '^\d+$' })
    if ($vals.Count -ne 4) {
        throw "Pre-flight geometry check returned unexpected output: '$($geomRaw.Trim())'"
    }
    [int64]$p50Start = [int64]$vals[0]
    [int64]$p50Size  = [int64]$vals[1]
    [int64]$p53Start = [int64]$vals[2]
    [int64]$p53Size  = [int64]$vals[3]
    [int64]$minWinSectors = 51363840

    if ($p50Start -ne 8814592 -or $p50Size -ne 614400) {
        throw "SAFETY ABORT: Unsupported $EspPartName layout (start=$p50Start size=$p50Size; expected start=8814592 size=614400). This does not match stock Galaxy J6+ (32 GB / 64 GB) PIT."
    }
    if ($p53Start -ne 9674752 -or $p53Size -lt $minWinSectors) {
        throw "SAFETY ABORT: Unsupported $WinPartName layout (start=$p53Start size=$p53Size; expected start=9674752 size>=$minWinSectors). Check device model (e.g. J4+) or repartitioned PIT."
    }

    $p53Gib = [math]::Round(($p53Size * 512.0) / 1GB, 2)
    if ($p53Size -ge 90000000) {
        Write-Host "  Pre-flight geometry OK: Galaxy J6+ 64 GB detected ($EspPartName 300 MiB, $WinPartName $p53Gib GiB / $p53Size sec)." -ForegroundColor Green
        Write-Host "  TIP (64 GB): After first boot into Windows, open Disk Management and Extend Volume C: to use full ~$p53Gib GiB." -ForegroundColor Cyan
    } else {
        Write-Host "  Pre-flight geometry OK: Galaxy J6+ 32 GB detected ($EspPartName 300 MiB, $WinPartName $p53Gib GiB / $p53Size sec)." -ForegroundColor Green
    }

    # Cross-check live Disk / p50 / p53 GUIDs without requiring sgdisk or hexdump
    $tmpGptLocal = [System.IO.Path]::GetTempFileName()
    $tmpPy = [System.IO.Path]::GetTempFileName() + ".py"
    try {
        & $Adb shell "dd if=/dev/block/mmcblk0 of=/tmp/j6p_gpt.bin bs=512 count=34 2>/dev/null" | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "Pre-flight GPT pull failed; skipping live GUID cross-check."
            return
        }
        & $Adb pull /tmp/j6p_gpt.bin $tmpGptLocal | Out-Null
        & $Adb shell "rm -f /tmp/j6p_gpt.bin" | Out-Null
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $tmpGptLocal) -or (Get-Item $tmpGptLocal).Length -lt (34 * 512)) {
            Write-Warning "Pre-flight GPT pull incomplete; skipping live GUID cross-check."
            return
        }

        $pyCode = @'
import sys, uuid, struct
data = open(sys.argv[1], "rb").read()
hdr = data[512:512+92]
if hdr[:8] != b"EFI PART":
    print("ERR=NO_EFI_PART")
    sys.exit(2)
disk_guid = str(uuid.UUID(bytes_le=hdr[56:72])).upper()
ent = data[1024:1024+128*128]
p50_guid = str(uuid.UUID(bytes_le=ent[49*128+16:49*128+32])).upper()
p53_guid = str(uuid.UUID(bytes_le=ent[52*128+16:52*128+32])).upper()
p53_end = struct.unpack_from("<Q", ent, 52*128+40)[0]
print(f"DISK_GUID={disk_guid}")
print(f"ESP_GUID={p50_guid}")
print(f"WIN_GUID={p53_guid}")
print(f"WIN_END_LBA={p53_end}")
'@
        $pyCode | Set-Content -Path $tmpPy -Encoding ASCII
        $liveOut = & $Python $tmpPy $tmpGptLocal 2>&1
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "Pre-flight GPT parse skipped: $($liveOut -join ' ')"
            return
        }
        $live = @{}
        foreach ($line in $liveOut) {
            if ($line -match "^([A-Z0-9_]+)=(.+)$") { $live[$Matches[1]] = $Matches[2].ToUpperInvariant() }
        }
        $mismatch = $false
        foreach ($k in @("DISK_GUID", "ESP_GUID", "WIN_GUID")) {
            if ($DeviceGuids.ContainsKey($k) -and $live.ContainsKey($k) -and $DeviceGuids[$k].ToUpperInvariant() -ne $live[$k]) {
                Write-Warning "GUID mismatch for ${k}: file='$($DeviceGuids[$k])' vs live='$($live[$k])'. Update $GuidsFile if needed!"
                $mismatch = $true
            }
        }
        if (-not $mismatch) {
            Write-Host "  Live GPT GUID check PASSED: DISK, $EspPartName, and $WinPartName match $GuidsFile." -ForegroundColor Green
        }
    } finally {
        & $Adb shell "rm -f /tmp/j6p_gpt.bin" 2>$null | Out-Null
        Remove-Item -Path $tmpGptLocal, $tmpPy -Force -ErrorAction SilentlyContinue
    }
}

# --- Validate required inputs ---
if (-not $FlashOnly) {
    foreach ($req in @($EsdPath, $DriversDir, $CertPath, $UnattendPath)) {
        if (-not (Test-Path $req)) { throw "Required input missing: $req" }
    }
    if (-not (Test-Path (Join-Path $DriversDir "sec_ts_touch\sec_ts_touch.sys")))     { throw "sec_ts_touch.sys missing in $DriversDir" }
    if (-not (Test-Path (Join-Path $DriversDir "j6p_buttons\j6p_buttons.sys")))       { throw "j6p_buttons.sys missing in $DriversDir" }
    if (-not (Test-Path (Join-Path $DriversDir "j6p_gpt_filter\j6p_gpt_filter.sys"))) { throw "j6p_gpt_filter.sys missing in $DriversDir" }

    if ((Test-Path "${EspLetter}:\") -or (Test-Path "${WinLetter}:\")) {
        throw "Drive letter ${EspLetter}: or ${WinLetter}: is already in use. Pass free letters with -EspLetter / -WinLetter."
    }
} elseif ($Mode -ne "VHD") {
    throw "-FlashOnly can only be used with -Mode VHD."
}

$VhdAttached = $false
$SoftLoaded  = $false
$SysLoaded   = $false
$BcdLoaded   = $false
$DeviceGuids = $null

try {
    if ($Mode -eq "VHD" -and $FlashOnly) {
        if (-not (Test-Path $VhdPath))     { throw "-FlashOnly: VHD not found at $VhdPath" }
        if (-not (Test-Path $PatchScript)) { throw "GPT patcher missing: $PatchScript" }
        $Python = Resolve-Python
        Ensure-GuidsFile -Path $GuidsFile
        $DeviceGuids = Read-KvFile -Path $GuidsFile
        $EspPartName = if ($DeviceGuids.ContainsKey("ESP_PART")) { $DeviceGuids["ESP_PART"] } else { "mmcblk0p50" }
        $WinPartName = if ($DeviceGuids.ContainsKey("WIN_PART")) { $DeviceGuids["WIN_PART"] } else { "mmcblk0p53" }
        $EspBlockDev = "/dev/block/$EspPartName"
        $WinBlockDev = "/dev/block/$WinPartName"

        $AdbCheck = Resolve-Adb -Hint $AdbPath
        Test-TwrpDevicePreflight -Adb $AdbCheck -Python $Python -EspPartName $EspPartName -WinPartName $WinPartName -DeviceGuids $DeviceGuids -GuidsFile $GuidsFile

        $existingImg = Get-DiskImage -ImagePath $VhdPath -ErrorAction SilentlyContinue
        if ($existingImg -and $existingImg.Attached) {
            Write-Host "  Detaching attached VHD before reading raw slices..." -ForegroundColor Yellow
            try { Dismount-DiskImage -ImagePath $VhdPath -ErrorAction Stop | Out-Null }
            catch { Invoke-Diskpart @("select vdisk file=""$VhdPath""", "detach vdisk") }
        }

        Write-Host "=== -FlashOnly: skipping [1-6/7], jumping straight to [7/7] streaming ===" -ForegroundColor Green
    } else {
    if ($Mode -eq "VHD") {
        if (-not (Test-Path $PatchScript)) { throw "GPT patcher missing: $PatchScript" }
        $Python = Resolve-Python
        Ensure-GuidsFile -Path $GuidsFile
        $DeviceGuids = Read-KvFile -Path $GuidsFile
        foreach ($k in @("DISK_GUID", "ESP_GUID", "WIN_GUID")) {
            if (-not $DeviceGuids.ContainsKey($k)) { throw "Missing $k in $GuidsFile" }
        }
        $DiskGuid = $DeviceGuids["DISK_GUID"].ToUpperInvariant()
        $EspGuid  = $DeviceGuids["ESP_GUID"].ToUpperInvariant()
        $WinGuid  = $DeviceGuids["WIN_GUID"].ToUpperInvariant()

        Write-Host "=== [1/7] Creating & GPT-GUID-matching fixed VHD ===" -ForegroundColor Yellow
        Write-Host "  Target Disk GUID: $DiskGuid"
        Write-Host "  Target ESP  GUID: $EspGuid"
        Write-Host "  Target WIN  GUID: $WinGuid"

        $EspPartName = if ($DeviceGuids.ContainsKey("ESP_PART")) { $DeviceGuids["ESP_PART"] } else { "mmcblk0p50" }
        $WinPartName = if ($DeviceGuids.ContainsKey("WIN_PART")) { $DeviceGuids["WIN_PART"] } else { "mmcblk0p53" }
        $EspBlockDev = "/dev/block/$EspPartName"
        $WinBlockDev = "/dev/block/$WinPartName"

        if (-not $SkipFlash) {
            $AdbCheck = Resolve-Adb -Hint $AdbPath
            Test-TwrpDevicePreflight -Adb $AdbCheck -Python $Python -EspPartName $EspPartName -WinPartName $WinPartName -DeviceGuids $DeviceGuids -GuidsFile $GuidsFile
        }

        $vhdDir = Split-Path -Parent $VhdPath
        if (-not (Test-Path $vhdDir)) { New-Item -ItemType Directory -Path $vhdDir -Force | Out-Null }

        if ($ResumeVhd) {
            if (-not (Test-Path $VhdPath)) { throw "-ResumeVhd specified, but VHD not found: $VhdPath" }
            $existingImg = Get-DiskImage -ImagePath $VhdPath -ErrorAction SilentlyContinue
            if ($existingImg -and $existingImg.Attached) {
                Write-Host "  Detaching existing attached VHD before clean re-attach..." -ForegroundColor Yellow
                try { Dismount-DiskImage -ImagePath $VhdPath -ErrorAction Stop | Out-Null }
                catch { Invoke-Diskpart @("select vdisk file=""$VhdPath""", "detach vdisk") }
            }
            Write-Host "  -ResumeVhd: reusing existing VHD $VhdPath (skipping DISM apply)..." -ForegroundColor Green
        } else {
            if (Test-Path $VhdPath) {
                $existingImg = Get-DiskImage -ImagePath $VhdPath -ErrorAction SilentlyContinue
                if ($existingImg -and $existingImg.Attached) {
                    Write-Host "  Detaching stale attached VHD: $VhdPath" -ForegroundColor Yellow
                    try {
                        Dismount-DiskImage -ImagePath $VhdPath -ErrorAction Stop | Out-Null
                    } catch {
                        Invoke-Diskpart @(
                            "select vdisk file=""$VhdPath""",
                            "detach vdisk"
                        )
                    }
                }
                Write-Host "  Removing previous VHD: $VhdPath"
                Remove-Item -Path $VhdPath -Force
            }

            # 25500 MiB total: headroom for GPT + Windows MSR (16 MiB) + alignment.
            # Partitions: 300 MiB ESP (== p50 cache 614,400 sec) + 25080 MiB WIN (51,363,840 sec <= p53 userdata 51,396,568 sec).
            Invoke-Diskpart @(
                "create vdisk file=""$VhdPath"" maximum=25500 type=fixed",
                "select vdisk file=""$VhdPath""",
                "attach vdisk",
                "convert gpt",
                "create partition efi size=300",
                "format quick fs=fat32 label=""ESPJ6P""",
                "create partition primary size=25080",
                "format quick fs=ntfs label=""WINJ6P""",
                "detach vdisk"
            )

            Write-Host "`nPatching primary & backup GPT headers/tables in VHD..."
            & $Python $PatchScript $VhdPath $DiskGuid $EspGuid $WinGuid
            if ($LASTEXITCODE -ne 0) { throw "patch_vhd_guids.py failed!" }
        }

        Write-Host "`nAttaching VHD and verifying GUIDs match 100%..."
        Invoke-Diskpart @(
            "select vdisk file=""$VhdPath""",
            "attach vdisk"
        )
        $VhdAttached = $true
        Start-Sleep -Seconds 2

        $diskImg = Get-DiskImage -ImagePath $VhdPath
        $diskNum = ($diskImg | Get-Disk).Number
        $attachedDisk = Get-Disk -Number $diskNum
        $attachedParts = Get-Partition -DiskNumber $diskNum | Sort-Object Offset

        $actualDiskGuid = $attachedDisk.Guid.Trim('{', '}').ToUpperInvariant()
        if ($actualDiskGuid -ne $DiskGuid) {
            throw "VHD Disk GUID mismatch! Expected $DiskGuid, got $actualDiskGuid"
        }

        $espPart = $attachedParts | Where-Object { $_.GptType -ieq "{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}" } | Select-Object -First 1
        $winPart = $attachedParts | Where-Object { $_.GptType -ieq "{ebd0a0a2-b9e5-4433-87c0-68b6B72699C7}" } | Select-Object -First 1
        if (-not $espPart -or -not $winPart) { throw "Could not locate ESP/WIN partitions on re-attached VHD." }

        $actualEspGuid = $espPart.Guid.Trim('{', '}').ToUpperInvariant()
        $actualWinGuid = $winPart.Guid.Trim('{', '}').ToUpperInvariant()
        if ($actualEspGuid -ne $EspGuid -or $actualWinGuid -ne $WinGuid) {
            throw "VHD Partition GUID mismatch! ESP=$actualEspGuid (exp $EspGuid), WIN=$actualWinGuid (exp $WinGuid)"
        }
        Write-Host "  GUID VERIFICATION PASSED: Disk, ESP, and WIN match phone GPT 100%!" -ForegroundColor Green

        if ([string]$espPart.DriveLetter -ine $EspLetter) {
            Set-Partition -DiskNumber $diskNum -PartitionNumber $espPart.PartitionNumber -NewDriveLetter $EspLetter | Out-Null
        }
        if ([string]$winPart.DriveLetter -ine $WinLetter) {
            Set-Partition -DiskNumber $diskNum -PartitionNumber $winPart.PartitionNumber -NewDriveLetter $WinLetter | Out-Null
        }
        Start-Sleep -Seconds 1
    } else {
        Write-Host "=== [1/7] UMS Mode ===" -ForegroundColor Yellow
        Write-Host "Before continuing, expose mmcblk0p50 (300 MiB) as ${EspLetter}: and mmcblk0p53 (~24.5 GiB / ~53.6 GiB) as ${WinLetter}:"
        $confirm = Read-Host "Type YES to format ${EspLetter}: (FAT32) and ${WinLetter}: (NTFS)"
        if ($confirm -cne "YES") { Write-Host "Aborted."; exit 0 }
        Invoke-Diskpart @(
            "select volume $EspLetter",
            "format quick fs=fat32 label=""ESPJ6P""",
            "select volume $WinLetter",
            "format quick fs=ntfs label=""WINJ6P"""
        )
    }

    if ($Mode -eq "VHD" -and $ResumeVhd) {
        Write-Host "`n=== [2-4/7] -ResumeVhd: skipping DISM Apply-Image & refreshing .reloc-enabled .sys drivers ===" -ForegroundColor Yellow
        if (-not (Test-Path "${WinLetter}:\Windows\System32\winload.efi")) {
            throw "-ResumeVhd failed: ${WinLetter}:\Windows\System32\winload.efi not found!"
        }
        $gptFilterSrc = Join-Path $DriversDir "j6p_gpt_filter\j6p_gpt_filter.sys"
        $gptFilterDst = "${WinLetter}:\Windows\System32\drivers\j6p_gpt_filter.sys"
        Copy-Item -Path $gptFilterSrc -Destination $gptFilterDst -Force
        Write-Host "  Refreshed $gptFilterDst"

        # Replace INF-installed drivers via official DISM (DriverStore is owned by TrustedInstaller)
        $drvTable = & dism /Image:"${WinLetter}:\" /Get-Drivers /Format:Table
        if ($LASTEXITCODE -ne 0) { throw "dism /Get-Drivers failed ($LASTEXITCODE)" }
        foreach ($line in $drvTable) {
            if ($line -match "^\s*(oem\d+\.inf)\s*\|\s*(sec_ts_touch\.inf|j6p_buttons\.inf|j6p_battery\.inf|j6p_backlight\.inf|j6p_cajon_audio\.inf)\b") {
                $oemInf = $Matches[1]
                $origInf = $Matches[2]
                Write-Host "  Removing old $oemInf ($origInf)..."
                & dism /Image:"${WinLetter}:\" /Remove-Driver /Driver:$oemInf
                if ($LASTEXITCODE -ne 0) { throw "dism /Remove-Driver $oemInf failed ($LASTEXITCODE)" }
            }
        }
        Write-Host "  Re-injecting refreshed signed ARM64 drivers via DISM..."
        & dism /Image:"${WinLetter}:\" /Add-Driver /Driver:"$DriversDir" /Recurse /ForceUnsigned
        if ($LASTEXITCODE -ne 0) { throw "dism /Add-Driver failed ($LASTEXITCODE)" }

        $pantherDir = "${WinLetter}:\Windows\Panther"
        if (-not (Test-Path $pantherDir)) { New-Item -ItemType Directory -Path $pantherDir -Force | Out-Null }
        $unattendDst = Join-Path $pantherDir "unattend.xml"
        Copy-Item -Path $UnattendPath -Destination $unattendDst -Force
        Write-Host "  Refreshed $unattendDst"
        Write-Host "  Verified winload.efi, refreshed all 7 signed ARM64 drivers, and unattend.xml present."
    } else {
        Write-Host "`n=== [2/7] Applying Windows 11 ARM64 (21H2-23H2, Index $ImageIndex, Compact) ===" -ForegroundColor Yellow
        & dism /Apply-Image /ImageFile:"$EsdPath" /Index:$ImageIndex /ApplyDir:"${WinLetter}:\" /Compact
        if ($LASTEXITCODE -ne 0) { throw "dism /Apply-Image failed ($LASTEXITCODE)" }

        Write-Host "`n=== [3/7] Injecting signed ARM64 drivers (7 drivers including boot-start j6p_gpt_filter) ===" -ForegroundColor Yellow
        & dism /Image:"${WinLetter}:\" /Add-Driver /Driver:"$DriversDir" /Recurse /ForceUnsigned
        if ($LASTEXITCODE -ne 0) { throw "dism /Add-Driver failed ($LASTEXITCODE)" }

        $gptFilterSrc = Join-Path $DriversDir "j6p_gpt_filter\j6p_gpt_filter.sys"
        $gptFilterDst = "${WinLetter}:\Windows\System32\drivers\j6p_gpt_filter.sys"
        Copy-Item -Path $gptFilterSrc -Destination $gptFilterDst -Force
        Write-Host "  Copied boot-start filter -> $gptFilterDst"

        Write-Host "`n=== [4/7] Copying unattend.xml ===" -ForegroundColor Yellow
        $pantherDir = "${WinLetter}:\Windows\Panther"
        if (-not (Test-Path $pantherDir)) { New-Item -ItemType Directory -Path $pantherDir -Force | Out-Null }
        Copy-Item -Path $UnattendPath -Destination (Join-Path $pantherDir "unattend.xml") -Force
    }

    Write-Host "`n=== [5/7] Offline Registry (Test Cert -> ROOT + TrustedPublisher, Pagefile, Minidump, j6p_gpt_filter) ===" -ForegroundColor Yellow
    Unload-OfflineHive "HKLM\J6P_SOFT"
    Unload-OfflineHive "HKLM\J6P_SYS"

    $blobInfo = Build-CertRegistryBlob -CerFile $CertPath
    Write-Host "  Test cert thumbprint: $($blobInfo.Thumbprint) (Blob=$($blobInfo.Blob.Length) bytes)"

    $softHive = "${WinLetter}:\Windows\System32\config\SOFTWARE"
    & reg load HKLM\J6P_SOFT $softHive
    if ($LASTEXITCODE -ne 0) { throw "reg load SOFTWARE failed" }
    $SoftLoaded = $true

    foreach ($store in @("ROOT", "TrustedPublisher")) {
        $subPath = "J6P_SOFT\Microsoft\SystemCertificates\$store\Certificates\$($blobInfo.Thumbprint)"
        Set-OfflineRegValue -SubKeyPath $subPath -Name "Blob" -Value $blobInfo.Blob -Kind ([Microsoft.Win32.RegistryValueKind]::Binary)
        Write-Host "  Installed cert into offline $store store"
    }

    Unload-OfflineHive "HKLM\J6P_SOFT"
    $SoftLoaded = $false

    $sysHive = "${WinLetter}:\Windows\System32\config\SYSTEM"
    & reg load HKLM\J6P_SYS $sysHive
    if ($LASTEXITCODE -ne 0) { throw "reg load SYSTEM failed" }
    $SysLoaded = $true

    $mmSub = "J6P_SYS\ControlSet001\Control\Session Manager\Memory Management"
    Set-OfflineRegValue -SubKeyPath $mmSub -Name "PagingFiles" -Value ([string[]]@("C:\pagefile.sys 0 0")) -Kind ([Microsoft.Win32.RegistryValueKind]::MultiString)

    $ccSub = "J6P_SYS\ControlSet001\Control\CrashControl"
    Set-OfflineRegValue -SubKeyPath $ccSub -Name "CrashDumpEnabled" -Value 3 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $ccSub -Name "AutoReboot"       -Value 1 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $ccSub -Name "Overwrite"        -Value 1 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $ccSub -Name "MinidumpDir"      -Value "%SystemRoot%\Minidump" -Kind ([Microsoft.Win32.RegistryValueKind]::ExpandString)
    Write-Host "  Configured Pagefile (C:\pagefile.sys 0 0) & Minidump (CrashDumpEnabled=3)"

    # Register boot-start (Start=0) DiskDrive UpperFilter j6p_gpt_filter strictly BEFORE partmgr
    $svcSub = "J6P_SYS\ControlSet001\Services\j6p_gpt_filter"
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "Type"         -Value 1 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "Start"        -Value 0 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "ErrorControl" -Value 1 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "Group"        -Value "Filter" -Kind ([Microsoft.Win32.RegistryValueKind]::String)
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "ImagePath"    -Value "System32\drivers\j6p_gpt_filter.sys" -Kind ([Microsoft.Win32.RegistryValueKind]::ExpandString)
    Set-OfflineRegValue -SubKeyPath $svcSub -Name "DisplayName"  -Value "J6+ eMMC GPT Overlay Filter" -Kind ([Microsoft.Win32.RegistryValueKind]::String)

    $diskClassSub = "J6P_SYS\ControlSet001\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}"
    $existingRaw = Get-OfflineRegValue -SubKeyPath $diskClassSub -Name "UpperFilters"
    $existingUpper = @()
    if ($existingRaw) {
        $existingUpper = @($existingRaw | Where-Object { $_ -and $_ -ine "j6p_gpt_filter" })
    }
    $newUpper = New-Object System.Collections.Generic.List[string]
    $inserted = $false
    foreach ($u in $existingUpper) {
        if (-not $inserted -and $u -ieq "partmgr") {
            $newUpper.Add("j6p_gpt_filter")
            $inserted = $true
        }
        $newUpper.Add($u)
    }
    if (-not $inserted) {
        $newUpper.Insert(0, "j6p_gpt_filter")
    }
    Set-OfflineRegValue -SubKeyPath $diskClassSub -Name "UpperFilters" -Value ([string[]]$newUpper.ToArray()) -Kind ([Microsoft.Win32.RegistryValueKind]::MultiString)
    Write-Host "  Registered j6p_gpt_filter (Start=0) UpperFilters=$($newUpper -join ', ')"

    # Ensure sdbus and sdstor boot-start overrides stay enabled (prevents BSOD 0x7B on fresh Win11 21H2-23H2)
    foreach ($sdSvc in @("sdbus", "sdstor")) {
        $soSub = "J6P_SYS\ControlSet001\Services\$sdSvc\StartOverride"
        Set-OfflineRegValue -SubKeyPath $soSub -Name "0" -Value 0 -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    }
    Write-Host "  Set StartOverride\0 = 0 for sdbus and sdstor"

    Unload-OfflineHive "HKLM\J6P_SYS"
    $SysLoaded = $false

    Write-Host "`n=== [6/7] Installing UEFI BCD & boot flags ===" -ForegroundColor Yellow
    $bcdStore = "${EspLetter}:\EFI\Microsoft\Boot\BCD"
    if ($ResumeVhd -and (Test-Path $bcdStore)) {
        Write-Host "  -ResumeVhd: removing stale BCD store before bcdboot (prevents duplicate entries)..." -ForegroundColor Cyan
        Remove-Item -Path $bcdStore, "${bcdStore}.LOG*" -Force -ErrorAction SilentlyContinue
    }
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & bcdboot "${WinLetter}:\Windows" /s "${EspLetter}:" /f UEFI /c /nofirmwaresync /v
    $bbCode = $LASTEXITCODE
    $ErrorActionPreference = $prevEap

    $targetEntry = "{default}"
    if ($bbCode -ne 0) {
        Write-Host "  NOTE: bcdboot returned $bbCode (expected cross-arch x64->ARM64 issue on Win11 26100). Using manual ARM64 UEFI BCD fallback..." -ForegroundColor Yellow
        $efiMsBoot = "${EspLetter}:\EFI\Microsoft\Boot"
        $efiFonts  = "${EspLetter}:\EFI\Microsoft\Boot\Fonts"
        $efiRes    = "${EspLetter}:\EFI\Microsoft\Boot\Resources"
        $efiBoot   = "${EspLetter}:\EFI\Boot"
        foreach ($d in @($efiMsBoot, $efiFonts, $efiRes, $efiBoot)) {
            if (-not (Test-Path $d)) { New-Item -ItemType Directory -Path $d -Force | Out-Null }
        }
        Copy-Item -Path "${WinLetter}:\Windows\Boot\EFI\*" -Destination $efiMsBoot -Recurse -Force
        Copy-Item -Path "${WinLetter}:\Windows\Boot\Fonts\*" -Destination $efiFonts -Recurse -Force
        if (Test-Path "${WinLetter}:\Windows\Boot\Resources") {
            Copy-Item -Path "${WinLetter}:\Windows\Boot\Resources\*" -Destination $efiRes -Recurse -Force
        }
        Copy-Item -Path "${WinLetter}:\Windows\Boot\EFI\bootmgfw.efi" -Destination (Join-Path $efiBoot "bootaa64.efi") -Force

        if (Test-Path $bcdStore) { Remove-Item -Path $bcdStore -Force }
        & bcdedit /createstore $bcdStore
        if ($LASTEXITCODE -ne 0) { throw "bcdedit /createstore failed" }
        & bcdedit /store $bcdStore /create "{bootmgr}" /d "Windows Boot Manager"
        & bcdedit /store $bcdStore /set "{bootmgr}" device "partition=${EspLetter}:"
        & bcdedit /store $bcdStore /set "{bootmgr}" path "\EFI\Microsoft\Boot\bootmgfw.efi"
        & bcdedit /store $bcdStore /set "{bootmgr}" locale en-US

        $createOut = (& bcdedit /store $bcdStore /create /d "Windows 11" /application osloader) -join "`n"
        if ($LASTEXITCODE -ne 0 -or $createOut -notmatch "(\{[0-9A-Fa-f\-]{36}\})") {
            throw "Failed to create OS loader entry in BCD: $createOut"
        }
        $osGuid = $Matches[1]
        $targetEntry = $osGuid
        & bcdedit /store $bcdStore /set $osGuid device "partition=${WinLetter}:"
        & bcdedit /store $bcdStore /set $osGuid osdevice "partition=${WinLetter}:"
        & bcdedit /store $bcdStore /set $osGuid path "\Windows\system32\winload.efi"
        & bcdedit /store $bcdStore /set $osGuid systemroot "\Windows"
        & bcdedit /store $bcdStore /set $osGuid locale en-US
        & bcdedit /store $bcdStore /set $osGuid nx OptIn
        & bcdedit /store $bcdStore /set "{bootmgr}" default $osGuid
        & bcdedit /store $bcdStore /displayorder $osGuid /addfirst
        & bcdedit /store $bcdStore /timeout 0
        Write-Host "  Manual ARM64 UEFI boot files + BCD created cleanly ($osGuid)!" -ForegroundColor Green
    }

    & bcdedit /store $bcdStore /set $targetEntry testsigning on
    & bcdedit /store $bcdStore /set $targetEntry nointegritychecks on
    & bcdedit /store $bcdStore /set $targetEntry recoveryenabled no
    & bcdedit /store $bcdStore /set $targetEntry bootlog yes
    & bcdedit /store $bcdStore /set $targetEntry debug off
    & bcdedit /store $bcdStore /set $targetEntry bootstatuspolicy ignoreallfailures
    & bcdedit /store $bcdStore /set "{bootmgr}" displaybootmenu no

    # Mark BCD hive as an official Windows System Store (fixes spbcd.dll 0xC0000098 in specialize)
    Write-Host "  Setting BCD Description system-store flags (KeyName=BCD00000000, System=1, TreatAsSystem=1)..." -ForegroundColor Cyan
    Unload-OfflineHive "HKLM\J6P_BCD"
    & reg load HKLM\J6P_BCD $bcdStore
    if ($LASTEXITCODE -ne 0) { throw "reg load BCD failed" }
    $BcdLoaded = $true
    Set-OfflineRegValue -SubKeyPath "J6P_BCD\Description" -Name "KeyName"       -Value "BCD00000000" -Kind ([Microsoft.Win32.RegistryValueKind]::String)
    Set-OfflineRegValue -SubKeyPath "J6P_BCD\Description" -Name "System"        -Value 1             -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Set-OfflineRegValue -SubKeyPath "J6P_BCD\Description" -Name "TreatAsSystem" -Value 1             -Kind ([Microsoft.Win32.RegistryValueKind]::DWord)
    Unload-OfflineHive "HKLM\J6P_BCD"
    $BcdLoaded = $false
    Remove-Item -Path "${bcdStore}.LOG*" -Force -ErrorAction SilentlyContinue

    if ($Mode -eq "VHD") {
        $BcdPatchScript = Join-Path (Split-Path -Parent $PatchScript) "patch_bcd_native_gpt.py"
        if (-not (Test-Path $BcdPatchScript)) { throw "BCD native GPT patcher missing: $BcdPatchScript" }
        Write-Host "  Stripping embedded VHD parent locator from BCD (converting to native GPT)..." -ForegroundColor Cyan
        & $Python $BcdPatchScript --require-system-store $bcdStore $bcdStore $DiskGuid $EspGuid $WinGuid
        if ($LASTEXITCODE -ne 0) { throw "patch_bcd_native_gpt.py failed!" }
        Remove-Item -Path "${bcdStore}.LOG*" -Force -ErrorAction SilentlyContinue
    }

    if (-not (Test-Path "${EspLetter}:\EFI\Boot\bootaa64.efi")) {
        throw "Verification failed: ${EspLetter}:\EFI\Boot\bootaa64.efi missing!"
    }
    if (-not (Test-Path $bcdStore)) {
        throw "Verification failed: $bcdStore missing!"
    }
    Write-Host "  BCD configured & verified:"
    & bcdedit /store $bcdStore /enum all
    } # end if (-not ($Mode -eq "VHD" -and $FlashOnly))

    if ($Mode -eq "VHD") {
        if (-not $FlashOnly) {
            Write-Host "`nDetaching VHD cleanly..."
            Invoke-Diskpart @(
                "select vdisk file=""$VhdPath""",
                "detach vdisk"
            )
            $VhdAttached = $false
        }

        if ($SkipFlash) {
            Write-Host "`n=== [7/7] -SkipFlash set: VHD ready at $VhdPath ===" -ForegroundColor Green
            exit 0
        }

        Write-Host "`n=== [7/7] Streaming ESP and WIN slices to Galaxy J6+ via adb forward + nc ===" -ForegroundColor Yellow
        $offsetsRaw = & $Python $PatchScript --dump-offsets $VhdPath
        if ($LASTEXITCODE -ne 0) { throw "patch_vhd_guids.py --dump-offsets failed" }
        $offMap = @{}
        foreach ($line in $offsetsRaw) {
            if ($line -match "^([A-Z0-9_]+)=(.+)$") { $offMap[$Matches[1]] = $Matches[2] }
        }

        [int64]$espStartByte = [int64]$offMap["ESP_START_LBA"] * 512
        [int64]$espLenBytes  = [int64]$offMap["ESP_SECTORS"] * 512
        [int64]$winStartByte = [int64]$offMap["WIN_START_LBA"] * 512
        [int64]$winLenBytes  = [int64]$offMap["WIN_SECTORS"] * 512

        # Safety check: VHD partition sizes must NOT exceed real device ESP/WIN partition sizes!
        if ($DeviceGuids.ContainsKey("ESP_START_LBA") -and $DeviceGuids.ContainsKey("ESP_END_LBA")) {
            [int64]$realEspSectors = [int64]$DeviceGuids["ESP_END_LBA"] - [int64]$DeviceGuids["ESP_START_LBA"] + 1
            if ([int64]$offMap["ESP_SECTORS"] -gt $realEspSectors) {
                throw "SAFETY ABORT: VHD ESP ($($offMap['ESP_SECTORS']) sectors) > real $EspPartName ($realEspSectors sectors)!"
            }
        }
        if ($DeviceGuids.ContainsKey("WIN_START_LBA") -and $DeviceGuids.ContainsKey("WIN_END_LBA")) {
            [int64]$realWinSectors = [int64]$DeviceGuids["WIN_END_LBA"] - [int64]$DeviceGuids["WIN_START_LBA"] + 1
            if ([int64]$offMap["WIN_SECTORS"] -gt $realWinSectors) {
                throw "SAFETY ABORT: VHD WIN ($($offMap['WIN_SECTORS']) sectors) > real $WinPartName ($realWinSectors sectors)!"
            }
        }

        $Adb = Resolve-Adb -Hint $AdbPath
        & $Adb shell "umount /tmp/esp 2>/dev/null; umount /cache 2>/dev/null; umount /data 2>/dev/null; umount /sdcard 2>/dev/null; sync" | Out-Null
        Stream-SliceToDevice -Adb $Adb -SourceFile $VhdPath -ByteOffset $espStartByte -ByteLength $espLenBytes -TargetBlockDev $EspBlockDev -Port 5555
        Stream-SliceToDevice -Adb $Adb -SourceFile $VhdPath -ByteOffset $winStartByte -ByteLength $winLenBytes -TargetBlockDev $WinBlockDev -Port 5555

        Write-Host "`nFinalizing with sync..."
        & $Adb shell sync
    }

    Write-Host "`nDEPLOYMENT COMPLETE! On Galaxy J6+ TWRP, tap Reboot > System to boot Windows 11!" -ForegroundColor Green
} finally {
    if ($SoftLoaded) {
        [gc]::Collect(); Start-Sleep -Milliseconds 300
        & reg unload HKLM\J6P_SOFT 2>$null | Out-Null
    }
    if ($SysLoaded) {
        [gc]::Collect(); Start-Sleep -Milliseconds 300
        & reg unload HKLM\J6P_SYS 2>$null | Out-Null
    }
    if ($BcdLoaded) {
        [gc]::Collect(); Start-Sleep -Milliseconds 300
        & reg unload HKLM\J6P_BCD 2>$null | Out-Null
    }
    if ($VhdAttached) {
        Write-Host "Cleanup: detaching VHD..."
        try {
            Dismount-DiskImage -ImagePath $VhdPath -ErrorAction Stop | Out-Null
        } catch {
            try {
                Invoke-Diskpart @(
                    "select vdisk file=""$VhdPath""",
                    "detach vdisk"
                )
            } catch {
                Write-Warning "VHD detach cleanup warning: $_"
            }
        }
    }
}
