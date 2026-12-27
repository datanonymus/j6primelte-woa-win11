# What I Did to Make It Work — Galaxy J6+ (`SM-J610F` / MSM8917) Engineering Post-Mortem

This is a concise, hands-on engineering log documenting every major hardware and kernel blocker solved between initial Windows 11 ARM64 bring-up (**Stage 1**) and full dynamic power/OTG management (**Stage 2 — `v1.1.0`** / commit `2b13d55`).

For step-by-step installation, see [INSTALL.md](INSTALL.md). For Stage 1 loader/ABI notes, see [TECHNICAL_NOTES.md](TECHNICAL_NOTES.md).

---

## 1. Foundation & Stage 1 (`a11ad5f` → `7c6c00c`)

- **UEFI & Memory Map (`Mu-Silicium`):** Relocated the 32-bit BGRX8888 SimpleFB display buffer to `0xA9000000` (5 MB, `720x1480`), raised all 4 Cortex-A53 cores to `1.40 GHz`, and disabled `LOW_POWER_S0_IDLE_CAPABLE` (S0ix) in `FADT.aslc` (`Flags = 0x00100000`, `ArmBootArch = 0x0001`).
- **Non-Destructive GPT RAM Overlay (`j6p_gpt_filter.sys`):** Stock Samsung eMMC GPT is never modified on disk. `p50` (`cache`, 300 MiB) becomes ESP and `p53` (`userdata`, 24.51 GiB on 32 GB / `~53.6 GiB` on 64 GB) becomes Windows `C:`; writes to GPT sectors return `STATUS_MEDIA_WRITE_PROTECTED`.
- **ARM64 Cross-Compile ABI Traps:** Passed `/TSAWARE:NO` to `lld-link` (clearing `0x8000`), preserved `.reloc` via a volatile anchor pointer (`g_RelocAnchor`), and signed all drivers with `/fd SHA256 /ph` (embedded page hashes required for boot-start `winload.efi`).
- **Internal Wi-Fi (`WCN3610`):** `J6pWcnssDxe` votes 6 RPM-SMD rails + Shared XO, boots WCNSS via TrustZone **`SMC64`** (`PAS_ID = 6`), validates `IRIS_ID = 0x91100004` / `WCNSS_CTRL 2.1.5.1`, and passes a Rev-7 live handoff page discovered dynamically from ACPI `_CRS`. In Windows, handling unsolicited `unkInd = 312` indications and enabling `802.11n` HT20 + RX A-MPDU pushed throughput from `1.5 Mbps` to **`~19.9 Mbps ↓ / 11.1 Mbps ↑`**.
- **15-Minute Heavy-Load Shutdown Hang Fix:** Synchronized `DO_POWER_PAGABLE` in `IRP_MN_DEVICE_USAGE_NOTIFICATION` and waited for real `DiskS5Completion` / `PostS5D3Completion` in `j6p_gpt_filter.c`, passing **4/4 heavy-load 15+ minute Restart tests**.
- **MicroSD Cold-Boot (`SDCC2` @ `0x07864000`):** Powered `PM8917 L11/L12` at 2.95 V, clocked `GCC_SDCC2_APPS` to 50 MHz (`0x11F`), handled card-detect mismatch, and aligned `Caps0[15:8]` with the real 50 MHz clock so `sdbus.sys` stopped dividing by 4 (4-bit High Speed cold-boot).

---

## 2. The Open-Drain I2C Trap & 16-Second `S2MU005` Self-Reset

While testing **33W charging** and **5.1V USB OTG** on `S2MU005` (`0x3D` on bit-bang I2C `GPIO 18/19`), we caught a baffling failure:
- In UEFI, `S2MU005` kept `0x0E=0x14` (OTG boost 5.1V) and `0x10=0x12 / 0x15=0x16` (`1000/1150 mA` charging) rock-solid.
- Once Windows booted and `j6p_battery.sys` started polling, **all charger registers (`0x0E..0x19`) silently reset to POR (`500/450 mA`, OTG dead)** while MUIC registers (`0xB2`, `0xB5`, `0xB8`) did *not* reset — and repeating `-Watch` snapshots caught the charger resetting **every ~16 seconds**!

