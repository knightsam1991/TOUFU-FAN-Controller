#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# TouFu Fan Controller - Linux udev rule installer
# usage: sudo sh linux-setup.sh
set -e
if [ "$(id -u)" != "0" ]; then
  echo "please run as root: sudo sh linux-setup.sh" >&2
  exit 1
fi
cat > /etc/udev/rules.d/99-toufu-fan.rules <<'RULE'
SUBSYSTEM=="usb", ATTR{idVendor}=="1209", ATTR{idProduct}=="7e57", ATTR{product}=="TouFuFanController", ENV{ID_MM_DEVICE_IGNORE}="1", ENV{ID_MM_CANDIDATE}="0"
SUBSYSTEM=="tty", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="7e57", ATTRS{product}=="TouFuFanController", ENV{ID_MM_PORT_IGNORE}="1"
# uncomment the next line to hide this disk icon on the desktop
#SUBSYSTEM=="block", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="7e57", ATTRS{product}=="TouFuFanController", ENV{UDISKS_IGNORE}="1"
RULE
udevadm control --reload-rules
udevadm trigger
echo "[ok] rule installed - unplug and replug the device."
