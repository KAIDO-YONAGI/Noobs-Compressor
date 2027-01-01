# Engineering 业务路由

文档 ID：`BUS-ENGINEERING`  
状态：`Active`  
维护计数：`3/5`  
最后更新：`2027-01-01`

## 维护规则

任务路由、权威文档或职责边界变化时更新本文，详细文档索引在所属功能域 Router 就近维护。证据记录在[开发日志](DeveloperLog.md)；计数与维护周期遵循[工作流维护规则](../Workflow/Workflow_Guide.md#维护规则)。

## 任务线索

| 线索 | 权威文档 |
|---|---|
| `构建、CMake 选项、MinGW、LTO、gcc-ar、单元测试、ctest、产物位置` | `工程实践.md` |
| `吞吐、内存峰值、瓶颈定位、SFC_WORKERS、块大小` | `工程实践.md` |
| `威胁模型、完整性、篡改检测、路径穿越、覆盖风险` | `工程实践.md` |

## 下级导航

| 子类 | Router |
|---|---|
| 无 | 无 |

## 并发资源

- `workflow:Engineering`
- `path:BuildTest/`
- `path:.vscode/`
- `pipeline:BuildPublishRun`

## 能力边界

本根拥有构建事实、性能数字与安全结论。性能数字必须带测量条件与来源；安全结论变更需用户确认。

## 文档索引

| 文档 ID | 路径 | 状态 | 职责 |
|---|---|---|---|
| `ENG-GUIDE` | `工程实践.md` | Active | 构建与测试、性能画像、威胁模型与残余风险 |
