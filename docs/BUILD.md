# Build from Source Guide (Developers) — Galaxy J6+ (`SM-J610F` / `j6primelte`)

Follow this guide if you want to **generate your own test-signing certificate**, **build UEFI (`Mu-j6primelte.img`), all 7 ARM64 Windows kernel drivers, and `j6p_brightness_tray.exe` from source**, audit binaries, or package a release ZIP.

**Complete Steps 1–4 on your PC first**, then switch to **[INSTALL.md](INSTALL.md)** to back up your phone and deploy.

---

## Prerequisites

- **Windows 10/11 PC** (PowerShell as Administrator)
- **WSL2 Ubuntu** with these packages installed:
  - `clang`, `lld`, `llvm`, `gcc-aarch64-linux-gnu`, `acpica-tools` (`iasl`), `nasm`, `python3`, `python3-venv`, `pefile`, `mingw-w64`, `rsync`
- **Windows SDK** (`10.0.26100.0` or newer): `signtool.exe` and `makecat.exe`
- **Microsoft WDK ARM64 headers** placed locally at `.\tools\wdk_arm64\Include\` (needed for building `j6p_wcnss_wifi.sys`)
- **External UEFI repositories:**
  - `Mu-Silicium` (`https://github.com/Project-Silicium/Mu-Silicium`)
  - `Silicium-ACPI` (`https://github.com/Project-Silicium/Silicium-ACPI`)
- **Optional (for `scripts/dev/audit_arm64_drivers.sh` only):** Windows 11 21H2 (`22000.318` — minimum ABI baseline ensuring forward compatibility across `21H2–23H2`) ARM64 `ntoskrnl.exe`, `hidclass.sys`, `ndis.sys`, `battc.sys`, and `portcls.sys` placed at `.\reference\win11_arm64_ref\`.

---

## Step 1 — Generate Your Own Test-Signing Certificate

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\dev\new_test_cert.ps1"
```

This creates:
- `.\drivers\out_arm64\WoATestSign.pfx` (private key — **NEVER commit or share!**)
- `.\drivers\out_arm64\WoATestSign.cer` (public cert — installed offline into Windows `ROOT` and `TrustedPublisher`)

Default password is `woatest` (override with `-Password` if desired).

---

## Step 2 — Build UEFI (`Mu-j6primelte.img`)

Clone `Mu-Silicium` and `Silicium-ACPI` into `.\repos\` (default), **OR** point to existing clones anywhere on disk using **`WSLENV`**.

> [!IMPORTANT]
> **PowerShell 5.1 Warning:** Do **NOT** pass inline `wsl bash -c 'MU_SRC="..." ...'` — PowerShell 5.1 strips inner double quotes when paths contain spaces, causing silent failures. **Always use `WSLENV` as shown below:**

```powershell
$env:MU_SRC = "/mnt/d/path/to/Mu-Silicium"
$env:ACPI_SRC = "/mnt/d/path/to/Silicium-ACPI"
$env:WSLENV = if ($env:WSLENV) { "${env:WSLENV}:MU_SRC:ACPI_SRC" } else { "MU_SRC:ACPI_SRC" }
wsl bash "./scripts/dev/build_j6plus_uefi.sh"
```

*(If you cloned both repos into `.\repos\Mu-Silicium` and `.\repos\Silicium-ACPI`, simply run `wsl bash "./scripts/dev/build_j6plus_uefi.sh"`.)*

### Understanding the 3 Output Files in `.\out\`
| File | Purpose |
| --- | --- |
| `Mu-j6primelte-notrailer.img` | Intermediate raw Android boot image (**do NOT flash directly** to Samsung J6+). |
| **`Mu-j6primelte.img`** | Final boot image with the required 16-byte `SEANDROIDENFORCE` trailer — **the ONLY file used to flash `boot` (`mmcblk0p23`)**. |
| `SILICIUM_UEFI.fd` | EDK2 firmware volume reference output. |

### Pre-Flash UEFI Verification Checklist (`v1.3.0`)
- `DSDT.aml` compiled via `iasl -tc DSDT.asl` contains `AUD0`/`J6PA0001`, `BAT0`/`J6PB0001`, `BL00`/`J6PL0001`, `USB0`/`PNP0D20`/`USBH`, `WIFI`/`J6PW0001`/`_DIS`, and `SDC2`.
- `FADT` has `Flags = 0x00100000` (S0ix **OFF**) and `ArmBootArch = 0x0001`.
- `J6pSdhciDxe` dynamically patches both Primary and Backup GPT in RAM for both 32 GB and 64 GB eMMC.
- `J6pAdspDxe` boots `adsp.mdt` (`PAS_ID=1` @ `0x8C200000`) and publishes `J6P_ADSP_HANDOFF` @ `0xA9541000`.
- All runtime drivers link `BaseDebugLibNull` and **none** link `RamFbSerialPortLib` (`ResetSystemRuntimeDxe` also has `TimerLib=False`).
- `.\out\Mu-j6primelte.img` ends with exact 16-byte ASCII `SEANDROIDENFORCE`.

---

## Step 3 — Build & Sign All 7 ARM64 Drivers & Brightness Tray (`/fd SHA256 /ph`)

`scripts/dev/build_arm64_drivers.sh` builds `sec_ts_touch.sys`, `j6p_buttons.sys`, `j6p_gpt_filter.sys`, `j6p_battery.sys`, `j6p_backlight.sys`, and `j6p_cajon_audio.sys` (with `/SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP` so `j6p_battery`, `j6p_backlight`, and `j6p_cajon_audio` are strictly `NOT_PAGED`).

```powershell
wsl bash "./scripts/dev/build_arm64_drivers.sh"
wsl bash "./scripts/dev/build_j6p_wifi_arm64.sh"
wsl bash "./tools/j6p_brightness_tray/build_arm64_tray.sh"

