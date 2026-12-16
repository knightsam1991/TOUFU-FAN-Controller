# firmware-net — 网络版固件

`firmware-net/` 是 TOUFU-FAN 网络版主板的固件工程，负责 10 路风扇调速与测速、两路温度采集、本地控制曲线、USB 虚拟网卡与内嵌网页、虚拟 U 盘安装包，以及给 Windows / Linux 上位机用的串口协议。

对普通用户来说，这里最常用的是 **`build/TouFuFanController.uf2`**：把它拖进设备的 `RPI-RP2` 磁盘即可完成烧录。对整个仓库来说，`firmware-net/` 也是自包含的——虚拟 U 盘里的插件 DLL 与 Linux 驱动都从本目录的 `usb-dist/` 打包，只拷贝这一个文件夹也能编出带完整安装包的固件。

## 包含内容

| 路径 | 内容 |
|---|---|
| `build/` | 编译产物（不入库）：`TouFuFanController.uf2` 烧录文件、`.elf`、`.bin` 等 |
| `src/` | 固件 C 源码：风扇 IO、温度、控制环、配置存储、网页服务、USB 网卡与串口协议 |
| `boards/` | 板级定义 `toufu_rp2354a.h` |
| `web-proto/` | 内嵌网页源码 `firmware.html`、本地预览 `demo.html` 与生成脚本 |
| `usb-dist/` | 虚拟 U 盘内容：`windows/` 插件包、`linux/` 驱动包、`root/` 控制页与说明模板 |
| `tools/` | 打包脚本 `gen_msc_files.py` 与同步脚本 `sync-usb-dist.py` |
| `CMakeLists.txt`、`pico_sdk_import.cmake` | CMake 构建配置与 Pico SDK 导入脚本 |
| `.vscode/` | VS Code（Raspberry Pi Pico 扩展）的构建任务与 C/C++ 智能提示配置 |

## 使用场景

- **刷机 / 升级**：直接烧录 `build/TouFuFanController.uf2`。
- **改网页界面**：修改 `web-proto/firmware.html`，重新生成 `src/webui_page.h` 后编译。
- **调整控制逻辑或引脚**：改 `src/`、`boards/` 后自行构建。
- **更新虚拟 U 盘安装包**：Windows 插件或 Linux 驱动编译后自动同步进 `usb-dist/`，重新编译固件即可固化。
- **只拿固件目录独立构建**：`firmware-net/` 不依赖仓库其他目录。

## 快速上手

烧录后插上 USB，设备会自动弹出虚拟 U 盘；双击盘内 `打开控制页.html` 进入网页，其余操作都在网页或上位机软件中完成。没有弹出 U 盘时，把新增网卡的 IPv4 末位改为 1 后访问 `http://192.168.X.1/`，或访问 `http://TFC-XXXX.local/`。

自己编译（需 CMake、Ninja、Pico SDK 2.3.1 与工具链 15_2_Rel1）：

```bash
cd firmware-net
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
# 产物：build/TouFuFanController.uf2
```

用 VS Code 的 Raspberry Pi Pico 扩展时请直接打开 `firmware-net/` 目录本身，不要打开仓库根目录；板型固定为 `toufu_rp2354a`，不要用扩展的切换板型功能。改网页后需重新生成头文件：

```bash
python web-proto/gen_page.py    # firmware.html -> src/webui_page.h
python web-proto/gen_demo.py    # 生成本地预览 demo.html
cmake --build build
```

## 进一步阅读

- 固件开发文档（架构、串口协议、Web API、配置、排障）：[`../docs/firmware-net.md`](../docs/firmware-net.md)
- 引脚表与电气要求：[`../docs/firmware-io-pinout.md`](../docs/firmware-io-pinout.md)
- 串口协议：[`../docs/serial-protocol.md`](../docs/serial-protocol.md)
- 其他文档：[`../docs/README.md`](../docs/README.md)

## 许可

本目录代码与脚本采用 MIT 许可，见根目录 [`LICENSE`](../LICENSE)；`usb-dist/linux/` 为 GPL-2.0-only，见 [`usb-dist/linux/LICENSE`](usb-dist/linux/LICENSE)。第三方组件见 [`THIRD_PARTY.md`](../THIRD_PARTY.md)。
