# Known Issues & Help Wanted (`v1.1.0`)

## Current Limitations & Minor Issues
- **MicroSD is cold-boot only (`SDCC2`):** Cards must be inserted before powering on. Hot-plug detection (`TLMM GPIO 67`) is not yet implemented in Windows.
- **Battery thermistor (`Tbat` via PM8917 VADC `MPP4`) is not read on Windows:** As a safety measure, `j6p_battery.sys` caps `DCP`/`CDP` charging at `1000 mA` input / `1150 mA` fast charge (`MIVR 4300 mV`) and relies on the S2MU005 IC's internal die thermal foldback (`0x0B[3:0] == 2`).
- **4 GB RAM models currently expose `~3 GB` (`2.70 GB usable`):** MemoryMap is currently sized for the 3 GB physical address layout.
- **Power button reports HID `Power Down` (`0x81`):** `j6p_buttons.sys` (`ACPI\SAMK0001`) works for Power/Vol+/Vol-, but does not yet report HID `System Wake Up` (`0x83`) or `PoSetSystemState` wake requests for waking an idled display.
- **No on-screen volume slider:** Pressing `Vol+` / `Vol-` delivers valid HID events (`j6p_buttons.sys`), but Windows hides the volume OSD until an audio endpoint exists.
- **Wi-Fi minor cosmetics:** `netsh wlan show interfaces` may occasionally show `Channel: 0`, and Taskbar Wi-Fi signal bars may briefly appear empty during reconnect transitions even while throughput (~20 Mbps) is normal. Only **2.4 GHz** is supported (WCN3610 hardware limit).
- **Sleep / Modern Standby disabled:** `LOW_POWER_S0_IDLE_CAPABLE` is intentionally cleared in `FADT.aslc` to avoid shutdown/idle hangs.

## Help Wanted (Stage 3 & Open Contributions)
1. **Audio (`Cajon` codec + ADSP/QDSP6 — Stage 3A)** — Bring up `adsp` PIL (`PAS_ID=1` @ `0x8C200000`) and port `PortCls`/`WaveRT` ARM64 (`qualcomm_cajon_audio`).
2. **Adreno 308 GPU Acceleration (Stage 3B)** — WDDM ARM64 bring-up for Windows 11 `22000` (currently Microsoft Basic Display Adapter).
3. **MicroSD Hot-Plug (`GPIO 67`)** — Card-detect signaling driver for `SDCC2`.
4. **Battery Thermistor (`Tbat`)** — Read PM8917 VADC `MPP4` to enable full temperature-compensated charging.
5. **Bluetooth (WCN3610 BT)** — Shared WCNSS HCI/SMD transport.
6. **Camera & Sensors** — Sensor hub / ISP drivers.
7. **Sibling MSM8917 Ports** — `j6p_wcnss_wifi` dynamically discovers the 4 KB Rev-7 handoff page from ACPI `_CRS` to ease porting to `j4primelte` / `j2y18lte`.
