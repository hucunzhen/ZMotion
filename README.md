# ZMotion 工作区

运动控制相关工程合集：

| 目录 | 说明 |
|------|------|
| `PlatformFoundation/` | 配置、Monitor、日志、Viewer/Editor 安装包 |
| `MotionFlow/` | 流程 Studio + Native 引擎安装包 |
| `docs/` | **[项目设计与部署规划](docs/项目设计与部署规划.md)**（整体架构、产线部署、后续开发计划） |

## 环境

- .NET 9 SDK
- Visual Studio「使用 C++ 的桌面开发」（含 MSVC x64）
- [Inno Setup 6+](https://jrsoftware.org/isdl.php)（打安装包）

## 一键编译 + 打包

在仓库根目录双击或命令行：

```bat
build-all.bat
build-all.bat release
build-all.bat release portable
```

PowerShell：

```powershell
.\scripts\build-all.ps1
.\scripts\build-all.ps1 -Configuration Release -PortableOnly
.\scripts\build-all.ps1 -SkipMotionFlow
```

产物：

- `PlatformFoundation\dist\installer-publish\` — 便携运行目录
- `PlatformFoundation\dist\setup\` — PF 安装包
- `MotionFlow\dist\installer-publish\` — Studio 便携目录
- `MotionFlow\dist\setup\` — MotionFlow 安装包

单独构建仍可用子工程内的 `build-and-pack.bat` / `build-installer.bat`。