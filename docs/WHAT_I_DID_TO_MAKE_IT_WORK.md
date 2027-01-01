# What I Did to Make It Work — Galaxy J6+ (`SM-J610F` / MSM8917) Engineering Post-Mortem

This is a concise, hands-on engineering log documenting every major hardware and kernel blocker solved from initial Windows 11 ARM64 bring-up (**`v1.0.0`**) through dynamic power/OTG (**`v1.1.0` / `v1.2.0`**) and **Qualcomm Cajon ADSP Speaker Audio (`v1.3.0`)**.

For step-by-step installation or upgrading, see [INSTALL.md](INSTALL.md). For loader/ABI notes, see [TECHNICAL_NOTES.md](TECHNICAL_NOTES.md).

---

## 1. Initial Bring-Up (`v1.0.0`)

- **UEFI & Memory Map (`Mu-Silicium`):** Relocated the 32-bit BGRX8888 SimpleFB display buffer to `0xA9000000` (5 MB, `720x1480`), raised all 4 Cortex-A53 cores to `1.40 GHz`, and disabled `LOW_POWER_S0_IDLE_CAPABLE` (S0ix) in `FADT.aslc` (`Flags = 0x00100000`, `ArmBootArch = 0x0001`).
- **Non-Destructive GPT RAM Overlay (`j6p_gpt_filter.sys`):** Stock Samsung eMMC GPT is never modified on disk. `p50` (`cache`, 300 MiB) becomes ESP and `p53` (`userdata`, 24.51 GiB on 32 GB / `~53.6 GiB` on 64 GB) becomes Windows `C:`; writes to GPT sectors return `STATUS_MEDIA_WRITE_PROTECTED`.
- **ARM64 Cross-Compile ABI Traps:** Passed `/TSAWARE:NO` to `lld-link` (clearing `0x8000`), preserved `.reloc` via a volatile anchor pointer (`g_RelocAnchor`), and signed all drivers with `/fd SHA256 /ph` (embedded page hashes required for boot-start `winload.efi`).
- **Internal Wi-Fi (`WCN3610`):** `J6pWcnssDxe` votes 6 RPM-SMD rails + Shared XO, boots WCNSS via TrustZone **`SMC64`** (`PAS_ID = 6`), validates `IRIS_ID = 0x91100004` / `WCNSS_CTRL 2.1.5.1`, and passes a Rev-7 live handoff page discovered dynamically from ACPI `_CRS`. Handling unsolicited `unkInd = 312` indications and enabling `802.11n` HT20 + RX A-MPDU pushed throughput from `1.5 Mbps` to **`~19.9 Mbps down / 11.1 Mbps up`**.
- **15-Minute Heavy-Load Shutdown Hang Fix:** Synchronized `DO_POWER_PAGABLE` in `IRP_MN_DEVICE_USAGE_NOTIFICATION` and waited for real `DiskS5Completion` / `PostS5D3Completion` in `j6p_gpt_filter.c`, passing **4/4 heavy-load 15+ minute Restart tests**.
- **MicroSD Cold-Boot (`SDCC2` @ `0x07864000`):** Powered `PM8917 L11/L12` at 2.95 V, clocked `GCC_SDCC2_APPS` to 50 MHz (`0x11F`), handled card-detect mismatch, and aligned `Caps0[15:8]` with the real 50 MHz clock so `sdbus.sys` stopped dividing by 4 (4-bit High Speed cold-boot).

---

## 2. The Open-Drain I2C Trap & 16-Second `S2MU005` Self-Reset

While testing **33W charging** and **5.1V USB OTG** on `S2MU005` (`0x3D` on bit-bang I2C `GPIO 18/19`), we caught a baffling failure:
- In UEFI, `S2MU005` kept `0x0E=0x14` (OTG boost 5.1V) and `0x10=0x12 / 0x15=0x16` (`1000/1150 mA` charging) rock-solid.
- Once Windows booted and `j6p_battery.sys` started polling, **all charger registers (`0x0E..0x19`) silently reset to POR (`500/450 mA`, OTG dead)** every **~16 seconds**, while MUIC registers (`0xB2`, `0xB5`, `0xB8`) did *not* reset!

**Root Cause:** Our bit-bang I2C helper saved and restored `TLMM_GPIO_CFG` (`saveSda`/`saveScl`) **after** clearing `GPIO_OUT = 0`. That restored `GPIO 18/19` (and `GPIO 20/21` on backlight) into **push-pull output LOW**, pinning `SDA` and `SCL` to `0 V` between transactions and triggering the `S2MU005` charger watchdog reset.

