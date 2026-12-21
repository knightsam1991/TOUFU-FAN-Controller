<div align="center">

# TOUFU-FAN

[简体中文](README.md) | [English](README.en.md)

**10 路 4-pin 风扇控制器 / HUB · 双路 1-Wire 测温 · Windows / Linux / 浏览器三端控制**

[![License](https://img.shields.io/badge/license-MIT%20%7C%20GPL--2.0--only%20%7C%20CERN--OHL--S--2.0-blue.svg)](#许可证)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20Web-brightgreen.svg)](#功能特性)
[![Fans](https://img.shields.io/badge/fans-10%20%C3%97%204--pin-orange.svg)](#规格速览)
[![Power](https://img.shields.io/badge/power-SATA%2012%20V%20%C2%B7%2054%20W-yellow.svg)](#规格速览)

<img src="image/promo.png" alt="TOUFU-FAN 宣传图：10 路 4-pin 风扇控制器 / HUB" width="720">

</div>

TOUFU-FAN 是一块自研的 **10 路 4-pin 风扇控制器 / HUB**，基于 RP2354A 打造。它为每个风扇提供独立的 PWM 调速与转速反馈，板载一颗 1-Wire 温度传感器并支持外接一路远程温度探头；通过 USB 接入电脑后，可以用 **Windows FanControl 插件**、**Linux 标准 hwmon** 或 **浏览器内嵌网页**来控制，也可以不接电脑、仅靠板载曲线独立运行。

传统主板的风扇接口少、常常共用调速，也不方便查看每一路转速。TOUFU-FAN 相当于把一台小型风扇控制器塞进机箱：SATA 取电，10 个标准 4-pin 风扇口各自独立调速和测速，同时带两路温度采集。插上 USB 后它会提供串口与一块免驱虚拟网卡，并在首次使用时弹出一个只读小 U 盘，里面放着中英文控制页入口和完整安装包。

## 功能特性

### 硬件设计

- **10 路独立风扇控制**：10 路 25 kHz PWM + 10 路 TACH 转速采集，每一路都能单独调速、单独读转速，不共用控制。
- **SATA 供电，最大 54 W**：只使用 SATA 的 12 V 供电，USB 只传数据不供电；适合多风扇、冷排风扇、水泵等 12 V 负载。
- **接口保护扎实**：电源输入带过流与 TVS 保护；转速采集接口带限流与钳位，12 V 误串不会损坏控制器；PWM 输出为开漏驱动，可外拖多个同信号风扇。
- **双温度输入**：板载 1-Wire 温度传感器 + 一路外接 1-Wire 温度接口（XH-3AW，带 3.3 V 供电），可按需选择哪一路作为控制温度源。
- **开放可复刻**：单面布板，Altium 工程、原理图 PDF、Gerber、BOM 与 3D 外壳模型全部公开，可自行打样与二次修改。

### 软件与体验

- **三端控制，全平台可用**
  - **Windows**：FanControl 插件，按 CPU / GPU 等系统温度自动调速；也能把控制器上的两路温度传感器提供给 FanControl 作为控制源。
  - **Linux**：标准 hwmon 内核模块，`sensors`、`fancontrol`、`CoolerControl` 等工具直接识别，无需专用软件。
  - **任意系统**：内嵌网页，浏览器直接打开即可看数据、改曲线。
- **脱离电脑独立运行**：板载控制环，支持 7 点温度曲线、固定转速、失效兜底与起转占空比，上电即可按本机温度自动调速；拔掉电脑或关闭插件也不会失控。
- **数据看板与曲线编辑**：网页实时显示每路风扇的转速、占空比、当前控制来源（本地曲线 / 手动固定 / PC 接管 / 失效兜底）以及两路温度；支持每路独立编辑曲线、选择温度源、复制配置到其他通道、查看最近 60 分钟转速与温度历史、自定义通道名、中英双语与深浅主题。
- **配置不丢**：全部曲线、通道名、设备设置与 5 组自定义预设断电重启仍在；另有 5 组内置档位（默认 / 静音 / 均衡 / 性能 / 全速）一键切换；支持配置导入导出、恢复出厂与重启。
- **免驱虚拟网卡**：设备提供 USB 虚拟网卡，Windows 使用系统内置驱动，不需要装 INF。设备地址默认为 `192.168.X.1`，也支持 `TFC-XXXX.local` 域名；多台设备同时接入也不会撞地址，网页里可手动改 IP 段避免与本地网络冲突。
- **地址卡 U 盘**：首次连接自动弹出一块只读 U 盘，根目录直接打开中英文控制页，盘内 `Windows` 与 `Linux` 文件夹附带完整安装包和说明；打开控制页后自动隐藏（单次模式），也可设为永久显示或关闭；之后仍能从网页面板随时下载同一个安装包。
- **Windows 插件体验完善**：支持多台设备同时接入、自动识别、运行中热插拔不报错；控制卡启用哪几路，哪几路就交给 FanControl 接管，未启用的通道立刻回到控制器本地曲线。

## 界面预览

以下截图来自设备内嵌网页与各端软件，网页数据为演示数据。

### 网页控制面板

浏览器直接访问即可打开，支持中英文、深浅主题与 12 套配色。

<table>
  <tr>
    <td align="center" width="50%"><img src="image/web-overview-light.png" alt="风扇总览（浅色）" width="440"><br><sub>风扇总览 · 浅色（10 路卡片一览，含转速、占空比、控制来源与迷你曲线）</sub></td>
    <td align="center" width="50%"><img src="image/web-overview-dark.png" alt="风扇总览（深色）" width="440"><br><sub>风扇总览 · 深色（ROG 红黑配色）</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="image/web-channel-detail.png" alt="通道详情与曲线编辑" width="440"><br><sub>通道详情 · 实时转速 / 占空比 / 温度、7 点曲线编辑、60 分钟历史</sub></td>
    <td align="center" width="50%"><img src="image/web-channel-detail-dark.png" alt="通道详情（深色）" width="440"><br><sub>通道详情 · 深色主题（含失效兜底与曲线）</sub></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="image/web-settings-palette.png" alt="设备设置与配色" width="440"><br><sub>设备设置 · 12 套配色、深浅主题、中英文切换</sub></td>
    <td align="center" width="50%"><img src="image/web-copy-channels.png" alt="复制配置到其他通道" width="440"><br><sub>复制配置到其他通道 · 批量复制曲线、温度源、报警与起转占空比</sub></td>
  </tr>
</table>

### Windows / Linux / 虚拟 U 盘

<table>
  <tr>
    <td align="center" width="33%"><img src="image/FanControl.png" alt="FanControl 插件" width="380"><br><sub>Windows · FanControl 插件（按设备与通道独立接管）</sub></td>
    <td align="center" width="33%"><img src="image/CoolerControl.png" alt="CoolerControl" width="380"><br><sub>Linux · CoolerControl（标准 hwmon 设备）</sub></td>
    <td align="center" width="33%"><img src="image/Linux.png" alt="免驱地址卡 U 盘" width="380"><br><sub>免驱地址卡 U 盘（中英文控制页与安装包）</sub></td>
  </tr>
</table>

## 规格速览

| 项目 | 规格 |
|---|---|
| 主控 | RP2354A（30 GPIO / 2 MB Flash） |
| 风扇接口 | 10 × 4-pin，单路独立 25 kHz PWM + TACH |
| 温度输入 | 板载 1-Wire 传感器 ×1；外接 1-Wire 接口（XH-3AW，3.3 V）×1 |
| 供电 | SATA 12 V（USB 仅传数据，不供电） |
| 最大功率 | 54 W |
| USB 功能 | 串口 + 虚拟网卡 + 只读虚拟 U 盘 |
| 支持平台 | Windows（FanControl）、Linux ≥ 5.15（hwmon）、任意系统浏览器 |
| 独立运行 | 支持（7 点曲线 / 固定转速 / 失效兜底 / 起转占空比） |
| 配置保存 | 断电保留（曲线、通道名、设备设置、5 组自定义预设 + 5 组内置档位） |
| 机械结构 | 单面布板；提供上下盖 STEP 模型 |

## 快速开始

1. **烧录固件**：先接好 SATA 12 V 供电（USB 不供电）；从 Releases 下载 `TouFuFanController.uf2`，按住板上的 BOOTSEL 键上电，把 UF2 拖进出现的 `RPI-RP2` 磁盘，烧完自动重启。
2. **打开控制页**：首次接入 USB 会弹出一个虚拟 U 盘，双击根目录的 `打开控制页.html`（英文 `Open-Control-Page.html`）即可进入网页看板。没有弹出 U 盘时，把新增的“未识别网络”网卡 IPv4 末位改为 1，访问 `http://192.168.X.1/`；或访问 `http://TFC-XXXX.local/`。
3. **在网页里配置**：看板顶部显示板载（BRT）与远端（RMT）温度；点任意一路风扇进入详情，选择温度源、控制方式、编辑曲线或固定占空比；右上角齿轮可改设备名、IP、地址卡模式、语言 / 主题、导入导出配置与预设。
4. **Windows 接入 FanControl**：退出 FanControl，把 Releases 里的 `FanControl.TouFuFanController.dll` 复制到 FanControl 安装目录的 `Plugins` 文件夹（常见 `C:\Program Files (x86)\FanControl\Plugins\`，需要管理员权限），重启 FanControl 后启用需要的控制卡；首次配对时在 FanControl 配对对话框中选择同名通道的转速传感器。
5. **Linux 接入 hwmon**：从虚拟 U 盘的 `Linux` 文件夹执行 `sudo bash install.sh`（或使用仓库 [`linux-hwmon/`](linux-hwmon) 目录），装好后 `sensors` 与 CoolerControl 即可看到温度、转速与 PWM。
6. **脱离电脑使用**：在网页里设好曲线并保持自动模式，不启动上位机控制即可按板载 / 远端温度独立调速。

各端的详细用法、注意事项与排障见对应目录的说明文档：

- Windows 插件：[`Windows-plugin/README.md`](Windows-plugin/README.md)
- Linux 驱动：[`linux-hwmon/README.md`](linux-hwmon/README.md)
- 固件烧录与虚拟 U 盘：[`firmware-net/README.md`](firmware-net/README.md)

## 适用场景

- **ITX / 小机箱多风扇**：主板风扇口不够，机箱里有多把排风扇、冷排风扇、水泵需要分别调速与监控。
- **水冷 / 分体水冷 / 静音主机**：按水温或机箱内温度独立控制冷排与机箱风扇，兼顾静音与散热。
- **NAS / 多盘位机箱 / 服务器改造**：多路风扇独立控温，Linux 下直接作为标准 hwmon 设备接入 `fancontrol` 或 CoolerControl。
- **不想装常驻软件**：只用浏览器网页配置，或让控制器脱离电脑按板载温度独立运行。
- **多设备 / 测试台 / 硬件玩家**：多台控制器同时接入自动区分，支持热插拔；硬件与结构文件开放，适合自行打样复刻。

## 仓库结构

| 目录 | 内容 | 入口文档 |
|---|---|---|
| `firmware-net/` | 网络版固件源码与虚拟 U 盘内容 | [`firmware-net/README.md`](firmware-net/README.md) |
| `Windows-plugin/` | FanControl 插件源码 | [`Windows-plugin/README.md`](Windows-plugin/README.md) |
| `linux-hwmon/` | Linux 内核模块与安装 / 更新 / 卸载脚本 | [`linux-hwmon/README.md`](linux-hwmon/README.md) |
| `hardware/` | 硬件源文件：Altium 工程（原理图、PCB）、原理图 PDF、Gerber、BOM | [`hardware/README.md`](hardware/README.md) |
| `3D/` | 三维模型：总装、板卡与外壳上下盖 STEP 文件 | [`3D/README.md`](3D/README.md) |
| `image/` | 实物照片与截图 | — |

## 已知限制与说明

- Linux 内核模块要求内核 ≥ 5.15，需要安装对应内核 headers 与 `util-linux`（提供 `ldattach`）；启用 Secure Boot 的机器需为模块做 MOK 签名。
- 控制器不会抢占电脑的默认路由（插上不会断网），因此系统不会自动弹出联网提示，请通过 U 盘里的控制页入口打开网页。
- `TFC-XXXX.local` 的解析速度取决于系统的 mDNS / `.local` 解析行为，直接使用 IP 最稳妥。
- 外接温度探头直接用即可（CN1 的 DQ 已在板上通过 3 kΩ 上拉到 3.3 V，无需探头端上拉）；主板没有 SWD 调试口，固件只能通过 USB BOOTSEL 烧录。
- 硬件为个人 DIY 开源分享设计，不属于商业认证产品。
- **安全提示**：板卡由 12 V（SATA）供电，最大功率 54 W，请使用足额线材并保证散热；本设计未经 FCC / CE 等认证，按“现状”提供，不对因使用造成的设备或数据损坏承担责任。

## 许可证

本仓库按目录分层授权：

| 范围 | 许可 | 全文 |
|---|---|---|
| `firmware-net/`（`usb-dist/linux/` 除外）、`Windows-plugin/` 源码与脚本 | MIT | [`LICENSE`](LICENSE) |
| `linux-hwmon/`、`firmware-net/usb-dist/linux/` | GPL-2.0-only | [`linux-hwmon/LICENSE`](linux-hwmon/LICENSE) |
| `hardware/`、`3D/` | CERN-OHL-S-2.0 | [`hardware/LICENSE`](hardware/LICENSE)、[`3D/LICENSE`](3D/LICENSE) |

第三方组件（Pico SDK、TinyUSB、lwIP、FanControl 插件 SDK 等）按各自原许可使用，详见 [`THIRD_PARTY.md`](THIRD_PARTY.md)。

## English Summary

TOUFU-FAN is an open-source **10-channel 4-pin fan controller / hub** built around the RP2354A. Each channel has independent 25 kHz PWM control and tachometer feedback. It reads an onboard 1-Wire temperature sensor plus an optional external 1-Wire probe, draws power from SATA 12 V (up to 54 W; USB is data-only), and offers three ways to control it: a **FanControl plugin for Windows**, a **standard Linux hwmon driver**, and an **embedded web dashboard** accessible through a driverless USB virtual NIC. It can also run standalone with onboard temperature curves.

Hardware sources (Altium project, schematic, Gerber, BOM), 3D STEP models, firmware, and host software are included in this repository. Software is licensed under MIT (with the Linux driver under GPL-2.0-only); hardware and 3D models are licensed under CERN-OHL-S-2.0.

完整英文版：[`README.en.md`](README.en.md)
