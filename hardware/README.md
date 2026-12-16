# hardware — 硬件源文件

[简体中文](README.md) | [English](README.en.md)

`hardware/` 存放 TOUFU-FAN 网络版主板的硬件设计源文件（Altium Designer 工程），供打样、复刻、维修和核对电路时使用。本目录只做资料归档，不参与固件或软件构建。

## 包含内容

| 文件                   | 内容                                   |
| ---------------------- | -------------------------------------- |
| `TOUFU_FAN.PrjPcb`     | Altium Designer 工程文件               |
| `TOUFU_FAN_NET.schdoc` | 网络版主板原理图                       |
| `TOUFU_FAN_NET.PcbDoc` | 网络版主板 PCB 版图                    |
| `TOUFU_FAN_NET.pdf`    | 原理图 PDF（便于直接查看）             |
| `GERBER/`              | Gerber、钻孔、坐标与贴片报告等打样文件 |
| `BOM.xls`              | 物料清单                               |
| `__Previews/`          | Altium 生成的文件预览                  |

主板主要规格：主控 RP2354A（30 GPIO / 2 MB Flash），10 路 4-pin 风扇（独立 25 kHz PWM + TACH），板载 1-Wire 温度传感器 + 一路外接 1-Wire 温度接口，SATA 12 V 供电（最大 54 W）。

## 使用场景

- **自行打样 / 复刻**：需要 Altium Designer 打开完整工程，或直接用 `GERBER/`、`BOM.xls` 下单；原理图可先用 `TOUFU_FAN_NET.pdf` 核对。
- **故障排查与维修**：对照原理图和版图检查供电、风扇接口与保护器件。
- **核对硬件版本**：确认丝印、接口与固件引脚是否对应。

## 使用注意

- **供电**：只使用 SATA 的 12 V，最大功率 54 W；USB 仅作数据口不供电，只插 USB 板子不上电，请使用足额线材。
- **外接温度探头**：支持DS18B20家族或其他同等协议的温度探头。CN1（XH-3AW）脚序为 1=3.3 V、2=DQ、3=GND；板上没有上拉电阻，请使用自带上拉的 1-Wire 探头（如 4.7 kΩ 到 3.3 V）。
- **烧录**：没有 SWD 调试口，只能通过 USB BOOTSEL 烧录。
- 引脚与功能以固件 [`../firmware-net/src/board.h`](../firmware-net/src/board.h) 为准；硬件与固件不一致时修改固件并同步文档。

## 相关目录

- 三维模型：[`../3D/README.md`](../3D/README.md)
- 固件工程：[`../firmware-net/README.md`](../firmware-net/README.md)

## 许可

本目录硬件设计文件采用 CERN-OHL-S-2.0，全文见 [`LICENSE`](LICENSE)。
