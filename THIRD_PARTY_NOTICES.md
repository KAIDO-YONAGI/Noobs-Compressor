# 第三方组件与许可 / Third-Party Notices

本文件列出 SFC（Simple Files Compressor）使用或随包分发的第三方组件及其许可。
**本项目自身代码的许可是 GPL-3.0**，完整原文见 [LICENSE](LICENSE)；
第三方组件不在该授权范围内，各自保留其许可证。

## 1. 本项目的美术与文档资源

| 资源 | 位置 | 来源 |
| --- | --- | --- |
| 应用图标 `YONAGII_512x512.ico` | `src/SFC_GUI/` | 项目作者 |
| 流程图 / UML / 结构图 | `DevFiles/FlowCharts/` | 项目作者 |
| 界面背景图 `images/background.jpg` | `src/SFC_GUI/` | **第三方素材** |

界面背景为**第三方素材**，不属于本项目，也**不在 GPL-3.0 的覆盖范围内**。该图已缩放并压缩为
1920×1080 JPEG（约 294 KB），作为 RCDATA 资源嵌入可执行文件；除该项外，上表其余资源
由项目作者制作。应用在背景资源缺失时以纯色背景正常运行。

GPL-3.0 只覆盖作者拥有版权的部分，覆盖不了他人素材。若你发现本仓库中任何资源的来源或授权
存在问题，请提交 issue，我们会核实并处理。

## 2. 构建工具链与系统库

- 构建工具链为 MinGW-w64 GCC 11.2.0 x64。Release 产物静态链接 GCC 运行库
  （`libgcc`、`libstdc++`、`winpthread`）；GCC 运行库按 GCC Runtime Library Exception
  随编译产物分发。
- 界面与核心代码链接 Windows 系统库（`user32`、`gdi32`、`gdiplus`、`comctl32`、
  `shell32`、`ole32`、`oleaut32`、`shlwapi`、`bcrypt`、`crypt32`、`advapi32`、`ws2_32`
  等）。这些组件随 Windows 提供，不随发布包分发。
- 通用控件版本 6 与 Per-Monitor V2 DPI 感知由可执行文件内嵌的 `app.manifest` 声明。
- 本项目不使用 Qt 或其他第三方界面库、压缩库或加密库。

## 3. 压缩与加密实现

按仓库内源码与文档，Huffman 压缩与 AES 加密均为本项目自行实现；加密经 Windows 提供的
加密服务（CNG）实现。构建仅依赖 MinGW-w64 GCC、CMake 与 Windows 系统库。

---

本文件是授权事实的汇总，**不是法律意见**。
