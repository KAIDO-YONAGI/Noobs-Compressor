# Simple Files Compressor 多 Agent 工作流路由

文档 ID：`ROOT-ROUTER`  
状态：`Active`  
最后更新：`2026-10-26`

## 维护规则

任务路由、权威文档或职责边界变化时更新本文，详细文档索引在所属功能域 Router 就近维护。证据记录在[开发日志](DeveloperLog.md)；计数与维护周期遵循[工作流维护规则](Workflow/Workflow_Guide.md#维护规则)。

### 维护

成功且实质影响某个业务的任务，会为该业务根的 `0/5` 计数加一。到达 `5/5` 时，
复查任务证据与项目实际状态，更新权威文档或记录 `reviewed-no-change`，然后归零。

本目录是 SFC 项目的权威文档入口。Agent 可以先做只读探查，但在进入细化分析、
派生 subagent、写入文件或调用会改变状态的工具之前，必须取得 WorkingAgent 租约。

## 工作方式

1. 从本文件路由。
2. 读 `Workflow\Concurrency_Guide.md`。
3. 用 `Workflow\Scripts\WorkingAgent.ps1` 取得精确租约。
4. 若租约状态显示重叠任务，且客户端支持原生 Agent 通信，先通知该任务再动手。
5. 先读被路由 Guide 的文档内目录，再读相关章节；需要日志时只定位最近一天或两天的相关条目，禁止整份日志载入上下文。
6. 成功、失败或取消都在 finally 路径释放租约。

## 权威顺序

1. 用户当前最新的明确要求。
2. 实际代码、资源、运行结果与可复现实验。
3. 业务 Guide/Design。
4. 业务 Router。
5. DeveloperLog 与 Proposal。
6. 模型入口文件与 Skill。

## 项目验证

本项目的构建、测试与状态变更流程，统一走 `Workflow\Project_Validation_Guide.md`。
该指南只收录本仓库中确实存在的命令，不套用其它项目的流程。

## 功能域路由

| 触发词或目标 | 必读文档 |
|---|---|
| 文档编写与结构 | `Workflow/Documentation_Standard.md` |
| 路由、分类、维护与按需读取 | `Workflow/Workflow_Guide.md` |
| 租约、冲突与范围协调 | `Workflow/Concurrency_Guide.md` |
| `Architecture` 相关任务 | `Architecture/Router.md` |
| `ArchiveFormat` 相关任务 | `ArchiveFormat/Router.md` |
| `Codec` 相关任务 | `Codec/Router.md` |
| `Engineering` 相关任务 | `Engineering/Router.md` |
| `GUI` 相关任务 | `GUI/Router.md` |
| `Pipeline` 相关任务 | `Pipeline/Router.md` |
| `Workflow` 相关任务 | `Workflow/Router.md` |

## 功能域导航

| 业务根 | Router |
|---|---|
| `Architecture` | `Architecture\Router.md` |
| `ArchiveFormat` | `ArchiveFormat\Router.md` |
| `Codec` | `Codec\Router.md` |
| `Engineering` | `Engineering\Router.md` |
| `GUI` | `GUI\Router.md` |
| `Pipeline` | `Pipeline\Router.md` |
| `Workflow` | `Workflow\Router.md` |

## 当前实现入口

按对应功能域 Router 定位 Guide/Design，再从相关章节定位实际代码、资源或运行入口。