**Root Cause:** Our bit-bang I2C helper saved and restored `TLMM_GPIO_CFG` (`saveSda`/`saveScl`) **after** clearing `GPIO_OUT = 0` during `I2cSetLine(..., FALSE)`. That restored `GPIO 18/19` (and `GPIO 20/21` on backlight!) into **push-pull output LOW**, actively pinning `SDA` and `SCL` to `0 V` between transactions. After holding the bus low, the `S2MU005` I2C/charger watchdog reset the entire charger register bank back to POR!

**Root Fix:** Removed `saveSda`/`saveScl` restoration completely across `J6pWcnssDxe.c`, `j6p_battery.c`, and `j6p_backlight.c`. Every I2C transaction leaves lines in **true open-drain high-impedance mode (`0x3U`, `OE=0`)** so external pull-ups keep `SDA/SCL` cleanly HIGH when idle. Immediately afterward:
- 5.1V OTG held rock-solid indefinitely across UEFI and Windows.
- 33W charging stopped resetting and sustained `+800 mA` net charge current into the battery.

---

## 3. Hardware Backlight (`TI LM3632A`), Battery BSODs & Fluent Tray App

- **Strict Hardware Safety (`j6p_backlight.sys`, `ACPI\J6PL0001`):** On `i2c@22` (`GPIO 20/21`, address `0x11`), `j6p_backlight.c` enforces a write rule allowing **only** `0x04` (`BRT_LSB[2:0]`) and `0x05` (`BRT_MSB[7:0]`), hard-clamped in kernel to **`[64 .. 2047]`** (never `0x000` black screen). Display power/bias registers (`0x02`, `0x03`, `0x09`, `0x0A`, `0x0C..0x11`) are strictly untouched.
- **Two Real-Hardware BSODs Fixed in `j6p_battery.sys`:**
  1. **`0x2B PANIC_STACK_SWITCH`:** `CAD.sys` sent `IOCTL_BATTERY_CHARGING_SOURCE_CHANGE` (`0x00294050`); `battc!BatteryClassIoctl` returned `STATUS_NOT_SUPPORTED` without completing the IRP, so forwarding it down to `ACPI.sys` completed synchronously with stale status and triggered 22x infinite recursion. Fixed by completing non-ACPI `STATUS_NOT_SUPPORTED` IOCTLs directly.
  2. **`0xD1 DRIVER_IRQL_NOT_LESS_OR_EQUAL`:** Paged code/data accessed at `DISPATCH_LEVEL` under `KSPIN_LOCK`. Fixed by linking `j6p_battery.sys` and `j6p_backlight.sys` with `/SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP` (`IMAGE_SCN_MEM_NOT_PAGED`).
- **Native Tray Utility (`tools/j6p_brightness_tray/`):** Built a standalone Win32 ARM64 Fluent brightness flyout (`j6p_brightness_tray.exe`) using `WS_EX_LAYERED` + `UpdateLayeredWindow` (32-bit PARGB) for crisp rounded corners, smooth fade/zoom animation, 28 ms throttling, Registry persistence, and zero admin rights required (`scripts/install_brightness_tray.ps1`).

---

## 4. Breaking `VID_0000&PID_0001 (Port Reset Failed)` for USB 2.0 High-Speed (480 Mbps)

After fixing the open-drain I2C bug, **Full-Speed (12 Mbps)** devices (wireless mouse dongle) enumerated and worked immediately — but **every High-Speed (480 Mbps)** device (`Kingston GT 101`, `Kingston XS1000` 1 TB SSD) failed in Windows with **`Error 43: Unknown USB Device (Port Reset Failed)` (`USB\VID_0000&PID_0001`)**.

We solved this systematically layer by layer:

