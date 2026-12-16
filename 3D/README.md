# 3D — 三维模型

`3D/` 存放 TOUFU-FAN 的机械结构 STEP 三维模型，供查看装配效果、3D 打印外壳或二次修改结构时使用。本目录只做资料归档，不参与构建。

## 包含内容

| 文件 | 内容 |
|---|---|
| `TOUFU_FAN_NET_ALL.STEP` | 整机总装模型（含外壳的完整装配） |
| `TOUFU_FAN_NET.step` | 由 Open CASCADE 导出的模型版本，便于在不同 CAD 软件中打开或转换 |
| `Top.STEP` | 外壳上盖 |
| `Bottom.STEP` | 外壳下盖 |

`Top.STEP` / `Bottom.STEP` 与总装模型均为 STEP AP214 格式，其中上、下盖与总装原始文件由 SolidWorks 2025 导出。

## 使用场景

- **外壳 3D 打印**：单独使用 `Top.STEP` / `Bottom.STEP` 打印上下盖。
- **装配检查**：打开 `TOUFU_FAN_NET_ALL.STEP` 查看板卡、风扇接口与外壳的相对位置。
- **二次修改**：在支持 STEP 的 CAD 软件（SolidWorks、Fusion 360、FreeCAD 等）里打开外壳或总装文件后修改。

## 注意

- 结构模型只描述外形与装配关系，电气引脚与功能以硬件工程和固件为准，见 [`../hardware/README.md`](../hardware/README.md) 与 [`../docs/firmware-io-pinout.md`](../docs/firmware-io-pinout.md)。
- 模型文件较大，已按二进制处理；不要用文本编辑器直接修改。

## 许可

本目录三维模型采用 CERN-OHL-S-2.0，全文见 [`LICENSE`](LICENSE)。
