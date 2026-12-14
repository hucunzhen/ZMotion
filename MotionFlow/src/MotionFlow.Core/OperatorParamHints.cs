namespace MotionFlow.Core;

/// <summary>算子参数字段说明（属性面板悬停提示）。Catalog 未带 description 时使用。</summary>
public static class OperatorParamHints
{
    private static readonly Dictionary<(string Op, string Name), string> ByOperator = new(StringTupleComparer.Instance)
    {
        [("Motion.Simulator.Start", "mode")] =
            "zsimu：启动 RTSys 目录下的 zsimu.exe。\nrtsys：启动 RTSys.exe 主程序。",
        [("Motion.Connect", "link")] =
            "simulator / rtsys / ethernet：经 zauxdll 网口连 RTSys 或 zsimu（需先启动仿真）。\nlocal：纯内存仿真，不连网口。",
        [("Motion.DispatchPath", "interpMode")] = InterpModeTip,
        [("Motion.DispatchPath", "useTcpPathLength")] = UseTcpPathLengthTip,
        [("Motion.DispatchPath", "speedSpace")] = SpeedSpaceTip,
        [("Motion.DispatchPath", "speed")] =
            "TCP 模式(useTcpPathLength/speedSpace=tcp 或已配 toolOffset)：刀尖线速度。\n关节模式：每段 ZAux_Direct_SetForceSpeed 合成速度。",
        [("Motion.DispatchPath", "rotAbout")] = RotAboutTip,
        [("Motion.DispatchPath", "unwrapRotAxis")] = UnwrapRotAxisTip,
        [("Motion.DispatchPath", "logCommands")] = LogCommandsTip,
        [("Motion.DispatchPathBuffer", "interpMode")] = InterpModeTip,
        [("Motion.DispatchPathBuffer", "useTcpPathLength")] = UseTcpPathLengthTip,
        [("Motion.DispatchPathBuffer", "speedSpace")] = SpeedSpaceTip,
        [("Motion.DispatchPathBuffer", "speed")] =
            "TCP 模式：刀尖线速度，Native 换算 SetForceSpeed；关节模式：speed 即 SetForceSpeed。",
        [("Motion.DispatchPathBuffer", "rotAbout")] = RotAboutTip,
        [("Motion.DispatchPathBuffer", "unwrapRotAxis")] = UnwrapRotAxisTip,
        [("Motion.DispatchPathBuffer", "logCommands")] = LogCommandsTip,
        [("Motion.DispatchPathBuffer", "append")] =
            "false：清空控制器缓冲再写入（首段）。\ntrue：向已有缓冲追加轨迹段。",
        [("Motion.ReadAxes", "positionSource")] =
            "mpos：测量位置 MPOS（反馈，推荐）。\ndpos：指令位置 DPOS。",
        [("Motion.ReadAxes", "trailSpace")] =
            "3D 窗口坐标系恒为关节轴 0–2；本参数保留供后续导出/扩展，当前不改变 3D 显示。",
        [("Motion.ReadAxes", "rotAbout")] = "预留与工具旋转相关扩展；3D 显示当前未使用。",
        [("Motion.ReadAxes", "includeVelocity")] = "true：采样 JSON 包含速度字段（刷新率会变低）。\nfalse：仅位置，轨迹更密。",
        [("Motion.Simulator.Stop", "onlyIfStarted")] = "true：只结束本流程「启动仿真器」拉起的进程。\nfalse：尝试结束探测到的仿真进程。",
        [("Motion.WaitDigitalIn", "match")] = "all：conditionsJson 中全部 DI 满足。\nany：任一满足即继续。",
        [("Motion.WaitEvent", "mode")] = "pulse：等待脉冲边沿。\nlatch：锁存直到 ackLatch。",
        [("Motion.WaitEvent", "ackLatch")] = "mode=latch 时，true 表示收到事件后需应答清除锁存。",
        [("Motion.Stop", "emergency")] = "true：急停；false：减速停止。",
        [("Motion.EnableAxis", "enable")] = "true：伺服使能；false：下使能。",
        [("Traj.TcpSpeed4Axis", "inputMode")] =
            "joint：路点为关节坐标。\ntcp：路点为刀尖 XYZ（含 rotAxis 角度），将反算关节。",
        [("Traj.TcpSpeed4Axis", "rotAbout")] = RotAboutTip,
        [("Traj.Rectangle", "closed")] = "true：首尾闭合矩形；false：开口四段。",
        [("Traj.Rectangle", "clockwise")] = "true：顺时针；false：逆时针。",
        [("Traj.Resample", "includeEndpoints")] = "true：保留首末端点；false：仅内部重采样点。",
        [("Traj.Concatenate", "skipDuplicateJoin")] = "true：拼接时若首尾重合则去掉重复点。",
    };