**Root Fix:** Removed `saveSda`/`saveScl` restoration completely across `J6pWcnssDxe.c`, `j6p_battery.c`, and `j6p_backlight.c`. Every I2C transaction leaves lines in **true open-drain high-impedance mode (`0x3U`, `OE=0`)**.

---

## 3. Hardware Backlight (`TI LM3632A`), Battery BSODs & Fluent Tray App

- **Strict Hardware Safety (`j6p_backlight.sys`, `ACPI\J6PL0001`):** On `i2c@22` (`GPIO 20/21`, address `0x11`), `j6p_backlight.c` only writes `0x04` (`BRT_LSB[2:0]`) and `0x05` (`BRT_MSB[7:0]`), hard-clamped in kernel to `[64 .. 2047]` during Display On, and zeroes `0x04`/`0x05` automatically on `GUID_CONSOLE_DISPLAY_STATE` Display Off (`v1.2.0`).
- **Two Real-Hardware BSODs Fixed in `j6p_battery.sys`:**
  1. **`0x2B PANIC_STACK_SWITCH`:** `CAD.sys` sent `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE` (`0x00294050`); `battc!BatteryClassIoctl` returned `STATUS_NOT_SUPPORTED` without completing the IRP, causing 22x recursive completion when forwarded to `ACPI.sys`. Fixed by completing non-ACPI `STATUS_NOT_SUPPORTED` IOCTLs directly.
  2. **`0xD1 DRIVER_IRQL_NOT_LESS_OR_EQUAL`:** Paged code/data accessed at `DISPATCH_LEVEL` under `KSPIN_LOCK`. Fixed by linking `j6p_battery.sys`, `j6p_backlight.sys`, and `j6p_cajon_audio.sys` with `/SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP` (`IMAGE_SCN_MEM_NOT_PAGED`).
- **Native Tray Utility (`tools/j6p_brightness_tray/`):** Built a standalone Win32 ARM64 Fluent layered brightness flyout (`j6p_brightness_tray.exe`) using `WS_EX_LAYERED` + `UpdateLayeredWindow` (32-bit PARGB) with 28 ms throttling, Registry persistence, and zero admin rights required (`scripts/install/install_brightness_tray.ps1`).

---

## 4. Breaking `VID_0000&PID_0001 (Port Reset Failed)` for USB 2.0 High-Speed (480 Mbps)

After fixing the open-drain I2C bug, **Full-Speed (12 Mbps)** devices worked immediately — but **every High-Speed (480 Mbps)** device failed in Windows with **`Error 43: Unknown USB Device (Port Reset Failed)` (`USB\VID_0000&PID_0001`)**.

1. **S2MU005 5.1V OTG Boost & MUIC Lock:** Conditional OTG enable when `ADC[4:0] == 0x00` and `VBUS|CHG == 0`, clearing `AUTO_SW` (`0xB2 = 0x13`), setting 1 MHz boost (`0x19 = 0x4C`), 1.5A OCP (`0x12 = 0x1F`), and 5.1V (`0x13 = 0x96`).
2. **Clocking, Dual Femto PHY POR & ACPI `_DSM`:** `GCC_USB_HS_SYSTEM` at `133.33 MHz` (`0x10B`), 2x POR clearing `SIDDQ`, `USB_PHY_CSR` (`0x0006C000`).
3. **The 50/50 Split Probe in UEFI:** Running a 55 ms EHCI `Port Reset` inside UEFI proved High-Speed Chirp succeeded (`HSP=1`, `PSPD=10b`) during `PR=1`, then dropped `PE=0` the instant `PR=0` deasserted — eliminating Windows `usbehci.sys` and `DSDT.asl`.
4. **The Breakthrough:** Live TWRP `dmesg` revealed Samsung's hidden Host-Mode override:
   ```text
   msm_otg_host_phy_tune: ULPI: 0x33 0x5d 0x2b 0x13 - original
   msm_otg_host_phy_tune: ULPI: 0x33 0x33 0x14 0x13 - modified
   ```
   Applying **`ULPI 0x81 = 0x33` and `ULPI 0x82 = 0x14`** after POR #2 kept `480 Mbps` locked in and mounted the **`Kingston XS1000` 1 TB SSD at `25.35 MB/s` raw sequential read**.

---

## 5. Reboot-Free OTG / Charger Hot-Plug (`v1.1.0`) & 64 GB / Wake Fixes (`v1.2.0`)

