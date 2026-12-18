# speed 与实测速度校验流程

在 **MotionFlow Studio** 里新建流程，从左侧算子面板 **拖到画布** 即可搭建（也可直接打开同目录下的 `.flow.json` 样例）。

---

## A. 关节 MSPEED（对比 `speed` 与轴 MSPEED）

### 拖入算子（4 个）

| 画布顺序 | 算子类型 | 说明 |
|----------|----------|------|
| 1 | **连接控制器** `Motion.Connect` | 链 monitor 时 `link` 留空即用 appsettings |
| 2 | **读轴状态** `Motion.ReadAxes` | 与 Connect 并行分支 |
| 3 | **路径 Buffer 下发** `Motion.DispatchPathBuffer` | 主运动 |
| 4 | **断开连接** `Motion.Disconnect` | Dispatch 与 ReadAxes 两路都接到 Disconnect |

### 执行连线

```
Connect ──exec──► DispatchPathBuffer ──exec──► Disconnect
    │
    └──exec──► ReadAxes ──exec──► Disconnect
```

（只连 **执行线**；本用例不需要 Traj 数据口。）

### 属性（选中节点后在右侧改）

**连接控制器**

| 参数 | 值 |
|------|-----|
| link | 空（monitor）或按需 |
| timeoutMs | 3000 |

**读轴状态**

| 参数 | 值 |
|------|-----|
| axisCount | 4 |
| positionSource | mpos |
| includeVelocity | true |
| refreshMs | 20 |
| maxMonitorMs | 120000 |

**路径 Buffer 下发**

| 参数 | 值 |
|------|-----|
| axisCount | 4 |
| speed | **500**（测试时改 100 / 500 / 1000） |
| speedSpace | joint |
| useTcpPathLength | false |
| speedAxisCount | 4 |
| interpMode | line |
| pointsJson | `[[0,0,0,0],[150,0,0,0]]` |
| waitComplete | true |
| logCommands | 1 |

**目的**：`speed`（关节合成 → `SetForceSpeed`）应接近巡航段 **MSPEED**（ReadAxes 采样）。

### 怎么测

1. **PlatformMonitor** 已运行（monitor 模式）。
2. 多次运行，只改 **路径 Buffer 下发** 的 `speed`。
3. 运行中点开 **读轴状态** 的实时页：看 **轴 0 MSPEED** 巡航峰值。
4. Flow 日志：`SetForceSpeed(0,…)` ≈ `speed`。
5. Monitor 日志：无 `readback mismatch`（见 [tcp-speed-setforce-and-measurement.md](../docs/tcp-speed-setforce-and-measurement.md) §8）。

**期望**：150mm 单直线、低密度点下，巡航 MSPEED ≈ `speed`；`speed` 成比例缩放时峰值 MSPEED 大致同比例（加减速、密点除外）。

样例文件：`test-speed-vs-joint-mspeed.flow.json`

---

## B. 刀尖 TCP（对比刀尖 `speed` 与 ReadAxes 刀尖速度）

### 多拖 1 个 Traj 算子

在 **连接控制器** 与 **路径 Buffer 下发** 之间增加：

| 算子 | 类型 |
|------|------|
| 四轴刀尖定速轨迹（或你产线用的 Tcp 轨迹算子） | `Traj.TcpSpeed4Axis` |

### 连线

```
Connect ──exec──► TcpSpeed4Axis ──exec──► DispatchPathBuffer ──exec──► Disconnect
                    │ pointsJson ────────────────► pointsJson
Connect ──exec──► ReadAxes ──exec──► Disconnect
```

**数据口**：Traj 的 `pointsJson` → Dispatch 的 `pointsJson`（必须连，否则轨迹为空）。

### 关键属性

**Traj**：`stepMm`、`toolOffsetJson`、`rotAxis`、`rotAbout` 与产线一致；示例点 `[[0,0,0,0],[80,0,0,0]]`。

**路径 Buffer 下发**

| 参数 | 值 |
|------|-----|
| useTcpPathLength | true |
| speed | 刀尖 mm/s（反复改此值测试） |
| toolOffsetJson / rotAxis / rotAbout | 与 Traj 相同 |
| logCommands | 1 |

**读轴状态**：`tcpSpeedWindowMs` 如 400；看界面 **刀尖 TCP 速度 / 全程均速**（与 MSPEED 口径不同）。

样例文件：`test-speed-vs-tcp-mspeed.flow.json`

---

## 常见调整

- 只测平移：关节用例保持两点直线；TCP 用例可只用平移段点列。

## 失败：`PMON_Client_DispatchPath rc=30`

表示 **PlatformMonitor 运动独占租约** 与当前 Flow 客户端不一致（未先连上并占住独占，或独占在别的进程上）。

1. 确认 **执行线**：`连接控制器` **必须先于** `路径 Buffer 下发`（不能只有 ReadAxes 连着 Connect）。
2. 流程末尾保留 **断开连接**，再重跑；或先手动跑一次 Disconnect。
3. 打开 **PlatformMonitor 监视器** → **强制释放独占** → Studio 再 **连接控制器** → 下发。
4. 快照里若已有 `exclusiveHolder`（其它 HMI/第二套 Studio），需先释放再连。

（更新 `MotionOperatorNative.dll` 后，下发前会自动再申请/刷新租约，并附带中文提示。）

## 失败：`PMON_Client_DispatchPath rc=16`

**含义**：PlatformMonitor 已下发运动，但在 **等待本段/整段轴 idle** 时超时（你这次约 **15 s**，常对应 Monitor 里段等待的下限）。

**优先排查**

1. **监视器里轴是否在动**：MPOS 有变化吗？若不动 → 使能、急停、告警、限位、未连上卡/仿真。
2. **首点是否过远**：当前 MPOS 与 `pointsJson` 第一点差很大时，先把第一点设成当前附近或加回零。
3. **刀尖/TCP 螺旋**：`多轴点位运动`（`DispatchPath`）是 **逐段同步等待**；点很密、段速很慢时可能超时。测速推荐 **`路径 Buffer 下发`** + `waitComplete=true`（样例 `test-speed-vs-joint-mspeed.flow.json`）。
4. Flow / Monitor 日志：`segment wait timeout`、`wait axes idle timeout`、是否有 `move failed`（rc=15）。

若监视器里 **已显示 idle** 仍 rc=16：旧版 Monitor 用 `GetIfIdle` 等待，与界面用的 **IDLE 参数** 不一致；请重编 **PlatformMonitor.exe**（`WaitAxesIdle` 已与快照逻辑对齐）。
- 对齐产线螺旋：换与你现场相同的 Traj + `toolOffsetJson`。
- 采样更密：ReadAxes `refreshMs=10`（注意 Monitor 负载）。