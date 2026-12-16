# hardware — 硬件源文件

`hardware/` 存放 TOUFU-FAN 网络版主板的硬件设计源文件（Altium Designer 工程），供打样、复刻、维修和核对电路时使用。本目录只做资料归档，不参与固件或软件构建。

## 包含内容

| 文件 | 内容 |
|---|---|
| `TOUFU_FAN.PrjPcb` | Altium Designer 工程文件 |
| `TOUFU_FAN_NET.schdoc` | 网络版主板原理图 |
| `TOUFU_FAN_NET.PcbDoc` | 网络版主板 PCB 版图 |
| `TOUFU_FAN_NET.pdf` | 原理图 PDF（便于直接查看） |
| `GERBER/` | Gerber、钻孔、坐标与贴片报告等打样文件 |
| `BOM.xls` | 物料清单 |
| `__Previews/` | Altium 生成的文件预览 |

主板主要规格：主控 RP2354A（30 GPIO / 2 MB Flash），10 路 4-pin 风扇（独立 25 kHz PWM + TACH），板载 1-Wire 温度传感器 + 一路外接 1-Wire 温度接口，SATA 12 V 供电（最大 54 W），PWM 通道与引脚分配见 [`../docs/firmware-io-pinout.md`](../docs/firmware-io-pinout.md)。

## 电源与保护（按原理图）

- **供电入口**：只使用 SATA 电源 P1 的 12 V（脚 13–15）与 GND（脚 4/5/6/10/12）；3.3 V 脚（1–3）标 NC、5 V 脚（7–9）悬空，均未使用。USB Type-C 仅作数据口，VBUS 未连接，**只插 USB 不接 SATA 时整板不上电**。
- **12 V 输入**：`D2` SMAJ12CA 双向 TVS 并在 12V_DC 与地之间，随后经 `F1` 1812L600SL16GRG 自恢复保险丝（Ihold 6 A / Itrip 12 A / 16 V）到 12V_BUS，配 3×100 µF + 100 nF + 10 µF 去耦，直供 10 路风扇的脚 2。
- **54 W 上限**：来自 SATA 12 V 三个引脚各 1.5 A（合计 4.5 A × 12 V）；F1 的保持电流为 6 A，只在短路或大过流（≥12 A）时动作，不能当作 4.5–6 A 区间的过载保护。
- **3.3 V**：`U2` TMI3359 降压（L1 4.7 µH，R7 31.6 kΩ / R8 10 kΩ，C4 27 pF 前馈，EN 经 R9 100 kΩ 上拉到输入），输入 C5 10 µF + C6 100 nF，输出 C27/C3 10 µF + C2 100 nF。
- **MCU 供电**：RP2354A 内部稳压 `VREG_LX` → L2 3.3 µH → 1.1 V（DVDD，C25/C26 4.7 µF + 3×100 nF）；`VREG_AVDD` 经 R28 33 Ω + C19 4.7 µF 从 3.3 V 滤波；ADC_AVDD / IOVDD / QSPI_IOVDD / USB_OTP_VDD 直连 3.3 V，配 8×100 nF（C11–C18）。

## 接口与信号（按原理图）

- **风扇口 FAN1–FAN10**：KF2510-4AGW（2.54 mm），脚序 1=GND、2=12V_BUS、3=TACH、4=PWM。
  - PWM：MCU GPIO → 10 kΩ 下拉（R20/R21/R22/R23/R25/R26/R27/R37/R38/R47）→ `Q1–Q10` LN237N3T5G（N 沟道 MOSFET，30 V / 1.5 A，栅极内置 ESD 与串阻）漏极开路到脚 4，源极接地。**逻辑反相**：MCU 输出高时把风扇 PWM 拉低，固件按 `100 - duty` 换算。
  - TACH：3.3 V 经 10 kΩ 上拉到 TACH 网络，`D3–D12` BAT54L 肖特基（阳极接 TACH、阴极接 3.3 V）钳位，再经 1 kΩ 串阻（R16–R19、R33–R36、R48、R49）到脚 3；无 RC 滤波电容。
- **温度**：
  - 板载 `U1` GX1832D（2 脚 1-Wire，寄生供电）：DQ 经 R1 3 kΩ 上拉到 3.3 V，再经 R3 27 Ω 到 GPIO12（DQ1）；固件转换期间开启强上拉。
  - 外接 `CN1` XH-3AW：脚 1 = 3.3 V 经 `F2` 500 mA 保险丝与 `D13` BAT54L（约 0.2–0.3 V 压降）供电，C10 100 nF 去耦；脚 2 = DQ2 经 R5 27 Ω 到 GPIO13；脚 3 = GND。**DQ2 板上没有上拉电阻**，外接 DS18B20 需探头端自带上拉（如 4.7 kΩ 到 3.3 V），固件另开 MCU 内部上拉并在转换期间强上拉。
- **USB**：Type-C 16P 仅数据，CC1/CC2 各 5.1 kΩ 下拉（R4/R6），D+/D− 的 A/B 面并接后经 R10/R11 27 Ω 到 GPIO51/52；数据线无独立 ESD 保护器件。
- **按键与调试**：`SW1` 复位（RUN 对地）；`SW2` BOOTSEL（QSPI_SS 经 R39 1 kΩ 到地）；SWCLK/SWDIO 未引出，**无 SWD 调试口**，只能通过 USB BOOTSEL 烧录。
- **时钟**：X1 12 MHz，C23/C24 15 pF，XOUT 串 R40 1 kΩ。
- **状态灯**：GPIO18 → R2 10 kΩ → D1 LED → GND，高电平点亮。原理图 D1 标注为 RED，BOM 型号 NCD0603G1 为绿色 LED，以实物 / BOM 为准；10 kΩ 限流下电流约 0.1 mA，亮度偏低属正常。
- **未用 GPIO**：GPIO10、11、14、15、16、17、29 悬空；无模拟量采样（GPIO26–29 中 26/27/28 已作 TACH9/PWM10/TACH10）。

## 使用场景

- **自行打样 / 复刻**：需要 Altium Designer 打开完整工程，或直接用 `GERBER/`、`BOM.xls` 下单；原理图可先用 `TOUFU_FAN_NET.pdf` 核对。
- **故障排查与维修**：对照原理图和版图检查供电、风扇接口与保护器件。
- **核对硬件版本**：确认丝印、接口与固件引脚是否对应。

## 注意

- 引脚与功能的**唯一事实来源**是固件 [`../firmware-net/src/board.h`](../firmware-net/src/board.h)（及 `boards/toufu_rp2354a.h`）；完整引脚表与电气约束见 [`../docs/firmware-io-pinout.md`](../docs/firmware-io-pinout.md)。如果硬件与固件不一致，修改固件并同步文档，不要仅凭旧版原理图改板。
- Altium 工程与预览文件已按二进制处理，不要用文本编辑器直接修改。
- 本目录中的 `History` 备份目录已移除，只保留当前定稿文件；`TOUFU_FAN.PrjPcbStructure` 由 Altium 打开工程时自动重建，仓库中不再保留。
- 原理图与 BOM 的已知差异：状态灯 D1 原理图标注 RED，BOM 为绿色 NCD0603G1。

## 相关目录

- 三维模型：[`../3D/README.md`](../3D/README.md)
- 固件工程：[`../firmware-net/README.md`](../firmware-net/README.md)
- 文档索引：[`../docs/README.md`](../docs/README.md)

## 许可

本目录硬件设计文件采用 CERN-OHL-S-2.0，全文见 [`LICENSE`](LICENSE)。