- **Unconditional Host PHY Tune in UEFI:** `J6pWcnssDxe.c` writes `ULPI 0x81=0x33, 0x82=0x14` on every boot without touching `ULPI 0x0A` pull-downs, leaving BC1.2 charger detection intact.
- **6-State Power Machine in `j6p_battery.c`:** `IDLE` / `OTG` / `CHG_DCP` / `CHG_CDP` / `CHG_SDP` / `FAULT_COOLDOWN` (+ `SHUTDOWN`) with 500 ms fast poll, instant `< 1 s` OTG cut-off, 1.0 s attach debounce, 17-register hard whitelist (`0x16 VBAT_REG` strictly read-only), and deadlock-free `DispatchShutdown` restoring `0xB8 = ONE_SHOT` for Android LPM offline charging.
- **Dynamic 64 GB GPT Overlay & Display Wake (`v1.2.0`):** `J6pSdhciDxe.c` now derives Backup GPT LBAs dynamically from the live eMMC (supporting both 32 GB and 64 GB), `j6p_buttons.sys 1.1.1.0` uses a one-shot `F24` pulse + `PoSetSystemState(0x07)` for display wake, and `j6p_backlight.sys 1.1.1.0` tracks `GUID_CONSOLE_DISPLAY_STATE`.

---

## 6. Qualcomm Cajon ADSP Speaker Audio (`v1.3.0`)

Bringing up internal speaker audio (`j6p_cajon_audio.sys 1.3.0.0`, `ACPI\J6PA0001`) took **four stacked layers** of UEFI, SMD/APR, DSP, and PM8937 analog fixes:

### UEFI ADSP PIL Bring-Up Traps (`J6pAdspDxe`)
- **ELF Relocation & Memory Map Abort:** Stock `adsp.mdt` is linked at `0x8A200000` (overlapping Modem), so `J6pAdspDxe` relocates all `13` segments (`10,958,505 B`) by `+0x02000000` into `0x8C200000..0x8DA00000` (zeroing 2 empty BSS segments `ph[06]`/`ph[16]`). Removing `HobOnlyNoCacheSetting` on `ADSP Region` in `MemoryMapLib.c` prevented EL1 Data Aborts prior to `PAS_ID = 1` (`SMC64`) authentication.
- **Two Stacked EDK2 Protocol Traps:** Installing the ordering protocol with a `NULL` interface pointer caused `CoreLocateProtocol()` to return `EFI_NOT_FOUND` indefinitely, while an unguarded `OnReadyToBoot` callback fired before FAT32 mounted ESP (`p50`) — leaving `J6pAdspDxe` silently dormant until replaced with a non-`NULL` marker pointer and `if (mWcnssAttempted)` gating.
- **Missing Analog Rail & RAM Overlap:** Added RPM-SMD voting for PM8917's analog charge-pump/PA rail `pm8917_s4` (`smpa4`, `2.05 V`, `470 mA`), and replaced upstream's hardcoded `PCM_ADDRESS = 0xD8042000` (inside active Windows RAM on J6+) with `0xA9541000` (handoff), `0xA9542000` (`12 KB` 3-period PCM DMA), and `0xA9545000` (`4 KB` trace ring) inside the existing `64 KB` `MEM_RES` block.

### SMD Transport, Crackling & Mid-Bring-Up Kernel Bugs (`1.0.0.0` -> `1.0.12.0`)
- **First Replay Silence & Crackling (`1.0.0.0 -> 1.0.1.0`):** UEFI hands off `apr_audio_svc` (`cid=6`, `type=0x201`) in `remSt = 4 (CLOSING)` with non-zero FIFO pointers (`lH=40, rH=56`). Closing SMD per stream broke subsequent replays and overwrote real error codes with `SMD_CLOSED`. Keeping SMD persistently `OPENED (2)` across `D0`, separating `LastError*`/`RecentTrace`, raising `RenderWorker` to `LOW_REALTIME_PRIORITY (16)`, refilling all 3 periods *before* sleeping, and dropping the `+19 ms` late-timer penalty brought `UnderrunCount` to `0`.
- **`SPEAKER_EN_FAIL: 0xC0000186` & DJ Bass Distortion (`1.0.2.0`):** Fixed ordering so MCLK (`0x224`) + PDM (`0x228`) + PM8937 digital reset (`0x046` with settle delay) run before `0x294`, switched `gAprToken` to monotonic global increments, replaced `FAST_MUTEX` (`APC_LEVEL`) with `KMUTEX` (`PASSIVE_LEVEL`) for safe Registry writes, and added 6x SPMI arbiter retries with `dmb sy` on `PPID 0x1F0/0x1F1` (contending with `j6p_buttons` 20 ms polling). Setting stock J6+ `RX3 Digital Volume = 82` (`-2 dB`, `0x29C = 0xFE`) plus a pure-integer Q15 DSP chain (`~135 Hz` symmetric 1st-order HPF `ALPHA_Q15 = 32199`, `±28000` 4:1 soft-knee limiter, `±32000` ceiling) eliminated bass clipping.
- **APR Teardown Leak & WaveRT Red Herring (`1.0.3.0 -> 1.0.8.0`):** Draining the `+3` in-flight buffers via `PAUSE -> FLUSH -> DrainPendingWrites() -> CLOSE` plus `0x200` RX3 interpolator reset cured packet leaks. After briefly catching `±1` dither in the ring buffer despite `LiveEndpointPeak = 0.41` (and confirming Windows 11 `AudioDg.exe` rejects Timer-Driven WaveRT with `StreamOpens = 0` in `1.0.6.0`), locking Event-Driven WaveRT with `NodeCount = 0`, `PosLock`, and QPC interpolation (`1.0.7.0`) proved Windows wasn't at fault: silent session `s=6` was pumping **`LastPeakIn = 32349` / `LastPeakOut = 31475`** straight into DMA.
- **I2S Width & Full-Bank Diff (`1.0.10.0 -> 1.0.12.0`):** Fixed `0x20C` (`0x13` 24-bit -> `0x23 -> 0x33` 16-bit/48 kHz) and LPASS Mux / `0x2A4` (9.6 MHz) ordering. Full-bank CRC32 + 384-byte hex diffs then cleared the entire digital codec (`DigCrc = 3892936696`, 511/512 registers identical; `0x043` only mirrored live PDM pin state) and exposed one volatile clue on `0x1F1`: **`0x1C8` (`SPKR_SAR_STATUS`) toggling `0x10 <-> 0x0F`**.

