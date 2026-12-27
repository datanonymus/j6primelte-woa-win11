# Windows 11 21H2 ARM64 for Samsung Galaxy J6+ (`SM-J610F` / `j6primelte`)

**Release `v1.1.0` (Stage 2 — commit `2b13d55`) — maintained by `datanonymus`**

Native UEFI (`Mu-Silicium`) + custom ARM64 Windows kernel drivers bringing **Windows 11 Pro 21H2 (`22000.318`) ARM64** to the **Samsung Galaxy J6+ (`SM-J610F`, Qualcomm MSM8917 Snapdragon 425, 3/32 GB & 4/64 GB variants)** — with working **802.11b/g/n internal Wi-Fi**, **MicroSD (cold-boot)**, **10-point multitouch**, **hardware buttons**, **native Battery & Fuel Gauge**, **33W dynamic fast charging**, **hardware LCD backlight + Fluent tray app**, **USB 2.0 High-Speed (480 Mbps) OTG with reboot-free hot-plug**, RDP access, and clean shutdown/reboot.

> **Variant note:** Both **3/32 GB** and **4/64 GB** eMMC layouts are supported by `j6p_gpt_filter.sys` and `deploy_win11_offline.ps1`. On **64 GB** models, open **Disk Management → Extend Volume `C:`** after first boot to claim the full `~53.6 GiB` partition. On **4 GB RAM** models, Windows currently reports `~3 GB` (`2.70 GB usable`) under the existing MemoryMap.

> [!CAUTION]
> **READ BEFORE PROCEEDING**
> - **ONLY Windows 11 21H2 (`22000.318` / `22000.x`) ARM64 is supported.** **DO NOT use Windows 11 24H2** — the Snapdragon 425 Cortex-A53 is ARMv8.0 and lacks ARMv8.1 instructions required by 24H2.
> - **Back up your device first!** Always dump `efs` (`p22`), `modem` (`p44`), `apnhlos` (`p45`), `boot` (`p23`), `dtbo` (`p25`), and raw GPT before making any changes.
> - **This repository distributes source code, ACPI tables, docs, and scripts ONLY.** It contains **NO** Windows ISO/ESD, **NO** `.vhd` images, **NO** private signing keys (`.pfx`), and **NO** proprietary Samsung/Qualcomm firmware blobs (`wcnss.*`, `WCNSS_qcom_wlan_nv.bin`, `mac.info`). You extract firmware directly from your own phone.
> - Flashing custom boot images and repartitioning/formatting storage carries risk of data loss. Proceed at your own risk.

---

## Hardware Status

| Component | Status | Notes |
| --- | --- | --- |
| Windows 11 Pro 21H2 (`22000.318`) ARM64 | **Working** | Full desktop boot without USB OTG required |
| CPU (`4x Cortex-A53`) | **Working** | All 4 cores running at `1.40 GHz` |
| RAM (`3 GB` / `4 GB` LPDDR3) | **Working** | `2.70 GB` usable under 4 GB physical address space (`4 GB` models currently limited to `~3 GB` by MemoryMap) |
| Display (`S6D7AT0B01`, `720x1480`) | **Working** | SimpleFB relocated 32-bit BGRX8888 framebuffer (`0xA9000000`, 5 MB) |
| Touchscreen (`sec_ts` @ I2C2 `0x48`) | **Working** | 10-point multitouch HID minidriver (`sec_ts_touch.sys`) |
| Physical Buttons (`Power`, `Vol+`, `Vol-`) | **Working** | Direct-MMIO TLMM + PM8937 SPMI HID minidriver (`j6p_buttons.sys`, `ACPI\SAMK0001`) |
| eMMC Storage (GPT RAM Overlay) | **Working** | Stock GPT untouched (`p50=ESP`, `p53=WIN`, `j6p_gpt_filter.sys`, 32 GB & 64 GB) |
| MicroSD Card (`SDCC2` @ `0x07864000`) | **Working (Cold-Boot)** | 50 MHz High Speed 4-bit; card must be inserted before boot |
| Internal Wi-Fi (`WCNSS / WCN3610`) | **Working** | NDIS 6.40 `802.11b/g/n` + RX A-MPDU (`~19.9 Mbps ↓ / 11.1 Mbps ↑`, 8 ms ping) |
| Battery & Fuel Gauge (`S2MU005` `0x3B`/`0x3D`) | **Working** | `j6p_battery.sys` + `battc.sys`, native Windows Taskbar battery icon (`ACPI\J6PB0001`) |
| Fast Charging (33W adapter tested) | **Working** | Dynamic `DCP`/`CDP` (`1000/1150 mA`, `MIVR 4300 mV`) ↔ `SDP` (`500/500 mA`) switching; S2MU005 die foldback |
| Backlight Brightness (`TI LM3632A` `0x11`) | **Working** | `j6p_backlight.sys` (`ACPI\J6PL0001`) + `j6p_brightness.ps1` + Fluent `j6p_brightness_tray.exe` |
| USB 2.0 High-Speed OTG (`480 Mbps`) | **Working** | ChipIdea EHCI + SNPS Femto PHY (`ULPI 0x81=0x33, 0x82=0x14`); tested `Kingston XS1000` 1 TB @ **`25.35 MB/s`** raw read + reboot-free hot-plug OTG ↔ Charging |
| Remote Desktop (RDP) | **Working** | Configured automatically by `Install_WiFi_And_RDP.cmd` |
| Clean Reboot / Shutdown | **Working** | Verified >15 min heavy-load Reboot (`FADT` S0ix OFF, `DO_POWER_PAGABLE` fix) + deadlock-free OTG shutdown (`0xB8=ONE_SHOT` restores LPM offline charging) |
| Audio (`Cajon` codec + ADSP/QDSP6) | **Planned (Stage 3A)** | Next milestone; hardware matches MSM8917 Cajon reference |
| Adreno 308 GPU Acceleration | **Planned (Stage 3B)** | Currently uses Microsoft Basic Display Adapter |
| MicroSD Hot-Plug | **Planned** | Needs `GPIO 67` card-detect driver |
| Battery Thermistor (`Tbat` via `MPP4`) | **Not Working / Planned** | Not read on Windows yet; charging capped at `1000/1150 mA` + IC die foldback |
| Bluetooth | **Not Working** | Shares WCNSS hardware |
| Camera / Sensors / Cellular (Modem) | **Not Working** | Not ported |
| Sleep / Modern Standby (S0ix) | **Not Working** | Intentionally disabled in `FADT` to prevent shutdown/idle hangs |

