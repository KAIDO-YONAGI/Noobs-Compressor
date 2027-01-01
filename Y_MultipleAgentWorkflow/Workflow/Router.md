# 工作流路由

文档 ID：`WF-ROUTER`  
状态：`Active`  
维护计数：`0/5`  
最后更新：`2026-10-26`

## 维护规则

任务路由、权威文档或职责边界变化时更新本文，详细文档索引在所属功能域 Router 就近维护。证据记录在[开发日志](DeveloperLog.md)；计数与维护周期遵循[工作流维护规则](Workflow_Guide.md#维护规则)。

本目录存放工作流自身的规则、模板与租约脚本，不存放业务事实。

| 任务 | 该读什么 |
|---|---|
| 路由规则、分类增殖、层级深度、维护计数 | `Workflow_Guide.md` |
| 租约、冲突、等待、覆盖、心跳 | `Concurrency_Guide.md` |
| 文档写作规则：文档头、证据要求、禁用表述 | `Documentation_Standard.md` |
| 本项目的构建与测试命令 | `Project_Validation_Guide.md` |
| 新建业务根的骨架 | `Templates\BusinessRouter.template.md` |
| 新建业务日志的骨架 | `Templates\DeveloperLog.template.md` |
| 租约操作 | `Scripts\WorkingAgent.ps1` |
| 租约回归测试 | `Scripts\Test-WorkingAgent.ps1` |

通用方法论的来源是 `Workflow_Configuration_Guide.md`，它与本目录的规则冲突时，
以本目录的项目实际配置为准。

## 变更约束

- 修改根级分类、工作区级规则或模型入口，必须先获得用户确认。
- 修改脚本与模板属于 managed 文件，改动会被实例清单登记为本地漂移，需在提交说明中写明。
- 本目录不写业务结论；业务结论只写在对应业务根。

## 文档索引

| 文档 ID | 路径 | 状态 | 职责 |
|---|---|---|---|
| `WF-DOC-STANDARD` | `Documentation_Standard.md` | Active | 文档撰写规则：时态、证据、结构、禁用表述 |
| `WF-GUIDE` | `Workflow_Guide.md` | Active | 路由、分类增殖、深度、维护计数 |
| `WF-CONCURRENCY` | `Concurrency_Guide.md` | Active | 租约、冲突、心跳、完成释放 |
| `WF-PROJECT-VALIDATION` | `Project_Validation_Guide.md` | Reference | 本项目构建、测试与 Win10 虚拟机验证 |
| `WF-CONFIG-METHOD` | `../Workflow_Configuration_Guide.md` | Active | 通用多 Agent 工作流配置方法 |
