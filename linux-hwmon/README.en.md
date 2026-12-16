# linux-hwmon — Standard Linux hwmon Driver

[简体中文](README.md) | English

`linux-hwmon/` contains the Linux kernel module and helper scripts for TOUFU-FAN. It bridges the controller's USB CDC serial port to a standard **hwmon** device, so existing tools such as `sensors`, `fancontrol`, and `CoolerControl` can directly read temperatures, fan speeds, and PWM controls without any dedicated client.

## Use Cases

- **Linux desktops**: use the controller with CoolerControl or fancontrol to regulate fan speed from CPU / GPU / drive temperatures.
- **Linux servers / NAS**: integrate it as a standard hwmon device into existing monitoring and cooling policies.
- **Multiple controllers / hot-plugging**: taken over automatically on plug-in, distinguished per device, and restored after replugging.
- **No Windows environment**: use all 10 fan channels and both temperatures fully without the FanControl plugin.

## Quick Start

Requirements: Linux kernel ≥ 5.15, matching kernel headers, DKMS, `util-linux` (for `ldattach`), and root. `install.sh` detects and installs the distribution-specific dependencies automatically.

**Install from the device's own USB drive** (the virtual drive that appears after connecting the controller; its `Linux驱动` folder contains the same installer files):

```bash
cd /media/$USER/TFC-XXXX/Linux驱动
sudo bash install.sh
```

**Or install from the repository directory**:

```bash
cd linux-hwmon
sudo bash install.sh
```

No reboot is needed after installation; a connected controller is taken over immediately. Verify with:

```bash
sensors                             # shows the TFC-XXXX BRT / RMT temperatures and fan speeds
```

After modifying the driver day-to-day, run `sudo bash update.sh`; to remove it completely, run `sudo bash uninstall.sh`. Machines with Secure Boot enabled must sign the module with a MOK first. If ModemManager grabs the network adapter as a 4G modem and the control page becomes unreachable, run `sudo bash linux-setup.sh` and replug the controller once.

CoolerControl discovers the device automatically; configure curves directly for `pwm1..N`. Writing `1` to `pwmN_enable` hands control to host software; writing `0` or `≥2` returns the channel to the controller's local curve.

## License

This directory (driver and installer scripts) is licensed under GPL-2.0-only; see [`LICENSE`](LICENSE).
