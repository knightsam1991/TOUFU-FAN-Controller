# firmware-net — 网络版固件

[简体中文](README.md) | [English](README.en.md)

`firmware-net/` 是 TOUFU-FAN 网络版主板的固件工程，负责 10 路风扇调速与测速、两路温度采集、本地控制曲线、USB 虚拟网卡与内嵌网页、虚拟 U 盘安装包，以及给 Windows / Linux 上位机用的串口协议。

## 使用

从 Releases 下载 **`TouFuFanController.uf2`**，按住板上的 BOOTSEL 键上电，把 UF2 拖进出现的 `RPI-RP2` 磁盘即可完成烧录；设备需接 SATA 12 V 供电（USB 只传数据）。

烧录后插上 USB，设备会自动弹出虚拟 U 盘；双击盘内 `打开控制页.html` 进入网页，其余操作都在网页或上位机软件中完成。没有弹出 U 盘时，通过查看以太网IP地址访问，默认地址格式为： `http://192.168.X.1/`，或访问 `http://TFC-XXXX.local/`。

## 从源码编译

需要准备：

- **Pico SDK 2.3.1 与工具链 15_2_Rel1**（含 CMake、Ninja）：推荐用 VS Code 的 Raspberry Pi Pico 扩展安装，扩展默认把它们放在 `~/.pico-sdk`。
- **Python 3**：构建时把 `usb-dist/` 打包进固件（`msc_files.h`），只使用标准库，不需要 pip 装包。如果没装，CMake 会给出各系统的安装命令；也可以在配置时加 `-DTOUFU_AUTO_INSTALL_PYTHON=ON`，让 CMake 尝试自动安装（Windows 用 winget，macOS 用 Homebrew）。

### 方式一：VS Code + Pico 扩展

1. 安装 VS Code 与 Raspberry Pi Pico 扩展，由扩展安装 Pico SDK 2.3.1 和工具链。
2. 用 VS Code 打开 `firmware-net/` 目录本身（不要打开仓库根目录）。
3. 第一次先在命令面板执行 `Configure CMake`，完成后执行 `Compile Project`；也可以直接运行 `.vscode/tasks.json` 里预置的编译任务。产物在 `build/TouFuFanController.uf2`。

板型已固定在 `boards/toufu_rp2354a.h`，不需要在扩展里切换板型；如果要换板型，先删除 `build/` 再重新配置。

### 方式二：命令行

SDK 装在默认位置（`~/.pico-sdk`）时，在 `firmware-net/` 目录执行：

```bash
cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DPICO_SDK_PATH="$HOME/.pico-sdk/sdk/2.3.1" \
      -DPICO_TOOLCHAIN_PATH="$HOME/.pico-sdk/toolchain/15_2_Rel1"
cmake --build build
```

以上为 bash / Git Bash 写法；PowerShell 请合并为一行，cmd 中把 `$HOME` 换成 `%USERPROFILE%`。如果 SDK 装在别处，把两个路径改成实际位置。命令行里找不到 `cmake` / `ninja` 时，可以把扩展安装目录里的版本加入 `PATH`（`~/.pico-sdk/cmake/v4.3.4/bin`、`~/.pico-sdk/ninja/v1.13.2`）；用 VS Code 内置终端打开本目录时会自动带上这些路径。

产物同样是 `build/TouFuFanController.uf2`，按上面“使用”里的方法烧录。

补充说明：

- 修改过 `web-proto/firmware.html` 后，先运行 `python web-proto/gen_page.py` 重新生成 `src/webui_page.h`，再编译；只想本地看网页效果可以运行 `python web-proto/gen_demo.py` 生成 `web-proto/demo.html`，不参与固件构建。
- 修改 `usb-dist/` 下的文件（插件、驱动、根目录模板）后重新编译即可，构建时会自动重新打包进固件。

## 目录说明

| 路径 | 内容 |
|---|---|
| `src/` | 固件源码 |
| `boards/` | 板级定义 |
| `web-proto/` | 内嵌网页源码 |
| `usb-dist/` | 虚拟 U 盘内容：控制页入口、Windows 插件、Linux 驱动 |
| `tools/` | 打包辅助脚本 |
| `CMakeLists.txt`、`pico_sdk_import.cmake` | 构建配置 |

## 许可

本目录代码与脚本采用 MIT 许可，见根目录 [`LICENSE`](../LICENSE)；`usb-dist/linux/` 为 GPL-2.0-only，见 [`usb-dist/linux/LICENSE`](usb-dist/linux/LICENSE)。第三方组件见 [`THIRD_PARTY.md`](../THIRD_PARTY.md)。
