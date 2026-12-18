# 刀尖 TCP 速度：从 `speed` 到 `SetForceSpeed`，再从轴反馈反算刀尖速度

本文说明 MotionFlow + PlatformMonitor 路径下，**用户设定的刀尖线速度**如何换算为 ZMotion **`SetForceSpeed`**，以及 Studio ReadAxes 如何用**同一套运动学**从轴位置反算刀尖速度并显示。适用于 `motion.link=monitor`（或直连卡）+ `DispatchPath` / `DispatchPathBuffer` + `useTcpPathLength=true` 的典型 TCP 工艺链（如 `Traj.TcpSpeed4Axis` → `Motion.DispatchPathBuffer` → `Motion.ReadAxes`）。

---

## 1. 语义约定（先分清三个“速度”）

| 名称 | 谁定义 | 单位 | 含义 |
|------|--------|------|------|
| **算子 `speed`** | 用户在 Flow 节点参数里填写 | mm/s（刀尖线速度目标） | 期望刀尖沿轨迹的**标称**线速度；**不是**直接写给卡的合成速度。 |
| **`FORCE_SPEED`（`SetForceSpeed`）** | 正运动控制器连续插补 API | 与 `SetUnits` 一致的**合成**速度量级 | 每段 `MoveAbsSp` 前写入主轴（通常轴 0）的**段速**；SP 缓冲以它为准，不等于单纯的 `SetSpeed`。 |
| **实测刀尖 TCP 速度** | ReadAxes / 日志 | mm/s | 由 **MPOS（或配置的 positionSource）** + `toolOffsetJson` 做 `ForwardTcp`，再对轨迹微分或全程路程/时间得到。 |

**往返校验（原则）**：若换算与观测使用**相同的** `ForwardTcp` / `TcpDistance` / `toolOffsetJson` / `rotAxis` / `rotAbout`，且卡能在段时长 \(T = L_\text{tcp}/V_\text{cmd}\) 内跑完关节位移，则「设定 `speed` → 执行 → 反算刀尖速度」不应长期、系统性差一个数量级。密点轨迹、拐角减速、下发排队等会使**平均**刀尖速度低于名义值，且 **`speed` 很大时**往往更明显（见第 6 节）。

---

## 2. 流程总览

```mermaid
flowchart LR
  subgraph Flow
    A["DispatchPathBuffer\nspeed, useTcpPathLength"]
    B["MotionOperators\nTryLoadTcpPathKin"]
    C["MotionBoard /\nMonitorLink"]
  end
  subgraph Monitor
    D["MonitorExecuteDispatchMapping\nhdr.speed, useTcpPathLength"]
    E["SegmentForceSpeed\nL_tcp, L_eff, T"]
    F["ZAux SetForceSpeed\n+ MoveAbsSp"]
  end
  subgraph Measure
    G["ReadAxes MPOS 采样"]
    H["TcpOffsetKinematics4\nForwardTcp"]
    I["UI 滑动窗 / 全程均速"]
  end
  A --> B --> C --> D --> E --> F
  F --> G --> H --> I
```

**配置共用**：`appsettings.json`（或 Flow 全局）里的 `motion.toolOffsetJson`、`motion.rotAxis`、`motion.rotAbout` 应与 Traj、Dispatch、ReadAxes 一致；Monitor 下发时从共享内存头里带入 TCP 偏置字段。

---

## 3. 阶段 A：Flow 如何解释 `speed`

### 3.1 算子入口

文件：`MotionFlow/native/MotionOperatorNative/MotionOperators.cpp`（`Motion.DispatchPath` / `Motion.DispatchPathBuffer`）

1. 读取 `speed`（默认 100）、`axisCount`、`speedAxisCount`（0 表示用全部插补轴）、`interpMode` 等。
2. 调用 `TryLoadTcpPathKin` 决定是否 **TCP 计速模式**：
   - 显式 `useTcpPathLength=true/false`，或
   - `speedSpace=tcp|joint`，或
   - 未写时：若 `toolOffsetJson` 非零则默认 TCP 模式。
