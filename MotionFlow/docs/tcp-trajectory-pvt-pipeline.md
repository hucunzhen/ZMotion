# TCP 轨迹生成 → 关节逆解 → PVT 下发 → 刀尖正解：设计与现状

本文描述 MotionFlow / PlatformFoundation 中**四轴刀尖（TCP）工艺链**的端到端语义：如何在流程图里生成刀尖几何、如何变成关节路点、如何用 `MultiMovePvtAbs` 下发、如何用 `ForwardTcp` 显示刀尖轨迹，以及当前局限与后续计划。

**相关文档**：[刀尖 TCP 速度与 SetForceSpeed（line/SP 模式）](tcp-speed-setforce-and-measurement.md)  
**参考样例**：`MotionFlow/samples/test.flow.json`（`interpMode=pvt` + `useTcpPathLength=true`）

---

## 1. 目标与范围

| 目标 | 说明 |
|------|------|
| **轨迹定义在刀尖** | 用户/工艺关心的是 TCP 路径与刀尖线速度 `speed`（mm/s）。 |
| **控制器只吃关节** | ZMotion 缓冲里写的是各轴 `DPOS/MPOS`（枢轴 + 旋转轴），不是笛卡尔插补器。 |
| **闭环显示** | ReadAxes 在 `trailSpace=tcp` 时用与下发相同的运动学把 MPOS 正解为刀尖，便于对比「意图 vs 实测」。 |

**不在本文范围**：机械手 `Connframe`、多机协同、CAM 后置；`interpMode=line/spaceArc` 的 `MoveAbsSp` + `SetForceSpeed` 见 TCP 速度专文。

---

## 2. 坐标与运动学约定

实现：`PlatformFoundation/native/PlatformZMotion/TcpOffsetKinematics.{h,cpp}`（MotionOperator / Monitor / Studio 共用一套公式）。

### 2.1 关节含义

- **轴 0–2（MPOS）**：**回转中心（枢轴）**在机床直角系下的 X/Y/Z（mm），**不是刀尖**。
- **轴 `rotAxis`（常为 3）**：绕 `rotAbout`（常为 `'Z'`）的安装角 R（度）。
- **`toolOffsetJson` / `motion.toolOffsetJson`**：R=0 时，刀尖相对枢轴在**随 R 旋转的局部系**下的 `[dx,dy,dz]`（mm）。

### 2.2 正逆解

```
正运动：  P_tcp = P_pivot + R_rotAbout(θ) · offset_local
逆运动：  P_pivot_xyz = P_tcp − R_rotAbout(θ) · offset_local ，θ 取路点给定/插补的 R
```

- `TcpDistance(a,b)`：对两关节姿态分别 `ForwardTcp` 后求刀尖欧氏距离（计速、密点步长用）。
- `InverseLinear`：给定 TCP 目标与 θ，只解枢轴 XYZ；其余轴由路点插补逻辑填充。

### 2.3 配置必须一致

以下路径须使用**相同**的 `toolOffsetJson`、`rotAxis`、`rotAbout`：

- `Traj.TcpSpeed4Axis` 逆解  
- `DispatchPath*` 的 `useTcpPathLength` / PVT 计速  
- `Motion.ReadAxes` 的 `trailSpace=tcp`  

来源：Flow 全局、`appsettings.json`、Monitor 共享内存头（`link=monitor` 时）。

---

## 3. 端到端数据流

```mermaid
flowchart TB
  subgraph Traj["轨迹算子（关节路点列）"]
    A["Traj.Arc3Point / 折线 / CSV …"]
    B["Traj.OutwardNormalAxis（可选）"]
    C["Traj.TcpSpeed4Axis\ninputMode=tcp, stepMm"]
  end
  subgraph Joint["关节空间点列 pointsJson"]
    J["每行 4 轴：枢轴 XYZ + R\n（已由 TCP 逆解 + 密点）"]
  end
  subgraph Dispatch["Motion.DispatchPathBuffer"]
    D["interpMode=pvt\nspeed, useTcpPathLength\nspeedAxisCount, pvtTickMs"]
  end
  subgraph Plan["PlatformZMotion"]
    P["BuildPvtAbsSegments\nT_plan, ticks, 段末速"]
    Q["DispatchPvtAbsSegments\nMultiMovePvtAbs 分批"]
  end
  subgraph Card["ZMotion"]
    Z["四轴 PVT-Abs 缓冲执行"]
  end
  subgraph Show["Motion.ReadAxes"]
    R["MPOS 采样"]
    F["ForwardTcp → 刀尖轨迹/速度"]
  end
  A --> B --> C --> J --> D --> P --> Q --> Z --> R --> F
```

**执行路径**：