### The "Coin-Flip Silence", 5.0V Boost (`CAJON_2_0`) & `gCodecWarm` (`1.0.13.0` -> `1.3.0.0`)
- **1-Bit PDM Scope on `GPIO 74` (`1.0.13.0`):** Sampling `PDM_RX2` density directly proved `>13 sigma` modulated audio reached PM8937 even on silent sessions (`Idle 96/104/114` -> `Loud 75/111/171`), isolating the fault 100% to the unconfigured PM8937 `SPK_PMU` boost stage (`0x1C0..0x1CB`).
- **`CAJON_2_0` 5.0V Boost (`1.0.14.0`):** Enabling stock `BOOST_SWITCH` + 5.0V Boost (`0x1C2 bit5=0`, `0x1C0=0xA2`, `0x1C1=0x14`, `0x1C4=0x88`, `0x1C3=0xDF`, `0x04A bit5=1`) with a **40 ms** `SPK_PMD` discharge settle made playback loud and distortion-free (`0` OCP faults) — and made post-teardown silence deterministic.
- **Warm-Codec Persistence (`1.0.15.0 -> 1.3.0.0`):** Keeping MCLK/PDM/5.0V Boost/PA warm in `D0` (`gCodecWarm`), muting only digital `0x294` between streams, and running full `TeardownWarmCodecLocked()` strictly on `D3` / `Shutdown` / `Stop` / `Remove` / error wiped out 100% of silent replays and dropped `StartupMs` from `72 ms` to **`31 ms`** (catching the full Windows 11 boot sound). Stripping heavy diagnostic telemetry yielded the lean **`41,944 B`** release driver (`1.3.0.0`).

### Packaging & Deployment Gotchas (for Other MSM8917 Porters)
- **Split Firmware Partitions:** On `j6primelte`, `wcnss.*` lives on `apnhlos` (`mmcblk0p45`), `adsp.*` lives on `modem` (`mmcblk0p44`), and `dsp` (`mmcblk0p43`) holds only userspace `.so.1` libraries.
- **Offline `dism` vs Online `pnputil`:** `dism /Add-Driver /ForceUnsigned` accepts catalog-less packages offline, whereas live `pnputil /add-driver /install` requires signed `.cat` catalogs across all **6/6** INF packages and returns **`0`**, **`3010`** (reboot required), or **`259`** (already up to date) on success.

---

## 7. Key Takeaways

1. **Always check vendor overrides in live `dmesg`, not just upstream DTS.** Generic Qualcomm `phy-init-seq` got us 95% of the way; a single live TWRP `dmesg` line (`msm_otg_host_phy_tune`) solved the last 5%.
2. **Never restore saved GPIO mux/direction after pulling a bit-bang I2C line LOW.** Leave I2C GPIOs open-drain (`OE=0`).
3. **Bisect audio physically at the PDM pin** — measuring 1-bit PDM density on `GPIO 74` isolated the right half (`PM8937` Boost/PA) cleanly without guessing.
4. **Keep kernel drivers strictly `NOT_PAGED` and enforce register whitelists** whenever touching raw PMIC/charger/backlight/codec registers.