3. TCP 模式时加载 `TcpOffsetKinematics4`（与 `appsettings` / 节点参数一致）。
4. `link=monitor` 时走 `MonitorLink::DispatchPathBuffer(..., tcpPtr, ...)`，不经过本进程 `OpenEth`。

### 3.2 关节模式 vs TCP 模式

| 模式 | `tcpPtr` | 每段 `SetForceSpeed` |
|------|----------|----------------------|
| **joint**（`useTcpPathLength=false` 且未按 TCP 推断） | `nullptr` | 恒为算子 `speed`（视为合成 `FORCE_SPEED`） |
| **TCP**（`useTcpPathLength=true`） | 非空 | `SegmentForceSpeed(speed, from, to, ...)` 按段计算 |

用户口头说的「设置 TCP 速度 1000 mm/s」在工程上对应：**TCP 模式 + `speed=1000`**。

---

## 4. 阶段 B：`speed` → `SetForceSpeed`（Monitor 与直连共用公式）

实现位置（两套代码同公式）：

- `MotionFlow/native/MotionOperatorNative/MotionBoard.cpp` — `SegmentForceSpeed`
- `PlatformFoundation/native/PlatformMonitor/MonitorDispatchPath.cpp` — `SegmentForceSpeed`
- 合成长度：`MotionFlow/native/MotionOperatorNative/TcpOffsetKinematics.cpp` — `TcpSynthesisLengthMm`

Monitor 在 `MonitorExecuteDispatchMapping` 中根据共享内存头 `hdr.useTcpPathLength` 构造 `TcpKin`（`MonitorDispatchPath.cpp`）。

### 4.1 核心定义（按段）

对相邻关节点 `from`、`to` 与名义刀尖速度 \(V_\text{tcp} =\) `speed`：

1. **刀尖路程（观测同口径）**  
   \[
   L_\text{tcp} = \texttt{TcpDistance(from, to)}
   \]
   使用 `ForwardTcp` 算刀尖坐标再欧氏距离（C++：`TcpOffsetKinematics4::TcpDistance`）。

2. **段时长目标（刀尖语义）**  
   \[
   T = \frac{L_\text{tcp}}{V_\text{tcp}}
   \]
   即：若刀尖匀速 \(V_\text{tcp}\)，走完本段刀尖路程应用时间 \(T\)。

3. **合成路程 `L_eff`（mm 等价，用于对齐卡插补）** — `TcpSynthesisLengthMm`  
   对参与插补的每一轴 \(i\)（默认 `axisCount` 根轴，`speedAxisCount>0` 时可限制）：
   - **平移轴**（\(i \neq \text{rotAxis}\)）：贡献 \(\Delta_i^2\)（mm）。
   - **旋转轴**（\(i = \text{rotAxis}\)）：不直接用度，而是固定其它关节为 `from`，仅把旋转轴设到 `to` 的角度，算  
     \(\texttt{TcpDistance(from, to\_\text{rot-only})}^2\) 作为**刀尖 mm 等价**贡献。  

   最后 \(L_\text{eff} = \sqrt{\sum \text{贡献}}\)。

   这样旋转对刀尖的影响与 `ForwardTcp` 一致，避免「° 与 mm 直接平方和」导致 \(L_\text{joint} \ll L_\text{tcp}\) 而把段速压得过低。

4. **写入卡的段速**  
   \[
   \text{FORCE\_SPEED} = \frac{L_\text{eff}}{T} = V_\text{tcp} \cdot \frac{L_\text{eff}}{L_\text{tcp}}
   \]

代码等价：

```cpp
// T = lTcp / vTcp;
// segSp = lEff / T;
float SegmentForceSpeed(..., double tcpSpeed, ..., const TcpKin* tcpKin) {
    const double lTcp = tcpKin->TcpDistance(from, to);
    const double lEff = tcpKin->TcpSynthesisLengthMm(from, to, axisCount);
    const double t = lTcp / tcpSpeed;
    return (float)(lEff / t);
}
```

