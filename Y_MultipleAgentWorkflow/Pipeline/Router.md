# Pipeline 业务路由

文档 ID：`BUS-PIPELINE`  
状态：`Active`  
维护计数：`0/5`  
最后更新：`2026-10-26`

## 维护规则

任务路由、权威文档或职责边界变化时更新本文，详细文档索引在所属功能域 Router 就近维护。证据记录在[开发日志](DeveloperLog.md)；计数与维护周期遵循[工作流维护规则](../Workflow/Workflow_Guide.md#维护规则)。

## 任务线索

| 线索 | 权威文档 |
|---|---|
| `线程模型、关闭顺序、卡死、丢块、取消、SFC_WORKERS` | `流水线.md` |
| `BufferPool、SafeQueue、WriteSorter 的接口、所有权与误用后果` | `流水线.md` |

## 下级导航

| 子类 | Router |
|---|---|
| 无 | 无 |

## 并发资源

- `workflow:Pipeline`
- `path:src/Y_Manager/`
- `path:src/BufferPool/`
- `path:src/ThreadPool/`

## 能力边界

并发契约的唯一权威在本根。引入新的共享可变状态前必须先更新本篇，否则视为违反流水线契约。

## 文档索引

| 文档 ID | 路径 | 状态 | 职责 |
|---|---|---|---|
| `PIPE-DESIGN` | `流水线.md` | Active | 三段流水线、序号与重排、关闭协议、并发组件 |

