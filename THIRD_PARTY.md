# 第三方组件与许可说明

[简体中文](THIRD_PARTY.md) | [English](THIRD_PARTY.en.md)

本项目按目录分层授权，具体见根 [`README.md`](README.md) 的“许可证”一节与各目录 `LICENSE`。
下列第三方组件/文件按各自原许可使用，不受本项目许可覆盖：

| 组件 / 文件 | 位置 | 许可 | 说明 |
|---|---|---|---|
| Raspberry Pi Pico SDK 2.3.1 | 构建时外部依赖（不随仓库分发） | BSD-3-Clause | 固件构建与链接依赖 |
| `pico_sdk_import.cmake` | `firmware-net/pico_sdk_import.cmake` | BSD-3-Clause | 原样取自 Pico SDK，保留原版权头 |
| TinyUSB | 构建时外部依赖（Pico SDK 自带） | MIT | 固件 USB 协议栈依赖 |
| `ncm_device.c` | `firmware-net/src/net/ncm_device.c` | MIT | 源自 TinyUSB 的 NCM 类驱动（含上游版权头，已按本项目需求修改） |
| lwIP | 构建时外部依赖（Pico SDK 自带） | BSD-3-Clause | 固件 TCP/IP 协议栈依赖 |
| FanControl 插件 SDK | `Windows-plugin/Dlls/FanControl.Plugins.dll`、`FanControl.Plugins.xml` | FanControl 自身条款 | 用于编译 FanControl 插件，非本项目版权；FanControl 本体为第三方软件 |
| 硬件设计文件 | `hardware/`、`3D/` | CERN-OHL-S-2.0 | 本项目原创，按该许可发布 |

说明：

- 构建产物 `TouFuFanController.uf2` 中静态链接了 Pico SDK / TinyUSB / lwIP，分发固件二进制时请同时遵守上述 BSD/MIT 许可的声明要求（保留版权与许可文本）。
- `FanControl.Plugins.dll` 的再分发依据 FanControl 官方插件文档；如对其条款有疑虑，可自行从已安装的 FanControl 目录复制该文件，本项目源码不依赖仓库内这一副本之外的任何内容。
- 若后续引入新的第三方代码或资源，请同步更新本文件。