### 4.2 卡 API 调用顺序（每段直线 SP）

文件：`PlatformFoundation/native/PlatformZMotion/ZMotionBridge.cpp`

1. `WriteSpSegmentSpeed` → `ZAux_Direct_SetForceSpeed(master=0, segSp)`  
   可选：`SetStartMoveSpeed` / `SetEndMoveSpeed` 设为较宽（如 `segSp * 50`），减轻拐角过慢。
2. `ZAux_Direct_MoveAbsSp` 写入本段关节目标（多轴列表）。

**注意**：下发前 `ApplyAxisSpeeds` 还会对各轴 `SetSpeed` / `SetAccel` / `SetDecel`（`MonitorDispatchPath.cpp`），连续缓冲**段执行速度以 `SetForceSpeed` 为主**；`SetSpeed` 更像轴上限与连接缺省。

### 4.3 连接时与下发时

- **Monitor 启动连接**：`MonitorService::ConnectBoard` 按 `connectSpeed_`、 `motion.axisAccelJson` / `axisDecelJson` 做 `SetupAxis` + `SetMerge`（从轴 merge 到主轴）。
- **每次 Dispatch**：`ApplyAxisSpeeds(..., hdr.speed, axisAccel_, axisDecel_)` 用**本次算子的 `speed`** 覆盖轴 `SetSpeed`（及加减速）。

### 4.4 调试日志

`DispatchPathBuffer` 设 `logCommands=1` 时，`DispatchSegmentLog.cpp` 输出首段等样本，例如：

```text
seg 1/N tcpV=1000.000 lTcp=0.2900 lEff=0.2850 T=0.0003s =>
ZAux_Direct_SetForceSpeed(0,985.000) ZAux_Direct_MoveAbsSp(...)
```

可用于核对：同一段上 `SetForceSpeed ≈ lEff / (lTcp/tcpV)`。

---

## 5. 阶段 C：从轴数据反算刀尖 TCP 速度（ReadAxes / Studio）

### 5.1 数据来源

- **轴位置**：Monitor 快照里各轴 **MPOS**（或 ReadAxes 参数 `positionSource`，推荐 `mpos`）。  
  `motion.link=monitor` 时 Flow 通过管道读快照，不直连卡。
- **采样**：`Motion.ReadAxes` 的 `refreshMs>0` 时后台周期采样，直至流程结束；JSON 中带 `samplePeriodMs`（名义间隔），Studio 同步轨迹与刀尖速度。

### 5.2 运动学（必须与下发一致）

文件：`MotionFlow/src/MotionFlow.Core/TcpOffsetKinematics4.cs`（与 C++ `TcpOffsetKinematics4` 对齐）

- 从 `appsettings` / Flow 读 `toolOffsetJson`、`rotAxis`、`rotAbout`。
- `ForwardTcp(j0, j1, j2, rotDeg)` → 刀尖 \((t_x, t_y, t_z)\) mm。

### 5.3 速度计算（`ReadAxesLiveTelemetry`）

文件：`MotionFlow/src/MotionFlow.Studio/Services/ReadAxesLiveTelemetry.cs`

对每个 ReadAxes 节点、每次新样本 \((j_0..j_3)\)：

1. `ForwardTcp` → \((t_x, t_y, t_z)\)。
2. **累计全程（会话均速）**（从第二样本起）  
   - \(\Delta L_\text{tcp} = \| \mathbf{t}_k - \mathbf{t}_{k-1} \|\)  
   - \(\Delta t\) = **相邻两次样本的 UTC 墙钟差**（异常间隔时回退名义 `samplePeriodMs`）  
   - 累加 `TcpSessionPathMm`、`TcpSessionTimeSec`  
   - **全程均速** \(= \texttt{TcpSessionPathMm} / \texttt{TcpSessionTimeSec}\)

