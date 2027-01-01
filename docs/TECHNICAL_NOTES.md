# Technical Notes & Engineering Discoveries (`j6primelte` / MSM8917)

This document summarizes the non-obvious platform bugs and Windows 11 ARM64 kernel pitfalls solved while bringing up **Windows 11 Pro ARM64 (`21H2–23H2`)** on **Samsung Galaxy J6+ (`SM-J610F`)** (all drivers are audited against the `22000.318` minimum ABI baseline for forward compatibility through `23H2`).

---

## 1. The `lld-link` `/TSAWARE:NO` Trap (`Code 39` / Loader Rejection)
When cross-compiling ARM64 WDM/NDIS/PortCls drivers with `clang` + `lld-link`, `lld-link` sets `IMAGE_DLLCHARACTERISTICS_TERMINAL_SERVER_AWARE` (`0x8000`) by default even with `/DRIVER`. The Windows kernel loader expects `TSAWARE` **clear** (`DllCharacteristics = 0x01E0` with `/INTEGRITYCHECK`).
- **Fix:** Always pass `/SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO` to `lld-link` and verify with `scripts/dev/audit_arm64_drivers.sh`.

## 2. Base Relocations (`.reloc`) & Boot-Start Page Hashes (`/ph`)
- **`.reloc` stripping:** A driver with zero absolute pointer globals lets `lld-link` drop `.reloc`, causing `winload.efi` / `ntoskrnl` to reject relocation under KASLR (`Code 39`).
  - **Fix:** Keep a volatile anchor pointer (`static const VOID *volatile g_RelocAnchor = &DriverEntry;`) and link with `/DYNAMICBASE /HIGHENTROPYVA /FIXED:NO`.
- **Page Hashes (`/ph`):** Boot-start drivers (`Start=0`, like `j6p_gpt_filter.sys`) loaded by `winload.efi` before `C:` is mounted **fail with `0xc0000428`** if signed without embedded page hashes.
  - **Fix:** Always sign `.sys` binaries with `signtool.exe sign /fd SHA256 /ph`.

## 3. Non-Destructive eMMC GPT RAM Overlay (`CMD28` Protection, 32 GB & 64 GB)
Samsung's eMMC layout leaves physical GPT modifications fragile on Galaxy J6+ (and Odin/PIT editing risks hard-bricking).
- **Fix:** Keep stock GPT 100% untouched. Both UEFI (`J6pSdhciDxe`) and Windows (`j6p_gpt_filter.sys`, placed strictly before `partmgr` in `DiskDrive` `UpperFilters`) dynamically read the real Primary/Backup GPT into RAM, rewrite `p50` (`cache`, 300 MiB) to **ESP** and `p53` (`userdata`, 24.51 GiB on 32 GB / `~53.6 GiB` on 64 GB) to **Basic Data**, hide stock `p18`/`p45` drive letters (attribute bit 63), recompute **both** `PartitionEntryArrayCRC32` and `HeaderCRC32`, and block writes to GPT sectors with `STATUS_MEDIA_WRITE_PROTECTED`.

## 4. AArch64 TrustZone `SMC64` PIL Handoff (`WCNSS PAS_ID = 6` & `ADSP PAS_ID = 1`)
On MSM8917 running AArch64 UEFI (`Mu-Silicium`), Qualcomm's TrustZone PIL service uses the **`SMC64` calling convention** (`0x40000000` prefix):
- `J6pWcnssDxe` votes all 6 RPM-SMD rails (`L3/S2/L5/L7/L19/L9`), `smpa4` (`2.05 V`), and Shared XO (`19.2 MHz`), boots WCNSS (`PAS_ID = 6`), validates `IRIS_ID = 0x91100004` and `WCNSS_CTRL 2.1.5.1`, and publishes the **Rev-7 live handoff page** (`0xA9540000`, discovered dynamically by `j6p_wcnss_wifi.sys` via ACPI `_CRS`).
- `J6pAdspDxe` runs immediately afterward, loads `adsp.mdt` + `adsp.b*` into `0x8C200000..0x8DA00000`, authenticates `PAS_ID = 1`, verifies `AVCS_GET_STATE (0x1290C) -> ready=1`, and publishes `J6P_ADSP_HANDOFF` (`0xA9541000`) with a 12 KiB PCM DMA region (`0xA9542000`) and 4 KiB trace ring (`0xA9545000`).

