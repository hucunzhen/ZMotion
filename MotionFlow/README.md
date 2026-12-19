# MotionFlow

基于**算子图**的运动控制流程编排：**C++** 算子与流程引擎，**C 导出**供 **C#** P/Invoke，**.NET MAUI** 编辑并运行流程。

**版本**：根目录 [`VERSION`](VERSION)（当前 **0.1.0**）· [变更记录](CHANGELOG.md) · [发版说明](docs/VERSIONING.md) · 仓库 https://github.com/hucunzhen/MotionFlow

**设计文档**：[上位机软件设计](docs/上位机软件设计.md)（与 [`上位机软件设计.xmind`](上位机软件设计.xmind) 同步：架构、实施路线、现场避坑、急停与 Flow/BAS 分工）· [刀尖 speed → SetForceSpeed → 实测 TCP](docs/tcp-speed-setforce-and-measurement.md) · 导图批量更新：`scripts/patch-xmind-roadmap.py`

## 项目规则

1. **所有算子均在 C++ 层实现**（`native/MotionOperatorNative`），除非在 [`docs/OPERATOR_EXCEPTIONS.md`](docs/OPERATOR_EXCEPTIONS.md) 中**明确登记**为 C# 例外。C# 仅负责流程 JSON、P/Invoke 与界面；运行一律走 Native 流程引擎。  
   - Cursor / Agent：见 [`.cursor/rules/operators-cpp-only.mdc`](.cursor/rules/operators-cpp-only.mdc)、[`AGENTS.md`](AGENTS.md)。

## 结构

| 路径 | 说明 |
|------|------|
| `native/MotionOperatorNative` | C++ 算子库 + 流程引擎（`MotionOperatorNative.dll`） |
| `src/MotionFlow.Interop` | P/Invoke 封装 |
| `src/MotionFlow.Core` | 流程文档模型（与 JSON 对齐） |
| `src/MotionFlow.Studio` | **.NET MAUI**（Windows）图形化算子编辑、连线、配置页 |

## 算子库（配置单源 + C++ 实现）

元数据唯一来源：`native/MotionOperatorNative/MotionOperatorCatalog.json`（参数 / ports / choices）；`scripts/build-operator-catalog.py` 生成嵌入 `.inc` 与 Core 副本。实现仍在 C++（`MotionOperators.cpp` / `TrajOperators.cpp`），C# 只导入 schema。

运动 / IO / 流程 / 数据共 **50+** 个算子。主要包括：

- **连接**：Connect、Disconnect、EnableAxis  
- **运动**：DispatchPath、DispatchPathBuffer、MoveAbs/Rel、Jog、Home、Stop、WaitDone、SetSpeed、CompareOut、CamTable、Handwheel  
- **状态**：ReadAxes、ReadAlarm、ClearAlarm、ReadLimits  
- **IO**：ReadDigitalIn、WriteDigitalOut、WaitDigitalIn、PulseOut  
- **流程**：Delay、Log、SetVariable、Assert、Branch（真/假双执行出）  
- **数据**：LoadPoints、TransformPoints、MergeAxes  

底层为 `MotionBoard`：`link=local` 为内存仿真；`simulator`/`ethernet` 等经 **zauxdll** 连 RTSys/真卡。变量比较可用 `$变量名` 引用 `Flow.SetVariable`。

### 全局配置（统一）

**唯一持久化文件**：`PlatformFoundation/config/appsettings.json`（路径由 `ZMOTION_CONFIG_ROOT` 等定位）。运行时通过 **PlatformConfig.dll** 的 `PCFG_Load` / `PCFG_GetString` 读进程内配置（`PlatformConfigService`）；Native 同样经 `MotionAppConfig` → `PCFG_*`，**不由 C# 直接 parse JSON 文件**。配置编辑器保存后，Studio 监视文件变更并 `PCFG_Load` + `MOTION_App_ReloadConfig`，TCP 偏置等立即生效（无须重启）。Monitor 侧另有管道 `ReloadConfig`。

| 键 | 说明 |
|----|------|
| `motion.backend` | **`direct`**（默认）：Flow 经 **zauxdll** `OpenEth` 下发轨迹/点位/IO |
| `motion.backend` | **`monitor`**：不直连卡，经 **PlatformMonitorClient** 读快照 / 发 MoveAbs、Stop、SetOp（需先起 `PlatformMonitor.exe`） |
| `motion.link` / `endpoint` / `units` … | 未在 Connect 算子填写时用作默认值 |
| `motion.toolOffsetJson` / `rotAxis` / `rotAbout` | **全局工具偏置**（配置编辑器维护）；TcpSpeed、DispatchPath 等共用 |
| `motion.axisAccelJson` / `axisDecelJson` | **各轴加减速**（JSON 数组，与 `axisCount` 等长；线性 mm/s²，旋转轴度/s²）；Monitor 连接与下发路径时写入 ZAux |
| `paths.rtsysHome` / `paths.zauxDllDir` | 直连时用于定位 RTSys / DLL（也可设环境变量 `MOTION_ZMOTION_BIN`） |

