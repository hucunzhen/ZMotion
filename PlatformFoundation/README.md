# PlatformFoundation

**C++ 全局配置** + **WPF 配置编辑器**。其它模块链接 `PlatformConfig.dll`，通过 C API 读配置（进程内单例）。

## 结构

| 路径 | 说明 |
|------|------|
| `native/PlatformConfig` | `PlatformConfig.dll`：`ConfigStore` + 轻量 JSON |
| `native/PlatformMonitor` | 监控服务逻辑（快照 + 命名管道命令） |
| `native/PlatformMonitorHost` | `PlatformMonitor.exe`（独占 zaux，轮询 + 运动） |
| `native/PlatformMonitorClient` | `PlatformMonitorClient.dll`（`PMON_Client_*`） |
| `native/PlatformZMotion` | `ZMotionBridge` 静态库 |
| `config/appsettings.json` | 用户配置（打包/安装**默认不覆盖**；模板见同目录 `appsettings.json.example`） |
| `config/monitor-sample-state.json` | 监视器采集开关（用户文件，同样默认不覆盖） |
| `src/PlatformConfig.Editor` | 配置读写界面 |
| `src/PlatformMonitor.Viewer` | Monitor 连接与数据监视（WPF） |
| `src/PlatformFoundation.Logging` | 程序日志 + 操作日志（写盘） |
| `src/PlatformFoundation.LogViewer` | 独立日志浏览器（筛选/搜索） |

## C API（`PlatformConfigExport.h`）

- `PCFG_SetConfigPath` / `PCFG_Load` / `PCFG_Save`
- `PCFG_GetJson` / `PCFG_SetJson`（整份文档）
- `PCFG_GetString` / `PCFG_SetString`（点分路径，如 `motion.endpoint`）

## 统一输出 / 安装（与 MotionFlow 同一目录）

两边产物进仓库根 **`ZMotion\dist\app`**，安装包 **`ZMotion\dist\setup\ZMotion-Setup-*.exe`**，安装到 **`{ProgramFiles}\ZMotion`**。

```bat
cd /d D:\work\ZMotion
build-all.bat
dev-run.bat
```

`PlatformFoundation\build-and-pack.bat` / `scripts\build-installer.ps1` 已转发到上述统一脚本。

## 一键编译 + Inno 打包（推荐）

```bat
cd /d D:\work\ZMotion
build-all.bat
```

输出：`dist\setup\ZMotion-Setup-*.exe`（版本见仓库根 `VERSION`）。

安装后写入**系统环境变量**（新开的进程可见；修改后请重启 MotionFlow Studio）：

| 变量 | 含义 |
|------|------|
| `PLATFORM_FOUNDATION_HOME` | 本产品的安装根目录 |
| `PLATFORM_CONFIG_EDITOR_HOME` | 同上（配置编辑器 exe 所在目录） |
| `ZMOTION_CONFIG_ROOT` | `config\` 目录（`appsettings.json`） |

MotionFlow Studio 安装包另写 `MOTIONFLOW_STUDIO_HOME`。

需本机：**VS C++ x64**、**.NET 9 SDK**、**Inno Setup 6/7**（路径见 `installer\inno.config.ps1` 或环境变量 `PLATFORM_ISCC`）、**正运动 SDK zip**（默认 `D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip`，打包时自动解出 `64DLL\zauxdll.dll` / `zmotion.dll` 打进安装目录）。

等同：`build-installer.bat`（仅打安装包入口）。

调试：

```bat
build-and-pack.bat debug
```

## 便携目录（非安装包、需本机 .NET 9）

```powershell
.\scripts\build-portable.ps1 -Configuration Release
```

输出：`dist\PlatformFoundation-Release-win-x64\`。

## 手动编译

```powershell
# Native（也可省略：生成 Editor/Viewer 时若缺 DLL 会自动跑 native\ensure-platform-config.ps1）
.\native\build-native.ps1 -Configuration Debug

