# ZMotion 工作区

运动控制相关工程合集：

| 目录 | 说明 |
|------|------|
| `PlatformFoundation/` | 配置、Monitor、日志、Viewer / Editor |
| `MotionFlow/` | 流程 Studio + Native 引擎 |
| `docs/` | **[项目设计与部署规划](docs/项目设计与部署规划.md)** |
| `dist/app/` | **统一运行目录**（两边编译产物合在一处） |
| `dist/setup/` | **统一安装包** `ZMotion-Setup-*.exe` |

## 环境

- .NET 9 SDK
- Visual Studio「使用 C++ 的桌面开发」（含 MSVC x64）
- [Inno Setup 6+](https://jrsoftware.org/isdl.php)（打安装包）

## 统一输出与安装（同一目录）

PlatformFoundation 与 MotionFlow **输出到同一 `dist\app`**，**打成同一安装包**，安装到 **`{ProgramFiles}\ZMotion`**，共享 DLL 与 `config\`。

```bat
build-all.bat
build-all.bat release
build-all.bat release no-setup
build-all.bat release dev
```

```powershell
.\scripts\build-all.ps1
.\scripts\build-all.ps1 -SkipInstaller
.\scripts\build-all.ps1 -DevOnly
```

| 产物 | 路径 |
|------|------|
| 运行目录 | `dist\app\` |
| 安装包 | `dist\setup\ZMotion-Setup-<tag>.exe`（如 `ZMotion-Setup-v0.3.0.exe`） |
| 安装位置 | `{ProgramFiles}\ZMotion` |

版本：仓库根 `VERSION`（SemVer）；发布标签 `v` + VERSION；安装包文件名带该标签。

子项目里的 `build-installer` / `build-and-pack` 已转发到上述统一脚本。

## 开发一键启动（免安装包）

```bat
dev-run.bat
dev-run-skip-build.bat
```

从 `dist\app` 启动；**自包含发布**，不要求本机已装 .NET 运行时。  
若曾用旧的「框架依赖」同步过 `dist\app`，会出现「缺少 .NET」——再跑一次不带 `-SkipBuild` 的 `dev-run.bat` / `build-all.bat release no-setup` 即可覆盖。