---

## Key Features (Through Stage 2)

- **Zero-OTG deployment workflow** using a GUID-matched fixed VHD streamed over `adb forward` + `nc`.
- **Non-destructive GPT RAM Overlay** (`p50` `cache` = 300 MiB ESP, `p53` `userdata` = 24.51 GiB on 32 GB / `~53.6 GiB` on 64 GB) preserving stock GPT and TWRP on `p24`.
- **UEFI Rev-7 WCNSS Live Handoff** (`J6pWcnssDxe`) with TrustZone `SMC64` authentication (`PAS_ID=6`) and dynamic ACPI `_CRS` discovery.
- **Unified S2MU005 Hot-Plug Power State Machine (Phase 4C):** 500 ms fast poll (`0x49`/`0x4A`/`0x08`/`0x0B`/`0x0E`), instant `< 1 s` (0-debounce) 5.1V OTG cut-off on detach or fault, 1.0 s OTG attach debounce, 17-register Hard Whitelist (`0x16 VBAT_REG` strictly read-only), and backward-compatible 40-byte `IOCTL_J6P_BATT_DIAG_READ` diagnostics.
- **True USB 2.0 High-Speed (480 Mbps) OTG:** Dual Femto PHY POR + `133.33 MHz` clock + Samsung's `msm_otg_host_phy_tune` (`ULPI 0x81=0x33, 0x82=0x14`) applied unconditionally at boot so hot-plug OTG in Windows runs at full 480 Mbps without rebooting.
- **Strict Hardware Backlight Safety:** `j6p_backlight.sys` only writes `LM3632A` `0x04`/`0x05` (kernel clamped `[64..2047]`), never touches display bias/power rails, and ships with a native Win32 ARM64 Fluent tray utility (`j6p_brightness_tray.exe`).
- **Clean release builds:** No diagnostic color bars by default (gated behind `#ifdef J6P_SHUTDOWN_DIAG_BARS`).

---

## Roadmap

- **Stage 1 (Completed — `v1.0.0`):** Mu-Silicium UEFI, ACPI, eMMC GPT RAM overlay (32/64 GB), 10-point Touch, Physical Buttons, WCN3610 Wi-Fi, RDP, clean Reboot/Shutdown, MicroSD (`SDCC2` cold-boot).
- **Stage 2 (Completed — `v1.1.0`):** Battery & Fuel Gauge (`j6p_battery.sys`), 33W dynamic charging (`DCP/CDP/SDP`), `LM3632A` hardware backlight (`j6p_backlight.sys` + `j6p_brightness_tray.exe`), USB 2.0 High-Speed 480 Mbps OTG, and Phase 4C reboot-free hot-plug OTG ↔ Charging state machine.
- **Stage 3 (Planned):**
  - **3A — Audio:** Port `qualcomm_cajon_audio` (`PortCls`/`WaveRT` ARM64) + ADSP/QDSP6 PIL bring-up (`PAS_ID=1` @ `0x8C200000`).
  - **3B — GPU:** Investigate Adreno 308 WDDM ARM64 acceleration (`dxgkrnl` Win11 + Mesa `adreno308_compiler.dll`).
  - **Follow-ups:** MicroSD hot-plug (`GPIO 67`), `Tbat` thermistor (`MPP4`), and `j6p_buttons` HID System Wake Up (`0x83`) polish.

