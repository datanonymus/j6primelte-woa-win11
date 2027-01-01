<#
.SYNOPSIS
    Packages a clean GitHub Release archive (j6primelte-woa-<Version>-release.zip)
    plus SHA256SUMS.txt containing source, docs, scripts, prebuilt Mu-j6primelte.img,
    the 7 signed ARM64 drivers + j6p_brightness_tray.exe, and public WoATestSign.cer ONLY.

.DESCRIPTION
    Hard fail-fast gates block any forbidden files (.pfx, private keys, firmware/,
    mac.info, WCNSS_mac_cfg*, .esd, .vhd, backups/, reference/, tools/wdk_arm64/,
    -notrailer.img, .fd) and verify SEANDROIDENFORCE + Authenticode thumbprint match.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = "",
    [string]$BinariesRoot = "",
    [string]$OutDir = "",
    [string]$Version = "v1.3.0"
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Resolve-Abs {
    param([string]$Path)
    if ([System.IO.Path]::IsPathRooted($Path)) { return [System.IO.Path]::GetFullPath($Path) }
    return [System.IO.Path]::GetFullPath((Join-Path $PWD.ProviderPath $Path))
}

if ([string]::IsNullOrWhiteSpace($RepoRoot)) {
    $parent = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
    $relCandidate = Join-Path $parent "release\j6primelte-woa-win11"
    if ((Test-Path -LiteralPath (Join-Path $relCandidate "docs\INSTALL.md")) -and (Test-Path -LiteralPath (Join-Path $relCandidate "README.md"))) {
        $RepoRoot = $relCandidate
    } else {
        $RepoRoot = $parent
    }
}
$RepoRoot = Resolve-Abs $RepoRoot
if ([string]::IsNullOrWhiteSpace($BinariesRoot)) { $BinariesRoot = $RepoRoot }
$BinariesRoot = Resolve-Abs $BinariesRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) { $OutDir = Join-Path $RepoRoot "out" }
$OutDir = Resolve-Abs $OutDir

Write-Host "=== Packaging Release $Version ===" -ForegroundColor Cyan
Write-Host "  RepoRoot:     $RepoRoot"
Write-Host "  BinariesRoot: $BinariesRoot"
Write-Host "  OutDir:       $OutDir"

if (-not (Test-Path -LiteralPath $RepoRoot))     { throw "RepoRoot not found: $RepoRoot" }
if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot "README.md")))       { throw "README.md not found in RepoRoot: $RepoRoot" }
if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot "docs\INSTALL.md"))) { throw "docs\INSTALL.md not found in RepoRoot: $RepoRoot" }
if (-not (Test-Path -LiteralPath $BinariesRoot)) { throw "BinariesRoot not found: $BinariesRoot" }
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

