# 托管层算子例外清单

**默认：所有算子仅在 C++（`native/MotionOperatorNative`）实现。**

仅下列 `type` 允许在 C# 中实现**执行逻辑**（不仅是 UI）。未列入本文件的算子 **禁止** 在 `MotionFlow.Core` / `MotionFlow.Studio` 中实现运行时行为。

| type | 允许的文件 | 理由 | 计划 |
|------|------------|------|------|
| _(空)_ | — | — | — |

## 如何申请例外

1. 在 PR/变更说明中写明：为何无法放在 C++（例如：仅限 WinUI 系统 API、临时原型等）。
2. 在本表增加一行，并指定**唯一**托管实现文件（建议 `src/MotionFlow.Core/ManagedOperators/` 下单文件）。
3. **不得**使用与 C++ catalog 中已有的 `type` 相同的名字，除非已删除 C++ 实现并迁移完成。

## 非例外（常见误解）

| 内容 | 是否算「C# 算子」 |
|------|-------------------|
| `OperatorCatalog.Fallback()` | 否 — 嵌入的同份 catalog JSON，仅 DLL 缺失时展示；运行仍要求 Native |
| `NativeFlowEngine` / P/Invoke | 否 — 桥接层 |
| 流程 JSON 模型 `FlowDocument` | 否 — 数据契约 |