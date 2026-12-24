# Windows 11 21H2 ARM64 for Samsung Galaxy J6+ (`SM-J610F` / `j6primelte`)

**Release `v1.0.0` — maintained by `datanonymus`**

Native UEFI (`Mu-Silicium`) + custom ARM64 Windows kernel drivers bringing **Windows 11 Pro 21H2 (`22000.318`) ARM64** to the **Samsung Galaxy J6+ (`SM-J610F`, Qualcomm MSM8917 Snapdragon 425, 3/32 GB & 4/64 GB variants)** — including working **802.11b/g/n internal Wi-Fi (`WCNSS Pronto / WCN3610`)**, 10-point multitouch, hardware buttons, RDP access, and clean shutdown/reboot.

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
| Display (`S6D7AT0B01`, `720x1480`) | **Working** | Relocated 32-bit BGRX8888 framebuffer (`0xA9000000`, 5 MB) |
| Touchscreen (`sec_ts` @ I2C2 `0x48`) | **Working** | 10-point multitouch HID minidriver (`sec_ts_touch.sys`) |
| Physical Buttons (`Power`, `Vol+`, `Vol-`) | **Working** | Direct-MMIO TLMM + PM8937 SPMI HID minidriver (`j6p_buttons.sys`) |
| eMMC Storage (GPT RAM Overlay) | **Working** | Stock GPT untouched (`p50=ESP`, `p53=WIN`, `j6p_gpt_filter.sys`) |
| Internal Wi-Fi (`WCNSS / WCN3610`) | **Working** | NDIS 6.40 `802.11b/g/n` + RX A-MPDU (`~19.9 Mbps ↓ / 11.1 Mbps ↑`, 8 ms ping) |
| Remote Desktop (RDP) | **Working** | Configured automatically by `Install_WiFi_And_RDP.cmd` |
| Clean Reboot / Shutdown | **Working** | Verified 4/4 passes >15 min uptime & heavy RAM/pagefile load (`FADT` S0ix OFF, `DO_POWER_PAGABLE` fix) |
| Audio (ADSP / Speaker / Mic) | **Not Working / Help Wanted** | No audio driver ported yet |
| Battery / Charging (`s2mu005` @ I2C7 `0x3b`) | **Not Working / Help Wanted** | No battery miniport yet |
| Adreno 308 GPU Acceleration | **Not Working / Help Wanted** | Uses Microsoft Basic Display Adapter |
| USB OTG | **Not Working / Help Wanted** | Host controller driver not ported |
| Bluetooth | **Not Working / Help Wanted** | Shares WCNSS hardware |
| Camera / Sensors / Cellular | **Not Working / Help Wanted** | Out of scope for v1.0.0 |

---

## Key Features in `v1.0.0`

- **Zero-OTG deployment workflow** using a GUID-matched fixed VHD streamed over `adb forward` + `nc`.
- **Non-destructive GPT RAM Overlay** (`p50` `cache` = 300 MiB ESP, `p53` `userdata` = 24.51 GiB on 32 GB / `~53.6 GiB` on 64 GB) preserving stock GPT and TWRP on `p24`.
- **UEFI Rev-7 WCNSS Live Handoff** (`J6pWcnssDxe`) with TrustZone `SMC64` authentication (`PAS_ID=6`).
- **Dynamic ACPI `_CRS` handoff discovery** in `j6p_wcnss_wifi` to make porting to sibling MSM8917 devices (`J4+`, `J2 Pro`) straightforward.
- **No diagnostic color bars** in release builds (gated behind `#ifdef J6P_SHUTDOWN_DIAG_BARS`, default OFF).
- **Per-device MAC provisioning** from the user's own `efs` partition (`mac.info`), zero hardcoded personal MACs.

---

## Repository Structure

```text
j6primelte-woa-win11/
├── README.md                 # Overview, hardware matrix, credits
├── INSTALL.md                # End-user quick install (GitHub Release ZIP, no compiling)
├── KNOWN_ISSUES.md           # Minor remaining bugs & Help Wanted roadmap
├── docs/
│   ├── BUILD.md              # Developer guide: build UEFI & sign drivers from source
│   └── TECHNICAL_NOTES.md    # Deep-dive engineering discoveries & fixes
├── uefi/
│   ├── j6primeltePkg/        # Mu-Silicium platform package (DXE, ResetSystemLib, WCNSS PIL)
│   └── Configs/j6primelte.toml
├── acpi/
│   ├── Platforms/Samsung/j6primelte/  # DSDT.asl
│   └── Silicon/Qualcomm/MSM8917/      # FADT.aslc (S0ix OFF), MADT, GTDT, DBG2
├── drivers/
│   ├── common/               # ARM64 WDM ABI header & 22000.318 .def export files
│   ├── j6p_gpt_filter/       # Boot-start GPT RAM overlay & DO_POWER_PAGABLE fix
│   ├── sec_ts_touch/         # 10-point I2C2 touch HID minidriver
│   ├── j6p_buttons/          # Power / Vol+ / Vol- HID minidriver
│   └── j6p_wcnss_wifi/       # NDIS 6.40 WCN3610 802.11b/g/n + RX A-MPDU driver
├── windows/
│   └── unattend.xml          # Offline OOBE bypass & touch-keyboard defaults
└── scripts/                  # Backup, FW extraction, cert gen, build, audit, package & deploy scripts
```

---

## Documentation

- **[INSTALL.md](INSTALL.md)** — **End-User Quick Install** using the prebuilt GitHub Release ZIP (no WSL2, WDK, or compiling required).
- **[docs/BUILD.md](docs/BUILD.md)** — **Build from Source Guide** for developers (WSL2, `WSLENV`, `iasl`, WDK, `/ph` driver signing, optional import audit & release packaging).
- **[KNOWN_ISSUES.md](KNOWN_ISSUES.md)** — Remaining minor cosmetic issues and areas open for pull requests.
- **[docs/TECHNICAL_NOTES.md](docs/TECHNICAL_NOTES.md)** — Lessons learned (`/TSAWARE:NO`, `.reloc`, `/ph`, `CMD28` GPT overlay, `SMC64`, `unkInd=312`, and the 15-minute shutdown hang fix).

---

## Credits & Acknowledgments

- **[bargmy](https://github.com/bargmy)** — `J250_Windows_Drivers` (WCN3610 Wi-Fi driver foundation) and MSM8917 UEFI / PIL reference (`kernel_samsung_msm8917_UEFI`).
- **[Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** — UEFI framework and MSM8917 ACPI templates.
- **[skglab-dev](https://github.com/skglab-dev)** — Early Snapdragon 425/435 WoA research and driver patterns.
- **[ishu110901]([https://github.com/skglab-dev](https://github.com/ishu110901))** — Tester, helped me indentify bugs and provided the neccessary information to fix the partitioning issue in the 64GB version.
- **AI Agent Collaboration** — Developed transparently with AI coding agent assistance for cross-compilation debugging, disassembly verification, PE/COFF binary auditing, and documentation.