`DispatchPath` / `DispatchPathBuffer` 仅在 **`direct`**（或 `local` 仿真）下可用；`monitor` 模式下会返回错误。

可选依赖（Native 构建会复制）：`PlatformConfig.dll`、`PlatformMonitorClient.dll`（**监视事件**）。

### 监视事件（与运动直连并存）

`PlatformMonitor.exe` 按 `monitor.events` 检测边沿/阈值，写入快照 **v3** 事件队列与 latch。Flow 算子 **`Motion.WaitEvent`**（`name` / `mode=pulse|latch`）经 `PlatformMonitorClient` 等待，**不要求** `motion.backend=monitor`。Monitor 与 Flow **共用同一份** `appsettings.json`（Monitor 独占 zaux 读卡；Flow 直连下发运动时需避免双连接冲突——现场常见做法：仅 Monitor 连仿真/真卡做采集与事件，运动也在 Monitor 侧扩展，或分阶段只开一侧；若 Flow 直连真卡则勿同时让 Monitor OpenEth）。

配置示例见 `PlatformFoundation/config/appsettings.json` 中 `monitor.events`。

**Studio 急停联动**：`monitor.watchEstopInFlow`（默认 true）时，流程运行期间轮询 Monitor 的 `estopActive` / `monitor.estopEventName`（默认 `EStop`）；触发则等同于点「停止」并 `stopMotion`。需 **PlatformMonitor 常开**（与 Flow 运动直连可并存，Monitor 占观测连接）。

### 日志与日志浏览器

- 目录：`%LocalAppData%\PlatformFoundation\logs\{MotionFlow.Studio|PlatformMonitor|…}\app|audit\`
- Studio：**运行窗口**仍为实时输出；逐步执行写入 **程序日志**（`Flow`）；启停/保存/急停等写入 **操作日志**（含 `corr` 关联一次运行）
- 工具栏 **「日志浏览器」** → `PlatformFoundation.LogViewer.exe`（安装包会一并发布）

## 编译

### Native（需安装 Visual Studio「使用 C++ 的桌面开发」工作负载）

> **MSB8020 / 找不到 v180 工具集**：`v180` 是 MSBuild 的 VC 目标路径，**不是** `PlatformToolset`。VS 2026 (18) 默认工具集为 **`v145`**。本仓库的 `vcxproj` 已改为使用系统默认/自动检测；若仍报错，请在安装程序中勾选 **MSVC v145 x64/x86 生成工具**。

```powershell
# 推荐：MSBuild 工程
powershell -ExecutionPolicy Bypass -File D:\work\MotionFlow\native\build-native.ps1 -Configuration Release

# 或 CMake（若已安装 cmake）
cmake -S D:\work\MotionFlow\native\MotionOperatorNative -B D:\work\MotionFlow\native\build
cmake --build D:\work\MotionFlow\native\build --config Release
```

`build-native.ps1` 会把 `MotionOperatorNative.dll` 复制到 Studio 输出目录。

### 统一输出 / 安装目录

PlatformFoundation 与 MotionFlow **编译产物进同一目录** `ZMotion\dist\app`，**打成同一安装包** `ZMotion\dist\setup\ZMotion-Setup-*.exe`，安装到 **`{ProgramFiles}\ZMotion`**（共享 DLL 与 `config\`）。

```bat
cd /d D:\work\ZMotion
build-all.bat
build-all.bat release no-setup
build-all.bat release dev
```

开发免安装启动（同样用 `dist\app`）：

```bat
ZMotion\dev-run.bat
ZMotion\dev-run-skip-build.bat
```

### C#（MAUI，需安装 `dotnet workload install maui`）

```powershell
dotnet build D:\work\MotionFlow\MotionFlow.sln -c Debug
dotnet build D:\work\MotionFlow\src\MotionFlow.Studio\MotionFlow.Studio.csproj -f net9.0-windows10.0.19041.0 -c Debug
dotnet run --project D:\work\MotionFlow\src\MotionFlow.Studio\MotionFlow.Studio.csproj -f net9.0-windows10.0.19041.0

### Visual Studio 调试

