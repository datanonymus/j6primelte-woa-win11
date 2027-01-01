# Windows 11 ARM64 for Samsung Galaxy J6+ (`SM-J610F` / `j6primelte`)

**Release `v1.3.0` — maintained by `datanonymus`**

Native UEFI (`Mu-Silicium`) + **7 custom signed ARM64 Windows kernel drivers** + native Fluent brightness tray utility bringing **Windows 11 Pro ARM64 (21H2–23H2)** to the **Samsung Galaxy J6+ (`SM-J610F`, Qualcomm MSM8917 Snapdragon 425, 3/32 GB & 4/64 GB variants)** — with working **internal speaker audio (ADSP + PM8937 5.0V Boost)**, **802.11b/g/n internal Wi-Fi**, **MicroSD (cold-boot)**, **10-point multitouch**, **hardware buttons with display wake (`F24`)**, **native Battery & Fuel Gauge**, **33W dynamic fast charging**, **hardware LCD backlight with display-off power save + Fluent tray app**, **USB 2.0 High-Speed (480 Mbps) OTG with reboot-free hot-plug**, RDP access, and clean shutdown/reboot.

> **Variant note:** Both **3/32 GB** and **4/64 GB** eMMC layouts are supported automatically in both UEFI (`J6pSdhciDxe`) and Windows (`j6p_gpt_filter.sys` + `scripts/install/03_deploy_win11_vhd.ps1`). On **64 GB** models, open **Disk Management -> Extend Volume `C:`** after first boot to claim the full `~53.6 GiB` partition. On **4 GB RAM** models, Windows currently reports `~3 GB` (`2.70 GB usable`) under the existing MemoryMap.

> [!CAUTION]
> **READ BEFORE PROCEEDING**
> - **ONLY Windows 11 23H2 (`22631.x`) ARM64 and below (`21H2–23H2`) is supported.** **DO NOT use Windows 11 24H2** — the Snapdragon 425 Cortex-A53 is ARMv8.0 and lacks ARMv8.1 instructions required by 24H2.
> - **Back up your device first!** Always dump `efs` (`p22`), `modem` (`p44`), `apnhlos` (`p45`), `boot` (`p23`), `dtbo` (`p25`), and raw GPT before making any changes.
> - **This repository distributes source code, ACPI tables, docs, and scripts ONLY.** It contains **NO** Windows ISO/ESD, **NO** `.vhd` images, **NO** private signing keys (`.pfx`), and **NO** proprietary Samsung/Qualcomm firmware blobs (`wcnss.*`, `adsp.*`, `WCNSS_qcom_wlan_nv.bin`, `mac.info`). You extract firmware directly from your own phone.
> - Flashing custom boot images and repartitioning/formatting storage carries risk of data loss. Proceed at your own risk.

---

## Hardware Status

