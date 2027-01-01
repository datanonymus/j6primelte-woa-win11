# Known Issues & Help Wanted (`v1.3.0`)

## Current Limitations & Minor Issues
- **3.5mm Headphone Jack & Microphone are not yet supported:** `j6p_cajon_audio.sys 1.3.0.0` supports internal speaker playback (`PRI_MI2S` + PM8937 `CAJON_2_0` 5.0V Boost) only. Headset jack detection, earpiece, and microphone capture are not yet implemented.
- **MicroSD is cold-boot only (`SDCC2`):** Cards must be inserted before powering on. Hot-plug detection (`TLMM GPIO 67`) is not yet implemented in Windows.
- **Battery thermistor (`Tbat` via PM8917 VADC `MPP4`) is not read on Windows:** As a safety measure, `j6p_battery.sys` caps `DCP`/`CDP` charging at `1000 mA` input / `1150 mA` fast charge (`MIVR 4300 mV`) and relies on the S2MU005 IC's internal die thermal foldback (`0x0B[3:0] == 2`).
- **4 GB RAM models currently expose `~3 GB` (`2.70 GB usable`):** MemoryMap is currently sized below 4 GB to keep all DMA buffers 32-bit safe for ADSP/WCNSS.
- **Wi-Fi minor cosmetics:** `netsh wlan show interfaces` may occasionally show `Channel: 0`, and Taskbar Wi-Fi signal bars may briefly appear empty during reconnect transitions even while throughput (~20 Mbps) is normal. Only **2.4 GHz** is supported (WCN3610 hardware limit).
- **Sleep / Modern Standby disabled:** `LOW_POWER_S0_IDLE_CAPABLE` is intentionally cleared in `FADT.aslc` to avoid shutdown/idle hangs.

## Help Wanted (Open Contributions)
1. **3.5mm Headphone Jack & Microphone Capture** — Extend `j6p_cajon_audio` with MBHC jack detection, headset routing, and `TX` capture path.
2. **Adreno 308 GPU Acceleration** — WDDM ARM64 bring-up for Windows 11 ARM64 (`21H2–23H2`, currently Microsoft Basic Display Adapter).
3. **MicroSD Hot-Plug (`GPIO 67`)** — Card-detect signaling driver for `SDCC2`.
4. **Battery Thermistor (`Tbat`)** — Read PM8917 VADC `MPP4` to enable full temperature-compensated charging.
5. **Bluetooth (WCN3610 BT)** — Shared WCNSS HCI/SMD transport.
6. **Camera, Sensors & Cellular (RIL)** — Sensor hub, ISP, and modem integration.
7. **Sibling MSM8917 Ports** — Both `j6p_wcnss_wifi` and `j6p_cajon_audio` use dynamic UEFI handoff / ACPI discovery to ease porting to `j4primelte` / `j2y18lte`.
