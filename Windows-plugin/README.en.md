# Windows-plugin — FanControl Plugin

[简体中文](README.md) | English

`Windows-plugin/` is the plugin project for Windows [FanControl](https://github.com/Rem0o/FanControl.Releases). It talks to TOUFU-FAN over USB CDC serial and exposes the controller's **10 fan channels (tachometer + PWM control)** and **two temperature sensors (onboard BRT / remote RMT)** to FanControl, so fans can follow system temperatures such as CPU and GPU.

## Use Cases

- **Windows gaming / workstations**: control case and radiator fans from CPU / GPU temperatures with FanControl.
- **Use the controller's temperatures in FanControl**: the BRT / RMT inputs can serve as temperature sources for FanControl curves.
- **Multiple controllers at once**: the plugin distinguishes devices automatically, so one PC can host several controllers.
- **Hot-plugging**: unplugging or re-plugging the controller while running won't make FanControl report errors.

## Quick Start

Prebuilt DLLs are available from Releases, or from the virtual USB drive's `Windows插件` folder.

1. Install [FanControl](https://github.com/Rem0o/FanControl.Releases) first.
2. **Exit FanControl completely** (it locks the DLL while running, so copying would fail).
3. Copy `FanControl.TouFuFanController.dll` into FanControl's `Plugins` folder (create it if missing; typically `C:\Program Files (x86)\FanControl\Plugins\`, which is UAC-protected and needs administrator rights).
4. Restart FanControl; entries named `[TFC-xxxx] Fan #n`, `Control #n`, `BRT`, and `RMT` will appear. The `DUMMY` placeholder entries can be ignored.
5. **Enable a control card** for the plugin to take over that channel; unchecking it immediately returns the channel to the controller's local curve. The web dashboard reflects this as "PC takeover".
6. **Pair tachometer sensors**: the first time FanControl uses a control card, select the tachometer sensor with the same channel name in the pairing dialog (the plugin provides a highlighted default, but the final binding must be confirmed in the app; re-pair after switching to a new device or when new channels are added by a firmware update).

## Building from Source

Requires the .NET SDK (8.0 or newer; the project targets .NET Framework 4.8 and restores `Microsoft.NETFramework.ReferenceAssemblies` from NuGet on first restore, so network access is required). The FanControl plugin SDK file `FanControl.Plugins.dll` is already included under `Dlls/`; no separate download is needed.

From the `Windows-plugin/` directory:

```bash
dotnet build -c Release
```

- Output: `bin/Release/FanControl.TouFuFanController.dll` (`bin/` and `obj/` are intermediate outputs and are not tracked).
- When building inside the repository, the DLL is automatically copied to `firmware-net/usb-dist/windows/` after a successful build, and is packed into the virtual USB drive the next time the firmware is built.
- You can also open `FanControl.TouFuFanMulti.csproj` in Visual Studio and build the Release configuration.

After building, copy the DLL into FanControl's `Plugins` folder as described under "Quick Start" above (exit FanControl completely before replacing an installed DLL).

## License

The source in this directory is licensed under MIT; see [`LICENSE`](../LICENSE) at the repository root. `Dlls/FanControl.Plugins.*` are third-party FanControl plugin SDK files; see [`THIRD_PARTY.en.md`](../THIRD_PARTY.en.md).