$sdk      = "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
$signtool = "$sdk\signtool.exe"
$makecat  = "$sdk\makecat.exe"
$pfx      = ".\drivers\out_arm64\WoATestSign.pfx"

# Sign all 7 .sys drivers with /ph (Page Hashes REQUIRED for boot-start drivers!)
@(
    ".\drivers\out_arm64\sec_ts_touch\sec_ts_touch.sys",
    ".\drivers\out_arm64\j6p_buttons\j6p_buttons.sys",
    ".\drivers\out_arm64\j6p_gpt_filter\j6p_gpt_filter.sys",
    ".\drivers\out_arm64\j6p_wcnss_wifi\j6p_wcnss_wifi.sys",
    ".\drivers\out_arm64\j6p_battery\j6p_battery.sys",
    ".\drivers\out_arm64\j6p_backlight\j6p_backlight.sys",
    ".\drivers\out_arm64\j6p_cajon_audio\j6p_cajon_audio.sys"
) | ForEach-Object {
    & $signtool sign /f $pfx /p woatest /fd SHA256 /ph $_
    if ($LASTEXITCODE -ne 0) { throw "signtool failed: $_" }
}

# Sign j6p_brightness_tray.exe
& $signtool sign /f $pfx /p woatest /fd SHA256 ".\drivers\out_arm64\j6p_backlight\j6p_brightness_tray.exe"
if ($LASTEXITCODE -ne 0) { throw "signtool failed: j6p_brightness_tray.exe" }

# Build and sign all 6 catalogs (.cat) for online pnputil install
# (CatalogVersion=2, HashAlgorithms=SHA256, PageHashes=true, OSAttr=2:10.0)
$catPkgs = @(
    'sec_ts_touch',
    'j6p_buttons',
    'j6p_wcnss_wifi',
    'j6p_battery',
    'j6p_backlight',
    'j6p_cajon_audio'
)
foreach ($drv in $catPkgs) {
    $dir = ".\drivers\out_arm64\$drv"
    $cdf = Join-Path $dir "$drv.cdf"
    @(
        '[CatalogHeader]'
        "Name=$drv.cat"
        'PublicVersion=0x0000001'
        'EncodingType=0x00010001'
        'CatalogVersion=2'
        'HashAlgorithms=SHA256'
        'PageHashes=true'
        'CATATTR1=0x10010001:OSAttr:2:10.0'
        ''
        '[CatalogFiles]'
        "<hash>$drv.inf=$drv.inf"
        "<hash>$drv.sys=$drv.sys"
    ) | Set-Content -LiteralPath $cdf -Encoding ASCII
    Push-Location $dir
    & $makecat -v "$drv.cdf"
    $mcRc = $LASTEXITCODE
    Pop-Location
    if ($mcRc -ne 0) { throw "makecat failed on $drv.cdf" }
    & $signtool sign /f $pfx /p woatest /fd SHA256 "$dir\$drv.cat"
    if ($LASTEXITCODE -ne 0) { throw "signtool failed on $drv.cat" }
    Remove-Item -LiteralPath $cdf -Force
}
```

---

## Step 4 — Optional: PE Flags & Real `22000.318` Import Audit

If you modified driver source code, verify PE flags (`/TSAWARE:NO`, `.reloc`, `NOT_PAGED`, checksum, signature) and 100% real `22000.318` kernel exports (minimum ABI baseline — guarantees a single driver binary remains forward-compatible across Windows 11 `21H2–23H2`):

```powershell
# Extract the 5 reference binaries from Windows 11 21H2 ARM64 ESD (Index 6), e.g. with 7-Zip:
7z e ".\22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd" `
    6\Windows\System32\ntoskrnl.exe `
    6\Windows\System32\drivers\hidclass.sys `
    6\Windows\System32\drivers\ndis.sys `
    6\Windows\System32\drivers\battc.sys `
    6\Windows\System32\drivers\portcls.sys `
    -o".\reference\win11_arm64_ref"

wsl bash "./scripts/dev/audit_arm64_drivers.sh"
```

Confirm **`ALL AUDITS PASSED!`** (`sec_ts_touch` 31/31, `j6p_buttons` 27/27, `j6p_gpt_filter` 26/26, `j6p_wcnss_wifi` 55/55, `j6p_battery` 40/40, `j6p_backlight` 29/29, `j6p_cajon_audio` 47/47).

---

## Step 5 — Package GitHub Release ZIP

To create a clean, audited end-user archive (`j6primelte-woa-v1.3.0-release.zip` + `SHA256SUMS.txt`) containing **only** the repo source, `out\Mu-j6primelte.img`, all **14 signed binaries** (**7 `.sys` drivers + 6 `.cat` catalogs + `j6p_brightness_tray.exe`**), and public `WoATestSign.cer` (strictly blocking `.pfx`, `firmware/`, `*.mdt`, `*.b??`, `mac.info`, `.esd`, `.vhd`, `backups/`, etc.):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\dev\package_release_zip.ps1" -Version "v1.3.0"
```

Once packaged, proceed to **[INSTALL.md](INSTALL.md)** to back up and deploy or upgrade.
