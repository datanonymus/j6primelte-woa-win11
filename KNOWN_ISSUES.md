# Known Issues & Help Wanted (`v1.0.0`)

## Minor Cosmetic Issues
- **`netsh wlan show interfaces` may occasionally display `Channel: 0`** depending on driver timing or reconnect transitions, even while the connection operates normally on the AP's actual 2.4 GHz channel (1–14).
- **Taskbar Wi-Fi signal icon may occasionally display empty/missing bars** even while the connection and throughput (~20 Mbps) remain completely normal; toggling Wi-Fi or waiting for the next quality notification refreshes the bars.
- **No on-screen volume slider** when pressing `Vol+` / `Vol-` — hardware key events are delivered properly (`j6p_buttons.sys`), but Windows hides the volume OSD until an audio endpoint exists.
- **Only 2.4 GHz Wi-Fi is supported** (hardware limitation of Qualcomm WCN3610).

## Help Wanted (Open for Contributions / PRs)
If you would like to contribute to `j6primelte-woa-win11` or port this stack to sibling MSM8917 devices (**Galaxy J4+ / `j4primelte`**, **Galaxy J2 Pro / `j2y18lte`**):

1. **Audio (ADSP / Speaker / Headset / Mic)** — Firmware loader & audio DSP bridge.
2. **Battery & Charging (`s2mu005` fuelgauge @ I2C7 `0x3b`)** — Windows Battery Class minidriver.
3. **Adreno 308 GPU Acceleration** — Display/3D acceleration (currently using Microsoft Basic Display).
4. **USB OTG / Host Mode** — EHCI/ChipIdea host mode driver (`PNP0D20`).
5. **Bluetooth (WCN3610 BT)** — Shared WCNSS HCI/SMD transport.
6. **Camera & Sensors** — Sensor hub / ISP drivers.
7. **Sibling MSM8917 Ports** — `j6p_wcnss_wifi` now discovers the 4 KB Rev-7 handoff page dynamically from ACPI `_CRS` specifically to ease porting!