- `link=simulator|ethernet|…`：`MotionBoard` → `DispatchPvtAbsPath`（本进程 `zauxdll`）。
- `link=monitor`：`MonitorLink` →共享内存→ `PlatformMonitor` → 同一套 `BuildPvtAbsSegments` / `DispatchPvtAbsSegments`。

---

## 4. 阶段 A：TCP 轨迹如何「生成」

### 4.1 推荐做法：在刀尖空间定义再逆解

**算子**：`Traj.TcpSpeed4Axis`（`TrajOperators.cpp`）

| 参数 | 作用 |
|------|------|
| `inputMode=tcp` | 路点 0–2 解释为**刀尖** X/Y/Z；`rotAxis` 为 R。 |
| `inputMode=joint`（默认） | 0–2 为枢轴；刀尖仅用于 `TcpDistance` 密点。 |
| `stepMm` | 相邻路点间按**刀尖弦长**插密（`AppendTcpDensifiedSegment`）。 |

**密点算法（每段 ja→jb）**：

1. `WaypointTcp`：得到两端刀尖 `(tx,ty,tz)` 与 `th0/th1`（TCP 模式直接读 0–2；关节模式 `ForwardTcp`）。
2. 在刀尖空间线性插值 `(tx,ty,tz)`，`th` 最短角插值 `LerpAngleDeg`。
3. 每个采样点 `InverseLinear` → 枢轴 XYZ，非 0/1/2/`rotAxis` 轴在关节空间线性插值（`JointAlongTcpSegment`）。

输出：**关节坐标点列**（折线逼近 TCP 路径；步长越小越接近真实弧/曲线）。

### 4.2 `Traj.Arc3Point` 的语义（易混）

- 在**指定平面**（如 XY）对 **p1、p2、p3 的平面坐标** 做三点圆弧采样（`stepAngleDeg`）。
- 输出点写在**同一套标量**里：若 p1 写的是枢轴坐标，则得到的是**枢轴平面圆弧**，不是刀尖圆弧。
- **若要刀尖半径 10 的半圆**：应让三点落在**刀尖空间**（或先用 TCP 几何算好刀尖折线），再经 **`TcpSpeed4Axis` + `inputMode=tcp`** 逆解；不应默认「Arc3Point 输出 = 刀尖弧」。

### 4.3 `Traj.OutwardNormalAxis`（可选）

- 根据折线在平面内切向，给 `normalAxis`（常为 3）赋**朝外的法向角**（度数），用于摆头/第四轴跟法向。
- 在**当前点列所在空间**的 XY 切向计算；若前面是枢轴弧而目标是 TCP 弧，应先统一到 TCP 链再算法向。

### 4.4 典型样例链（`test.flow.json`）

```
Connect → Arc3Point → OutwardNormalAxis → TcpSpeed4Axis(tcp, stepMm=1)
       → DispatchPathBuffer(pvt, speed=10, useTcpPathLength, speedAxisCount=3)
       → ReadAxes(trailSpace=tcp)
```

工艺意图：密点 + TCP 计速 + PVT + 刀尖轨迹显示。若 Arc 三点按枢轴填写而 `inputMode=tcp`，则几何语义错误——见 §7。

---

## 5. 阶段 B：TCP 计速与关节段时长（PVT 规划）

**入口**：`BuildPvtAbsSegments`（`PvtTrajectoryPlan.cpp`）  
**触发**：`DispatchPvtAbsPath` ← `MotionBoard` / `MonitorExecuteDispatchMapping`（`useTcpPathLength=true` 时传入 TCP 偏置）。

### 5.1 段时长 `T_plan`（连续）

对每个关节路点段 `from → to`：

| `useTcpPathLength` | 路径长 | 时间 |
|--------------------|--------|------|
| **true** | `L_tcp = TcpDistance(from,to)`（刀尖弦长） | `T_plan = L_tcp / V_cmd` |
| false | 关节合成距离 / `speedAxisCount` | `T_plan = L_joint / V_cmd` |

**TCP 模式下 XYZ 枢轴增量**（用于段速分轴）：

- `ForwardTcp(to)` 得目标刀尖；
- `InverseLinear(from, tx, ty, tz, θ_to)` 得本段应走的枢轴 Δ（与正运动互逆，避免用裸 `to[0]-from[0]` 当平移量）。

`V_cmd` = 算子 `speed`（mm/s 刀尖线速度目标）。`speedAxisCount=3` 时仅前 3 轴参与关节模式距离；**TCP 计速始终用刀尖距离**。

### 5.2 量化：`ticks` 与 `T_act`

```
remainderMs += T_plan × 1000
ticks = max(1, floor(remainderMs / pvtTickMs))   // 段间传递余量，避免密弧 round 系统性偏慢
remainderMs -= ticks × pvtTickMs
T_act = ticks × pvtTickMs
```

