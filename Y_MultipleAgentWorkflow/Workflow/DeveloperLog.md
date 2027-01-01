# Workflow Developer Log

## 维护规则

按项目约定记录带日期的任务事实、验证证据与维护计数，现行结论同步到对应 Guide。了解现状优先读取 Guide；需要任务历史时，只定位并读取最近一天或两天的相关条目，禁止整份日志载入上下文。只有任务需要追溯历史时才按日期、标题或关键词定向读取更早条目。读取范围不改变存储保留，删除具体历史条目须经用户明确确认。纯文档维护不增加业务计数。

## 2026-10-26: Protocol initialized

- Created hierarchical routing, five-level limit, maintenance cycle, and WorkingAgent
  concurrency controls.
- Project-specific resources and build/run barriers remain to be confirmed.

## 2027-01-01：验证指南同步原生 Win32 构建

- 任务：同步 `Project_Validation_Guide.md` 的构建命令、环境与成功标准，移除 Qt 构建分支。
- 验证证据：GUI Release 构建在 `BuildTest/build` 执行成功；测试工程在 `BuildTest/tests/build` 构建并由 `ctest` 执行，10/10 通过；产物与测试目录位于忽略目录。
- 维护计数：`0/5`（纯文档同步）。

## 2027-01-01：固化 Win10 虚拟机无界面验证

- 任务：在项目验证指南中记录 Win10 虚拟机离线注入、无界面启动、结果回读与恢复流程，并补充触发条件与成功标准。
- 关键文件/资源：`Workflow/Project_Validation_Guide.md`、`BuildTest/vm/win10_vm_test.sh`、`BuildTest/vm/guest_smoke.ps1`。
- 验证证据：脚本在 Windows 10 Build 10240 虚拟机上完成一次 `prepare`、自动启动与 `collect` 循环，恢复后的 `SAM` 与 `SOFTWARE` 与备份 `cmp` 一致，`result.txt` 含 `SMOKE_PASS`。
- 维护计数：`0/5`（纯文档同步）。