1. 将 **MotionFlow.Studio** 设为启动项目；配置 **Debug | x64**（或 Release | x64，与 Native 同配置）。  
2. **直接 F5**：`native/BuildNative.targets` 会在生成 Studio **之前** MSBuild `MotionOperatorNative`，再把 DLL 复制到 `win-x64` 输出目录。输出窗口应出现 `[MotionFlow] 生成 MotionOperatorNative …`。  
3. 若改 C++ 后仍像旧逻辑：先**退出**正在运行的 Studio（否则 DLL 可能被占用无法覆盖）。  
4. 仅改 UI、想跳过 C++：`dotnet build` / VS 生成时加 `-p:SkipMotionNativeBuild=true`。  
5. 手动编 Native：`native\build-native.ps1 -Configuration Debug`。

Studio 当前仅目标 **Windows**（`MotionOperatorNative.dll` P/Invoke）；后续可再加其他 MAUI 目标做只读编辑。

### 命令行 / 后台运行流程

不打开界面、直接把 `.flow.json` 交给引擎（适合脚本/调度）：

```powershell
dotnet build D:\work\MotionFlow\src\MotionFlow.Runner\MotionFlow.Runner.csproj -c Release -p:Platform=x64
D:\work\MotionFlow\scripts\run-flow.ps1 D:\path\to\motion.flow.json

# 或
MotionFlow.Runner.exe D:\path\to\motion.flow.json
```

带界面但启动后自动加载并在**后台线程**跑流程（主窗口仍可编辑）：

```text
MotionFlow.Studio.exe --run D:\path\to\motion.flow.json
MotionFlow.Studio.exe D:\path\to\motion.flow.json --background
```

退出码：`MotionFlow.Runner` 成功为 `0`，失败为 `1`。

运行前请将 `MotionOperatorNative.dll` 放到 `MotionFlow.Studio` 输出目录（PostBuild 在已构建 native 后自动复制）。

## 一键打包

```powershell
# 框架依赖（体积小，目标机需安装 .NET 9 Desktop Runtime；RID 为 win-x64）
D:\work\MotionFlow\package.ps1

# 自包含（体积大，无需单独装运行时）
D:\work\MotionFlow\package.ps1 -SelfContained

# 仅打 C#（本机尚未装 C++ 工具链时）
D:\work\MotionFlow\package.ps1 -SkipNative
```

或双击 `package.bat`。输出在 `dist\`：`MotionFlow-Release-...` 文件夹与同名 `.zip`（含 `samples`、`README.md`、`MotionOperatorNative.dll`）。

> **NETSDK1083**：.NET SDK 10 不再识别 `win10-x64`，请用已更新的 `package.ps1`（内部为 `win-x64`），并确保 `MotionFlow.Studio.csproj` 含 `<RuntimeIdentifiers>win-x64</RuntimeIdentifiers>`。

## Inno Setup 安装包（自包含 + 版本信息）

需本机已安装 [Inno Setup](https://jrsoftware.org/isdl.php)。本仓库默认路径：`installer\inno.config.ps1` → **`D:\Program Files\Inno Setup 7\ISCC.exe`**。

```powershell
# 自包含发布 → 生成 dist\setup\MotionFlow-Setup-<VERSION>.exe
D:\work\MotionFlow\scripts\build-installer.ps1

# 或双击
D:\work\MotionFlow\build-installer.bat
```

- 版本号读取根目录 **`VERSION`**，写入安装包 **VersionInfo** 与输出文件名。
- 内含 .NET 运行时（`-r win-x64` 自包含）及 `MotionOperatorNative.dll`、`samples`。
- 脚本：`installer\MotionFlow.iss`；ISCC 路径见 `installer\inno.config.ps1`。
- 安装包 **属性 → 详细信息** 中可见产品/文件版本（与 `VERSION` 一致）。
- **覆盖安装**：若检测到同 AppId 的旧版本，安装程序会先静默卸载旧版，再全新安装（交互模式会提示确认）。

## 版本与 Git

- 修改版本：编辑 `VERSION` → `scripts\sync-version.ps1`
- 升版：`scripts\bump-version.ps1 -Patch`（或 `-Minor` / `-Major`）
- 推送（本机代理异常时）：`scripts\git-push.ps1`
- 打标签：`scripts\tag-release.ps1 -Push`

## 流程 JSON

见 `samples/connect_dispatch_disconnect.flow.json`。  
**speed 与 MSPEED / 刀尖速度校验**：Studio 拖入「连接控制器 / 读轴状态 / 路径 Buffer 下发 / 断开连接」按 `samples/test-speed-vs-mspeed.md` 连线；或打开 `samples/test-speed-vs-joint-mspeed.flow.json`。