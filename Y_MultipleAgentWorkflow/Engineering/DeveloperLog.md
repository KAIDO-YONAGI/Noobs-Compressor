# Engineering 开发日志

## 维护规则

按项目约定记录带日期的任务事实、验证证据与维护计数，现行结论同步到对应 Guide。了解现状优先读取 Guide；需要任务历史时，只定位并读取最近一天或两天的相关条目，禁止整份日志载入上下文。只有任务需要追溯历史时才按日期、标题或关键词定向读取更早条目。读取范围不改变存储保留，删除具体历史条目须经用户明确确认。纯文档维护不增加业务计数。

记录已完成任务的证据、受影响的文件与资源、验证结果、结论，以及维护计数的变化。

## 2026-10-26：权威文档建立

- 任务：为 Engineering 业务根建立首份权威文档。
- 关键文件/资源：`Engineering/工程实践.md`
- 验证证据：文档先逐条核对代码，再由独立核验 Agent 与源码对抗比对后定点修正。
- 维护计数：`0/5`（初始化不计入）。

## 2027-01-01：GUI 改用原生 Win32 与无 Qt 构建

- 任务：移除 GUI 的 Qt 依赖，更新 CMake 构建、资源编译与验证口径。
- 关键文件/资源：`BuildTest/CMakeLists.txt`、`src/SFC_GUI/app.rc`、`src/SFC_GUI/app.manifest`、`src/CompressorFileSystem/Commons/include/EncodingUtils.h`、`src/CompressorFileSystem/Commons/src/EncodingUtils.cpp`、`Y_MultipleAgentWorkflow/Workflow/Project_Validation_Guide.md`。
- 验证证据：`cmake -S BuildTest -B BuildTest/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 配置与构建成功，产物 `BuildTest/bin/SFC/SimpleFilesCompressorGUI.exe` 为 2,071,040 字节（版本 2.2.2）；`cmake -S BuildTest/tests -B BuildTest/tests/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 配置、构建、`ctest` 10/10 通过。背景图压缩至 300,694 字节；界面在 96 DPI 与 175% 缩放（168 DPI）下通过主机自动化验证。
- 维护计数：`0/5 → 1/5`。

## 2027-01-01：源码目录统一迁入 src/，移除 MainLoop 占位入口

- 任务：将 `BufferPool`、`CompressionModules`、`CompressorFileSystem`、`EncryptionModules`、`SFC_GUI`、`ThreadPool`、`Y_Manager` 迁入 `src/`；`BuildTest` 的源码根改为 `SFC_SOURCE_ROOT`，测试相对包含与文档路径同步更新；删除无实现的 `Y_Manager/MainLoop.h/.cpp`，调用方直接包含 `CompressionLoop.h` 与 `DecompressionLoop.h`。
- 关键文件/资源：`BuildTest/CMakeLists.txt`、`BuildTest/sfc_core.cmake`、`BuildTest/tests/CMakeLists.txt`、`BuildTest/tests/tool_archivebaseline.cpp`、`src/SFC_GUI/src/CompressionWorker.h`、`src/Y_Manager/`。
- 验证证据：`cmake -S BuildTest -B BuildTest/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 配置与构建成功；`cmake -S BuildTest/tests -B BuildTest/tests/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release` 配置、构建、`ctest` 10/10 通过；核心源清单由 21 个减为 20 个 `.cpp`。
- 维护计数：`1/5 → 2/5`。

## 2027-01-01：固化 Win10 虚拟机无界面验证

- 任务：新增 Win10 虚拟机注入、冒烟与恢复脚本，将无界面验证流程写入项目验证指南，并同步清单与构建说明中的 DPI 事实。
- 关键文件/资源：`BuildTest/vm/win10_vm_test.sh`、`BuildTest/vm/guest_smoke.ps1`、`Y_MultipleAgentWorkflow/Workflow/Project_Validation_Guide.md`、`Y_MultipleAgentWorkflow/Engineering/工程实践.md`、`src/SFC_GUI/app.manifest`。
- 验证证据：`win10_vm_test.sh prepare` 与 `collect` 在 Windows 10 Build 10240 虚拟机上完成注入、自动登录、`guest_smoke.ps1` 启动 GUI、结果回读与 `SAM`/`SOFTWARE` 恢复，`result.txt` 含 `WINDOW title=世凪的压缩软件` 与 `SMOKE_PASS`；GUI Release 构建成功，`ctest` 10/10 通过。
- 维护计数：`2/5 → 3/5`。