- `pvtTickMs` 应对齐控制器 **SERVO_PERIOD**（常见 1 ms = 1 tick）；当前为**用户参数**，未自动读取卡参数。
- 手册未规定 ticks 上下限；类型为 `uint32`。单次 API 包长限制见错误码 **30006**（与 `iMoveLen`、轴数相关）。

### 5.3 段末 PvT 速度（`pSpeedlist`）

控制器语义：`ZAux_Direct_MultiMovePvtAbs` 每段给出 **绝对位置、ticks、段末轴速度**；段内由卡根据前后段末速度自动加减速。

当前实现（两遍）：

1. 第一遍：为每段算 `ticks` 与 `absPos`（路点关节角）。
2. 第二遍：**段末速度**  
   - 非末段：用**下一段**关节 Δ（TCP 时 XYZ 用逆解 Δ）/ **下一段 `T_act`**，**带符号**（lookahead）；  
   - 末段：本段 Δ / 本段 `T_act`。

**注意**：段末速度影响段内曲线形状，不只是「标称均速」；路点位置不变，但刀尖在段间的实际轨迹仍受 PvT 平滑影响（见 §7）。

### 5.4 旋转轴展开

`unwrapRotAxis=true` 时，下发前按当前 MPOS 对旋转轴路点做 **±180° 展开**（`RebaseRotaryAxisNearMpos`），减少 PVT 走长路径。

---

## 6. 阶段 C：PVT 下发策略

**实现**：`PvtDispatch.cpp` → `ZMotionBridge::MultiMovePvtAbs`。

| 策略 | 说明 |
|------|------|
| **分批** | `EffectivePvtBatchSize`：单轴每批最多 25 段；多轴 `≈ max(1, 25/axisCount)`，避免 **rc=30006**。 |
| **缓冲** | 批与批之间 `WaitBufferSpace`；`DispatchPathBuffer` 可走缓冲追加。 |
| **Merge** | 下发前 `PrepareAxesForPvtAbs`（Base + SetMerge）；结束后 `RestoreMergeForBufferedSp`。 |
| **示波** | `triggerBeforeQueue` 可 `ZAux_Trigger`。 |
| **完成** | `waitComplete` 时等待 idle；超时与 cancel 见算子返回码。 |
| **rotSeparateSp** | **PVT 下无效**（日志提示）；四轴同批 PVT。 |

**与 line/SP 差异**：

| 项目 | line / `MoveAbsSp` | PVT |
|------|-------------------|-----|
| 段速 | `SetForceSpeed`（合成） | 各轴 `pSpeedlist` + `ticks` |
| 轨迹 | 控制器直线/空间弧插补 | 关节折线 + PvT 段内平滑 |
| TCP 速度 | 段级 FORCE_SPEED 与 T 对齐 | 依赖密点 + TCP 计速 + tick 量化 |

---

## 7. 阶段 D：正解回 TCP（观测）

**算子**：`Motion.ReadAxes`（`trailSpace=tcp`）

1. 按 `positionSource`（推荐 **mpos**）读各轴位置/速度。
2. `TcpOffsetKinematics4.ForwardTcp` → 刀尖 `(tx,ty,tz)` 写入轨迹缓存。
3. 刀尖速度：对刀尖位置差分 / `tcpSpeedWindowMs` 滑动窗，或全程路程÷时间（UI 与 `TcpOffsetKinematics4.cs` 一致）。

**校验原则**：与下发共用同一套 `ForwardTcp` / `toolOffsetJson` / `rotAxis` / `rotAbout` 时，**刀尖轨迹形状**应与密点 TCP 折线接近；**瞬时/平均刀尖速度**受 PVT、量化、采样间隔影响，可低于 `speed`。

---

## 8. 已知问题与风险

### 8.1 几何语义

| 问题 | 影响 |
|------|------|
| **Arc3Point 在枢轴空间采样 + TcpSpeed `inputMode=tcp`** | 把枢轴坐标当刀尖逆解，TCP 弧半径/形状错误。 |
| **TCP 密点是弦线** | 弧半径偏小、弧长偏短；`stepMm` 越大偏差越大。 |
| **非零 `toolOffsetJson` 且 R 变化** | 枢轴圆弧 ≠ 刀尖圆弧（刀尖半径含偏置旋转项）。 |

### 8.2 运动学与计速