# Forbidden patterns checked on BOTH staged files AND final ZIP entries (POSIX-style relative path)
function Assert-NotForbidden {
    param([string]$RelPath)
    $norm = $RelPath.Replace('\', '/')
    $leaf = [System.IO.Path]::GetFileName($norm)
    $checks = @(
        @{ Pat = '\.(pfx|pvk|key|pem)$';                            Why = 'private signing key' }
        @{ Pat = '(^|/)firmware(/|$)';                              Why = 'proprietary firmware directory' }
        @{ Pat = '\.mdt$';                                          Why = 'proprietary WCNSS mdt blob' }
        @{ Pat = '\.b[0-9]{2}$';                                    Why = 'proprietary WCNSS segment blob' }
        @{ Pat = 'WCNSS_qcom_wlan_nv|WCNSS_qcom_cfg|WCNSS_wlan_dictionary|WCNSS_cfg\.dat|WCNSS_mac_cfg'; Why = 'proprietary/per-device WCNSS config' }
        @{ Pat = 'mac\.info|wlan_mac';                              Why = 'per-device MAC file' }
        @{ Pat = '\.(esd|iso|wim|vhd|vhdx)$';                       Why = 'OS image / virtual disk' }
        @{ Pat = '(^|/)backups(/|$)';                               Why = 'local device backups' }
        @{ Pat = '(^|/)reference(/|$)';                             Why = 'Microsoft reference binaries' }
        @{ Pat = '(^|/)tools/wdk_arm64(/|$)';                       Why = 'Microsoft WDK headers' }
        @{ Pat = '-notrailer\.img$';                                Why = 'intermediate untrailered image' }
        @{ Pat = '\.fd$';                                           Why = 'intermediate EDK2 firmware volume' }
        @{ Pat = '(^|/)\.git(/|$)';                                 Why = 'git metadata' }
    )
    foreach ($c in $checks) {
        if ($norm -imatch $c.Pat -or $leaf -imatch $c.Pat) {
            throw "FORBIDDEN FILE BLOCKED ($($c.Why)): $norm"
        }
    }
}

$stageDir = Join-Path $env:TEMP ("j6p_release_stage_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null

try {
    Write-Host "`n[1/5] Copying clean repository files..." -ForegroundColor Yellow
    $topFiles = @('README.md', 'LICENSE', '.gitignore')
    foreach ($f in $topFiles) {
        $src = Join-Path $RepoRoot $f
        if (Test-Path -LiteralPath $src) {
            Copy-Item -LiteralPath $src -Destination (Join-Path $stageDir $f) -Force
        }
    }

    $topDirs = @('docs', 'scripts', 'windows', 'uefi', 'acpi', 'drivers', 'tools')
    $skipDirs = @('out_arm64', '__pycache__', '.git', 'wdk_arm64')
    foreach ($d in $topDirs) {
        $srcRoot = Join-Path $RepoRoot $d
        if (-not (Test-Path -LiteralPath $srcRoot)) { continue }
        Get-ChildItem -LiteralPath $srcRoot -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring($RepoRoot.Length).TrimStart('\', '/')
            $parts = $rel -split '[\\/]'
            foreach ($sd in $skipDirs) {
                if ($parts -contains $sd) { return }
            }
            if ($_.Extension -in @('.pyc', '.log', '.bak')) { return }
            $dst = Join-Path $stageDir $rel
            $dstParent = Split-Path -Parent $dst
            if (-not (Test-Path -LiteralPath $dstParent)) {
                New-Item -ItemType Directory -Path $dstParent -Force | Out-Null
            }
            Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
        }
    }

    Write-Host "[2/5] Copying & verifying prebuilt release binaries..." -ForegroundColor Yellow
    $uefiSrc = Join-Path $BinariesRoot "out\Mu-j6primelte.img"
    if (-not (Test-Path -LiteralPath $uefiSrc)) { throw "Missing Mu-j6primelte.img at $uefiSrc" }
    $uefiBytes = [System.IO.File]::ReadAllBytes($uefiSrc)
    if ($uefiBytes.Length -lt 16) { throw "Mu-j6primelte.img is unexpectedly small ($($uefiBytes.Length) B)" }
    $trailer = [System.Text.Encoding]::ASCII.GetString($uefiBytes, $uefiBytes.Length - 16, 16)
    if ($trailer -ne "SEANDROIDENFORCE") {
        throw "Mu-j6primelte.img is missing SEANDROIDENFORCE trailer (got '$trailer')"
    }
    $uefiDst = Join-Path $stageDir "out\Mu-j6primelte.img"
    New-Item -ItemType Directory -Path (Split-Path -Parent $uefiDst) -Force | Out-Null
    Copy-Item -LiteralPath $uefiSrc -Destination $uefiDst -Force
    Write-Host "  OK: out\Mu-j6primelte.img ($($uefiBytes.Length) B, SEANDROIDENFORCE verified)"

    $cerSrc = Join-Path $BinariesRoot "drivers\out_arm64\WoATestSign.cer"
    if (-not (Test-Path -LiteralPath $cerSrc)) { throw "Missing public certificate WoATestSign.cer at $cerSrc" }
    $cerObj = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 $cerSrc
    $cerThumb = $cerObj.Thumbprint.ToUpperInvariant()
    $cerDst = Join-Path $stageDir "drivers\out_arm64\WoATestSign.cer"
    New-Item -ItemType Directory -Path (Split-Path -Parent $cerDst) -Force | Out-Null
    Copy-Item -LiteralPath $cerSrc -Destination $cerDst -Force
    Write-Host "  OK: drivers\out_arm64\WoATestSign.cer (Thumbprint=$cerThumb, Subject=$($cerObj.Subject))"

    $driverFiles = @(
        "sec_ts_touch\sec_ts_touch.sys",
        "sec_ts_touch\sec_ts_touch.inf",
        "sec_ts_touch\sec_ts_touch.cat",
        "j6p_buttons\j6p_buttons.sys",
        "j6p_buttons\j6p_buttons.inf",
        "j6p_buttons\j6p_buttons.cat",
        "j6p_gpt_filter\j6p_gpt_filter.sys",
        "j6p_wcnss_wifi\j6p_wcnss_wifi.sys",
        "j6p_wcnss_wifi\j6p_wcnss_wifi.inf",
        "j6p_wcnss_wifi\j6p_wcnss_wifi.cat",
        "j6p_battery\j6p_battery.sys",
        "j6p_battery\j6p_battery.inf",
        "j6p_battery\j6p_battery.cat",
        "j6p_backlight\j6p_backlight.sys",
        "j6p_backlight\j6p_backlight.inf",
        "j6p_backlight\j6p_backlight.cat",
        "j6p_backlight\j6p_brightness_tray.exe",
        "j6p_backlight\install_brightness_tray.ps1",
        "j6p_cajon_audio\j6p_cajon_audio.sys",
        "j6p_cajon_audio\j6p_cajon_audio.inf",
        "j6p_cajon_audio\j6p_cajon_audio.cat"
    )
    $signedVerifyList = @(
        "sec_ts_touch\sec_ts_touch.sys",
        "sec_ts_touch\sec_ts_touch.cat",
        "j6p_buttons\j6p_buttons.sys",
        "j6p_buttons\j6p_buttons.cat",
        "j6p_gpt_filter\j6p_gpt_filter.sys",
        "j6p_wcnss_wifi\j6p_wcnss_wifi.sys",
        "j6p_wcnss_wifi\j6p_wcnss_wifi.cat",
        "j6p_battery\j6p_battery.sys",
        "j6p_battery\j6p_battery.cat",
        "j6p_backlight\j6p_backlight.sys",
        "j6p_backlight\j6p_backlight.cat",
        "j6p_backlight\j6p_brightness_tray.exe",
        "j6p_cajon_audio\j6p_cajon_audio.sys",
        "j6p_cajon_audio\j6p_cajon_audio.cat"
    )

    foreach ($df in $driverFiles) {
        $src = Join-Path $BinariesRoot ("drivers\out_arm64\" + $df)
        if (-not (Test-Path -LiteralPath $src)) { throw "Missing required driver file: $src" }
        $dst = Join-Path $stageDir ("drivers\out_arm64\" + $df)
        New-Item -ItemType Directory -Path (Split-Path -Parent $dst) -Force | Out-Null
        Copy-Item -LiteralPath $src -Destination $dst -Force

        if ($df -eq "j6p_gpt_filter\j6p_gpt_filter.sys") {
            $gptLen = (Get-Item -LiteralPath $dst).Length
            if ($gptLen -lt 10900) {
                throw "REFUSING legacy 32GB-only j6p_gpt_filter.sys ($gptLen B < 10900 B). Use the 32/64GB build!"
            }
        }

        if ($signedVerifyList -contains $df) {
            $sig = Get-AuthenticodeSignature -LiteralPath $dst
            if (-not $sig.SignerCertificate) {
                throw "Driver file is NOT signed: $df"
            }
            $sigThumb = $sig.SignerCertificate.Thumbprint.ToUpperInvariant()
            if ($sigThumb -ne $cerThumb) {
                throw "Signer thumbprint mismatch on ${df}: expected $cerThumb, got $sigThumb"
            }
            Write-Host "  OK SIGNED: drivers\out_arm64\$df ($sigThumb)"
        } else {
            Write-Host "  OK:        drivers\out_arm64\$df"
        }
    }

    Write-Host "[3/5] Running hard forbidden-file gate on staged tree..." -ForegroundColor Yellow
    $stagedFiles = Get-ChildItem -LiteralPath $stageDir -Recurse -File
    foreach ($sf in $stagedFiles) {
        $rel = $sf.FullName.Substring($stageDir.Length).TrimStart('\', '/')
        Assert-NotForbidden -RelPath $rel
    }
    Write-Host "  OK: $($stagedFiles.Count) staged files passed forbidden-file gate."

    Write-Host "[4/5] Building ZIP archive & re-auditing every ZIP entry..." -ForegroundColor Yellow
    $zipName = "j6primelte-woa-$Version-release.zip"
    $zipPath = Join-Path $OutDir $zipName
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    [System.IO.Compression.ZipFile]::CreateFromDirectory(
        $stageDir,
        $zipPath,
        [System.IO.Compression.CompressionLevel]::Optimal,
        $false
    )

    $za = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $entryCount = $za.Entries.Count
        foreach ($e in $za.Entries) {
            Assert-NotForbidden -RelPath $e.FullName
        }
    } finally {
        $za.Dispose()
    }
    $zipSize = (Get-Item -LiteralPath $zipPath).Length
    Write-Host "  OK: $zipPath ($zipSize B, $entryCount entries audited)" -ForegroundColor Green

    Write-Host "[5/5] Writing SHA256SUMS.txt..." -ForegroundColor Yellow
    $sumsPath = Join-Path $OutDir "SHA256SUMS.txt"
    $sumLines = New-Object System.Collections.Generic.List[string]
    $zipHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $zipPath).Hash.ToLowerInvariant()
    $sumLines.Add("$zipHash  $zipName")
    $hashTargets = @(
        "out\Mu-j6primelte.img",
        "drivers\out_arm64\WoATestSign.cer",
        "drivers\out_arm64\sec_ts_touch\sec_ts_touch.sys",
        "drivers\out_arm64\sec_ts_touch\sec_ts_touch.cat",
        "drivers\out_arm64\j6p_buttons\j6p_buttons.sys",
        "drivers\out_arm64\j6p_buttons\j6p_buttons.cat",
        "drivers\out_arm64\j6p_gpt_filter\j6p_gpt_filter.sys",
        "drivers\out_arm64\j6p_wcnss_wifi\j6p_wcnss_wifi.sys",
        "drivers\out_arm64\j6p_wcnss_wifi\j6p_wcnss_wifi.cat",
        "drivers\out_arm64\j6p_battery\j6p_battery.sys",
        "drivers\out_arm64\j6p_battery\j6p_battery.cat",
        "drivers\out_arm64\j6p_backlight\j6p_backlight.sys",
        "drivers\out_arm64\j6p_backlight\j6p_backlight.cat",
        "drivers\out_arm64\j6p_backlight\j6p_brightness_tray.exe",
        "drivers\out_arm64\j6p_cajon_audio\j6p_cajon_audio.sys",
        "drivers\out_arm64\j6p_cajon_audio\j6p_cajon_audio.cat"
    )
    foreach ($ht in $hashTargets) {
        $hp = Join-Path $stageDir $ht
        $hh = (Get-FileHash -Algorithm SHA256 -LiteralPath $hp).Hash.ToLowerInvariant()
        $sumLines.Add("$hh  $($ht.Replace('\','/'))")
    }
    $sumLines | Set-Content -LiteralPath $sumsPath -Encoding ASCII
    Write-Host "  OK: $sumsPath" -ForegroundColor Green
    $sumLines | ForEach-Object { Write-Host "    $_" }

    Write-Host "`nRELEASE PACKAGING COMPLETE!" -ForegroundColor Green
} finally {
    if (Test-Path -LiteralPath $stageDir) {
        Remove-Item -LiteralPath $stageDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
