# MotionFlow — Agent / 贡献约定

## 算子（强制）

**规则 1：所有算子都在 C++ 层实现，除非在 `docs/OPERATOR_EXCEPTIONS.md` 中明确登记为例外。**

- 实现目录：`native/MotionOperatorNative/`（`MotionOperators.cpp`、`GetMotionOperatorCatalogJson()`、`FlowEngine`）。
- C#：`MotionFlow.Interop` + UI/JSON；**不要**在 Studio/Core 里新增算子执行逻辑。
- 细则见：`.cursor/rules/operators-cpp-only.mdc`

## 版本

- 单一来源：根目录 `VERSION`（SemVer）
- 发版流程：`docs/VERSIONING.md`

## 分层

| 层 | 项目 | 职责 |
|----|------|------|
| Native | `MotionOperatorNative` | 算子、板卡抽象、流程引擎、C API |
| Interop | `MotionFlow.Interop` | P/Invoke |
| Core | `MotionFlow.Core` | 流程文档模型、从 Native 拉 catalog |
| Studio | `MotionFlow.Studio` (.NET MAUI, Windows) | 编辑与运行（运行 = Native 引擎） |

产品与上机路线见 [`docs/上位机软件设计.md`](docs/上位机软件设计.md)（对应根目录 `上位机软件设计.xmind`）。