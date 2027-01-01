# GUI 开发日志

## 维护规则

按项目约定记录带日期的任务事实、验证证据与维护计数，现行结论同步到对应 Guide。了解现状优先读取 Guide；需要任务历史时，只定位并读取最近一天或两天的相关条目，禁止整份日志载入上下文。只有任务需要追溯历史时才按日期、标题或关键词定向读取更早条目。读取范围不改变存储保留，删除具体历史条目须经用户明确确认。纯文档维护不增加业务计数。

记录已完成任务的证据、受影响的文件与资源、验证结果、结论，以及维护计数的变化。

## 2026-10-26：权威文档建立

- 任务：为 GUI 业务根建立首份权威文档。
- 关键文件/资源：`GUI/界面设计.md`
- 验证证据：文档先逐条核对代码，再由独立核验 Agent 与源码对抗比对后定点修正。
- 维护计数：`0/5`（初始化不计入）。

## 2027-01-01：移除 Qt，改用原生 Win32 界面

- 任务：将 GUI 从 Qt Widgets 重写为原生 Win32 实现，补齐高 DPI 缩放、原生文件对话框与内嵌翻译表，并同步界面设计文档。
- 关键文件/资源：`src/SFC_GUI/src/main.cpp`、`MainWindow.h/.cpp`、`MainWindow_Compression.cpp`、`MainWindow_Decompression.cpp`、`CompressionWorker.h/.cpp`、`NativeDialogs.h/.cpp`、`Translations.h/.cpp`、`TranslationsZh.inc`、`UiUtils.h`、`src/SFC_GUI/app.rc`、`src/SFC_GUI/app.manifest`、`src/SFC_GUI/images/background.jpg`。
- 验证证据：`cmake -S BuildTest -B BuildTest/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 配置与构建成功；`ctest --test-dir BuildTest/tests/build --output-on-failure` 10/10 通过；界面在 96 DPI 与 175% 缩放（168 DPI）下渲染正常，压缩/解压往返、AES 口令流程、模式切换与自动填充经主机自动化脚本验证。Win10 虚拟机验证由用户委托执行。
- 维护计数：`0/5 → 1/5`。

## 2027-01-01：改用系统 DPI 感知

- 任务：将 GUI 从 Per-Monitor V2 改为系统 DPI 感知，删除运行时解析 DPI API、`WM_DPICHANGED` 重排与字体重建逻辑，并同步界面设计、README、用户指南与第三方声明。
- 关键文件/资源：`src/SFC_GUI/app.manifest`、`src/SFC_GUI/src/MainWindow.h`、`src/SFC_GUI/src/MainWindow.cpp`、`README.md`、`README.en.md`、`readme_UserGuide.txt`、`THIRD_PARTY_NOTICES.md`、`Y_MultipleAgentWorkflow/GUI/界面设计.md`、`Y_MultipleAgentWorkflow/GUI/Router.md`。
- 验证证据：`cmake -S BuildTest -B BuildTest/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 构建成功，0 警告，产物 `SimpleFilesCompressorGUI.exe` 为 2,070,016 字节；`ctest --test-dir BuildTest/tests/build --output-on-failure` 10/10 通过；主机 Win11 175% 缩放下窗口 DPI 为 168、`GetAwarenessFromDpiAwarenessContext` 返回系统感知，客户区 1260×788；Win10 10240 虚拟机 200% 缩放下 `guest_smoke.ps1` 输出 `WINDOW` 与 `SMOKE_PASS`，主窗口 1466×971。系统 DPI 感知构建与 Per-Monitor V2 构建在单显示器同 DPI 下截图逐像素一致。
- 维护计数：`1/5 → 2/5`。
