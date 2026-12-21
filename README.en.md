<div align="center">

# TOUFU-FAN

[简体中文](README.md) | English

**10-Channel 4-Pin Fan Controller / Hub · Dual 1-Wire Temperature Inputs · Windows / Linux / Web Control**

[![License](https://img.shields.io/badge/license-MIT%20%7C%20GPL--2.0--only%20%7C%20CERN--OHL--S--2.0-blue.svg)](#license)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20Web-brightgreen.svg)](#features)
[![Fans](https://img.shields.io/badge/fans-10%20%C3%97%204--pin-orange.svg)](#specifications)
[![Power](https://img.shields.io/badge/power-SATA%2012%20V%20%C2%B7%2054%20W-yellow.svg)](#specifications)

<img src="image/promo.png" alt="TOUFU-FAN poster: 10-channel 4-pin fan controller / hub" width="720">

</div>

TOUFU-FAN is a self-designed **10-channel 4-pin fan controller / hub** built around the RP2354A. It provides independent PWM speed control and tachometer feedback for every fan, includes one onboard 1-Wire temperature sensor, and supports one external remote temperature probe. Connected to a PC over USB, it can be controlled through the **Windows FanControl plugin**, the **standard Linux hwmon driver**, or the **built-in web dashboard**; it can also run standalone from its onboard curves without a PC.

Traditional motherboards have few fan headers, often share one control signal across several fans, and make it hard to read individual fan speeds. TOUFU-FAN is like fitting a small fan controller inside your case: it draws power from SATA, gives 10 standard 4-pin fan headers independent speed control and tachometer readings, and reads two temperature inputs. Once USB is connected it exposes a serial port and a driverless virtual network adapter, and on first use it presents a small read-only USB drive containing Chinese and English control page shortcuts and the complete installers.

## Features

### Hardware Design

- **10 independent fan channels**: 10 × 25 kHz PWM + 10 × TACH inputs; every channel can be controlled and monitored separately, with no shared control signal.
- **SATA power, up to 54 W**: Powered only from the SATA 12 V rail; USB carries data only and does not supply power. Suited to 12 V loads such as multiple fans, radiator fans, and pumps.
- **Solid interface protection**: Overcurrent and TVS protection on the power input; tachometer inputs are current-limited and clamped so accidental 12 V contact won't damage the controller; PWM outputs use open-drain drivers and can drive multiple fans sharing the same signal.
- **Dual temperature inputs**: Onboard 1-Wire temperature sensor + one external 1-Wire temperature header (XH-3AW, with 3.3 V supply); either input can be selected as the control temperature source.
- **Open and reproducible**: Single-sided PCB layout; the Altium project, schematic PDF, Gerber, BOM, and 3D enclosure models are all public, ready for you to order boards and modify.

### Software & Experience

- **Three ways to control, works everywhere**
  - **Windows**: FanControl plugin — control fans from CPU / GPU temperatures; also exposes the controller's two temperature sensors to FanControl as control sources.
  - **Linux**: Standard hwmon kernel module — recognized directly by `sensors`, `fancontrol`, `CoolerControl`, and similar tools, with no vendor software required.
  - **Any OS**: Embedded web dashboard — open it in a browser to view data and edit curves.
- **Standalone operation without a PC**: Onboard control loop with 7-point temperature curves, fixed speed, fail-safe fallback, and startup duty; automatically adjusts fan speed to local temperature right after power-on, so unplugging the PC or closing the plugin won't leave fans uncontrolled.
- **Dashboard and curve editor**: Real-time fan speed, duty cycle, active control source (local curve / manual fixed / PC takeover / fail-safe), and both temperatures for every channel; per-channel curve editing, temperature source selection, copying a configuration to other channels, 60-minute fan speed and temperature history, custom channel names, Chinese/English UI, and light/dark themes.
- **Configuration persists**: All curves, channel names, device settings, and 5 custom presets survive power cycles; 5 built-in profiles (Default / Silent / Balanced / Performance / Full Speed) switch with one click; configuration import/export, factory reset, and reboot.
- **Driverless virtual network adapter**: A USB virtual NIC — Windows uses the built-in driver, no INF required. Default device address is `192.168.X.1`, and `TFC-XXXX.local` is also supported; multiple devices can be connected at once without address conflicts, and the IP subnet can be changed in the web UI to avoid conflicts with your LAN.
- **Address-card USB drive**: On first connection, a read-only USB drive appears; open the Chinese/English control page from its root, and find complete installers in the `Windows` (Windows plugin) and `Linux` (Linux driver) folders. The drive hides itself after the control page is opened (one-shot mode), or can be set to always show or disabled; the same installer bundle can be downloaded anytime from the web panel.
- **Polished Windows plugin**: Supports multiple devices, automatic detection, and hot-plugging without errors; channels are taken over by FanControl only when their control cards are enabled — disabled channels immediately fall back to the controller's local curve.

## Screenshots

The screenshots below are from the built-in web dashboard and host software; web data is demo data.

### Web Control Panel

Open it directly in any browser; supports Chinese/English, light/dark themes, and 12 color palettes.

<table>
  <tr>
    <td align="center" width="50%"><img src="image/web-overview-light.png" alt="Fan overview (light)" width="440"><br><sub>Fan overview · light (10 channel cards with RPM, duty, control source, and sparklines)</sub></td>
    <td align="center" width="50%"><img src="image/web-overview-dark.png" alt="Fan overview (dark)" width="440"><br><sub>Fan overview · dark (ROG red/black palette)</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="image/web-channel-detail.png" alt="Channel detail and curve editor" width="440"><br><sub>Channel detail · live RPM / duty / temperature, 7-point curve editor, 60-minute history</sub></td>
    <td align="center" width="50%"><img src="image/web-channel-detail-dark.png" alt="Channel detail (dark)" width="440"><br><sub>Channel detail · dark theme (with fail-safe and curve)</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="image/web-settings-palette.png" alt="Device settings and palettes" width="440"><br><sub>Device settings · 12 palettes, light/dark theme, Chinese/English</sub></td>
    <td align="center" width="50%"><img src="image/web-copy-channels.png" alt="Copy settings to other channels" width="440"><br><sub>Copy to other channels · batch-copy curves, temp source, alarm, and startup duty</sub></td>
  </tr>
</table>

### Windows / Linux / Address-Card USB Drive

<table>
  <tr>
    <td align="center" width="33%"><img src="image/FanControl.png" alt="FanControl plugin" width="380"><br><sub>Windows · FanControl plugin (per-device, per-channel takeover)</sub></td>
    <td align="center" width="33%"><img src="image/CoolerControl.png" alt="CoolerControl" width="380"><br><sub>Linux · CoolerControl (standard hwmon device)</sub></td>
    <td align="center" width="33%"><img src="image/Linux.png" alt="Address-card USB drive" width="380"><br><sub>Driverless address-card USB drive (control page and installers)</sub></td>
  </tr>
</table>

## Specifications

| Item | Specification |
|---|---|
| MCU | RP2354A (30 GPIO / 2 MB Flash) |
| Fan headers | 10 × 4-pin, independent 25 kHz PWM + TACH per channel |
| Temperature inputs | Onboard 1-Wire sensor ×1; external 1-Wire header (XH-3AW, 3.3 V) ×1 |
| Power | SATA 12 V (USB is data-only, no power) |
| Max power | 54 W |
| USB functions | Serial port + virtual network adapter + read-only virtual USB drive |
| Supported platforms | Windows (FanControl), Linux ≥ 5.15 (hwmon), any OS with a browser |
| Standalone operation | Yes (7-point curve / fixed speed / fail-safe / startup duty) |
| Configuration storage | Retained across power cycles (curves, channel names, device settings, 5 custom presets + 5 built-in profiles) |
| Mechanical | Single-sided PCB; STEP models for top and bottom enclosure covers |

## Quick Start

1. **Flash the firmware**: Connect SATA 12 V power first (USB does not power the board). Download `TouFuFanController.uf2` from Releases, hold the board's BOOTSEL button while plugging in, and drag the UF2 onto the `RPI-RP2` drive; the board reboots automatically when done.
2. **Open the control page**: On first USB connection a virtual USB drive appears; double-click `Open-Control-Page.html` in its root (Chinese: `打开控制页.html`) to open the dashboard. If no drive appears, set the last IPv4 octet of the new "Unidentified network" adapter to 1 and browse to `http://192.168.X.1/`, or use `http://TFC-XXXX.local/`.
3. **Configure in the web UI**: The top of the dashboard shows onboard (BRT) and remote (RMT) temperatures; click any fan channel to choose its temperature source and control mode, edit the curve, or set a fixed duty cycle. The gear icon at top right opens device name, IP, address-card mode, language/theme, and configuration/preset import/export.
4. **Connect from Windows (FanControl)**: Exit FanControl, copy `FanControl.TouFuFanController.dll` from Releases into FanControl's `Plugins` folder (typically `C:\Program Files (x86)\FanControl\Plugins\`; may require administrator rights), then restart FanControl and enable the control cards you need. On first pairing, select the tachometer sensor with the same channel name in FanControl's pairing dialog.
5. **Connect from Linux (hwmon)**: From the virtual USB drive's `Linux` (Linux driver) folder, run `sudo bash install.sh` (or use the [`linux-hwmon/`](linux-hwmon) directory in this repository). Once installed, `sensors` and CoolerControl will show temperatures, fan speeds, and PWM controls.
6. **Run without a PC**: Set curves in the web UI and keep channels in automatic mode; the controller will regulate fan speed from onboard/remote temperature without any host software.

Detailed usage, notes, and troubleshooting for each side are in the corresponding directory docs:

- Windows plugin: [`Windows-plugin/README.en.md`](Windows-plugin/README.en.md)
- Linux driver: [`linux-hwmon/README.en.md`](linux-hwmon/README.en.md)
- Firmware flashing and virtual USB drive: [`firmware-net/README.en.md`](firmware-net/README.en.md)

## Use Cases

- **ITX / small cases with many fans**: more fans than motherboard headers — separate control and monitoring for case fans, radiator fans, and pumps.
- **Water cooling / custom loops / quiet builds**: control radiator and case fans independently based on coolant or case temperature, balancing silence and cooling.
- **NAS / multi-bay cases / server retrofits**: independent thermal control for each fan; works as a standard hwmon device under Linux with `fancontrol` or CoolerControl.
- **No resident software**: configure everything in a browser, or let the controller run standalone from onboard temperature.
- **Multi-device / test bench / hardware enthusiasts**: multiple controllers can be connected at once and are distinguished automatically, with hot-plug support; hardware and mechanical sources are open for your own builds and modifications.

## Repository Layout

| Directory | Contents | Entry document |
|---|---|---|
| `firmware-net/` | Network-edition firmware source and virtual USB drive contents | [`firmware-net/README.en.md`](firmware-net/README.en.md) |
| `Windows-plugin/` | FanControl plugin source | [`Windows-plugin/README.en.md`](Windows-plugin/README.en.md) |
| `linux-hwmon/` | Linux kernel module and install / update / uninstall scripts | [`linux-hwmon/README.en.md`](linux-hwmon/README.en.md) |
| `hardware/` | Hardware sources: Altium project (schematic, PCB), schematic PDF, Gerber, BOM | [`hardware/README.en.md`](hardware/README.en.md) |
| `3D/` | 3D models: assembly, board, and top/bottom enclosure STEP files | [`3D/README.en.md`](3D/README.en.md) |
| `image/` | Photos and screenshots | — |

## Known Limitations and Notes

- The Linux kernel module requires kernel ≥ 5.15 and matching kernel headers plus `util-linux` (for `ldattach`); machines with Secure Boot enabled need the module signed with a MOK.
- The controller does not take over the PC's default route (connecting it won't cut off networking), so the OS will not show an automatic network prompt; open the web UI via the control page shortcut on the USB drive.
- Resolution speed of `TFC-XXXX.local` depends on the system's mDNS / `.local` resolver; using the IP directly is the most reliable.
- External temperature probes work directly: CN1's DQ line is pulled up onboard via 3 kΩ to 3.3 V, so no pull-up on the probe is needed; the board has no SWD debug header, so firmware can only be flashed via USB BOOTSEL.
- The hardware is a personal DIY open-source design, not a commercially certified product.
- **Safety notice**: The board is powered from 12 V (SATA) at up to 54 W; use adequately rated cables and ensure sufficient cooling. This design is not FCC / CE certified and is provided "as is", without liability for damage to hardware or data caused by its use.

## License

This repository is licensed per directory:

| Scope | License | Full text |
|---|---|---|
| `firmware-net/` (except `usb-dist/linux/`), `Windows-plugin/` sources and scripts | MIT | [`LICENSE`](LICENSE) |
| `linux-hwmon/`, `firmware-net/usb-dist/linux/` | GPL-2.0-only | [`linux-hwmon/LICENSE`](linux-hwmon/LICENSE) |
| `hardware/`, `3D/` | CERN-OHL-S-2.0 | [`hardware/LICENSE`](hardware/LICENSE), [`3D/LICENSE`](3D/LICENSE) |

Third-party components (Pico SDK, TinyUSB, lwIP, FanControl plugin SDK, etc.) are used under their respective licenses; see [`THIRD_PARTY.en.md`](THIRD_PARTY.en.md).