| 问题 | 影响 |
|------|------|
| **PVT 走关节折线 + 段内平滑** | 刀尖路径不是解析圆弧；拐角处刀尖速度低于 `speed`。 |
| **`L_tcp` 用弦长** | `T_plan` 偏短 → ticks 偏少或段末速偏高。 |
| **`ticks≥1` + 段数过多** | 密弧（如 `stepAngleDeg=0.1` 且未再抽稀）每点至少 1 tick → 总时长≈**路点数×tickMs**；表现为**极慢**。规划侧已 **CoalescePvtSegmentWork** 合并后再分配 ticks；下发日志见 `sumPlanMs` / `sumActMs` / `act/plan`（应≈1.0，若 `WARN_SEG_GT_TICKS` 多为未重编 Monitor）。 |
| **逐段 round（已弃用）** | 旧逻辑可导致约 **0.87×** 名义速；现用 `DistributePvtTicks` 按 ΣT_plan 分配总 ticks。 |
| **`pvtTickMs` ≠ 真实 SERVO_PERIOD** | 时间与速度规划整体偏移。 |
| **PvT 段末速为标量分轴近似** | 未从 TCP 螺旋线速度分解到关节；高速或大 R 时刀尖速度不均匀。 |

### 8.3 工程与运维

| 问题 | 影响 |
|------|------|
| **30006 / buffer** | 段数过多需分批；批间等待不当可能欠载或停顿。 |
| **FastDec/Decel 未设** | 手册：PT/PVT 异常停可能依赖快减；工艺需 `SetAxisParams`。 |
| **globals 命名** | `ToolOffsetJson` vs `toolOffsetJson` 可能读不到；建议 camelCase 与 appsettings 一致。 |
| **测量** | `refreshMs=100` 对弯道的弦向速度偏小；看 session 均速比单窗稳。 |

---

## 9. 后续计划（建议优先级）

### P0 — 语义与文档对齐

- [ ] 在 Studio 提示/`Arc3Point` 文档中标明：**输出空间 = 输入 p1/p2/p3 的空间**；TCP 圆弧必须 `TcpSpeed4Axis` + `inputMode=tcp`。
- [ ] 提供标准样例：`tcp-arc-semicircle.flow.json`（三点刀尖坐标 + offset 说明）。

### P1 — 规划与卡参数一致

- [ ] 连接后读取 `SERVO_PERIOD`（或 ZBasic 等价）填充 `pvtTickMs`，减少手工误差。
- [x] PVT 规划日志输出 `inPts`、`sumPlanMs`、`sumActMs`、`act/plan`、`tgtTicks`（`logCommands`≠0）。
- [ ] 前几段 `PVT seg … ticks/T/absPos` 与刀尖实测对标。

### P2 — 轨迹质量

- [ ] **弧长计速**：`L_tcp` 可选弧长估算（平面弧解析 / 细分累加），减小 chord 偏快。
- [ ] **TCP 段末速**：由刀尖切向 `v_cmd` 反算关节速度（至少 XYZ），替代纯 Δ/t。
- [ ] **Arc3Point 模式**：`outputSpace=tcp|joint` 或在 TCP 模式下输出刀尖再批量逆解。

### P3 — 模式选型指南

- [ ] 文档/算子提示：追求刀尖匀速且轨迹光滑时，对比 **密点 PVT** vs **line + useTcpPathLength + SetForceSpeed**（见 TCP 速度专文）。
- [ ] 评估极密点 + 较大 `pvtTickMs` 分段合并，降低 tick 量化与 30006 压力。

### P4 — 测试

- [x] 单元测试：`PlatformZMotion/tests/PvtTrajectoryPlanTest`（`run_pvt_plan_test.ps1` 或 VS 生成 `PvtTrajectoryPlanTest`）。
- [ ] 回归：`test.flow.json` 刀尖半径、全程均速、与 `trailSpace=tcp` 轨迹重合度。

---

## 10. 关键源码索引

| 模块 | 路径 |
|------|------|
| TCP 运动学 | `PlatformFoundation/native/PlatformZMotion/TcpOffsetKinematics.*` |
| TCP 密点 / 逆解 | `MotionFlow/native/MotionOperatorNative/TrajOperators.cpp` |
| PVT 规划 | `PlatformFoundation/native/PlatformZMotion/PvtTrajectoryPlan.*` |
| PVT 下发 | `PlatformFoundation/native/PlatformZMotion/PvtDispatch.*` |
| Board 下发 | `MotionFlow/native/MotionOperatorNative/MotionBoard.cpp` |
| Monitor 下发 | `PlatformFoundation/native/PlatformMonitor/MonitorDispatchPath.cpp` |
| 刀尖显示 | `MotionFlow/src/MotionFlow.Studio/Services/ReadAxesLiveTelemetry.cs` |
| 参数提示 | `MotionOperatorCatalog.json`（`description` / `choices`） |

---

## 11. 修订记录

| 日期 | 说明 |
|------|------|
| 2026-12-18 | 初版：TCP→关节→PVT→正解全链路；含 tick 量化、lookahead 段末速、已知问题与计划。 |