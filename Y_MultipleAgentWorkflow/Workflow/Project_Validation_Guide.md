# 项目验证指南

文档 ID：`WF-PROJECT-VALIDATION`  
状态：`Active`  
维护计数：`0/5`  
最后更新：`2027-01-01`

## 维护规则

本文件对应的实现、约束或规则发生变化时，按已核验事实更新相关章节，证据记录在[开发日志](DeveloperLog.md)。修改小标题时同步文档内目录；计数与维护周期遵循[工作流维护规则](Workflow_Guide.md#维护规则)。

## 文档内目录

- [范围](#范围)
- [触发条件](#触发条件)
- [构建命令](#构建命令)
- [测试命令](#测试命令)
- [成功标准](#成功标准)
- [进程与状态](#进程与状态)
- [环境](#环境)
- [Win10 虚拟机无界面验证](#win10-虚拟机无界面验证)

先读目录，再按任务读取相关章节，避免整份指南载入上下文。

## 范围

本文件只记录 **Simple Files Compressor 仓库中确实存在** 的验证命令与状态变更。
状态为 `Active`：命令与 `README.md`、`BuildTest/` 下的 CMake 脚本一致，2027-01-01 已执行
GUI Release 构建与全部测试（10/10 通过）。

不得把其它项目的构建、发布或运行流程套用到这里。

## 触发条件

出现以下改动时，应按对应层级验证：

| 改动范围 | 最少验证 |
|---|---|
| 仅文档（`Y_MultipleAgentWorkflow/`、`README.md`） | 不需要构建 |
| `src/CompressionModules/`、`src/EncryptionModules/` | 对应单元测试 + 端到端 roundtrip |
| `src/CompressorFileSystem/`、`src/BufferPool/`、`src/ThreadPool/` | 全部单元测试 + 端到端 roundtrip |
| `src/Y_Manager/`、`src/SFC_GUI/` | 完整构建 + 全部测试 + 界面冒烟 |
| 归档格式、常量、`FileLibrary.h` | 完整构建 + 全部测试 + 更新格式规范 |
| 界面清单、DPI 或 Windows 版本兼容性 | 完整构建 + 全部测试 + Win10 虚拟机冒烟 |

## 构建命令

```powershell
$env:PATH = "D:\qt\Tools\mingw1120_64\bin;$env:PATH"
cmake -S BuildTest -B BuildTest/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build BuildTest/build --parallel
```

工程使用 MinGW-w64 GCC 11.2.0 编译，资源经 `windres` 编译进可执行文件，不依赖 Qt。
产物为单文件 `BuildTest/bin/SFC/SimpleFilesCompressorGUI.exe`。

## 测试命令

```powershell
$env:PATH = "D:\qt\Tools\mingw1120_64\bin;$env:PATH"
cmake -S BuildTest/tests -B BuildTest/tests/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build BuildTest/tests/build --parallel
ctest --test-dir BuildTest/tests/build --output-on-failure
```

已注册的测试名（来自 `BuildTest/tests/CMakeLists.txt`）：

| 测试名 | 可执行文件 | 覆盖点 |
|---|---|---|
| `unit_aes` | `test_aes` | AES 加解密与密钥派生 |
| `unit_bufferpool` | `test_bufferpool` | 缓冲池借出/归还与背压 |
| `unit_huffman` | `test_huffman` | 哈夫曼编解码往返 |
| `unit_flagtype` | `test_flagtype` | 各类标准的序列化与解析 |
| `unit_safequeue` | `test_safequeue` | 队列阻塞、唤醒与关闭 |
| `unit_writesorter` | `test_writesorter` | 序号重排 |
| `fixture_sample` | `tool_archivebaseline` | 生成长路径/中文目录样本 |
| `e2e_roundtrip_<模式>` | `tool_archivebaseline` | 各压缩模式的端到端往返 |

## 成功标准

- 配置与构建退出码为 0，无未处理警告升级为错误。
- `ctest` 全部通过；失败时用 `--output-on-failure` 查看用例输出。
- 端到端 roundtrip 比对通过，即解压结果与 baseline 目录逐文件一致。
- 界面冒烟通过：主窗口正常显示，压缩/解压往返、模式与口令校验、拖放与高 DPI 布局正常。
- Win10 虚拟机冒烟通过：`result.txt` 包含 `WINDOW` 行与 `SMOKE_PASS`，`screen.png` 可打开。

## 进程与状态

- 构建与测试都只写 `BuildTest/build/`、`BuildTest/tests/build/` 与 fixture 目录，
  不修改源码树以外的东西。
- `BuildTest/tests/build/` 下的 fixture 残留会影响后续比对，必要时整目录删除后重跑。
- 构建或测试期间不要并发修改源码，对应全局屏障 `pipeline:BuildPublishRun`。

## 环境

- MinGW-w64 GCC 11.2.0 x64（`D:/qt/Tools/mingw1120_64/bin`），提供 `gcc`、`g++`、`gcc-ar`、`windres` 与 `mingw32-make`。
- CMake 3.20 及以上。
- 无 Qt 或其他第三方库依赖，界面只链接 Windows 系统库。
- 详细依赖与第三方许可见仓库根 `README.md` 与 `THIRD_PARTY_NOTICES.md`。

## Win10 虚拟机无界面验证

当前开发机预置 Windows 10 Pro x64 Build 10240（1507）虚拟机，使用 VMware Workstation 17.6.2。
验证在 WSL 中离线挂载虚拟磁盘，注入自动登录设置与临时启动脚本，再以 `vmrun ... nogui`
启动虚拟机；启动脚本执行完毕后自动关机，结果从磁盘读回，最后恢复原始注册表并清理注入文件。
整个过程在后台进行，不占用宿主机桌面。

前置条件：

- 虚拟机处于关机状态。
- WSL 以 root 执行，提供 `qemu-nbd`、`ntfs-3g`、`chntpw` 与 `hivex` Python 模块；当前发行版为 `Ubuntu-xv6`。
- 已按「构建命令」生成 `BuildTest/bin/SFC/SimpleFilesCompressorGUI.exe`。
- 虚拟机文件位于 `D:\Virtual Machines\Windows 10 x64\`，包括 `Windows 10 x64.vmdk` 与 `Windows 10 x64.vmx`。

步骤：

1. 在 WSL 中准备虚拟机，创建独立的备份目录：

```powershell
wsl.exe -d Ubuntu-xv6 -- bash "/mnt/d/Programmes/Simple Files Compressor/BuildTest/vm/win10_vm_test.sh" prepare "/mnt/d/Virtual Machines/Windows 10 x64/Windows 10 x64.vmdk" "/mnt/d/Programmes/Simple Files Compressor/BuildTest/build/vm-test-hives"
```

`prepare` 备份当前的 `SAM`、`SOFTWARE` 与 `SYSTEM`，清空 `YONAGI` 口令并设置自动登录，
将 GUI 与 `guest_smoke.ps1` 注入 `C:\Users\YONAGI\sfc_test\`，在用户 Startup 目录写入临时启动脚本。
备份目录已有 `SAM` 或 `SOFTWARE` 时脚本拒绝覆盖。

2. 在 Windows PowerShell 中以无界面方式启动虚拟机，等待 `vmrun -T ws list` 显示虚拟机已关机：

```powershell
$vmrun = 'C:\Program Files (x86)\VMware\VMware Workstation\vmrun.exe'
$vmx = 'D:\Virtual Machines\Windows 10 x64\Windows 10 x64.vmx'
Start-Process -FilePath $vmrun -ArgumentList "-T ws start `"$vmx`" nogui" -WindowStyle Hidden
```

3. 在 WSL 中收集结果并恢复虚拟机：

```powershell
wsl.exe -d Ubuntu-xv6 -- bash "/mnt/d/Programmes/Simple Files Compressor/BuildTest/vm/win10_vm_test.sh" collect "/mnt/d/Virtual Machines/Windows 10 x64/Windows 10 x64.vmdk" "/mnt/d/Programmes/Simple Files Compressor/BuildTest/build/vm-test-hives" "/mnt/d/Programmes/Simple Files Compressor/BuildTest/build/vm-test-results"
```

`collect` 读取 `result.txt`、`run.log` 与 `screen.png`，从备份恢复 `SAM` 与 `SOFTWARE`，
删除 `sfc_test` 目录与启动脚本，并校验恢复后的注册表文件与备份一致。

`guest_smoke.ps1` 启动 GUI、等待主窗口、读取标题与窗口尺寸、抓取屏幕截图并写入 `result.txt`。
通过条件为输出包含 `WINDOW` 行与 `SMOKE_PASS`，且 `BuildTest/build/vm-test-results/screen.png` 可打开。
该冒烟覆盖主窗口创建、标题、系统 DPI 下的窗口尺寸与显示；压缩、解压与归档格式由「测试命令」中的 ctest 覆盖。
测试备份与结果位于被忽略的 `BuildTest/build/`，不进入仓库。
