TOUFU FAN Controller - Windows Readme

[Install]
  1. Close FanControl.
  2. Copy FanControl.TouFuFanController.dll into the Plugins folder of your
     FanControl installation (create the folder if it does not exist).
     Usually: C:\Program Files (x86)\FanControl\Plugins\
  3. Start FanControl again and tick the fans and temperatures listed under
     TFC-XXXX.

[Usage]
  · Every fan channel shows up as a separate control item in FanControl and
    can be enabled on its own.
  · Enable it and pick a curve -> that channel is driven by the PC and the
    control page shows "PC takeover".
  · Disable it -> control goes back to the device and the fan follows its
    built-in automatic curve.
  · Temperature BRT is the on-board probe, RMT is the external probe.

[Notes]
  · The plugin identifies devices by serial number, so several units can be
    used at the same time without interfering with each other.
  · Do not drive the same fan from FanControl and from the web page or other
    software at the same time.
  · Moving the device to another USB port needs no reconfiguration; the
    plugin finds it again automatically.

中文版：使用说明.txt
