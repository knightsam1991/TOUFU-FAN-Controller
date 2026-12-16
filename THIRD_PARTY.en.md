# Third-Party Components and Licenses

[简体中文](THIRD_PARTY.md) | English

This project is licensed per directory; see the "License" section of the root [`README.en.md`](README.en.md) and each directory's `LICENSE` file.
The following third-party components/files are used under their original licenses and are not covered by this project's licenses:

| Component / File | Location | License | Notes |
|---|---|---|---|
| Raspberry Pi Pico SDK 2.3.1 | External build dependency (not distributed with this repository) | BSD-3-Clause | Firmware build and link dependency |
| `pico_sdk_import.cmake` | `firmware-net/pico_sdk_import.cmake` | BSD-3-Clause | Copied verbatim from Pico SDK, original copyright header retained |
| TinyUSB | External build dependency (bundled with Pico SDK) | MIT | Firmware USB stack dependency |
| `ncm_device.c` | `firmware-net/src/net/ncm_device.c` | MIT | NCM class driver derived from TinyUSB (upstream copyright header retained, modified for this project) |
| lwIP | External build dependency (bundled with Pico SDK) | BSD-3-Clause | Firmware TCP/IP stack dependency |
| FanControl plugin SDK | `Windows-plugin/Dlls/FanControl.Plugins.dll`, `FanControl.Plugins.xml` | FanControl's own terms | Used to build the FanControl plugin; not this project's copyright. FanControl itself is third-party software |
| Hardware design files | `hardware/`, `3D/` | CERN-OHL-S-2.0 | Original to this project, released under this license |

Notes:

- The build output `TouFuFanController.uf2` statically links Pico SDK / TinyUSB / lwIP; when distributing firmware binaries, comply with the notice requirements of those BSD/MIT licenses (keep the copyright and license texts).
- Redistribution of `FanControl.Plugins.dll` follows FanControl's official plugin documentation; if you have doubts about its terms, you can copy the file from your own FanControl installation — the source code does not depend on anything beyond the copy included here.
- If you add new third-party code or resources later, update this file accordingly.
