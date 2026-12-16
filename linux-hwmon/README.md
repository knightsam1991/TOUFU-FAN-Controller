# linux-hwmon — Linux 标准 hwmon 驱动

[简体中文](README.md) | [English](README.en.md)

`linux-hwmon/` 是 TOUFU-FAN 的 Linux 内核模块与配套脚本。它把控制器的 USB CDC 串口桥接成一个标准的 **hwmon** 设备，于是 `sensors`、`fancontrol`、`CoolerControl` 等现成软件可以直接识别温度、风扇转速与 PWM 控制，不需要专门的客户端。

## 使用场景

- **Linux 桌面**：把控制器用于 CoolerControl 或 fancontrol，按 CPU / GPU / 硬盘温度控速。
- **Linux 服务器 / NAS**：作为标准 hwmon 设备接入现有监控与散热策略。
- **多控制器 / 热插拔**：插上自动接管，按设备区分，拔插后自动恢复。
- **无 Windows 环境**：不依赖 FanControl 插件即可完整使用全部 10 路风扇与两路温度。

## 快速使用

要求：Linux 内核 ≥ 5.15、对应内核 headers、DKMS、`util-linux`（提供 `ldattach`），需要 root。具体发行版依赖由 `install.sh` 自动识别安装。

**从设备自带 U 盘安装**（插上控制器后出现的虚拟盘，盘内 `Linux驱动` 文件夹放的是同一套安装文件）：

```bash
cd /media/$USER/TFC-XXXX/Linux驱动
sudo bash install.sh
```

**或从仓库目录安装**：

```bash
cd linux-hwmon
sudo bash install.sh
```

装完后无需重启，已插着的控制器会立即被接管。验证：

```bash
sensors                             # 看到 TFC-XXXX 的 BRT / RMT 温度与转速
```

日常修改驱动后执行 `sudo bash update.sh`，彻底移除执行 `sudo bash uninstall.sh`。Secure Boot 开启的机器需要先为模块做 MOK 签名。网口被 ModemManager 当成 4G 模块接管、导致控制页打不开时，执行 `sudo bash linux-setup.sh` 后拔插一次。

在 CoolerControl 中设备会被自动发现，直接给 `pwm1..N` 配置曲线即可；`pwmN_enable` 写 `1` 表示上位机接管，写 `0` 或 `≥2` 交还控制器本地曲线。

## 许可

本目录（驱动与安装脚本）采用 GPL-2.0-only，全文见 [`LICENSE`](LICENSE)。