| Component | Status | Notes |
| --- | --- | --- |
| Windows 11 Pro ARM64 (`21H2–23H2`, `22000.x`–`22631.x`) | **Working** | Full desktop boot without USB OTG required |
| CPU (`4x Cortex-A53`) | **Working** | All 4 cores running at `1.40 GHz` |
| RAM (`3 GB` / `4 GB` LPDDR3) | **Working** | `2.70 GB` usable under 4 GB physical address space (`4 GB` models currently limited to `~3 GB` by MemoryMap) |
| Display (`S6D7AT0B01`, `720x1480`) | **Working** | SimpleFB relocated 32-bit BGRX8888 framebuffer (`0xA9000000`, 5 MB) |
| Touchscreen (`sec_ts` @ I2C2 `0x48`) | **Working** | 10-point multitouch HID minidriver (`sec_ts_touch.sys`) |
| Physical Buttons (`Power`, `Vol+`, `Vol-`) | **Working** | Direct-MMIO TLMM + PM8937 SPMI HID minidriver (`j6p_buttons.sys 1.1.1.0`, `ACPI\SAMK0001`); Power button sends `F24` pulse + `PoSetSystemState` for display wake |
| eMMC Storage (GPT RAM Overlay) | **Working** | Stock GPT untouched (`p50=ESP`, `p53=WIN`, `j6p_gpt_filter.sys`, 32 GB & 64 GB in both UEFI & Windows) |
| MicroSD Card (`SDCC2` @ `0x07864000`) | **Working (Cold-Boot)** | 50 MHz High Speed 4-bit; card must be inserted before boot |
| Internal Wi-Fi (`WCNSS / WCN3610`) | **Working** | NDIS 6.40 `802.11b/g/n` + RX A-MPDU (`~19.9 Mbps down / 11.1 Mbps up`, 8 ms ping) |
| Internal Speaker Audio (`Cajon` + ADSP/QDSP6) | **Working** | `j6p_cajon_audio.sys 1.3.0.0` (`PortCls`/`WaveRT`, `ACPI\J6PA0001`), ADSP PIL live handoff, PM8937 `CAJON_2_0` 5.0V Speaker Boost, warm-codec session reuse (`StartupMs ~31 ms`, `0` underruns) |
| Battery & Fuel Gauge (`S2MU005` `0x3B`/`0x3D`) | **Working** | `j6p_battery.sys` + `battc.sys`, native Windows Taskbar battery icon (`ACPI\J6PB0001`) |
| Fast Charging (33W adapter tested) | **Working** | Dynamic `DCP`/`CDP` (`1000/1150 mA`, `MIVR 4300 mV`) <-> `SDP` (`500/500 mA`) switching; S2MU005 die foldback |
| Backlight Brightness (`TI LM3632A` `0x11`) | **Working** | `j6p_backlight.sys 1.1.1.0` (`ACPI\J6PL0001`, auto display-off power save) + `j6p_brightness.ps1` + Fluent `j6p_brightness_tray.exe` |
| USB 2.0 High-Speed OTG (`480 Mbps`) | **Working** | ChipIdea EHCI + SNPS Femto PHY (`ULPI 0x81=0x33, 0x82=0x14`); tested `Kingston XS1000` 1 TB @ **`25.35 MB/s`** raw read + reboot-free hot-plug OTG <-> Charging |
| Remote Desktop (RDP) | **Working** | Configured automatically by `scripts/install/Install_WiFi_And_RDP.cmd` |
| Clean Reboot / Shutdown | **Working** | Verified >15 min heavy-load Reboot (`FADT` S0ix OFF, `DO_POWER_PAGABLE` fix), clean OTG shutdown (`0xB8=ONE_SHOT`), and clean warm-codec audio teardown on `D3`/Shutdown |
| 3.5mm Headphone Jack / Microphone | **Not Working / Planned** | Internal speaker playback only in `v1.3.0` |
| Adreno 308 GPU Acceleration | **Planned** | Currently uses Microsoft Basic Display Adapter |
| MicroSD Hot-Plug | **Planned** | Needs `GPIO 67` card-detect driver |
| Battery Thermistor (`Tbat` via `MPP4`) | **Not Working / Planned** | Not read on Windows yet; charging capped at `1000/1150 mA` + IC die foldback |
| Bluetooth | **Not Working** | Shares WCNSS hardware |
| Camera / Sensors / Cellular (Modem) | **Not Working** | Not ported |
| Sleep / Modern Standby (S0ix) | **Not Working** | Intentionally disabled in `FADT` to prevent shutdown/idle hangs |

---

## Quick Start Workflows (2 Steps: PC TWRP -> 1-Click Desktop `.cmd`)

Download **`j6primelte-woa-v1.3.0-release.zip`** from **GitHub Releases**, extract it to a short folder (e.g., `D:\J6P_WoA`), boot your Galaxy J6+ into **TWRP Recovery**, and open **PowerShell** inside the extracted folder (add `-AdbPath "C:\path\to\adb.exe"` if `adb.exe` is not on `PATH`). All 3 workflows end with a single double-click on the Windows Desktop — **no manual file copying needed**:

