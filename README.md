# TOUFU-FAN 智能风扇控制器

TOUFU-FAN 是一块自研的 **10 路 4-pin 风扇控制器 / HUB**，基于 RP2354A（RP2350 内核）打造。它为每个风扇提供独立的 PWM 调速与转速反馈，板载一颗温度传感器并支持外接一路远程温度探头；通过 USB 接入电脑后，可以分别用 **Windows FanControl 插件**、**Linux 标准 hwmon** 或**浏览器内嵌网页**来控制，也可以不接电脑、仅靠板载曲线独立运行。

## 这是什么设备

传统主板的风扇接口少、常常共用调速、也不方便看到每一路转速。TOUFU-FAN 相当于把一台小型风扇控制器塞进机箱：SATA 口取电，10 个标准 4-pin 风扇口各自独立调速和测速，同时带两路温度采集。插上 USB 后它既是串口（给上位机软件用），也是一块“免驱网卡”（给浏览器网页用），还会在首次使用时弹出一个小 U 盘，里面放着中英文控制页入口和完整安装包。

### 硬件设计特色

- **10 路独立风扇控制**：10 路 25 kHz 硬件 PWM + 10 路 TACH 转速采集，可单独调每一路转速、单独读每一路转速，不共用控制。
- **SATA 供电，最大 54 W**：只使用 SATA 的 12 V（3.3 V / 5 V 脚未用），USB 口仅传数据不供电；板载 6 A 自恢复保险丝与 SMAJ12CA TVS 保护，适合多风扇、冷排风扇、水泵等 12 V 负载。
- **扎实的接口保护**：转速采集接口带 1 kΩ 限流与肖特基钳位，12 V 短接不会损坏控制器；PWM 输出经 30 V N-MOS 开漏（OD）驱动，能抗 12 V 串入，并可外拖多个同信号风扇，符合 Intel 风扇规范。
- **双温度输入**：板载 1-Wire 温度传感器 GX1832D + 一路外接 1-Wire 温度接口（XH-3AW，带 3.3 V 供电），可按需选择哪一路作为控制温度源。
- **小尺寸可复刻**：单面布板，硬件源文件（Altium 工程）与 3D 外壳模型均在仓库内公开。

### 功能特色

- **三端控制，全平台可用**
  - **Windows**：FanControl 插件，按 CPU / GPU 等系统温度自动调速；也能把控制器上的两路温度传感器提供给 FanControl 作为控制源。
  - **Linux**：标准 hwmon 内核模块，`sensors`、`fancontrol`、`CoolerControl` 等工具直接识别，无需专用软件。
  - **任意系统**：内嵌网页，浏览器直接打开即可看数据、改曲线；
- **脱离电脑独立运行**：板载 100 ms 控制环，支持 7 点温度曲线、固定转速、失效兜底、起转占空比、1.5 ℃ 温度滞环与输出斜坡，上电即可按本机温度自动调速；拔掉电脑或关闭插件也不会失控。
- **数据看板与曲线编辑**：网页实时显示每路风扇的转速、占空比、当前控制来源（本地曲线 / 手动固定 / PC 接管 / 失效兜底）以及两路温度；支持每路独立编辑曲线、选择温度源、复制配置到其他通道、查看最近 60 分钟转速与温度历史、自定义通道名、中英双语与深浅主题。
- **配置不丢**：全部曲线、通道名、设备设置与 5 组自定义预设保存在 Flash 中，断电重启仍在；另外 5 组内置档位（默认 / 静音 / 均衡 / 性能 / 全速）一键切换；支持配置导入导出、恢复出厂与重启。
- **免驱虚拟网卡**：USB 复合设备提供 CDC-NCM 网卡，Windows 使用系统内置驱动，不需要装 INF。设备 SN、MAC、IP（`192.168.X.1`）与 `.local` 域名由芯片身份派生，多台设备也不会撞地址；网页里可手动改 IP 段避免与本地网络冲突。
- **地址卡 U 盘**：首次连接自动弹出一块约 128 MB 的只读 U 盘，根目录直接打开中英文控制页，盘内 `Windows插件` 与 `Linux驱动` 文件夹附带完整安装包和说明；打开控制页后自动隐藏（单次模式），也可设为永久显示或关闭；之后仍能从网页面板随时下载同一个安装包 zip。
- **Windows 插件体验完善**：支持多台设备同时接入、自动按 SN 识别、运行中热插拔不报错；控制卡启用哪几路，哪几路就交给 FanControl 接管，未启用的通道立刻回到控制器本地曲线；内置虚拟风扇占位项，即使没插控制器软件也不会弹窗报警。

## 适用场景

- **ITX / 小机箱多风扇**：主板风扇口不够，机箱里有多把排风扇、冷排风扇、水泵需要分别调速与监控。
- **水冷 / 分体水冷 / 静音主机**：按水温或机箱内温度独立控制冷排与机箱风扇，兼顾静音与散热。
- **NAS / 多盘位机箱 / 服务器改造**：多路风扇独立控温，Linux 下直接作为标准 hwmon 设备接入 `fancontrol` 或 CoolerControl。
- **不想装常驻软件**：只用浏览器网页配置，或让控制器脱离电脑按板载温度独立运行。
- **多设备 / 测试台 / 硬件玩家**：多台控制器同时接入自动区分，支持热插拔；硬件与结构文件开放，适合自行打样复刻。

## 快速开始