---

## Repository Structure

```text
j6primelte-woa-win11/
├── README.md                    # Overview, hardware matrix, roadmap, credits
├── docs/
│   ├── INSTALL.md               # End-user install guide (Stages 1 & 2)
│   ├── BUILD.md                 # Developer guide: build UEFI, 6 ARM64 drivers & tray app
│   ├── KNOWN_ISSUES.md          # Remaining limitations & Help Wanted
│   ├── TECHNICAL_NOTES.md       # Stage 1 kernel/UEFI discoveries & fixes
│   └── WHAT_I_DID_TO_MAKE_IT_WORK.md # Engineering post-mortem (I2C, Backlight, 480 Mbps OTG, Phase 4C)
├── uefi/
│   ├── j6primeltePkg/           # Mu-Silicium platform package (DXE, ResetSystemLib, WCNSS/SDCC2/USB)
│   └── Configs/j6primelte.toml
├── acpi/
│   ├── Platforms/Samsung/j6primelte/  # DSDT.asl (BAT0, BL00, USB0, WIFI, SDC2)
│   └── Silicon/Qualcomm/MSM8917/      # FADT.aslc (S0ix OFF), MADT, GTDT, DBG2
├── drivers/
│   ├── common/                  # ARM64 WDM ABI header & 22000.318 .def export files
│   ├── j6p_gpt_filter/          # Boot-start GPT RAM overlay & DO_POWER_PAGABLE fix
│   ├── sec_ts_touch/            # 10-point I2C2 touch HID minidriver
│   ├── j6p_buttons/             # Power / Vol+ / Vol- HID minidriver (ACPI\SAMK0001)
│   ├── j6p_wcnss_wifi/          # NDIS 6.40 WCN3610 802.11b/g/n + RX A-MPDU driver
│   ├── j6p_battery/             # S2MU005 battery miniclass + Phase 4C hot-plug OTG/CHG driver
│   └── j6p_backlight/           # TI LM3632A hardware backlight WDM driver
├── tools/
│   └── j6p_brightness_tray/     # Native Win32 ARM64 Fluent layered brightness tray app
├── windows/
│   └── unattend.xml             # Offline OOBE bypass & touch-keyboard defaults
└── scripts/                     # Backup, FW extraction, build, audit, diag & deploy scripts
```

---

## Documentation

- **[docs/WHAT_I_DID_TO_MAKE_IT_WORK.md](docs/WHAT_I_DID_TO_MAKE_IT_WORK.md)** — **Engineering Post-Mortem** covering Stage 1 foundations, the 16-second S2MU005 I2C open-drain reset trap, `LM3632A` backlight, unlocking 480 Mbps USB OTG (`msm_otg_host_phy_tune`), and Phase 4C hot-plug power management.
- **[docs/INSTALL.md](docs/INSTALL.md)** — **End-User Install Guide** (Stage 1 deployment + Stage 2 Battery/Hot-Plug OTG & Backlight installation).
- **[docs/BUILD.md](docs/BUILD.md)** — **Build from Source Guide** for developers (WSL2, `WSLENV`, `iasl`, all 6 ARM64 kernel drivers + `j6p_brightness_tray.exe`, `/ph` signing, import audit).
- **[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)** — Remaining limitations and areas open for pull requests.
- **[docs/TECHNICAL_NOTES.md](docs/TECHNICAL_NOTES.md)** — Stage 1 low-level kernel/UEFI lessons learned (`/TSAWARE:NO`, `.reloc`, `/ph`, `CMD28` GPT overlay, `SMC64`, `unkInd=312`, and the 15-minute shutdown hang fix).

---

## Credits & Acknowledgments

- **[bargmy](https://github.com/bargmy)** — `J250_Windows_Drivers` (WCN3610 Wi-Fi driver foundation & MSM8917 Cajon/Adreno research) and MSM8917 UEFI / PIL reference (`kernel_samsung_msm8917_UEFI`).
- **[Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** — UEFI framework and MSM8917 ACPI templates.
- **[skglab-dev](https://github.com/skglab-dev)** — Early Snapdragon 425/435 WoA research and driver patterns.
- **[ishu110901](https://github.com/ishu110901)** — Tester, helped identify bugs and provided the necessary information to fix the partitioning issue on the 64 GB variant.
- **AI Agent Collaboration** — Developed transparently with AI coding agent assistance for cross-compilation debugging, disassembly verification, PE/COFF binary auditing, hardware reverse engineering, and documentation.
