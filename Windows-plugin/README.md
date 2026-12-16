# Windows-plugin — FanControl 插件

`Windows-plugin/` 是给 Windows 版 [FanControl](https://github.com/Rem0o/FanControl.Releases) 使用的插件工程，通过 USB CDC 串口与 TOUFU-FAN 通信，把控制器上的 **10 路风扇（转速 + PWM 控制）** 和 **两路温度传感器（板载 BRT / 远端 RMT）** 暴露给 FanControl，让风扇可以跟随 CPU、GPU 等系统温度自动调节。

## 包含内容

| 路径 | 内容 |
|---|---|
| `TouFuFanPlugin.cs`、`TouFuFanDevice.cs`、`TouFuFanSerial.cs` 等 | 插件源码：FanControl 接口、多设备与串口协议 |
| `FanSensor.cs`、`ControlSensor.cs`、`TempSensor.cs` | 转速、控制、温度三类传感器 |
| `bin/Release/FanControl.TouFuFanController.dll` | 预编译好的插件成品，可直接部署 |
| `Dlls/FanControl.Plugins.dll` | FanControl 插件接口引用，仅编译时使用 |
| `FanControl.TouFuFanMulti.csproj` | .NET 工程文件 |
| `README.md` | 本说明 |

## 使用场景

- **Windows 游戏 / 工作站**：用 FanControl 按 CPU / GPU 温度控制机箱、冷排风扇。
- **把控制器温度接入 FanControl**：BRT / RMT 两路温度可以作为 FanControl 曲线的温度源。
- **多台控制器同时使用**：插件按设备 SN 区分，一台电脑可同时接入多台控制器。
- **热插拔**：运行中拔出或重新插入控制器不会让 FanControl 报错。

## 快速使用

1. 先装好 [FanControl](https://github.com/Rem0o/FanControl.Releases)。
2. **完全退出 FanControl**（运行时会锁住 DLL，复制会失败）。
3. 把 `bin\Release\FanControl.TouFuFanController.dll` 复制到 FanControl 安装目录的
   `Plugins` 文件夹（没有就新建一个；常见位置 `C:\Program Files (x86)\FanControl\Plugins\`，
   该目录受 UAC 保护，需要管理员权限）。

4. 重启 FanControl，传感器列表中会出现 `[TFC-xxxx] Fan #n`、`Control #n`、`BRT`、`RMT` 以及固定的 `DUMMY` 占位项。
5. **启用控制卡**后，插件才会接管对应通道；取消勾选会立刻把该路交还给控制器本地曲线。网页看板会同步显示「PC 接管」。
6. **配对转速传感器**：FanControl 第一次使用某张控制卡时，在配对对话框中选择同名通道的转速传感器（插件会提供默认高亮项，但最终绑定需要在软件里确认；新设备、换 SN 或固件新增通道后需重新配对）。

需要自己编译时安装 .NET SDK 后执行（DLL 编译后会自动同步到 `firmware-net/usb-dist/windows/`）：

```powershell
cd Windows-plugin
dotnet build -c Release
```

## 进一步阅读

- 插件开发文档（传感器命名、串口指令、热插拔与接管机制）：[`../docs/windows-plugin.md`](../docs/windows-plugin.md)
- 串口协议：[`../docs/serial-protocol.md`](../docs/serial-protocol.md)
- 其他文档：[`../docs/README.md`](../docs/README.md)

## 许可

本目录源码采用 MIT 许可，见根目录 [`LICENSE`](../LICENSE)；`Dlls/FanControl.Plugins.*` 为 FanControl 插件 SDK 第三方文件，见 [`THIRD_PARTY.md`](../THIRD_PARTY.md)。
