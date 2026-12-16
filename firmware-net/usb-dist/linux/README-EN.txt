TOUFU FAN Controller - Linux Readme

[Install]  (kernel 5.15 or newer)
  1. Open a terminal and enter this folder, for example:
       cd /media/$USER/TFC-XXXX/Linux驱动
  2. Run:
       sudo bash install.sh
     The script installs the dependencies, builds the module and loads it.
     The device works right away - no replug and no reboot.
  3. Check:
       sensors
     You should see TFC-XXXX with the fan speeds and the BRT / RMT temperatures.

[Usage]
  · CoolerControl finds the device automatically. Pick a curve or a manual
    speed for each fan channel in its interface.
  · Manual or a curve -> the PC drives that fan. Unmanaged -> control goes
    back to the device and its built-in automatic curve.
  · Device name is TFC-XXXX; the last four digits are the serial number.
  · Temperatures: BRT is the on-board probe, RMT is the external probe.
    A missing probe reads 0 and does not raise an alarm.

[Two or more devices]
  · Each unit has its own name and can be used at the same time,
    controlled independently.
  · If a curve ends up on the wrong unit in CoolerControl, select that
    device again in the device list.

[Update and uninstall]
  · After a kernel update or with a newer driver:  sudo bash update.sh
  · Remove everything:  sudo bash uninstall.sh
  · Only the network compatibility rule (keeps the interface from being
    claimed as a 4G modem, which would stop the control page from opening):
       sudo bash linux-setup.sh

[Troubleshooting]
  · Missing kernel headers: install them as prompted, then run install.sh again.
  · Secure Boot enabled: the module has to be signed; the script explains how.
  · Device not visible after install: unplug and replug the USB cable.
  · Control page does not open: see 使用说明.txt in the disk root.

Chinese version: 使用说明.txt