1. **S2MU005 5.1V OTG Boost & MUIC Lock:** Implemented Samsung's exact conditional OTG sequence when `ADC[4:0] == 0x00` and `VBUS|CHG == 0`: disable WDT (`0x1A`), switch `0xB5 = 0x24` (`USB`), clear `AUTO_SW` (`0xB2 = 0x13` — critical so MUIC doesn't see its own 5.1V VBUS and disconnect `D+/D-`), toggle `T_EN_OTG`/`SCP`, set `0x0E = 0x14`, `0x19[6:5] = 10b` (1 MHz, reg `0x4C`), `0x12 = 0x1F` (1.5A OCP + `OCP_SW_OFF`), `0x13[4:0] = 0x16` (5.1V, reg `0x96`).
2. **Clocking, Dual Femto PHY POR & ACPI `_DSM`:** Mapped `USB_PHY_CSR` (`0x0006C000`), switched `GCC_USB_HS_SYSTEM` to nominal **`133.33 MHz` (`0x10B`)**, enabled `SLEEP_CLK (0x0184102C)`, pulsed **2x POR** (`0x01841034`) clearing `SIDDQ` (`0x0006C078`), wrote DTS `phy-init-seq` (`0x81=0x5D, 0x82=0x2B`), set `0x88 |= 0x01` (`OTG_COMP_DISABLE`) and `0x96 &= ~0x03`, and cleared `GENCONFIG BIT4` / `GENCONFIG_2 BIT19` / `APF_CTRL BIT0` in `DSDT.asl` `_DSM`. Still failed `Port Reset` on HS!
3. **The 50/50 Split Probe in UEFI (`v5_probe`):** We ran a 55 ms EHCI `Port Reset` inside UEFI before Windows even started. It proved **`HSP (BIT9) = 1` and `PSPD = 10b` (480 Mbps High-Speed Chirp succeeded!)** during `PR=1`, then immediately dropped `PE = 0`, `PEC = 1` (`HostDisconnect`) the instant `PR=0` deasserted — **eliminating Windows `usbehci.sys` and `DSDT.asl` 100%**.
4. **The Breakthrough (`twrp_usb_dump.txt`):** Comparing live TWRP `dmesg` on the exact same phone revealed Samsung's hidden Host-Mode override:
   ```text
   msm_otg_host_phy_tune: ULPI: 0x33 0x5d 0x2b 0x13 - original
   msm_otg_host_phy_tune: ULPI: 0x33 0x33 0x14 0x13 - modified
   ```
   The Qualcomm DTS `0x5D/0x2B` values were only the baseline; in Host Mode, Samsung overrides **`ULPI 0x81 = 0x33` and `ULPI 0x82 = 0x14` (with NO extra POR afterward)**. Writing `0x33/0x14` after POR #2 immediately kept `PE = 1`, `480 Mbps` locked in, survived `HCRESET`, and mounted the **`Kingston XS1000` 1 TB SSD at `25.35 MB/s` raw sequential read**.

---

## 5. Phase 4C — Unified Power & Hot-Plug OTG (`v1.1.0`)

To avoid requiring a reboot whenever switching between charging and USB OTG:

