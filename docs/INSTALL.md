# Installation & Upgrade Guide — Windows 11 Pro ARM64 on Galaxy J6+ (`SM-J610F`)

This guide is for **end users** using the prebuilt **`j6primelte-woa-v1.3.0-release.zip`** package from **GitHub Releases** — **no WSL2, Windows SDK, WDK, or compiling required**.

If you want to generate your own test-signing certificate and compile UEFI + drivers from source, follow **[BUILD.md](BUILD.md)** first, then return here.

> [!CAUTION]
> **Critical Safety Rules**
> 1. **ONLY use Windows 11 23H2 (`22631.x`) ARM64 and below (`21H2–23H2`, Pro edition).** **DO NOT use 24H2** (Snapdragon 425 Cortex-A53 is ARMv8.0 and lacks ARMv8.1 instructions required by 24H2).
> 2. **NEVER flash over `recovery` (`mmcblk0p24`, TWRP), `dtbo` (`mmcblk0p25`), or modify PIT/Odin partitions.**
> 3. **ONLY flash `Mu-j6primelte.img` to `boot` (`mmcblk0p23`).**
> 4. **Always back up your device first** before formatting or writing any partition.
> 5. When entering TWRP from an existing Windows 11 installation, always use **Restart** (not Shutdown) so Windows Fast Startup does not leave the NTFS volume locked read-only.

---

## Choose Your Workflow (All Follow 2 Steps: PC TWRP -> 1-Click Desktop `.cmd`)

Every workflow runs a PowerShell script from your PC while the phone is in TWRP, then finishes with **one double-click** on the Windows Desktop — **no manual file copying to the phone required**:

