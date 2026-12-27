# Build from Source Guide (Developers) — Galaxy J6+ (`SM-J610F` / `j6primelte`)

Follow this guide if you want to **generate your own test-signing certificate**, **build UEFI (`Mu-j6primelte.img`), all 6 ARM64 Windows kernel drivers, and `j6p_brightness_tray.exe` from source**, audit binaries, or package a release ZIP.

**Complete Steps 1–4 entirely on your PC first**, then switch to **[INSTALL.md](INSTALL.md)** (starting at Step 1) to back up your phone and deploy.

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
- **Optional (for `audit_arm64_drivers.sh` only):** Windows 11 21H2 (`22000.318`) ARM64 `ntoskrnl.exe`, `hidclass.sys`, `ndis.sys`, and `battc.sys` placed at `.\reference\win11_arm64_ref\`.

---

## Step 1 — Generate Your Own Test-Signing Certificate

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\new_test_cert.ps1"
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
wsl bash "./scripts/build_j6plus_uefi.sh"
```

*(If you cloned both repos into `.\repos\Mu-Silicium` and `.\repos\Silicium-ACPI`, you can simply run `wsl bash "./scripts/build_j6plus_uefi.sh"`.)*

### Understanding the 3 Output Files in `.\out\`
| File | Purpose |
| --- | --- |
| `Mu-j6primelte-notrailer.img` | Intermediate raw Android boot image (**do NOT flash directly** to Samsung J6+). |
| **`Mu-j6primelte.img`** | Final boot image with the required 16-byte `SEANDROIDENFORCE` trailer — **the ONLY file used to flash `mmcblk0p23`**. |
| `SILICIUM_UEFI.fd` | EDK2 firmware volume reference output. |

### Pre-Flash UEFI Verification Checklist (`v1.1.0`)
- `DSDT.aml` compiled via `iasl -tc DSDT.asl` contains `BAT0`/`J6PB0001`, `BL00`/`J6PL0001`, `USB0`/`PNP0D20`/`USBH`, `WIFI`/`J6PW0001`/`_DIS` (enables Device Manager **Disable Device**), and `SDC2`.
- `FADT` has `Flags = 0x00100000` (S0ix **OFF**) and `ArmBootArch = 0x0001`.
- All **7/7** runtime drivers link `BaseDebugLibNull` and **none** link `RamFbSerialPortLib` (`ResetSystemRuntimeDxe` also has `TimerLib=False`).
- `.\out\Mu-j6primelte.img` ends with exact 16-byte ASCII `SEANDROIDENFORCE`.

---

## Step 3 — Build & Sign All 6 ARM64 Drivers & Brightness Tray (`/fd SHA256 /ph`)

`scripts/build_arm64_drivers.sh` builds `sec_ts_touch.sys`, `j6p_buttons.sys`, `j6p_gpt_filter.sys`, `j6p_battery.sys`, and `j6p_backlight.sys` (with `/SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP` so `j6p_battery` and `j6p_backlight` are strictly `NOT_PAGED`).

```powershell
wsl bash "./scripts/build_arm64_drivers.sh"
wsl bash "./scripts/build_j6p_wifi_arm64.sh"
wsl bash "./tools/j6p_brightness_tray/build_arm64_tray.sh"

$sdk      = "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
$signtool = "$sdk\signtool.exe"
$makecat  = "$sdk\makecat.exe"
$pfx      = ".\drivers\out_arm64\WoATestSign.pfx"

# Sign all 6 .sys drivers with /ph (Page Hashes REQUIRED for boot-start drivers!)
@(
    ".\drivers\out_arm64\sec_ts_touch\sec_ts_touch.sys",
    ".\drivers\out_arm64\j6p_buttons\j6p_buttons.sys",
    ".\drivers\out_arm64\j6p_gpt_filter\j6p_gpt_filter.sys",
    ".\drivers\out_arm64\j6p_wcnss_wifi\j6p_wcnss_wifi.sys",
    ".\drivers\out_arm64\j6p_battery\j6p_battery.sys",
    ".\drivers\out_arm64\j6p_backlight\j6p_backlight.sys"
) | ForEach-Object {
    & $signtool sign /f $pfx /p woatest /fd SHA256 /ph $_
    if ($LASTEXITCODE -ne 0) { throw "signtool failed: $_" }
}

# Build and sign catalogs (.cat) for online pnputil install
Copy-Item ".\drivers\j6p_wcnss_wifi\ndis\j6p_wcnss_wifi.cdf" ".\drivers\out_arm64\j6p_wcnss_wifi\" -Force
Push-Location ".\drivers\out_arm64\j6p_wcnss_wifi"
& $makecat -v j6p_wcnss_wifi.cdf
Pop-Location
& $signtool sign /f $pfx /p woatest /fd SHA256 ".\drivers\out_arm64\j6p_wcnss_wifi\j6p_wcnss_wifi.cat"
if ($LASTEXITCODE -ne 0) { throw "signtool failed on j6p_wcnss_wifi.cat" }

# Create/sign j6p_battery.cat and j6p_backlight.cat (SHA256 catalog v2) similarly using makecat + signtool
```

---

## Step 4 — Optional: PE Flags & Real `22000.318` Import Audit

If you modified driver source code, verify PE flags (`/TSAWARE:NO`, `.reloc`, checksum, signature) and 100% real `22000.318` kernel exports:

```powershell
# Extract the 4 reference binaries from Windows 11 21H2 ARM64 ESD (Index 6), e.g. with 7-Zip:
7z e ".\22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd" `
    6\Windows\System32\ntoskrnl.exe `
    6\Windows\System32\drivers\hidclass.sys `
    6\Windows\System32\drivers\ndis.sys `
    6\Windows\System32\drivers\battc.sys `
    -o".\reference\win11_arm64_ref"

# (Or copy them from W:\Windows\System32\ and W:\Windows\System32\drivers\ after dism /Apply-Image.)
wsl bash "./scripts/audit_arm64_drivers.sh"
```

Confirm **`ALL AUDITS PASSED!`** (`sec_ts_touch` 31/31, `j6p_buttons` 26/26, `j6p_gpt_filter` 26/26, `j6p_wcnss_wifi` 55/55, `j6p_battery` 40/40, `j6p_backlight` 25/25).

---

## Step 5 — Optional: Package GitHub Release ZIP

To create a clean, audited end-user archive (`j6primelte-woa-v1.1.0-release.zip` + `SHA256SUMS.txt`) containing **only** the repo source, `out\Mu-j6primelte.img`, the 6 signed ARM64 drivers + `j6p_brightness_tray.exe`, and public `WoATestSign.cer` (strictly blocking `.pfx`, `firmware/`, `mac.info`, `.esd`, `.vhd`, `backups/`, etc.):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\package_release_zip.ps1" -Version "v1.1.0"
```

Once everything is built and signed on your PC, proceed to **[INSTALL.md](INSTALL.md) → Step 1** to back up your device and deploy.