    private const string InterpModeTip =
        "line：各轴直线段插补。\nspaceArc：正运动 MSpherical 立体圆弧（Helix 等连续点列可三段一组）。";

    private const string UseTcpPathLengthTip =
        "true：算子 speed=刀尖(TCP)速度；每段 FORCE_SPEED=SegmentForceSpeed(speed×L_joint/L_tcp)。\nfalse：speed 直接作为 SetForceSpeed 合成速度。\n未写时：若全局 toolOffsetJson 非 [0,0,0] 则自动按 TCP 换算；也可用 speedSpace=tcp|joint。";

    private const string SpeedSpaceTip =
        "tcp：同 useTcpPathLength=true，speed 为刀尖线速度。\njoint：speed 直接写入 SetForceSpeed（合成/关节口径）。";

    private const string RotAboutTip =
        "工具旋转所绕的 TCP 坐标轴（度单位旋转语义与 Traj.TcpSpeed4Axis 一致）。";

    private const string UnwrapRotAxisTip =
        "true：下发前按当前 MPOS 平移整条轨迹的旋转角，进站走最短圈，段间相对转角不变（Helix 多圈仍保留）。\nfalse：轨迹角度原样 MoveAbs，可能套圈。";

    private const string LogCommandsTip =
        "将每段下发的 zaux 指令写入程序日志（%LocalAppData%\\PlatformFoundation\\logs\\MotionFlow.Studio\\app）。\noff=关；summary=默认（≤32段全打，更长则首末+抽样）；all=更密抽样（≤128段逐段）。";

    public static IReadOnlyList<string> FixedChoices(OperatorParamDef param)
    {
        if (param.Enum is { Count: > 0 })
            return param.Enum;

        var d = param.Default?.Trim();
        if (d is "true" or "false")
            return ["false", "true"];

        return [];
    }

    public static string TooltipText(OperatorDef? op, OperatorParamDef param)
    {
        if (!string.IsNullOrWhiteSpace(param.Description))
            return param.Description.Trim();

        var key = (op?.Type ?? "", param.Name);
        if (ByOperator.TryGetValue(key, out var tip))
            return tip;

        var choices = FixedChoices(param);
        if (choices.Count > 0)
            return $"可选值：{string.Join("、", choices)}";

        var head = string.IsNullOrWhiteSpace(param.DisplayName)
            ? param.Name
            : $"{param.DisplayName}（{param.Name}）";
        if (!string.IsNullOrWhiteSpace(param.Default))
            return $"{head}\n默认：{param.Default}";
        return head;
    }

    private sealed class StringTupleComparer : IEqualityComparer<(string Op, string Name)>
    {
        public static readonly StringTupleComparer Instance = new();

        public bool Equals((string Op, string Name) x, (string Op, string Name) y) =>
            string.Equals(x.Op, y.Op, StringComparison.Ordinal)
            && string.Equals(x.Name, y.Name, StringComparison.OrdinalIgnoreCase);

        public int GetHashCode((string Op, string Name) obj) =>
            HashCode.Combine(
                StringComparer.Ordinal.GetHashCode(obj.Op ?? ""),
                StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Name ?? ""));
    }
}