1. **Fresh Install (New Setup):** Run in TWRP (Administrator PowerShell), then double-click **`Install_WiFi_And_RDP.cmd`** on the Windows Desktop (sets up Wi-Fi, RDP, and Brightness Tray; all 7 signed kernel drivers are injected offline). Full details in **[docs/INSTALL.md](docs/INSTALL.md)**:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\01_backup_device.ps1"
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\02_extract_firmware.ps1"
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\03_deploy_win11_vhd.ps1" -Mode VHD -EsdPath ".\win11_arm64.esd" -ImageIndex 6
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\install\04_flash_uefi_firmware.ps1"
   ```
   *(Replace `-EsdPath` with the exact filename of your Windows 11 `21H2–23H2` ARM64 `.esd` file inside `D:\J6P_WoA\`, or rename the file to `win11_arm64.esd`.)*
2. **Quick Upgrade (`v1.2.0` -> `v1.3.0`):** Run in TWRP, then double-click **`Install_J6P_Audio_v1.3.0.cmd`** on the Windows Desktop:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\update\update_v1.2_to_v1.3.ps1"
   ```
3. **Full Driver / UEFI / Firmware Repair or Upgrade (`v1.0.0` / `v1.1.0` -> `v1.3.0`):** Run in TWRP, then double-click **`Install_All_J6P_Drivers_v1.3.0.cmd`** on the Windows Desktop:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".\scripts\update\install_all_drivers.ps1"
   ```

---

## Release History

- **`v1.3.0` (Current):** Added Qualcomm Cajon internal speaker audio (`j6p_cajon_audio.sys 1.3.0.0`, ADSP PIL live handoff `J6pAdspDxe`, `AUD0` DSDT, PM8937 `CAJON_2_0` 5.0V Boost, warm-codec session reuse), reorganized `scripts/` into `install/`, `update/`, `diag/`, `dev/`, added automatic TWRP upgrade/repair scripts, and unified English documentation.
- **`v1.2.0`:** Added 64 GB dynamic GPT overlay in UEFI `J6pSdhciDxe`, `j6p_buttons.sys 1.1.1.0` (`F24` display wake-up), and `j6p_backlight.sys 1.1.1.0` (`GUID_CONSOLE_DISPLAY_STATE` auto display-off).
- **`v1.1.0`:** Added `S2MU005` battery & fuel gauge (`j6p_battery.sys`), 33W dynamic charging (`DCP`/`CDP`/`SDP`), `LM3632A` hardware backlight (`j6p_backlight.sys` + `j6p_brightness_tray.exe`), USB 2.0 High-Speed 480 Mbps OTG, and reboot-free OTG/Charger hot-plug state machine.
- **`v1.0.0`:** Initial release with Mu-Silicium UEFI, ACPI, eMMC GPT RAM overlay (32/64 GB), 10-point touch, physical buttons, WCN3610 Wi-Fi, RDP, clean reboot/shutdown, and MicroSD (`SDCC2` cold-boot).

---

## Repository Structure

```text
j6primelte-woa-win11/
├── README.md                        # Overview, hardware matrix, release history, credits
├── docs/
│   ├── INSTALL.md                   # End-user guide (Fresh install, v1.2->v1.3 upgrade, repair)
│   ├── BUILD.md                     # Developer guide: build UEFI, 7 ARM64 drivers & tray app
│   ├── KNOWN_ISSUES.md              # Remaining limitations & Help Wanted
│   ├── TECHNICAL_NOTES.md           # Low-level kernel/UEFI discoveries & fixes
│   └── WHAT_I_DID_TO_MAKE_IT_WORK.md # Engineering post-mortem (I2C, Backlight, OTG, ADSP Audio)
├── uefi/
│   ├── j6primeltePkg/               # Mu-Silicium platform package (WCNSS, ADSP PIL, SDCC2, USB)
│   └── Configs/j6primelte.toml
├── acpi/
│   ├── Platforms/Samsung/j6primelte/ # DSDT.asl (AUD0, BAT0, BL00, USB0, WIFI, SDC2)
│   └── Silicon/Qualcomm/MSM8917/     # FADT.aslc (S0ix OFF), MADT, GTDT, DBG2
├── drivers/
│   ├── common/                      # ARM64 WDM/PortCls ABI headers & 22000.318 baseline .def files
│   ├── j6p_gpt_filter/              # Boot-start GPT RAM overlay (32/64 GB) & DO_POWER_PAGABLE fix
│   ├── sec_ts_touch/                # 10-point I2C2 touch HID minidriver
│   ├── j6p_buttons/                 # Power (F24 wake) / Vol+ / Vol- HID minidriver
│   ├── j6p_wcnss_wifi/              # NDIS 6.40 WCN3610 802.11b/g/n + RX A-MPDU driver
│   ├── j6p_battery/                 # S2MU005 battery miniclass + hot-plug OTG/CHG driver
│   ├── j6p_backlight/               # TI LM3632A hardware backlight driver (auto display-off)
│   └── j6p_cajon_audio/             # Cajon WaveRT/PortCls speaker audio driver (v1.3.0.0)
├── tools/
│   └── j6p_brightness_tray/         # Native Win32 ARM64 Fluent layered brightness tray app
├── windows/
│   └── unattend.xml                 # Offline OOBE bypass & touch-keyboard defaults
└── scripts/
    ├── install/                     # Fresh install (01..04, Wi-Fi/RDP, tray installer, GPT tools)
    ├── update/                      # TWRP upgraders (update_v1.2_to_v1.3, install_all_drivers)
    ├── diag/                        # Diagnostics & utilities (battery_diag, j6p_brightness, etc.)
    └── dev/                         # Build, audit, test-cert & release packaging scripts