1. **烧录固件**：先接好 SATA 12 V 供电（USB 不供电）；从 Releases 下载 `TouFuFanController.uf2`（或自行编译后取 `firmware-net/build/TouFuFanController.uf2`），按住板上的 BOOTSEL 键上电，把 UF2 拖进出现的 `RPI-RP2` 磁盘，烧完自动重启。
2. **打开控制页**：首次接入 USB 会弹出一个虚拟 U 盘，双击根目录的 `打开控制页.html`（英文 `Open-Control-Page.html`）即可进入网页看板。没有弹出 U 盘时，把新增的“未识别网络”网卡 IPv4 末位改为 1，访问 `http://192.168.X.1/`；或访问 `http://TFC-XXXX.local/`。
3. **在网页里配置**：看板顶部显示板载（BRT）与远端（RMT）温度；点任意一路风扇进入详情，选择温度源、控制方式、编辑曲线或固定占空比；右上角齿轮可改设备名、IP、地址卡模式、语言 / 主题、导入导出配置与预设。
4. **Windows 接入 FanControl**：退出 FanControl，把 Releases 里的 `FanControl.TouFuFanController.dll`（或自行编译后的 `Windows-plugin/bin/Release/FanControl.TouFuFanController.dll`）复制到 FanControl 安装目录的 `Plugins` 文件夹（常见 `C:\Program Files (x86)\FanControl\Plugins\`，需要管理员权限），重启 FanControl 后启用需要的控制卡；首次配对时在 FanControl 配对对话框中选择同名通道的转速传感器。
5. **Linux 接入 hwmon**：从虚拟 U 盘的 `Linux驱动` 文件夹执行 `sudo bash install.sh`（或使用仓库 `linux-hwmon/` 目录），装好后 `sensors` 与 CoolerControl 即可看到温度、转速与 PWM。
6. **脱离电脑使用**：在网页里设好曲线并保持自动模式，不启动上位机控制即可按板载 / 远端温度独立调速。

## 目录导览

| 目录              | 内容                                                                           | 入口文档                                               |
| ----------------- | ------------------------------------------------------------------------------ | ------------------------------------------------------ |
| `firmware-net/`   | 网络版固件源码、内嵌网页源码、虚拟 U 盘打包源与构建脚本；`build/` 下为编译产物 | [`firmware-net/README.md`](firmware-net/README.md)     |
| `Windows-plugin/` | FanControl 插件源码与预编译 DLL                                                | [`Windows-plugin/README.md`](Windows-plugin/README.md) |
| `linux-hwmon/`    | Linux 内核模块、DKMS 配置与安装 / 更新 / 卸载脚本                              | [`linux-hwmon/README.md`](linux-hwmon/README.md)       |
| `hardware/`       | 硬件源文件：Altium Designer 工程（原理图、PCB、工程文件与预览）                | [`hardware/README.md`](hardware/README.md)             |
| `3D/`             | 三维模型：总装、板卡与外壳上下盖 STEP 文件                                     | [`3D/README.md`](3D/README.md)                         |
| `docs/`           | 开发文档：架构、串口协议、引脚表、工程约束、模块开发说明                         | [`docs/README.md`](docs/README.md)                     |

## 已知限制与说明

- Linux 内核模块要求内核 ≥ 5.15，需要安装对应内核 headers 与 `util-linux`（提供 `ldattach`）；启用 Secure Boot 的机器需为模块做 MOK 签名。
- 控制器不启用系统级联网检测弹窗（DHCP 不向电脑下发默认网关，避免抢走电脑默认路由导致断网），地址卡与网页会负责引导打开控制页。
- `TFC-XXXX.local` 的解析速度取决于系统的 mDNS / `.local` 解析行为，直接使用 IP 最稳妥。
- 配置格式版本变化时设备会回到出厂默认值，这是升级固件的预期行为。
- 硬件为个人 DIY 分享设计，USB VID 使用树莓派标识（`2E8A:000D`），不属于商业认证产品。
- **安全提示**：板卡由 12 V（SATA）供电，最大功率 54 W，请使用足额线材并保证散热；本设计未经 FCC / CE 等认证，按“现状”提供，不对因使用造成的设备或数据损坏承担责任。

## 许可证

本仓库按目录分层授权：

| 范围 | 许可 | 全文 |
|---|---|---|
| `firmware-net/`（`usb-dist/linux/` 除外）、`Windows-plugin/` 源码与脚本 | MIT | [`LICENSE`](LICENSE) |
| `linux-hwmon/`、`firmware-net/usb-dist/linux/` | GPL-2.0-only | [`linux-hwmon/LICENSE`](linux-hwmon/LICENSE) |
| `hardware/`、`3D/` | CERN-OHL-S-2.0 | [`hardware/LICENSE`](hardware/LICENSE)、[`3D/LICENSE`](3D/LICENSE) |
| `docs/` | CC BY-SA 4.0 | [`docs/LICENSE`](docs/LICENSE) |

第三方组件（Pico SDK、TinyUSB、lwIP、FanControl 插件 SDK 等）按各自原许可使用，详见 [`THIRD_PARTY.md`](THIRD_PARTY.md)。

## 更多文档

- 开发文档总索引：[`docs/README.md`](docs/README.md)
- 串口协议：[`docs/serial-protocol.md`](docs/serial-protocol.md)
- 系统架构与数据流：[`docs/architecture.md`](docs/architecture.md)
- 硬件引脚表：[`docs/firmware-io-pinout.md`](docs/firmware-io-pinout.md)
- 第三方组件许可：[`THIRD_PARTY.md`](THIRD_PARTY.md)
