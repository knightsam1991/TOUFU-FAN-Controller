# hardware — 硬件源文件

`hardware/` 存放 TOUFU-FAN 网络版主板的硬件设计源文件（Altium Designer 工程），供打样、复刻、维修和核对电路时使用。本目录只做资料归档，不参与固件或软件构建。

## 包含内容

| 文件 | 内容 |
|---|---|
| `TOUFU_FAN.PrjPcb` | Altium Designer 工程文件 |
| `TOUFU_FAN_NET.schdoc` | 网络版主板原理图 |
| `TOUFU_FAN_NET.PcbDoc` | 网络版主板 PCB 版图 |
| `TOUFU_FAN.PrjPcbStructure` | 工程结构说明文件 |
| `__Previews/` | Altium 生成的文件预览 |
| `TOUFU_FAN_NET.pdf` | 原理图 PDF（便于直接查看） |
| `GERBER/` | Gerber、钻孔、坐标与贴片报告等打样文件 |
| `BOM.xls` | 物料清单 |

主板主要规格：主控 RP2354A（30 GPIO / 2 MB Flash），10 路 4-pin 风扇（独立 25 kHz PWM + TACH），板载温度传感器 + 一路外接 1-Wire 温度接口，SATA 供电（最大 54 W，自恢复保险丝 + TVS 保护），PWM 输出经 OD 门并带 TACH 限流保护，PWM 通道与引脚分配见引脚表。

## 使用场景

- **自行打样 / 复刻**：需要 Altium Designer 打开完整工程；PCB 与原理图可直接用于下单。
- **故障排查与维修**：对照原理图和版图检查供电、风扇接口与保护器件。
- **核对硬件版本**：确认丝印、接口与固件引脚是否对应。

## 注意

- 引脚与功能的**唯一事实来源**是固件 [`../firmware-net/src/board.h`](../firmware-net/src/board.h)（及 `boards/toufu_rp2354a.h`）；完整引脚表见 [`../docs/firmware-io-pinout.md`](../docs/firmware-io-pinout.md)。如果硬件与固件不一致，修改固件并同步文档，不要仅凭旧版原理图改板。
- Altium 工程与预览文件已按二进制处理，不要用文本编辑器直接修改。
- 本目录中的 `History` 备份目录已移除，只保留当前定稿文件。

## 相关目录

- 三维模型：[`../3D/README.md`](../3D/README.md)
- 固件工程：[`../firmware-net/README.md`](../firmware-net/README.md)
- 文档索引：[`../docs/README.md`](../docs/README.md)

## 许可

本目录硬件设计文件采用 CERN-OHL-S-2.0，全文见 [`LICENSE`](LICENSE)。