```

---

## Documentation

- **[docs/INSTALL.md](docs/INSTALL.md)** — **End-User Guide** covering fresh install, quick `v1.2.0` -> `v1.3.0` upgrade, and full driver repair/sync.
- **[docs/BUILD.md](docs/BUILD.md)** — **Build from Source Guide** for developers (WSL2, `WSLENV`, `iasl`, all 7 ARM64 kernel drivers + `j6p_brightness_tray.exe`, `/ph` signing, import audit, release packaging).
- **[docs/WHAT_I_DID_TO_MAKE_IT_WORK.md](docs/WHAT_I_DID_TO_MAKE_IT_WORK.md)** — **Engineering Post-Mortem** covering open-drain I2C fixes, `LM3632A` backlight, 480 Mbps USB OTG, OTG/Charger hot-plug, and Qualcomm Cajon ADSP speaker audio.
- **[docs/TECHNICAL_NOTES.md](docs/TECHNICAL_NOTES.md)** — Low-level kernel/UEFI lessons learned (`/TSAWARE:NO`, `.reloc`, `/ph`, `CMD28` GPT overlay, `SMC64`, `unkInd=312`, and the 15-minute shutdown hang fix).
- **[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)** — Remaining limitations and areas open for pull requests.

---

## Credits & Acknowledgments

- **[bargmy](https://github.com/bargmy)** — `J250_Windows_Drivers` (WCN3610 Wi-Fi driver foundation & MSM8917 Cajon/Adreno research) and MSM8917 UEFI / PIL reference (`kernel_samsung_msm8917_UEFI`).
- **[Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** — UEFI framework and MSM8917 ACPI templates.
- **[skglab-dev](https://github.com/skglab-dev)** — Early Snapdragon 425/435 WoA research and driver patterns.
- **[ishu110901](https://github.com/ishu110901)** — Tester, helped identify bugs and provided the necessary information to fix the partitioning issue on the 64 GB variant.
- **AI Agent Collaboration** — Developed transparently with AI coding agent assistance for cross-compilation debugging, disassembly verification, PE/COFF binary auditing, hardware reverse engineering, and documentation.
