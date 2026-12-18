# PlatformMonitor IPC

## 角色

- **PlatformMonitor.exe**：加载 `appsettings.json`，连接控制器，周期刷新共享内存快照；通过命名管道执行运动与急停。
- **业务进程**（MotionFlow、HMI 等）：`PMON_Client_Attach` 读快照；`PMON_Client_MoveAbs` / `Stop` 发命令。**不得**再调用 `ZAux_OpenEth`。

## 快照布局

见 `native/PlatformMonitor/MonitorProtocol.h`：`MonitorSnapshotBlock`（header + 最多 32 轴）。读者应：

1. 读 `sequence`
2. 拷贝所需字段
3. 再读 `sequence`；若不一致则重试

## 管道协议

请求：`PmonRequestHeader`（magic `PMON` + cmd + payloadBytes）+ payload。  
响应：`PmonResponse`（`rc` + `message`）。

| Cmd | Payload | 说明 |
|-----|---------|------|
| Ping | — | 存活检测 |
| Stop | `PmonStopPayload.emergency` | 取消/急停（见 `MonitorService` 与 `ZMotionBridge::CancelAll`） |
| MoveAbs | `PmonMoveAbsPayload` | 多轴绝对 SP |
| Reconnect | — | 立即重连（与自动重连独立，可随时手动触发） |

### 控制器自动重连（Poll 检测）

当已 `OpenEth` 但连续若干轮读轴失败，Monitor 会关闭句柄并将快照 `connected=0`，随后按间隔自动再次 `ConnectBoard`：

| 配置键 | 默认 | 说明 |
|--------|------|------|
| `monitor.autoReconnect` | `true` | 是否启用 |
| `monitor.autoReconnectIntervalMs` | `5000` | 两次重连尝试最小间隔（ms） |
| `monitor.autoReconnectAfterFailures` | `3` | 连续失败 Poll 次数后判定断线 |

启动时首次连接失败也会按同一间隔重试。管道 `Reconnect` / `PMON_Client_Reconnect` 仍可立即重连。

## 配置键