# 编辑器（Configuration 须与 Native 一致：Debug 对 Debug，Release 对 Release）
dotnet run --project .\src\PlatformConfig.Editor\PlatformConfig.Editor.csproj -c Debug -p:Platform=x64
```

在 Visual Studio 中打开根目录 `PlatformFoundation.sln` 时，**请先生成/选中 `Debug|x64` 或 `Release|x64`**；C# 项目已声明对 `PlatformConfig` 等 native 工程的生成依赖。

## 其它 C++ 模块如何使用

```cpp
#include "PlatformConfigExport.h"
PCFG_SetConfigPath("D:\\work\\PlatformFoundation\\config\\appsettings.json");
PCFG_Load();
char ip[256];
PCFG_GetString("motion.endpoint", ip, sizeof ip);
```

多进程：各进程各自 `Load` 同一 json 路径，或以后由 Launcher 写入 `runtime-config.json`（见 `docs` 设计讨论）。

## PlatformMonitor（运动 / IO 单进程）

**唯一**对正运动 `OpenEth` 的进程是 `PlatformMonitor.exe`。Flow、界面等只链接 `PlatformMonitorClient.dll`：

| 机制 | 名称 |
|------|------|
| 共享快照（只读） | `Local\PlatformFoundation.Monitor.Snapshot.v1` |
| 命令管道 | `\\.\pipe\PlatformFoundation.Monitor` |

命令：`Ping`、`Stop`、`MoveAbs`、`SetOp`、`AckEvent`、`Reconnect`。快照 **v3** 含轴位、idle、数字量 IN（32 位）、`monitor.samples`、**`monitor.events`（level/latch + 事件队列）**、`sequence` 双读一致性。

### 配置事件（`monitor.events`）

在 `config/appsettings.json` 中定义 `monitor.eventCount` 与 `monitor.events.N.*`：

| 字段 | 说明 |
|------|------|
| `name` | 事件名（Flow 算子 `Motion.WaitEvent` 使用） |
| `source` | `estop` / `digitalIn` / `sample` / `axisIdle` / `axisAlarm` / `table` / `vr` / `remainBuffer` / … |
| `trigger` | `rising` / `falling` / `level` / `below` / `above` |
| `delivery` | `pulse`（入队）/ `latch`（`latched` 直至 `PMON_Client_AckEvent`） |
| `bit` / `axis` / `sampleName` / `threshold` / `debounceMs` | 按 source 选用 |

MotionFlow 运动可 **直连 zaux**，事件仍经 `PlatformMonitorClient` + `Motion.WaitEvent` 监听。

### 轴限位采集（`monitor.limitAxes`）

在 `monitor.samples` 之外可自动追加限位项（`ZAux_Direct_GetFwdIn/GetFsLimit/GetAxisStatus` 等，每轴每 poll 最多读一次）：

| 键 | 说明 |
|----|------|
| `monitor.limitAxes` | `0,1,2` 或 `0-3`：要为哪些轴生成采集项 |
| `monitor.limitFields` | 逗号分隔，默认全集；可选 `fwdIn`,`revIn`,`datumIn`,`fsLimit`,`rsLimit`,`fwdHard`,`revHard`,`fsExceeded`,`rsExceeded` |

也可在 `monitor.samples` 里手写：`{ "name": "轴1正限位IN", "kind": "fwdIn", "axis": 1 }`（`kind` 别名同 `limitFields`）。总项数 ≤ 24（`kPmonMaxSamples`）。

```bat
cd dist\PlatformFoundation-Release-win-x64
PlatformMonitor.exe --config config\appsettings.json
```

客户端 C API：`native/PlatformMonitorClient/MonitorClientExport.h`（`PMON_Client_Attach` / `ReadSnapshot` / `MoveAbs` / `Stop`）。

`appsettings.json` 可增加 `monitor.pollIntervalMs`（缺省回退 `io.digitalInPollMs`）。

编译：`native\PlatformFoundation.sln` 或 `native\build-native.ps1`。

监视 UI：

```bat
dotnet run --project src\PlatformMonitor.Viewer\PlatformMonitor.Viewer.csproj -c Release -p:Platform=x64
```

或 `build-and-pack.bat` 后运行 `PlatformMonitor.Viewer.exe`（安装后 Monitor 开机自启，Viewer 会自动连接快照；开发机无安装包时仍可用「启动 Monitor」）。事件区可 **清除选中/全部 Latch**（调用 `PMON_Client_AckEvent`，与流程里 `Motion.WaitEvent` + `ackLatch` 等价）。

## 日志

- 默认目录：`%LocalAppData%\PlatformFoundation\logs\{应用名}\app|audit\`
- **程序日志**：`yyyy-MM-dd.log`；**操作日志**：`yyyy-MM-dd.oplog`（JSON Lines）
- 配置：`logging` 节（见 `config/appsettings.json`）
- 独立浏览器：`PlatformFoundation.LogViewer.exe`（Viewer 内「日志浏览器」按钮会启动同目录 exe）

```bat
dotnet run --project src\PlatformFoundation.LogViewer\PlatformFoundation.LogViewer.csproj -c Release
```

命令行：`--logRoot` `--app PlatformMonitor.Viewer` `--mode audit` `--q 关键字`