- **Unconditional Host PHY Tune in UEFI (`v8_hotplug`):** `J6pWcnssDxe.c` now writes `ULPI 0x81=0x33, 0x82=0x14` on **every boot** (analog HS parameters only; `ULPI 0x0A` pull-downs remain strictly untouched when `!OtgEnabled`, so BC1.2 charger detection is completely unaffected).
- **6-State Power Machine in `j6p_battery.c`:**
  - `IDLE` / `OTG` / `CHG_DCP` / `CHG_CDP` / `CHG_SDP` / `FAULT_COOLDOWN` (+ `SHUTDOWN`).
  - **500 ms fast poll** (`0x49`, `0x4A`, `0x08`, `0x0B`, `0x0E`) + **4000 ms slow Fuel Gauge poll** (or immediate on transition).
  - **Instant OTG cut-off (0 debounce, `< 1 s`):** Cuts 5.1V boost immediately on `(0x49 & 0x80) == 0 && (0x49 & 0x1F) != 0x00` (with 1-tick `VBUS_OK` blanking so the VMID cap discharges cleanly), or enters a 5 s `FAULT_COOLDOWN` requiring `ADC_OPEN (0x1F)` on `0x0B != 0`, unexpected `VBUS_OK`, `VMID_OK` drop, or lost `OP_MODE`.
  - **2-tick (`~1.0 s`) OTG attach debounce** before raising 5.1V VBUS.
  - **Dynamic charging limits (safe without `Tbat`):** `DCP`/`CDP` → `1000 mA` input / `1150 mA` fast / `1000 mA` cool / `MIVR 4300 mV` (`0x0F[6:4]=1`, `0x1A=0x81`). `SDP`, unknown, idle, or `THERMAL_FOLDBACK` (`0x0B[3:0] == 2`) → `500/500/500 mA`.
- **17-Register Hard Whitelist:** Blocks `0x3B` (Fuel Gauge) and every register outside `{0x01, 0x29, 0x60, 0x0E, 0x0F, 0x10, 0x12, 0x13, 0x14, 0x15, 0x19, 0x1A, 0x1D, 0x88, 0xB2, 0xB5, 0xB8}` (`0x16 VBAT_REG`, `0x1C`, `0x57`, `0x59`, `0x7C`, `0xA1` are strictly banned). Clamps bitfields safely (e.g., `(0x14 & 0x3F) <= 0x13` preserving `BIT6 = 0x40`, `(0x10 & 0x3F) <= 0x12`, `(0x15 & 0x3F) <= 0x16`, `0xB2 BIT4 = 1`).
- **Deadlock-Free Shutdown & LPM Restore:** `DispatchShutdown` (`IoRegisterShutdownNotification`) sets an atomic `ShuttingDown` flag, serializes directly on `I2cMutex` (never joins `PollThread` inside `IRP_MJ_SHUTDOWN`), disables OTG boost, and restores `0xB8 = ONE_SHOT` so Android LPM offline charging works after Windows shuts down.
- **Backward-Compatible Diagnostics:** Kept `IOCTL_J6P_BATT_DIAG_READ` (`0x00226000`) at 40 bytes (`Version = 1`), enabling `AckMask` bit 27 (`0x08000000`) to pack `DriverState`, `LastFaultReason`, `OtgToggleCount`, and `WriteErrCount` into `Reserved` for `scripts/j6p_batt_diag.ps1 -Watch -IntervalSec 1`.

---

## 6. Lessons Learned & Stage 3 Next Steps

1. **Always check vendor overrides in live `dmesg`, not just upstream DTS.** Generic Qualcomm `phy-init-seq` got us 95% of the way; a single live TWRP `dmesg` line (`msm_otg_host_phy_tune`) solved the last 5%.
2. **Never restore saved GPIO mux/direction after pulling a bit-bang I2C line LOW.** Leave I2C GPIOs open-drain (`OE=0`) so external pull-ups govern the idle state.
3. **Always enforce kernel-side register whitelists and bitfield clamps** when controlling PMIC/charger/backlight ICs over raw GPIO I2C.
4. **Next up (Stage 3):**
   - **3A — Audio (`qualcomm_cajon_audio`):** J6+ DTS matches J250F nearly 1:1 (`cajon_codec`, `0x0C051000`/`0x0C0F0000`, `gpio69..74`, `SMEM 0x86300000`, `ADSP_DOORBELL 0x0B011008`, `ADSP FW 0x8C200000`, no external speaker PA). First step is booting `adsp` PIL (`PAS_ID=1`) in a test UEFI image and verifying `AVCS_GET_STATE (0x1290C)`.
   - **3B — GPU (`Adreno 308`):** Long-term port requiring `dxgkrnl.sys` Win11 ARM64 analysis, Mesa `24.3.0` ARM64 cross-compile, and `720x1480` framebuffer/KMD adaptation.