- `motion.link`：`simulator` | `rtsys` | `ethernet`（`simulator` + `127.0.0.1` / `local` 解析为 RTSys 本机）
- `motion.*`：endpoint、axisCount、timeout、units
- `io.estopInBit`：急停输入位
- **`monitor.pollTiersHelp`**（`appsettings.json` 内只读说明对象，引擎不解析）：汇总监视器「采集档」与毫秒对应关系
- `monitor.pollIntervalMs`：**高频档**采样周期，默认 **10ms**（缺省可回退 `io.digitalInPollMs`）。`PlatformMonitor` 主循环每该毫秒数执行一次 `PollOnce`；**热区**点位（`hot:true`、`digitalIn`、`remainBuffer`、`param` 等）**每轮都读**
- `monitor.defaultMediumPollMs`：**周期档**默认，默认 **100ms**。`samples.N` 为轴类（`axisMpos` / `axisMspeed` 等）且 `pollPeriodMs=0` 或未写时，按此间隔读（实际间隔 = `max(defaultMediumPollMs, pollIntervalMs)`）
- `monitor.defaultSlowPollMs`：默认 500ms，**当前引擎未使用**（TABLE/VR/限位为手动档 `pollPeriodMs=-1`）
- 点位 **`pollPeriodMs`**：`<0` 或 **`pollMode":"once"`** = **手动**（仅「采集一次」/ `PollSample`）；`0` = 按 kind 默认（轴类→`defaultMediumPollMs`）；`>0` = **周期档**指定毫秒（且 ≥ `pollIntervalMs`）
- 三档约定：**TABLE/VR/限位 → 手动**；**DI/缓冲/hot → 高频（`pollIntervalMs`）**；**轴状态 → 周期（默认 100ms 或自定 `pollPeriodMs`）**
- `monitor.masterAxis`：`remainBuffer` 默认主轴
- `monitor.sampleCount` + `monitor.samples.N`：**点位目录**（最多 128 条定义，见下表）；只写 `name`/`kind`/索引等，**不写是否采集**
- **`monitor-sample-state.json`**（与 `appsettings.json` 同目录）：由 **Monitor 监视器** 勾选「采集」维护；Monitor 启动/重载时应用
- 热区快照 ≤24、稀疏启用 ≤128（详见快照 v4）；限位在稀疏区
- `monitor.limitsEnabled`：是否展开 `limitAxes`×`limitFields` 限位采集（默认 true）
- **配置加载**：`PlatformMonitor` 通过 `PlatformConfig.dll`（`PCFG_ApplyConfigPath` / `PCFG_Load`）读 `appsettings.json`，路径解析与 Studio/配置编辑器一致（`ZMOTION_CONFIG_ROOT`、`PLATFORM_FOUNDATION_HOME`、安装目录 `config\`、可传 `--config`）。`ReloadConfig` 会 `LoadSettings` 全量重载（含 `motion.*`、采集目录、事件）；Viewer 可把当前 `appsettings` 路径随 `PmonReloadConfigPayload` 下发
- 管道命令 `ReloadConfig` / `SetSampleCatalogEnabled`：运行中重载 JSON 或切换 catalog 条目采集（见 `PmonCmd`）
- **运动独占（快照 v5）**：`AcquireExclusive`（20）/ `ReleaseExclusive`（21）/ `ForceReleaseExclusive`（22）。无租约时运动令与现网兼容；有租约时管道头须带 `leaseToken`。快照字段 `exclusiveHolderLabel` / `exclusiveHolderPid` / `exclusiveHolderProcess` 供监视器展示；`rc=30` token 不符，`rc=31` 已被他人占用
- **`DispatchPath`（19）**：`PMON_Client_DispatchPath` / `PMON_Client_DispatchPathBuffer` — 客户端将点列写入共享内存 `Local\PlatformFoundation.Monitor.DispatchPath.v1`，Monitor 在进程内下发 ZMotion（sync `MoveAbs` / 连续 `MoveAbsSp` / `MSpherical(Sp)`），支持 `line`/`spaceArc`、TCP 段速、`rotaryUnwrap`、buffer 链式 `append`
- `paths.zauxDllDir` / `paths.rtsysHome`：zauxdll 搜索路径

### monitor.samples 项

每项需 `name`、`kind`，并按 kind 使用 `index` / `axis` / `bit` / `param`：

| kind | 说明 |
|------|------|
| table | TABLE(index) |
| vr | VR(index) |
| axisMpos / axisDpos / axisMspeed | 轴号用 `axis` |
| axisStatus | AXISSTATUS |
| digitalIn / digitalOut | 位号用 `bit` |
| remainBuffer | 缓冲剩余；`axis` 或 `index` |
| param | `param` 名 + `axis`（如 IDLE） |

快照 v2：`hdr.sampleCount` + `samples[]` 写入共享内存；`PlatformMonitor.Viewer` 可实时查看。

## 监视界面

`src/PlatformMonitor.Viewer`：启动/连接 Monitor、显示轴与配置采集项。打包后运行 `PlatformMonitor.Viewer.exe`。

## 操作台

`src/PlatformMotion.Operator`：**PlatformMotion.Operator.exe** — 点动、回零、绝对/相对移动、轴参数（Speed/Accel/Decel/Units）、写 TABLE/VR、数字输出。全部经 Monitor 管道，与 Flow 一样不直连 zaux。

| Cmd | 客户端 API | 说明 |
|-----|------------|------|
| Jog | `PMON_Client_Jog` | `Single_Vmove`，先 SetSpeed |
| Datum | `PMON_Client_Datum` | `ZAux_Direct_Single_Datum`，仅下发模式号，不代替 ZDevelop 里的轴/IO 配置 |

### 回零没有动作时

正运动 `DATUM(mode)` / `Single_Datum` 与手册 **4.html（DATUM 回零）** 一致：

| 项 | 说明 |
|----|------|
| **mode** | **0 = 只清除轴错误，不会运动**（日志里曾出现 `mode=0` 就是这个原因）。常用 **3** 正向找原点、**4** 反向；碰限位后反找可用 **13/14**（=3/4+10）。 |
| **DatumIn** | 原点开关映射的 **IN 编号**（`DATUM_IN`）。操作台「限位设置」→ 写入后点「写入限位」。例程常设 `SetDatumIn(axis, 0)` 并用 `SetInvertIn` 反转电平。 |
| **SPEED / CREEP** | 找原点用 `SPEED`，离开原点爬行用 `CREEP`。Monitor 连接时会 `SetupAxis` 写 ATYPE=1、Units、Speed、加减速，**不写 CREEP**；需在 BASIC 或单独 API 设爬行速度（例程常用 50）。 |
| **FwdIn / RevIn** | 未接原点时可先跑模式 3，但碰正/负限会停；中间原点可用 13 等限位反找。 |
| **ATYPE** | 总线/编码器轴可能是 ATYPE=4 等，回零模式要加 100（手册红字）。连接默认 ATYPE=1。 |

管道只调 `Single_Datum`；**不**自动设 DatumIn/Creep。仿真 RTSys 同样要有可用的原点输入逻辑，否则表现为「指令成功、轴不动或一直寻不到原点」。
| MoveRel | `PMON_Client_MoveRel` | 读 MPOS + MoveAbs 增量 |
| SetAxisParams | `PMON_Client_SetAxisParams` | 负数表示不修改该项 |
| SetTable / SetVr | `PMON_Client_SetTable` 等 | 写 float TABLE / VR |
| Stop | `PMON_Client_StopEx(emg, axis)` | 指定轴或全部轴 |
| ReadLimits / SetLimits | `PMON_Client_ReadLimits` / `SetLimits` | JSON 读回；写时 `PMON_LIMIT_OMIT_*` 表示不改 |

操作写入 **audit** 日志（Jog/Stop/MoveAbs/Datum…），与监视器同一 `logging` 目录。

安装包（`scripts/build-installer.ps1`）已包含 **PlatformMonitor.Viewer.exe**、**PlatformMonitor.exe** 与 **PlatformMotion.Operator.exe**；开始菜单有「Monitor 监视器」「操作台」；MotionFlow Studio 工具栏「监视器」「操作台」启动对应程序。

## 日志排查

与 `PlatformFoundation.Logging` 同目录（默认 `%LocalAppData%\PlatformFoundation\logs\`）：

| 文件 | 内容 |
|------|------|
| `PlatformMonitor\app-YYYY-MM-DD.log` | 连接、限位 DLL 能力、`PollAllManual polled=… ok=… fail=…`；失败项在同级 **Warn** 行（含 `pollKey` 与 zaux 错误原文） |
| `PlatformMonitor\audit-YYYY-MM-DD.oplog` | 操作审计（含 `PollAllManual`） |
| `PlatformMonitor.Viewer\` 下同名 | Viewer 侧 `PollAllManualOnce`、Attach 等 |

监视器工具栏可打开 **LogViewer**。`appsettings.json` → `logging.*` 可改目录与保留天数。

限位单项失败时：在 Monitor **app** 日志搜 `PollAllManual` 或失败键（如 `0:fslimit`）；连接时若出现 `limit read APIs MISSING`，检查 `paths.zauxDllDir` 与 RTSys 自带的 `zauxdll.dll`。

## 与 MotionFlow 集成（建议）

1. **安装包**默认勾选「开机自动启动 PlatformMonitor」：写入 `Run` 项并以 `--background --config …\appsettings.json` 启动；重复启动会因单实例互斥直接退出。
2. **Viewer / 操作台 / MotionFlow**（`motion.backend=monitor`）启动时在 `monitor.attachTimeoutMs`（默认 60000）内自动 `AttachWait` + Ping，无需先点「启动 Monitor」。仅当用户在本机 UI 里手动「启动 Monitor」时，关闭该窗口才会结束对应进程。
3. Flow 运行时 `dllPath` 同目录放置 `PlatformMonitorClient.dll`。
4. 运动与 IO 经 `PMON_Client_*`；仿真由 Monitor 连 `127.0.0.1`。