## 5. WCN3610 Unsolicited HAL Indication (`unkInd = 312`)
On WCN3610 firmware `2.1.5.1`, an unsolicited 36-byte indication (`msg_type = 312`) can arrive on the `WLAN_CTRL` SMD channel while the driver is waiting for a synchronous HAL command response. Earlier logic treated unknown messages as fatal (`err = -9`), poisoning the radio state and triggering `Code 10` on PnP restart.
- **Fix:** Skip/log unexpected asynchronous indications during `exchange()` and continue polling for the expected response within the monotonic deadline (`KeQueryInterruptTime` — never `KeQuerySystemTime`, which jumps on NTP sync).

## 6. Disabling `LOW_POWER_S0_IDLE_CAPABLE` (S0ix) in `FADT`
The MSM8917 template `FADT.aslc` originally set `LOW_POWER_S0_IDLE_CAPABLE` (Modern Standby), even though the J6+ ACPI tables expose zero CPU idle states.
- **Fix:** Clear `LOW_POWER_S0_IDLE_CAPABLE` in `acpi/Silicon/Qualcomm/MSM8917/FADT.aslc`, keeping only `HW_REDUCED_ACPI` (`Flags = 0x00100000`) and `ARM_PSCI_COMPLIANT` (`ArmBootArch = 0x0001`).

## 7. Root Cause of the 15-Minute Heavy-Load Shutdown Hang (WDM `DO_POWER_PAGABLE` & `DiskS5Completion`)
On prolonged uptime (`>= 15 min`) or heavy RAM/pagefile pressure, pressing **Restart** completed `LastChanceShutdown` and NTFS flush, cleared the screen via `BasicDisplay.sys`, ran `sec_ts_touch`/`j6p_buttons` S5 + D3, and entered `disk.sys` post-S5 D3 — then hung indefinitely **before** ever calling `gRT->SetTime()` or `gRT->ResetSystem()`.
- **Root discoveries:**
  1. Disassembly of `sdbus.sys` showed that after paging starts, `sdbus.sys` clears `DO_POWER_PAGABLE` (`0x2000`) during `IRP_MN_DEVICE_USAGE_NOTIFICATION`. In `j6p_gpt_filter.c`, passing `IRP_MN_DEVICE_USAGE_NOTIFICATION` straight through without synchronizing `DO_POWER_PAGABLE` on the filter's own `DEVICE_OBJECT` violated WDM power-path rules when attached above non-disk devices.
  2. The original `j6p_gpt_filter.c` drew its S5 "done" bar immediately when `PoCallDriver(S5)` returned (`STATUS_PENDING`) rather than from a real `IoCompletionRoutine` (`DiskS5Completion`), masking completion ordering across the 3-tier eMMC stack (`disk.sys` -> `sdstor.sys` -> `sdbus.sys`).
- **Note on `sdbus.sys` registry flags:** Never set `DisableRuntimePower=1` / `ForceF0State=1` on `sdbus\Parameters` on this platform — it triggers an immediate boot BSOD (`IRQL_NOT_LESS_OR_EQUAL`, `DISPATCH_LEVEL`).
- **Outcome:** With proper `DO_POWER_PAGABLE` sync in `IRP_MN_DEVICE_USAGE_NOTIFICATION` + `DiskS5Completion` + `PostS5D3Completion` (and `FADT` S0ix OFF), Galaxy J6+ passed **4/4 heavy-load 15+ minute Restart tests** cleanly.

## 8. Other Highlights
- **CPU Frequency (`0.80 GHz` -> `1.40 GHz`):** Configured `APCS_PLL1` / `APCS_CMD_RCGR` in UEFI so Windows runs all 4 Cortex-A53 cores at full `1.40 GHz`.
- **Wi-Fi Throughput (`1.5 Mbps` -> `19.91 / 11.08 Mbps`):** Enabled `802.11n` HT20 (`IE 45`, `IE 50`, `IE 61`, `IE 221` WMM/QoS), fixed A-MPDU unicast replay false-drops, and defaulted `EnableAmpdu=1` (RX Block Ack).
- **Power Button Display Wake (`F24`) & Auto Backlight Off (`v1.2.0`):** `j6p_buttons.sys 1.1.1.0` sends a one-shot HID `F24` pulse + `PoSetSystemState(0x07)` while `j6p_backlight.sys 1.1.1.0` registers `GUID_CONSOLE_DISPLAY_STATE` to zero `LM3632A` `0x04`/`0x05` when Display Off and restore brightness on wake.
- **Clean Release Builds:** All diagnostic framebuffer bars (`J6pDrawDiagBar*`, `ResetSystemLib` RuntimeServices hooks) are compiled out by default behind `#ifdef J6P_SHUTDOWN_DIAG_BARS`.
