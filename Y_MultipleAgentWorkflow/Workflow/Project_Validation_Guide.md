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
