# Windows-plugin — FanControl 插件

[简体中文](README.md) | [English](README.en.md)

`Windows-plugin/` 是给 Windows 版 [FanControl](https://github.com/Rem0o/FanControl.Releases) 使用的插件工程，通过 USB CDC 串口与 TOUFU-FAN 通信，把控制器上的 **10 路风扇（转速 + PWM 控制）** 和 **两路温度传感器（板载 BRT / 远端 RMT）** 暴露给 FanControl，让风扇可以跟随 CPU、GPU 等系统温度自动调节。

## 使用场景

- **Windows 游戏 / 工作站**：用 FanControl 按 CPU / GPU 温度控制机箱、冷排风扇。
- **把控制器温度接入 FanControl**：BRT / RMT 两路温度可以作为 FanControl 曲线的温度源。
- **多台控制器同时使用**：插件自动区分设备，一台电脑可同时接入多台控制器。
- **热插拔**：运行中拔出或重新插入控制器不会让 FanControl 报错。

## 快速使用

成品 DLL 可从 Releases 下载，或使用设备虚拟 U 盘 `Windows插件` 文件夹内的版本。

1. 先装好 [FanControl](https://github.com/Rem0o/FanControl.Releases)。
2. **完全退出 FanControl**（运行时会锁住 DLL，复制会失败）。
3. 把 `FanControl.TouFuFanController.dll` 复制到 FanControl 安装目录的
   `Plugins` 文件夹（没有就新建一个；常见位置 `C:\Program Files (x86)\FanControl\Plugins\`，
   该目录受 UAC 保护，需要管理员权限）。
4. 重启 FanControl，传感器列表中会出现 `[TFC-xxxx] Fan #n`、`Control #n`、`BRT`、`RMT`；列表中的 `DUMMY` 占位项可忽略。
5. **启用控制卡**后，插件才会接管对应通道；取消勾选会立刻把该路交还给控制器本地曲线。网页看板会同步显示「PC 接管」。
6. **配对转速传感器**：FanControl 第一次使用某张控制卡时，在配对对话框中选择同名通道的转速传感器（插件会提供默认高亮项，但最终绑定需要在软件里确认；新设备或固件新增通道后需重新配对）。

## 从源码编译

需要 .NET SDK（8.0 及以上；工程目标为 .NET Framework 4.8，首次还原会从 NuGet 下载 `Microsoft.NETFramework.ReferenceAssemblies`，需要联网）。FanControl 插件 SDK 的 `FanControl.Plugins.dll` 已随仓库放在 `Dlls/` 目录，无需另外下载。

在 `Windows-plugin/` 目录执行：

```bash
dotnet build -c Release
```

- 产物为 `bin/Release/FanControl.TouFuFanController.dll`（`bin/`、`obj/` 为中间产物，不纳入版本管理）。
- 在仓库内构建时，编译完成后会自动把 DLL 复制到 `firmware-net/usb-dist/windows/`，下次编译固件会一起打包进虚拟 U 盘。
- 也可以用 Visual Studio 打开 `FanControl.TouFuFanMulti.csproj`，选 Release 配置生成。

编译完成后，按上面“快速使用”的步骤把 DLL 复制到 FanControl 的 `Plugins` 目录即可（替换已安装的 DLL 前先完全退出 FanControl）。

## 许可

本目录源码采用 MIT 许可，见根目录 [`LICENSE`](../LICENSE)；`Dlls/FanControl.Plugins.*` 为 FanControl 插件 SDK 第三方文件，见 [`THIRD_PARTY.md`](../THIRD_PARTY.md)。
