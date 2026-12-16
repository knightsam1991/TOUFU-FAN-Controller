# 3D — 3D Models

[简体中文](README.md) | English

`3D/` contains STEP 3D models of the TOUFU-FAN mechanical structure, for viewing the assembly, 3D-printing the enclosure, or making structural modifications. This directory is reference material only and is not part of any build.

## Contents

| File | Description |
|---|---|
| `TOUFU_FAN_NET.step` | Model version exported via Open CASCADE, easier to open or convert in different CAD tools |
| `Top.STEP` | Enclosure top cover |
| `Bottom.STEP` | Enclosure bottom cover |

`TOUFU_FAN_NET.step`, `Top.STEP`, and `Bottom.STEP` are all STEP AP214 files; the top and bottom cover originals were exported from SolidWorks 2025.

## Use Cases

- **3D-printing the enclosure**: print the top and bottom covers directly from `Top.STEP` / `Bottom.STEP`.
- **Assembly checks**: import `TOUFU_FAN_NET.step` together with `Top.STEP` / `Bottom.STEP` into a CAD program to check how the board and fan headers sit relative to the enclosure.
- **Modifications**: open the enclosure or board models in any STEP-capable CAD tool (SolidWorks, Fusion 360, FreeCAD, etc.) and edit them.

## Notes

- The mechanical models only describe the shape and assembly; electrical pins and functions follow the hardware project and firmware — see [`../hardware/README.en.md`](../hardware/README.en.md).
- The model files are large and marked as binary; do not edit them in a text editor.

## License

The 3D models in this directory are licensed under CERN-OHL-S-2.0; see [`LICENSE`](LICENSE) for the full text.