3. **滑动窗瞬时值**（UI 主显示）  
   - 队列保留窗内 \((t_x,t_y,t_z,\text{utc})\)，窗长 `tcpSpeedWindowMs`（默认 400 ms）。  
   - 窗内刀尖位移 / 窗内墙钟时间 → `windowSpeed`。  
   - EMA 平滑（`TcpSpeedEmaAlpha=0.35`）→ 界面「刀尖 TCP 速度」。

UI 文案在 `ReadAxesLivePage.xaml.cs` `BuildTcpSpeedLabel`：同时显示滑动窗速度与 **全程均速**（若采样段数 ≥ 2）。

### 5.4 反算公式（与设定对比时建议用全程均速）

对整段运动：

\[
V_\text{meas} \approx \frac{\sum_k \|\mathbf{t}_k - \mathbf{t}_{k-1}\|}{\sum_k \Delta t_k}
\]

若换算正确且控制器跟得上，\(V_\text{meas}\) 应接近算子 `speed`；密点 + 拐角 + 排队会使 **平均**低于名义，且 **`speed` 很大时**相对误差往往更大（固定每段损耗时间占比高）。

---

## 6. 为何 `speed` 缩放不一定成比例（80 @1000 vs 37 @100）

公式上 **`SetForceSpeed` ∝ `speed`**（同一段 `lTcp/lEff` 不变时）。若实测**相对设定值**的比例随 `speed` 变（8% vs 37%），常见原因包括：

1. **每段固定时间 \(t_0\)**（拐角、加减速未拉满、缓冲空/下发等待），与 `speed` 无关：  
   \(V_\text{meas} \approx L_\text{总} / \sum(L_\text{tcp}/V_\text{cmd} + t_0)\)。  
   `V_cmd` 越大，\(L_\text{tcp}/V_\text{cmd}\) 越小，\(t_0\) 占比越大。
2. **上万密点**（如 Helix + `TcpSpeed4Axis` 小 `stepMm`）放大 \(N \cdot t_0\)。
3. UI **滑动窗 + EMA** 滞后于巡航；对比 1000 vs 100 建议看 **全程均速** 与 Flow **总耗时**，而非单看某一瞬时值。

**建议验证**：同轨迹只改 `speed`，比较 (1) 日志 `SetForceSpeed` 是否 ×0.1；(2) 整段执行时间是否约 ×10；(3) ReadAxes **全程均速**是否约 ×0.1。若 (1) 线性而 (3) 不成比例，问题在运动执行/密点；若 (1) 不线性，查 Monitor 是否更新、`useTcpPathLength` 是否为 true。

---

## 7. 相关配置与代码索引

| 主题 | 位置 |
|------|------|
| 算子参数 `speed` / `useTcpPathLength` | `MotionOperators.cpp`, `OperatorParamHints.cs` |
| TCP 运动学 | `TcpOffsetKinematics.h/.cpp`, `TcpOffsetKinematics4.cs` |
| `SegmentForceSpeed` / 缓冲下发 | `MotionBoard.cpp`, `MonitorDispatchPath.cpp` |
| `SetForceSpeed` | `ZMotionBridge.cpp` `WriteSpSegmentSpeed` |
| 共享内存下发头 | `MonitorProtocol` / `PmonDispatchMappingHeader` |
| ReadAxes 采样 | `ReadAxesHistory.cpp`, `FlowEngine` 后台线程 |
| 刀尖速度 UI | `ReadAxesLiveTelemetry.cs`, `ReadAxesLivePage.xaml.cs` |
| 全局轴加减速 | `motion.axisAccelJson` / `axisDecelJson`，`MonitorService::LoadAxisKinematicsFromConfig` |

---

## 8. 如何确认 `SetForceSpeed` 是否生效

分三层：**指令是否写完** → **寄存器读回** → **运动是否按该速度跑**。

