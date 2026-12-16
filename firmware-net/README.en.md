# firmware-net — Network Firmware

[简体中文](README.md) | English

`firmware-net/` is the firmware project for the TOUFU-FAN network-edition board. It handles PWM control and tachometer readings for 10 fan channels, two temperature inputs, local control curves, the USB virtual network adapter and embedded web UI, the virtual USB drive installer contents, and the serial protocol used by the Windows / Linux host software.

## Usage

Download **`TouFuFanController.uf2`** from Releases, hold the board's BOOTSEL button while connecting power, and drag the UF2 onto the `RPI-RP2` drive to flash it. The device requires SATA 12 V power (USB carries data only).

After flashing and connecting USB, the device presents a virtual USB drive automatically. Double-click `打开控制页.html` on the drive (English: `Open-Control-Page.html`) to open the web UI; everything else is done in the web UI or host software. If the drive does not appear, check the Ethernet IP address of the new adapter and browse to `http://192.168.X.1/`, or use `http://TFC-XXXX.local/`.

## Building from Source

Prerequisites:

- **Pico SDK 2.3.1 and toolchain 15_2_Rel1** (including CMake and Ninja): the easiest way is the Raspberry Pi Pico extension for VS Code, which installs them under `~/.pico-sdk` by default.
- **Python 3**: used at build time to pack `usb-dist/` into the firmware (`msc_files.h`). Only the standard library is needed — no pip packages. If Python is missing, CMake prints installation commands for each OS; you can also configure with `-DTOUFU_AUTO_INSTALL_PYTHON=ON` to let CMake try to install it automatically (winget on Windows, Homebrew on macOS).

### Option 1: VS Code + Pico Extension

1. Install VS Code and the Raspberry Pi Pico extension, and let the extension install Pico SDK 2.3.1 and the toolchain.
2. Open the `firmware-net/` folder itself in VS Code (not the repository root).
3. Run `Configure CMake` from the command palette first, then `Compile Project`; you can also run the `Compile Project` task defined in `.vscode/tasks.json`. The output is `build/TouFuFanController.uf2`.

The board is fixed to `boards/toufu_rp2354a.h`; there is no need to switch boards in the extension. To use a different board, delete `build/` and configure again.

### Option 2: Command Line

With the SDK installed in the default location (`~/.pico-sdk`), run from the `firmware-net/` directory:

```bash
cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DPICO_SDK_PATH="$HOME/.pico-sdk/sdk/2.3.1" \
      -DPICO_TOOLCHAIN_PATH="$HOME/.pico-sdk/toolchain/15_2_Rel1"
cmake --build build
```

This is bash / Git Bash syntax; for PowerShell put it on a single line, and for cmd replace `$HOME` with `%USERPROFILE%`. If the SDK is installed elsewhere, change the two paths accordingly. If `cmake` or `ninja` is not found on the command line, add the versions installed by the extension to `PATH` (`~/.pico-sdk/cmake/v4.3.4/bin`, `~/.pico-sdk/ninja/v1.13.2`); the VS Code integrated terminal opened in this folder sets these paths automatically.

The output is again `build/TouFuFanController.uf2`; flash it as described under "Usage" above.

Notes:

- After editing `web-proto/firmware.html`, run `python web-proto/gen_page.py` to regenerate `src/webui_page.h` before building. To preview the page locally only, run `python web-proto/gen_demo.py` to generate `web-proto/demo.html` (not part of the firmware build).
- After changing files under `usb-dist/` (plugin, driver, root-page templates), just rebuild; they are repacked into the firmware automatically.

## Directory Overview

| Path | Contents |
|---|---|
| `src/` | Firmware source code |
| `boards/` | Board definition |
| `web-proto/` | Embedded web UI source |
| `usb-dist/` | Virtual USB drive contents: control page shortcuts, Windows plugin, Linux driver |
| `tools/` | Packaging helper scripts |
| `CMakeLists.txt`, `pico_sdk_import.cmake` | Build configuration |

## License

Code and scripts in this directory are licensed under MIT; see [`LICENSE`](../LICENSE) at the repository root. `usb-dist/linux/` is licensed under GPL-2.0-only; see [`usb-dist/linux/LICENSE`](usb-dist/linux/LICENSE). Third-party components are listed in [`THIRD_PARTY.en.md`](../THIRD_PARTY.en.md).
