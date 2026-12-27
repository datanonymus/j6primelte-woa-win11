# Installation Guide — Windows 11 Pro 21H2 ARM64 on Galaxy J6+ (`SM-J610F`)

This guide is for **end users** installing from the prebuilt **`j6primelte-woa-v1.1.0-release.zip`** package on **GitHub Releases** — **no WSL2, Windows SDK, WDK, or compiling required**.

If you prefer not to trust the prebuilt test-signing certificate (`WoATestSign.cer`) and want to generate your own certificate and compile UEFI + drivers from source, follow **[BUILD.md](BUILD.md)** first, then return here at **Step 1**.

> [!CAUTION]
> **Critical Safety Rules**
> 1. **ONLY use Windows 11 21H2 (`22000.318` / `22000.x`, Pro Index `6`).** **DO NOT use 24H2** (Snapdragon 425 Cortex-A53 is ARMv8.0 and lacks ARMv8.1 instructions required by 24H2).
> 2. **NEVER flash over `recovery` (`mmcblk0p24`, TWRP), `dtbo` (`mmcblk0p25`), or modify PIT/Odin partitions.**
> 3. **ONLY flash `Mu-j6primelte.img` to `boot` (`mmcblk0p23`).**
> 4. **Always back up your device first (Step 1)** before formatting or writing any partition.

---

## Step 0 — Prepare Files on Your PC (Before Touching the Phone)

