# TOUFU-FAN v0.2.0 (English)

中文版：[RELEASE_NOTES.md](https://github.com/knightsam1991/TOUFU-FAN-Controller/blob/main/RELEASE_NOTES.md)

Highlights of this release: **the redesigned web control page**, **the fix for interrupted driver-package downloads from the web page**, and **improved temperature probe diagnostics**.

> The Windows plugin and Linux driver are unchanged in this release and are identical to v0.1.0 (no need to reinstall if you already have v0.1.0). They are still attached for convenience, with the version in the file names updated to v0.2.0.

## Downloads

| File | Purpose |
|---|---|
| `TouFuFanController.uf2` | Firmware. Hold the BOOTSEL button while powering on, then drag the file onto the `RPI-RP2` drive to flash |
| `FanControl.TouFuFanController.dll` | Windows FanControl plugin (same as v0.1.0); copy to `FanControl\Plugins\` |
| `TOUFU-FAN-Windows-plugin-v0.2.0.zip` | Windows plugin DLL with Chinese/English instructions (same as v0.1.0) |
| `TOUFU-FAN-Linux-driver-v0.2.0.zip` | Linux hwmon driver, DKMS config and install script (same as v0.1.0); unzip and run `sudo bash install.sh` |
| `SHA256SUMS.txt` | SHA-256 checksums for the files above |

## What's New

### Web control page

**Overview**

- Cleaner layout for the 10 fan cards: 5 cards per row × 2 rows on desktop; compact 2 columns on narrow screens such as phones;
- One-click dark / light theme toggle in the top bar;
- New alert summary banner with a one-click "Show alerts" action; filter by "All / Alerts / PC control" and see the last update time;
- Clearer connection status; disconnect messages are now localized and no longer show raw English errors;
- Fixed the fan icon animation restarting from the beginning every 2 seconds.
- Data is cleared on disconnect and an offline state is shown

**Channel details and curve editing**

- New "Previous / Next channel" navigation with position indicator; asks for confirmation when there are unsaved changes;
- Select a control point on the curve to type temperature and duty values directly;
- Fixed duty mode now has a slider and a number box — no more dragging on the graph;
- Dragging only starts when holding a control point; clicking empty space no longer drags by mistake;
- Selected control points can be fine-tuned with the arrow keys (hold Shift for larger steps);
- New "Revert" button; warns before refreshing or closing the page if there are unsaved changes.
- Lost-RPM timer is capped and displayed as hours / minutes / seconds

**Copying and other actions**

- Copying to other channels now warns if no target channel or content is selected, and completion messages are more accurate;
- Waiting and reconnection flows after reboot, IP change, factory reset, preset load, and config import have been reworked to match actual device behavior: a unified waiting notice (with elapsed seconds and a manual close option), and automatic reconnection after a reboot on the same address;
- After changing the IP, a link to the new address is shown so you can open it with one click;
- A "Reconnect" button appears on the page after entering firmware update mode;
- After importing a config, the page detects whether it took effect: if the IP is unchanged it keeps working, if the IP changed it shows the new address.

**Settings and misc**

- New "Temperature probe diagnostics";
- Dialogs can be closed with `Esc`; confirmation dialogs focus "Cancel" by default to prevent accidental reboots from pressing Enter;
- Fixed disabled buttons not looking disabled, failure toasts being hard to read in dark theme, and toast duration not being controllable;
- More robust reconnection: stale data no longer overwrites fresh data, and returning from a background tab refreshes immediately.

### Firmware

- Fixed driver-package (zip) downloads from the web page being interrupted halfway with Chrome reporting "Failed - Network error"; downloads now complete;
- Fixed external DS18B20 probes displaying "CRC error" even though their checksum was valid;
- The CRC status of compatible probes (e.g. the onboard GX1832D) is now shown as "Non-standard" instead of "Error".

## Known Limitations

- The Linux driver requires kernel ≥ 5.15 and matching headers; machines with Secure Boot enabled need to sign the module with MOK.
- The controller does not take over the computer's default route (plugging it in does not disconnect the network), so the OS will not show a network prompt automatically; resolution speed of `TFC-XXXX.local` depends on the system's mDNS behavior — using the IP directly is the most reliable.
- Hardware is an individual DIY open-source design, powered by 12 V (SATA), max 54 W, not certified by FCC / CE, provided "as is", with no liability for damage to devices or data during use.

## Verification

```text
sha256sum -c SHA256SUMS.txt
```

## License

- `firmware-net/` (excluding `usb-dist/linux/`), `Windows-plugin/` source and scripts: MIT
- `linux-hwmon/`, `firmware-net/usb-dist/linux/`: GPL-2.0-only
- `hardware/`, `3D/`: CERN-OHL-S-2.0

Third-party licenses: see `THIRD_PARTY.md` (Chinese) / `THIRD_PARTY.en.md` (English).