### 8.1 指令层（下发当下）

| 检查项 | 含义 |
|--------|------|
| `ZAux_Direct_SetForceSpeed` 返回 **rc=0** | 在 `WriteSpSegmentSpeed` 内失败会直接中止本段 `MoveAbsSp`，下发算子报错（如 `move failed` / `ZAux_Direct_SetForceSpeed ...`）。 |
| **缺少导出** | 启动/连接日志若提示 `SetForceSpeed missing; SP buffer ignores SetSpeed`，则 SP 段**不会**用你算的段速，只会用轴 `SetSpeed`。需更新 `x64` 的 `zauxdll.dll`。 |
| `logCommands=1` | Flow 日志里能看到计划的 `SetForceSpeed(0,<segSp>)`；这是**将要写入**的值，不是读回。 |

### 8.2 读回层（写入后立刻）

`ZMotionBridge::WriteSpSegmentSpeed`（Monitor 与直连共用）在写入成功后会调用 **`ZAux_Direct_GetForceSpeed`**（若 DLL 导出）读主轴当前 FORCE_SPEED：

- 与写入值相差 **>2% 且 >1 mm/s** → 在 **PlatformMonitor** 应用日志写 **`AppWarn`**：`SetForceSpeed axis=0 wrote=… readback=… mismatch`  
  （日志浏览器 / `PlatformMonitor` 分类，运行一次下发后搜索 `readback` 或 `mismatch`。）
- 无告警通常表示**卡内参数已接受**；仍不排除缓冲里旧段在执行。

代码：`PlatformFoundation/native/PlatformZMotion/ZMotionBridge.cpp`（`HasGetForceSpeed()` / `GetForceSpeed()` 也可供后续工具读）。

### 8.3 运动层（是否真的按该速度跑）

读回只证明**设定生效**，不保证刀尖已到标称速度（拐角、加减速、密点）。

| 方法 | 做法 |
|------|------|
| **MSPEED** | Monitor 快照 / ReadAxes 在 `includeVelocity=true` 时读各轴 **MSPEED**（主轴 0 的量级应与段速同数量级；插补合成与刀尖 mm/s 不是同一量纲，仅作粗对比）。 |
| **刀尖路程 / 时间** | ReadAxes **全程均速**（见第 5 节）：总 TCP 路程 ÷ 总墙钟时间；与算子 `speed` 对比。 |
| **同步段**（`Motion.DispatchPath` 非 Buffer） | Monitor `RunPathSync` 每段 `WaitAxesIdle` 后可对比「段起始/结束 MPOS + 耗时」与 `T=L_tcp/speed`（Buffer 连续段不适用逐段等待）。 |

**建议最小验证**：`logCommands=1` 看计划段速 → 跑一小段 Buffer → 查 Monitor 日志无 `readback mismatch` → 看 ReadAxes 全程均速是否与 `speed` 同量级。

---

## 9. 推荐现场 checklist

1. `DispatchPathBuffer`：`useTcpPathLength=true`，`speed` 为刀尖 mm/s；`toolOffsetJson` 与 Traj 一致。  
2. 修改 `motion.axisAccel*` 或 Monitor 逻辑后 **重启 `PlatformMonitor.exe`**。  
3. 下发：`logCommands=1`，抽查 `tcpV / lTcp / lEff / T / SetForceSpeed`。  
4. 观测：ReadAxes `refreshMs` 适中（如 100），对比 **全程均速** 与轨迹总时长。  
5. 若均速长期远低于 `speed`：加大 `stepMm`、减少点数，或排查仿真拐角/缓冲（与公式无关的物理/调度瓶颈）。  
6. 查 Monitor 日志是否有 `SetForceSpeed … readback … mismatch`（第 8.2 节）。

---

*文档版本：与仓库中 `TcpSynthesisLengthMm` + ReadAxes 墙钟计速实现一致（2026-12）。*