### What You Need
- **Phone:** Samsung Galaxy J6+ (`SM-J610F` / `j6primelte`, **3/32 GB** or **4/64 GB**), bootloader unlocked, **TWRP** installed on `recovery` (`mmcblk0p24`).
- **PC:** Windows 10/11 (PowerShell as **Administrator**), USB cable (**no USB OTG cable needed**).
- **Android Platform Tools (`adb.exe`)**
- **Release Package:** `j6primelte-woa-v1.1.0-release.zip` from **GitHub Releases** (includes prebuilt `out\Mu-j6primelte.img`, the 6 signed ARM64 drivers + `j6p_brightness_tray.exe` in `drivers\out_arm64\`, and public cert `drivers\out_arm64\WoATestSign.cer` — **no** `.pfx` private key, **no** Windows image, **no** proprietary firmware).
- **Windows 11 21H2 ARM64 ESD:** `22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd` (verify Windows 11 Pro index with `dism /Get-WimInfo /WimFile:<path>.esd` — usually **Index `6`**).

### Setup Folder & `adb` on `PATH`
1. Extract `j6primelte-woa-v1.1.0-release.zip` to a short folder (e.g., `D:\J6P_WoA`).
2. Place `22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd` directly inside `D:\J6P_WoA\`.
3. Open **PowerShell as Administrator**, `cd` into that folder, and make sure `adb.exe` is on `PATH` (to avoid `'adb' is not recognized`):

```powershell
cd D:\J6P_WoA
# Replace with the actual path to your platform-tools folder (or pass -AdbPath to each script):
$env:PATH = "C:\platform-tools;" + $env:PATH
adb version
```

---

## Step 1 — Mandatory Full Backup (Phone in TWRP)

Boot your J6+ into **TWRP Recovery**, connect USB, and run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\backup_j6plus.ps1"
```

This creates a timestamped, SHA-256-verified backup under `.\backups\j6primelte_<timestamp>\`:
- `gpt_first_2mb.bin` (protective MBR + primary GPT)
- 13 critical partitions: `fsg` (`p10`), `modemst1` (`p19`), `modemst2` (`p20`), `param` (`p21`), **`efs` (`p22`)**, **`boot` (`p23`)**, **`recovery` (`p24`)**, **`dtbo` (`p25`)**, `fsc` (`p29`), `persist` (`p31`), `dsp` (`p43`), **`modem` (`p44`)**, **`apnhlos` (`p45`)**.

<details>
<summary>Manual adb/dd backup equivalent (binary-safe via <code>cmd /c</code> — <code>backup_j6plus.ps1</code> is strongly recommended)</summary>

> **Warning:** Do **not** use PowerShell 5.1's `>` redirection directly on `adb exec-out` binary streams — PowerShell 5.1 converts redirected output to UTF-16LE text and **silently corrupts** raw partition images (`efs`, `boot`, etc.). Always wrap the redirection in `cmd /c` as shown below, or use `.\scripts\backup_j6plus.ps1`.

```powershell
mkdir .\backups\manual -Force | Out-Null
cmd /c 'adb exec-out "dd if=/dev/block/mmcblk0 bs=1048576 count=2 2>/dev/null" > .\backups\manual\gpt_first_2mb.bin'
foreach ($p in @("22:efs","23:boot","24:recovery","25:dtbo","44:modem","45:apnhlos")) {
    $num, $name = $p.Split(':')
    cmd /c "adb exec-out `"dd if=/dev/block/mmcblk0p$num bs=1048576 2>/dev/null`" > .\backups\manual\${name}_mmcblk0p${num}.img"
}
```
</details>

Store this backup somewhere safe. It is your **only** recovery path for IMEI/EFS and stock Android.

---

## Step 2 — Extract Stock WCNSS Firmware & Device MAC (Phone in TWRP)

While still in **TWRP**, pull your own device's Qualcomm WCNSS firmware blobs, WLAN NV config, and Wi-Fi MAC address (read-only):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\extract_stock_fw_twrp.ps1"
```

This populates `.\firmware\wcnss_j6p\`:
- **From `apnhlos` (`mmcblk0p45`, VFAT RO):** `wcnss.mdt`, `wcnss.b00`, `wcnss.b01`, `wcnss.b02`, `wcnss.b04`, `wcnss.b06`, `wcnss.b09`, `wcnss.b10`, `wcnss.b11`, `wcnss.b12`
- **From `vendor` (`mmcblk0p48`, ext4 RO):** `WCNSS_qcom_wlan_nv.bin`, `WCNSS_qcom_cfg.ini`, `WCNSS_wlan_dictionary.dat`, `WCNSS_cfg.dat`
- **From `efs` (`mmcblk0p22`, ext4 RO):** `nv\mac.info`
- **Generated locally:** `WCNSS_mac_cfg.bin` (`2,108 B`) — built from `drivers\j6p_wcnss_wifi\core\wcnss_expected_config.h` with **your own** MAC stamped at offsets `8..13`.

---

## Step 3 — Offline Windows 11 21H2 Deployment (No USB OTG)

The J6+ uses a **non-destructive GPT RAM Overlay** that leaves your physical eMMC GPT 100% stock:

| Partition | Stock Name | Size | Windows Role (Overlay) |
| --- | --- | --- | --- |
| `mmcblk0p23` | `boot` | 32 MiB | `Mu-j6primelte.img` UEFI |
| `mmcblk0p24` | `recovery` | 32 MiB | **TWRP (UNTOUCHED)** |
| `mmcblk0p50` | `cache` | **300 MiB** | **EFI System Partition (FAT32 ESP)** |
| `mmcblk0p53` | `userdata` | **24.51 GiB** (32 GB) / **~53.6 GiB** (64 GB) | **Windows 11 OS (NTFS `C:`)** |

> If `.\out\j6plus_guids.txt` does not exist yet, `deploy_win11_offline.ps1` **automatically creates it** with the stock `SM-J610F` `p50`/`p53` overlay GUIDs.

> [!WARNING]
> This step **erases all data on `cache` (`p50`) and `userdata` (`p53`)**. Make sure your phone is in **TWRP** and PowerShell is running as **Administrator**.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\deploy_win11_offline.ps1" `
    -Mode VHD `
    -EsdPath ".\22000.318.211104-1236.co_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd" `
    -ImageIndex 6
```

**What `deploy_win11_offline.ps1` does automatically:**
1. Creates a GUID-matched fixed VHD on your PC (`patch_vhd_guids.py`).
2. Applies **Windows 11 Pro 21H2 (`22000.318`, Index 6)** via `dism /Apply-Image`.
3. Injects signed `sec_ts_touch` and `j6p_buttons`, installs `j6p_gpt_filter.sys`, and copies `windows\unattend.xml`.
4. Installs `WoATestSign.cer` into offline `ROOT` + `TrustedPublisher` stores.
5. Configures Pagefile (`C:\pagefile.sys 0 0`), Minidump (`CrashDumpEnabled = 3`), `j6p_gpt_filter` **before `partmgr`** in `DiskDrive` `UpperFilters`, and **`StartOverride\0 = 0`** for both `sdbus` and `sdstor` (critical anti-BSOD `0x7B`).
6. Configures ARM64 UEFI `BCD` (`testsigning on`, `nointegritychecks on`, `bootlog yes`, `patch_bcd_native_gpt.py`).
7. Streams raw ESP (`p50`) and WIN (`p53`) slices over `adb forward` + `nc` + `gunzip` + `dd` with **drain-before-FIN** and exact byte-count verification.

> **Tip:** If you ever need to re-flash an already-built `.\out\j6plus_deploy.vhd` without rebuilding it, run:
> ```powershell
> powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\deploy_win11_offline.ps1" -Mode VHD -FlashOnly
> ```

---

## Step 4 — Flash ESP Firmware + UEFI (`p23`) & Stage Wi-Fi Installer

Still in **TWRP**, run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\deploy_phaseB2_twrp.ps1"
```

This does:
1. Mounts `p50` (ESP) → copies your `wcnss.*` blobs + `WCNSS_qcom_wlan_nv.bin` + `WCNSS_mac_cfg.bin` into `\EFI\j6p_fw\wcnss\` and creates `live_handoff.flag` (`J6P-REV7-LIVE`).
2. Checks the `SEANDROIDENFORCE` trailer and flashes **`.\out\Mu-j6primelte.img`** to `/dev/block/mmcblk0p23` (`boot` **only**) with SHA-256 readback verification.
3. Mounts `p53` (NTFS) → stages `j6p_wcnss_wifi.{sys,inf,cat}`, NV/cfg, and `mac.info` into `C:\J6P_Stage\wifi\` and copies `Install_WiFi_And_RDP.cmd` to the Desktop.

> **Important:** On TWRP, tap **Reboot → System** manually. Do **not** run `adb reboot` (Samsung bootloaders often loop back into Recovery).

---

## Step 5 — First Boot OOBE, Wi-Fi / RDP & Returning to Stock Android

### First Boot & OOBE
- `windows\unattend.xml` automatically bypasses online OOBE, creates local Admin account **`J6Plus`** (blank password), disables Hibernate/sleep, and enables the floating Touch Keyboard (`TabTip.exe`).
- **64 GB variant:** After reaching the desktop, open **Disk Management** (`diskmgmt.msc`) → right-click **`C:`** → **Extend Volume** to claim the full `~53.6 GiB`. (**4 GB RAM** variants currently see `~3 GB` / `2.70 GB usable` under the existing MemoryMap.)
- If you ever land on a network-required OOBE screen manually, press `Shift+F10` (or open Touch Keyboard) and run `OOBE\BYPASSNRO`.

### Activating Wi-Fi & Remote Desktop (RDP)
1. On the Windows Desktop, tap **`Install_WiFi_And_RDP.cmd`** (auto-elevates to Administrator).
2. It installs the signed Wi-Fi driver (`j6p_wcnss_wifi.inf` + `.cat`), reads your `C:\J6P_Stage\wifi\mac.info` (validating 12 hex digits), writes `NetworkAddress`, sets **`EnableAmpdu=1`**, restarts `ACPI\J6PW0001\0`, enables RDP (`TCP/UDP 3389`, `profile=any`), starts `WlanSvc` + `TermService`, and prints your IPv4 address.
3. Connect to a **2.4 GHz WPA2-Personal** Wi-Fi network.
4. From your PC, open `mstsc.exe`, enter the phone's IPv4 address, and sign in as **`J6Plus`**.
   - **Smooth RDP tip (3 GB RAM):** In `mstsc.exe` → **Show Options → Display**, lower resolution (e.g., `1280x720` or `1024x768`) and choose **High Color (16 bit)**.

### Returning to Stock Android
1. Boot into **TWRP** on `p24` (hold **Power + Volume Up**).
2. Restore your backed-up stock `boot` image:
   ```powershell
   adb push ".\backups\j6primelte_<timestamp>\boot_mmcblk0p23.img" /tmp/stock_boot.img
   adb shell "dd if=/tmp/stock_boot.img of=/dev/block/mmcblk0p23 bs=1048576 && sync && rm -f /tmp/stock_boot.img"
   ```
3. In TWRP: **Wipe → Format Data** (`p53` back to ext4) and **Wipe → Advanced Wipe → Cache** (`p50` back to ext4).
4. Tap **Reboot → System** to boot back into stock Android.

---

## Step 6 — Stage 2 Drivers: Battery / Hot-Plug OTG, Backlight & Brightness Tray

> [!IMPORTANT]
> **UEFI Requirement:** Stage 2 drivers require UEFI **`v1.1.0`** (`out\Mu-j6primelte.img` from the `v1.1.0` release) or newer flashed to `mmcblk0p23`. This UEFI build exposes `BAT0` (`ACPI\J6PB0001`), `BL00` (`ACPI\J6PL0001`), `USB0` (`ACPI\PNP0D20`), `WIFI` (`ACPI\J6PW0001`), and `SDC2` in `DSDT.aml`, and unconditionally applies Samsung's Femto PHY host tuning (`ULPI 0x81=0x33, 0x82=0x14`) so hot-plug OTG runs at 480 Mbps High-Speed without rebooting. When building UEFI from source in `v1.1.0`, the build outputs `out\Mu-j6primelte.img` directly with full Stage 2 support already included.

**Prerequisites (if installing on an existing Windows 11 image):**
- Ensure **Test Signing** is enabled (`bcdedit /set testsigning on`) and your `WoATestSign.cer` is installed in both `LocalMachine\Root` and `LocalMachine\TrustedPublisher`. (Offline installs created by `deploy_win11_offline.ps1` already have both configured.)
- To build `j6p_battery.{sys,cat}`, `j6p_backlight.{sys,cat}`, and `j6p_brightness_tray.exe` from source, see **[BUILD.md](BUILD.md)**.

### 6.1 — Install `j6p_battery` (Fuel Gauge + 33W Dynamic Charging + Hot-Plug OTG)
From an **elevated PowerShell / Command Prompt** on the phone, inside the folder containing `j6p_battery.inf`, `j6p_battery.sys`, and `j6p_battery.cat` (e.g., `drivers\out_arm64\j6p_battery\`):

```powershell
pnputil /add-driver ".\j6p_battery.inf" /install
```

Verify the native Windows battery icon appears on the Taskbar, and monitor S2MU005 (`0x3B` / `0x3D`) and the Phase 4C hot-plug State Machine in real time using `scripts\j6p_batt_diag.ps1`:

```powershell
# Single snapshot
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_batt_diag.ps1"

# Live monitor (1-second interval, Ctrl+C to stop)
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_batt_diag.ps1" -Watch -IntervalSec 1
```

Expected states under `[State Machine (Phase 4C)]`: `IDLE (0)`, `OTG (1)`, `CHG_DCP (2)` (`1000/1150 mA`, `MIVR 4300 mV`), `CHG_CDP (3)`, `CHG_SDP (4)` (`500/500 mA`), `FAULT_COOLDOWN (5)`, `SHUTDOWN (6)`.

### 6.2 — Install `j6p_backlight` (TI `LM3632A` Hardware Brightness)
From an **elevated PowerShell / Command Prompt** on the phone, inside the folder containing `j6p_backlight.inf`, `j6p_backlight.sys`, and `j6p_backlight.cat` (e.g., `drivers\out_arm64\j6p_backlight\`):

```powershell
pnputil /add-driver ".\j6p_backlight.inf" /install
```

Quick control via `scripts\j6p_brightness.ps1` (talks to `\\.\J6pBacklight`, kernel clamped `[64..2047]`):

```powershell
# Open compact WinForms slider GUI (5%..100%)
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_brightness.ps1"

# Read current brightness & read-only LM3632A registers
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_brightness.ps1" -Get

# Set by percentage (5..100) or raw 11-bit value (64..2047)
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_brightness.ps1" -Set 60
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\j6p_brightness.ps1" -Raw 1024
```

### 6.3 — Install Fluent Brightness System Tray (`j6p_brightness_tray.exe`)
No Administrator privileges are required. Place `scripts\install_brightness_tray.ps1` in the **same folder** as `j6p_brightness_tray.exe` (e.g., `drivers\out_arm64\j6p_backlight\`), then run:

```powershell
# Install to %LOCALAPPDATA%\J6P\, register HKCU Run autostart, and launch immediately
powershell -NoProfile -ExecutionPolicy Bypass -File ".\install_brightness_tray.ps1"

# Uninstall and remove autostart entry
powershell -NoProfile -ExecutionPolicy Bypass -File ".\install_brightness_tray.ps1" -Uninstall
```