| Situation | Recommended Path |
| --- | --- |
| Brand-new installation on a Galaxy J6+ (32 GB or 64 GB) | **[Workflow A — Fresh Install](#workflow-a--fresh-install)** (`scripts/install/01..04` -> `Install_WiFi_And_RDP.cmd`) |
| Already running **`v1.2.0`** and want to add Speaker Audio (`v1.3.0`) | **[Workflow B — Quick Upgrade `v1.2.0` -> `v1.3.0`](#workflow-b--quick-upgrade-v120--v130)** (`update_v1.2_to_v1.3.ps1` -> `Install_J6P_Audio_v1.3.0.cmd`) |
| Running **`v1.0.0` / `v1.1.0`** or repairing missing/broken drivers | **[Workflow C — Full Repair / Sync to `v1.3.0`](#workflow-c--full-repair--sync-to-v130)** (`install_all_drivers.ps1` -> `Install_All_J6P_Drivers_v1.3.0.cmd`) |

---

## Workflow A — Fresh Install

### Step 0 — Prepare Files on Your PC
- **Phone:** Samsung Galaxy J6+ (`SM-J610F` / `j6primelte`, **3/32 GB** or **4/64 GB**), bootloader unlocked, **TWRP** installed on `recovery` (`mmcblk0p24`).
- **PC:** Windows 10/11 (PowerShell as **Administrator**), USB cable (**no USB OTG cable needed**), `adb.exe` (Android Platform Tools).
- **Release Package:** Extract `j6primelte-woa-v1.3.0-release.zip` to a short folder (e.g., `D:\J6P_WoA`).
- **Windows 11 ARM64 ESD (`21H2–23H2`, `<= 22631.x`, NO `24H2`):** Place your Windows 11 ARM64 `.esd` (e.g., `win11_arm64.esd`) inside `D:\J6P_WoA\`. Verify the **Windows 11 Pro** index with `dism /Get-WimInfo /WimFile:<path>.esd` (usually **Index `6`**).

Open **PowerShell as Administrator**, change into the extracted folder, and add `adb.exe` to `PATH`:

```powershell
cd D:\J6P_WoA
# Replace with the actual path to your platform-tools folder (or pass -AdbPath to each script):
$env:PATH = "C:\platform-tools;" + $env:PATH
adb version
adb devices
```

> **Check connection:** With your phone booted into TWRP and connected over USB, `adb devices` **must** list `<serial>    recovery` before proceeding. If the list is empty, try a different USB data cable/port or install the Samsung Android USB Drivers.

### Step 1 — Mandatory Full Backup (Phone in TWRP)
Power off your J6+ (or tap **Restart**), then press and hold **Volume Up + Power** until the **TWRP Recovery** screen appears. Connect USB and run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\01_backup_device.ps1"
```

This creates a timestamped, SHA-256-verified backup under `.\backups\j6primelte_<timestamp>\`:
- `gpt_first_2mb.bin` (protective MBR + primary GPT)
- 13 critical partitions resolved via `by-name/*`: `fsg`, `modemst1`, `modemst2`, `param`, **`efs`**, **`boot`**, **`recovery`**, **`dtbo`**, `fsc`, `persist`, `dsp`, **`modem`**, **`apnhlos`**.

<details>
<summary>Manual adb/dd backup equivalent (binary-safe via <code>cmd /c</code> — <code>01_backup_device.ps1</code> is strongly recommended)</summary>

> **Warning:** Do **not** use PowerShell 5.1's `>` redirection directly on `adb exec-out` binary streams — PowerShell 5.1 converts redirected output to UTF-16LE text and silently corrupts raw partition images. Always wrap the redirection in `cmd /c`:

```powershell
mkdir .\backups\manual -Force | Out-Null
cmd /c 'adb exec-out "dd if=/dev/block/mmcblk0 bs=1048576 count=2 2>/dev/null" > .\backups\manual\gpt_first_2mb.bin'
foreach ($p in @("22:efs","23:boot","24:recovery","25:dtbo","44:modem","45:apnhlos")) {
    $num, $name = $p.Split(':')
    cmd /c "adb exec-out `"dd if=/dev/block/mmcblk0p$num bs=1048576 2>/dev/null`" > .\backups\manual\${name}_mmcblk0p${num}.img"
}
```
</details>

Store this backup safely. It is your **only** recovery path for IMEI/EFS and stock Android.

### Step 2 — Extract Stock WCNSS & ADSP Firmware + Device MAC (Phone in TWRP)
While still in **TWRP**, pull your own device's proprietary firmware blobs (read-only):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\02_extract_firmware.ps1"
```

This populates:
- `.\firmware\wcnss_j6p\`: `wcnss.mdt`, `wcnss.b*` from `apnhlos` (`mmcblk0p45`, fallback `modem`), WLAN NV/config from `vendor`, `nv\mac.info` from `efs`, and locally generated `WCNSS_mac_cfg.bin` (`2,108 B`) stamped with your own MAC address.
- `.\firmware\adsp_j6p\`: `adsp.mdt` and all `adsp.b*` blobs from `modem` (`mmcblk0p44`, fallback `apnhlos`).

### Step 3 — Offline Windows 11 ARM64 Deployment (No USB OTG)
The J6+ uses a **non-destructive GPT RAM Overlay** that leaves your physical eMMC GPT 100% stock:

| Partition | Stock Name | Size | Windows Role (Overlay) |
| --- | --- | --- | --- |
| `mmcblk0p23` | `boot` | 32 MiB | `Mu-j6primelte.img` UEFI |
| `mmcblk0p24` | `recovery` | 32 MiB | **TWRP (UNTOUCHED)** |
| `mmcblk0p50` | `cache` | **300 MiB** | **EFI System Partition (FAT32 ESP)** |
| `mmcblk0p53` | `userdata` | **24.51 GiB** (32 GB) / **~53.6 GiB** (64 GB) | **Windows 11 OS (NTFS `C:`)** |

> If `.\out\j6plus_guids.txt` does not exist yet, `03_deploy_win11_vhd.ps1` automatically creates it with the stock `SM-J610F` `p50`/`p53` overlay GUIDs.

> [!WARNING]
> This step **erases all data on `cache` (`p50`) and `userdata` (`p53`)**. Make sure your phone is in **TWRP** and PowerShell is running as **Administrator**.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\03_deploy_win11_vhd.ps1" `
    -Mode VHD `
    -EsdPath ".\win11_arm64.esd" `
    -ImageIndex 6
```

> **Note:** Replace `-EsdPath` above with the exact filename of your Windows 11 `21H2–23H2` ARM64 `.esd` file inside `D:\J6P_WoA\` (or rename your `.esd` file to `win11_arm64.esd`). Verify the **Windows 11 Pro** index with `dism /Get-WimInfo /WimFile:<path>.esd` (usually **Index `6`**).

This creates a GUID-matched fixed VHD, applies Windows 11 Pro ARM64 (`21H2–23H2`), injects all **7 signed ARM64 drivers** (including boot-start `j6p_gpt_filter.sys` for 32/64 GB eMMC), installs `WoATestSign.cer` into offline `ROOT` + `TrustedPublisher`, sets `StartOverride\0 = 0` for `sdbus`/`sdstor`, configures ARM64 UEFI `BCD`, and streams both slices to `p50`/`p53` with exact byte-count verification.

> **Tip:** To re-flash an already-built `.\out\j6plus_deploy.vhd` without rebuilding it, pass `-FlashOnly`.

### Step 4 — Flash ESP Firmware + UEFI (`boot`) & Stage Desktop Installer
Still in **TWRP**, run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\04_flash_uefi_firmware.ps1"
```

This copies **both WCNSS (`\EFI\j6p_fw\wcnss\` + `live_handoff.flag`) and ADSP (`\EFI\j6p_fw\adsp\` + `adsp_live.flag`)** firmware onto ESP, flashes `.\out\Mu-j6primelte.img` to `boot` with SHA-256 readback, stages `j6p_brightness_tray.exe` + `install_brightness_tray.ps1` into `C:\J6P_Install\post_install\`, and drops **`Install_WiFi_And_RDP.cmd`** on the Windows Desktop.

> **Important:** In TWRP, tap **Reboot -> System** manually. Do **not** run `adb reboot`.

### Step 5 — First Boot: 1-Click Finish on Desktop (+ 64 GB Extend)
- **Be patient on first boot:** Windows 11 setup takes **2–5 minutes** and may **automatically restart once** while applying `unattend.xml` — let it finish and **do not force power-off**.
- `windows\unattend.xml` automatically bypasses OOBE and creates local Admin account **`J6Plus`** (blank password).
- **All 7 signed kernel drivers** (Touch, Buttons, GPT Filter, Wi-Fi, Battery, Backlight, Speaker Audio) were already injected offline in Step 3.
- Double-click **`Install_WiFi_And_RDP.cmd`** on the Desktop and tap **Yes** on the **UAC (User Account Control)** prompt — in one click it activates Wi-Fi (`EnableAmpdu=1`, MAC from `mac.info`), enables RDP (`TCP/UDP 3389`), and installs & starts the Fluent Brightness Tray (`C:\J6P_Install\post_install\`).
- After finishing (and rebooting Windows once if prompted), check the **Speaker, Wi-Fi, and Battery** icons in the bottom-right corner of the Taskbar to confirm everything is active.
- **64 GB variant:** Open **Disk Management** (`diskmgmt.msc`) -> right-click **`C:`** -> **Extend Volume** to claim the full `~53.6 GiB`.

---

## Workflow B — Quick Upgrade (`v1.2.0` -> `v1.3.0`)

Use this if your J6+ already runs **`v1.2.0`** and you only want to flash the `v1.3.0` UEFI, deploy ADSP firmware, and install **Speaker Audio (`j6p_cajon_audio.sys 1.3.0.0`)**.

1. From Windows, click **Start -> Restart** and hold **Volume Up + Power** to enter **TWRP** (avoids NTFS Fast Startup locks).
2. Connect USB and run from your extracted `v1.3.0` release folder (pass `-AdbPath "C:\path\to\adb.exe"` if `adb.exe` is not on `PATH`):
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\update\update_v1.2_to_v1.3.ps1"
   ```
   This automatically flashes `out\Mu-j6primelte.img` with SHA-256 readback, copies `adsp.mdt` + `adsp.b*` directly from `modem` (`mmcblk0p44`, RO, fallback `apnhlos`) to ESP `\EFI\j6p_fw\adsp\` + creates `adsp_live.flag`, stages `j6p_cajon_audio.{sys,inf,cat}` + `WoATestSign.cer` into `C:\J6P_Install\v1.3.0_audio\`, and drops **`Install_J6P_Audio_v1.3.0.cmd`** onto the Public Desktop.
3. In TWRP, tap **Reboot -> System**.
4. On the Windows Desktop, double-click **`Install_J6P_Audio_v1.3.0.cmd`** and tap **Yes** on the **UAC** prompt (auto-elevates, imports cert, installs driver via `pnputil`, saves log to `install.log`, removes the Desktop shortcut on success).
5. **Reboot Windows once** after installation completes, then check the **Speaker, Wi-Fi, and Battery** icons in the bottom-right corner of the Taskbar to confirm everything is active.

---

## Workflow C — Full Repair / Sync to `v1.3.0`

Use this if you are upgrading from **`v1.0.0` / `v1.1.0`** or need to refresh **all 7 drivers + UEFI + WCNSS/ADSP firmware + Brightness Tray**.

1. Enter **TWRP** using **Restart** from Windows (not Shutdown).
2. Connect USB and run (pass `-AdbPath "C:\path\to\adb.exe"` if `adb.exe` is not on `PATH`):
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\update\install_all_drivers.ps1"
   ```
   This flashes `out\Mu-j6primelte.img`, syncs `wcnss.*` from `apnhlos` (`mmcblk0p45`, RO, fallback `modem`) and `adsp.*` from `modem` (`mmcblk0p44`, RO, fallback `apnhlos`) to ESP (filling missing `WCNSS_qcom_wlan_nv.bin` / `WCNSS_qcom_cfg.ini` from `vendor`/`persist` RO without overwriting `WCNSS_mac_cfg.bin`), replaces `System32\drivers\j6p_gpt_filter.sys` (32/64 GB build) with SHA-256 verification, stages all 6 INF packages + `j6p_brightness_tray.exe` + `install_brightness_tray.ps1` + `WoATestSign.cer` into `C:\J6P_Install\all_v1.3.0\`, and drops **`Install_All_J6P_Drivers_v1.3.0.cmd`** onto the Public Desktop.
3. In TWRP, tap **Reboot -> System**.
4. On the Windows Desktop, double-click **`Install_All_J6P_Drivers_v1.3.0.cmd`** and tap **Yes** on the **UAC** prompt, then **Reboot Windows once** when finished. After reboot, check the **Speaker, Wi-Fi, and Battery** icons in the bottom-right corner of the Taskbar to confirm everything is active.

---

## Utilities & Diagnostics (`scripts/diag/`)

> **Where to run:** Run these commands **directly on the Galaxy J6+ inside Windows 11**. Copy the `scripts\diag\` folder to the phone if you want to run `battery_diag.ps1`, `j6p_brightness.ps1`, or `Toggle_Ampdu.cmd`. (`install_brightness_tray.ps1` is already pre-staged on the phone under `C:\J6P_Install\post_install\` on fresh installs, or `C:\J6P_Install\all_v1.3.0\` after a full sync.)

- **Battery / Charger / OTG Live Monitor:**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\diag\battery_diag.ps1"
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\diag\battery_diag.ps1" -Watch -IntervalSec 1
  ```
- **Hardware Brightness CLI / Slider (`\\.\J6pBacklight`, raw `[64..2047]`):**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\diag\j6p_brightness.ps1" -Get
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\diag\j6p_brightness.ps1" -Set 60
  ```
- **Fluent Brightness System Tray (no Admin required):**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\install_brightness_tray.ps1"
  powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\install_brightness_tray.ps1" -Uninstall
  ```
- **Wi-Fi RX A-MPDU Toggle:** Run `scripts\diag\Toggle_Ampdu.cmd` as Administrator.

---

## Returning to Stock Android
1. Boot into **TWRP** on `p24` (hold **Power + Volume Up**).
2. Restore your backed-up stock `boot` image:
   ```powershell
   adb push ".\backups\j6primelte_<timestamp>\boot_mmcblk0p23.img" /tmp/stock_boot.img
   adb shell "dd if=/tmp/stock_boot.img of=/dev/block/mmcblk0p23 bs=1048576 && sync && rm -f /tmp/stock_boot.img"
   ```
3. In TWRP: **Wipe -> Format Data** (`p53` back to ext4) and **Wipe -> Advanced Wipe -> Cache** (`p50` back to ext4).
4. Tap **Reboot -> System**.
