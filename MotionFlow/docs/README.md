# MotionFlow 文档

| 文档 | 内容 |
|------|------|
| [项目设计与部署规划.md](../../docs/项目设计与部署规划.md) | **全工作区**：PlatformFoundation + MotionFlow、安装自启、阶段开发与推广计划 |
| [上位机软件设计.md](上位机软件设计.md) | 架构、HAL、实施路线 ①–⑦、现场避坑、急停、Flow vs BAS、与代码对照 |
| [VERSIONING.md](VERSIONING.md) | 版本号与发版流程 |
| [OPERATOR_EXCEPTIONS.md](OPERATOR_EXCEPTIONS.md) | 允许在 C# 实现的算子例外（默认禁止） |
| [tcp-trajectory-pvt-pipeline.md](tcp-trajectory-pvt-pipeline.md) | **TCP 轨迹 → 逆解关节 → PVT 下发 → 刀尖正解** 设计与问题 |
| [tcp-speed-setforce-and-measurement.md](tcp-speed-setforce-and-measurement.md) | 刀尖 `speed`、SetForceSpeed（line/SP）、ReadAxes 测速 |

思维导图：仓库根目录 [`上位机软件设计.xmind`](../上位机软件设计.xmind)。  
用脚本刷新导图中「实施路线」「现场避坑」两枝：

```powershell
python D:\work\MotionFlow\scripts\patch-xmind-roadmap.py
```

导出 PDF（需 **Node.js**，用 Chromium 渲染，避免中文黑框）：

```powershell
python D:\work\MotionFlow\scripts\md-to-pdf.py
# 或：npx --yes md-to-pdf docs/上位机软件设计.md --config-file scripts/md-to-pdf-config.js
# 输出：docs/pdf/上位机软件设计.pdf
```