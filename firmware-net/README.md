# firmware-net — 网络版固件

`firmware-net/` 是 TOUFU-FAN 网络版主板的固件工程，负责 10 路风扇调速与测速、两路温度采集、本地控制曲线、USB 虚拟网卡与内嵌网页、虚拟 U 盘安装包，以及给 Windows / Linux 上位机用的串口协议。

## 使用

从 Releases 下载 **`TouFuFanController.uf2`**，按住板上的 BOOTSEL 键上电，把 UF2 拖进出现的 `RPI-RP2` 磁盘即可完成烧录；设备需接 SATA 12 V 供电（USB 只传数据）。

烧录后插上 USB，设备会自动弹出虚拟 U 盘；双击盘内 `打开控制页.html` 进入网页，其余操作都在网页或上位机软件中完成。没有弹出 U 盘时，把新增网卡的 IPv4 末位改为 1 后访问 `http://192.168.X.1/`，或访问 `http://TFC-XXXX.local/`。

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
