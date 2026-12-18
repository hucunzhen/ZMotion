namespace MotionFlow.Core;

/// <summary>算子参数字段说明（属性面板悬停提示）。Catalog 未带 description 时使用。</summary>
public static class OperatorParamHints
{
    private static readonly Dictionary<(string Op, string Name), string> ByOperator = new(StringTupleComparer.Instance)
    {
        [("Motion.Simulator.Start", "mode")] =
            "zsimu：启动 RTSys 目录下的 zsimu.exe。\nrtsys：启动 RTSys.exe 主程序。",
        [("Motion.Connect", "link")] =
            "monitor：经 PlatformMonitor 管道（先运行 PlatformMonitor.exe；本流程不 OpenEth）。\n" +
            "simulator / rtsys / ethernet：本进程 zauxdll 网口连 RTSys 或 zsimu（需先启动仿真）。\n" +
            "local：纯内存仿真，不连网口。",
        [("Motion.DispatchPathSync", "interpMode")] = InterpModeTip,
        [("Motion.DispatchPathSync", "useTcpPathLength")] = UseTcpPathLengthTip,
        [("Motion.DispatchPathSync", "speedSpace")] = SpeedSpaceTip,
        [("Motion.DispatchPathSync", "speed")] =
            "单位 mm/s，对应连续段 FORCE_SPEED 目标；轴上加减速为固定设定（SetSpeed 或连接时 SetAccel），全程不变。\n密点轨迹的全程平均刀尖速度可远低于本参数。\nTCP 模式：刀尖线速度；关节模式：合成 FORCE_SPEED。",
        [("Motion.DispatchPathSync", "rotAbout")] = RotAboutTip,
        [("Motion.DispatchPathSync", "unwrapRotAxis")] = UnwrapRotAxisTip,
        [("Motion.DispatchPathSync", "speedAxisCount")] =
            "路径长、段超时与每段 FORCE_SPEED 的 Lplan 只计前 N 轴；0 表示全部插补轴。四轴刀尖限速常用 3（仅 XYZ）。",
        [("Motion.DispatchPathSync", "rotSeparateSp")] = RotSeparateSpTip,
        [("Motion.DispatchPathSync", "logCommands")] = LogCommandsTip,
        [("Motion.DispatchPathSync", "pvtTickMs")] = PvtTickMsTip,
        [("Motion.DispatchPath", "interpMode")] = InterpModeTip,
        [("Motion.DispatchPath", "useTcpPathLength")] = UseTcpPathLengthTip,
        [("Motion.DispatchPath", "speedSpace")] = SpeedSpaceTip,
        [("Motion.DispatchPath", "speed")] =
            "（旧类型名，同轨迹下发·同步）单位 mm/s；TCP 为刀尖线速度，关节为合成 FORCE_SPEED。",
        [("Motion.DispatchPath", "rotAbout")] = RotAboutTip,
        [("Motion.DispatchPath", "unwrapRotAxis")] = UnwrapRotAxisTip,
        [("Motion.DispatchPath", "speedAxisCount")] =
            "含义同轨迹下发·同步。",
        [("Motion.DispatchPath", "rotSeparateSp")] = RotSeparateSpTip,
        [("Motion.DispatchPath", "logCommands")] = LogCommandsTip,
        [("Motion.DispatchPath", "pvtTickMs")] = PvtTickMsTip,
        [("Motion.DispatchPathBuffer", "interpMode")] = InterpModeTip,
        [("Motion.DispatchPathBuffer", "useTcpPathLength")] = UseTcpPathLengthTip,
        [("Motion.DispatchPathBuffer", "speedSpace")] = SpeedSpaceTip,
        [("Motion.DispatchPathBuffer", "speed")] =
            "单位 mm/s；含义同「轨迹下发·同步」。",
        [("Motion.DispatchPathBuffer", "rotAbout")] = RotAboutTip,
        [("Motion.DispatchPathBuffer", "unwrapRotAxis")] = UnwrapRotAxisTip,
        [("Motion.DispatchPathBuffer", "speedAxisCount")] =
            "含义同「轨迹下发·同步」。",
        [("Motion.DispatchPathBuffer", "rotSeparateSp")] = RotSeparateSpTip,
        [("Motion.DispatchPathBuffer", "logCommands")] = LogCommandsTip,
        [("Motion.DispatchPathBuffer", "pvtTickMs")] = PvtTickMsTip,
        [("Motion.DispatchPathBuffer", "append")] =
            "false：清空控制器缓冲再写入（首段）。\ntrue：向已有缓冲追加轨迹段。",
        [("Motion.ReadAxes", "positionSource")] =
            "mpos：测量位置 MPOS（反馈，推荐）。\ndpos：指令位置 DPOS。",
        [("Motion.ReadAxes", "trailSpace")] =
            "3D 窗口坐标系恒为关节轴 0–2；本参数保留供后续导出/扩展，当前不改变 3D 显示。",
        [("Motion.ReadAxes", "rotAbout")] = "预留与工具旋转相关扩展；3D 显示当前未使用。",
        [("Motion.ReadAxes", "includeVelocity")] =
            "true：采样 JSON 含 velocity（线性轴为 mm/s 量级，与 MPOS 用户单位一致）。\nfalse：仅位置，轨迹更密。",
        [("Motion.ReadAxes", "refreshMs")] =
            "后台采样间隔；界面推算 TCP 速度时用同一间隔（Native sync 带回 samplePeriodMs）。过小会加重网口读轴负载。",
        [("Motion.ReadAxes", "tcpSpeedWindowMs")] =
            "刀尖速度显示：在最近约该时长内刀尖位移÷时间，并带 EMA。与 Dispatch 的 speed 目标无关；密路径看「全程均速」更接近实际。",
        [("Motion.MoveAbs", "speed")] = MotionSpeedTip,
        [("Motion.MoveRel", "speed")] = MotionSpeedTip,
        [("Motion.Jog", "speed")] = MotionSpeedTip,
        [("Motion.Home", "speed")] = MotionSpeedTip,
        [("Motion.SetSpeed", "speed")] = MotionSpeedTip,
        [("Motion.SetSpeed", "accel")] = "单位 mm/s²（旋转轴为度/s²）。与 Connect 的 units 脉冲当量配合使用。",
        [("Motion.SetAxisParams", "axis")] = "物理轴号 0 起；四轴机旋转轴多为 3。",
        [("Motion.SetAxisParams", "speed")] =
            "ZAux SetSpeed。线性轴 mm/s；旋转轴 °/s。留空表示不修改。\nDispatch rotSeparateSp 从轴跟动用此上限。",
        [("Motion.SetAxisParams", "accel")] = "ZAux SetAccel；留空不改。线性 mm/s²，旋转 °/s²。",
        [("Motion.SetAxisParams", "decel")] = "ZAux SetDecel；留空不改。",
        [("Motion.SetAxisParams", "units")] =
            "ZAux SetUnits 脉冲当量；留空不改。通常 Connect 已设，勿随意改运行中轴。",
        [("Motion.MoveAbs", "position")] = MotionLinearPosTip,
        [("Motion.MoveRel", "delta")] = MotionLinearPosTip,
        [("Motion.Simulator.Stop", "onlyIfStarted")] = "true：只结束本流程「启动仿真器」拉起的进程。\nfalse：尝试结束探测到的仿真进程。",
        [("Motion.WaitDigitalIn", "match")] = "all：conditionsJson 中全部 DI 满足。\nany：任一满足即继续。",
        [("Motion.WaitEvent", "mode")] = "pulse：等待脉冲边沿。\nlatch：锁存直到 ackLatch。",
        [("Motion.WaitEvent", "ackLatch")] = "mode=latch 时，true 表示收到事件后需应答清除锁存。",
        [("Motion.Stop", "emergency")] = "true：急停；false：减速停止。",
        [("Motion.EnableAxis", "enable")] = "true：伺服使能；false：下使能。",
        [("Traj.TcpSpeed4Axis", "inputMode")] =
            "joint（默认）：路点 0–2 为枢轴 mm，刀尖步长按 ForwardTcp 计距（接 Traj.Arc3Point 等枢轴几何时用此项）。\n" +
            "tcp：路点 0–2 为刀尖 XYZ；枢轴当刀尖逆解会错轨、PVT 极慢（实测可仅 ~0.05 mm/s 而设定 10）。",
        [("Traj.TcpSpeed4Axis", "rotAbout")] = RotAboutTip,
        [("Traj.Rectangle", "closed")] = "true：首尾闭合矩形；false：开口四段。",
        [("Traj.Rectangle", "clockwise")] = "true：顺时针；false：逆时针。",
        [("Traj.Resample", "includeEndpoints")] = "true：保留首末端点；false：仅内部重采样点。",
        [("Traj.Concatenate", "skipDuplicateJoin")] = "true：拼接时若首尾重合则去掉重复点。",
        [("Traj.OutwardNormalAxis", "normalAxis")] = "写入外法向角(度)的轴号（常为 3，与 motion.rotAxis 一致）。",
        [("Traj.OutwardNormalAxis", "normalOffsetDeg")] =
            "在由点列几何算出的法向角上叠加的常数偏置(度)。法向由轴0–1平面内切向逆时针转 90°得到。",
    };

    private const string InterpModeTip =
        "line：各轴直线段插补。\nspaceArc：正运动 MSpherical 立体圆弧（Helix 等连续点列可三段一组）。\n" +
        "pvt：MultiMovePvtAbs 主机规划 PVT 批量下载；全轴同窗，rotSeparateSp 无效。";

    private const string PvtTickMsTip =
        "interpMode=pvt 时控制器 1 tick 的时长（ms），默认 1，应与 SERVO_PERIOD 一致（常见 1000µs→1ms）。\n" +
        "T_plan=L/V 量化为 ticks 后，段末速度按 T_act=ticks×本参数重算。speed/useTcpPathLength/speedAxisCount 与 line 段计速一致。";

    private const string MotionSpeedTip =
        "单位 mm/s（线性平移轴）。旋转轴为度/s。数值直接写入 ZAux SetSpeed/段速，与 MPOS 同为 Connect units 下的用户单位。";

    private const string MotionLinearPosTip = "线性轴为 mm；旋转轴为度。";

    private const string UseTcpPathLengthTip =
        "true：算子 speed=刀尖 TCP 线速度(mm/s)；每段 T=L_tcp/speed、L_eff=TcpSynthesisLengthMm、FORCE_SPEED=L_eff/T（与 ReadAxes 刀尖几何一致，便于往返校验）。\nfalse：speed 为合成 FORCE_SPEED(mm/s)。\n未写时：若 toolOffsetJson 非零则按 TCP 换算；也可用 speedSpace=tcp|joint。";

    private const string SpeedSpaceTip =
        "tcp：speed 为刀尖线速度(mm/s)。\njoint：speed 为合成 FORCE_SPEED(mm/s)。";

    private const string RotAboutTip =
        "旋转轴几何：R 绕哪根机床轴转（四轴 Z 滑台+法兰 R 填 Z）。toolOffsetJson 为 R=0 时刀尖在随 R 转的局部系下相对回转中心的 mm 偏置；MPOS 0–2 为回转中心非刀尖。";

    private const string UnwrapRotAxisTip =
        "true：下发前按当前 MPOS 平移整条轨迹的旋转角，进站走最短圈，段间相对转角不变（Helix 多圈仍保留）。\nfalse：轨迹角度原样 MoveAbs，可能套圈。";

    private const string RotSeparateSpTip =
        "true：interpMode=line 时前 speedAxisCount 轴用段 FORCE_SPEED，其余轴单独 MoveAbs(Sp) 按轴 SetSpeed 跟动（不占 XYZ 合成限速）。\nfalse：全轴共一条 MoveAbs(Sp)（默认，zsimu 小缓冲更省槽位）。\n需 speedAxisCount 小于轴数且大于 0。\ninterpMode=pvt 时本参数无效（四轴同窗 PVT）。";

    private const string LogCommandsTip =
        "将下发过程写入程序日志（%LocalAppData%\\PlatformFoundation\\logs\\…\\app）。\n" +
        "line/spaceArc：每段 MoveAbs(Sp)/MSpherical。\n" +
        "pvt：规划摘要、ZAux_Trigger、MultiMovePvtAbs 分批与各 PVT 段 ticks/pos/axisSpd。\n" +
        "off=关；summary=默认（≤32段全打，更长首末+抽样）；all=更密（≤128段逐段）。";

    /// <summary>下拉项。Value 写入流程；Label 给人看。</summary>
    public readonly record struct ParamChoice(string Value, string Label)
    {
        public override string ToString() => string.IsNullOrEmpty(Label) ? Value : Label;
    }

    /// <summary>
    /// 取值个数固定、靠记忆去填的参数。同名在不同算子含义不同时走 <see cref="ChoicesByOperator"/>。
    /// </summary>
    private static readonly Dictionary<string, ParamChoice[]> ChoicesByName = new(StringComparer.OrdinalIgnoreCase)
    {
        ["link"] =
        [
            C("monitor", "monitor（经 Monitor）"),
            C("simulator", "simulator（仿真器网口）"),
            C("rtsys", "rtsys（RTSys 网口）"),
            C("ethernet", "ethernet（网口）"),
            C("local", "local（内存仿真）")
        ],
        ["interpMode"] =
        [
            C("line", "line（直线）"),
            C("spaceArc", "spaceArc（立体圆弧）"),
            C("pvt", "pvt（PVT）")
        ],
        ["logCommands"] =
        [
            C("off", "off（关）"),
            C("summary", "summary（摘要）"),
            C("all", "all（逐段）")
        ],
        ["positionSource"] =
        [
            C("mpos", "mpos（反馈位置）"),
            C("dpos", "dpos（指令位置）")
        ],
        ["trailSpace"] =
        [
            C("joint", "joint（关节）"),
            C("tcp", "tcp（刀尖）")
        ],
        ["inputMode"] =
        [
            C("joint", "joint（枢轴）"),
            C("tcp", "tcp（刀尖）")
        ],
        ["speedSpace"] =
        [
            C("tcp", "tcp（刀尖速度）"),
            C("joint", "joint（合成速度）")
        ],
        ["plane"] =
        [
            C("XY", "XY"),
            C("YZ", "YZ"),
            C("ZX", "ZX"),
            C("XZ", "XZ")
        ],
        ["rotAbout"] =
        [
            C("X", "X"),
            C("Y", "Y"),
            C("Z", "Z")
        ],
        ["match"] =
        [
            C("all", "all（全部满足）"),
            C("any", "any（任一满足）")
        ],
        ["op"] =
        [
            C("eq", "eq（等于）"),
            C("ne", "ne（不等于）"),
            C("gt", "gt（大于）"),
            C("lt", "lt（小于）"),
            C("ge", "ge（大于等于）"),
            C("le", "le（小于等于）")
        ],
        ["direction"] =
        [
            C("1", "1（正向）"),
            C("-1", "-1（反向）")
        ],
        ["expected"] =
        [
            C("0", "0（低）"),
            C("1", "1（高）")
        ],
        ["stopInExpected"] =
        [
            C("0", "0（低）"),
            C("1", "1（高）")
        ],
        ["level"] =
        [
            C("debug", "debug"),
            C("info", "info"),
            C("warn", "warn"),
            C("error", "error")
        ],
        ["delimiter"] =
        [
            C(",", "逗号 ,"),
            C(";", "分号 ;"),
            C("\t", "Tab"),
            C("|", "竖线 |")
        ],
        ["waitComplete"] =
        [
            C("", "自动（随追加开关）"),
            C("true", "true（等到完成）"),
            C("false", "false（下发后返回）")
        ]
    };

    private static readonly Dictionary<(string Op, string Name), ParamChoice[]> ChoicesByOperator = new(StringTupleComparer.Instance)
    {
        [("Motion.Simulator.Start", "mode")] =
        [
            C("zsimu", "zsimu"),
            C("rtsys", "rtsys")
        ],
        [("Traj.Line", "mode")] =
        [
            C("spacing", "spacing（按步长）"),
            C("count", "count（按点数）")
        ],
        [("Motion.WaitEvent", "mode")] =
        [
            C("pulse", "pulse（脉冲）"),
            C("latch", "latch（锁存）")
        ],
        [("Motion.WriteDigitalOut", "value")] =
        [
            C("0", "0（低）"),
            C("1", "1（高）")
        ]
    };

    private static ParamChoice C(string value, string label) => new(value, label);

    public static IReadOnlyList<ParamChoice> FixedChoices(OperatorDef? op, OperatorParamDef param)
    {
        if (param.Enum is { Count: > 0 })
            return param.Enum.Select(v => new ParamChoice(v, v)).ToArray();

        var key = (op?.Type ?? "", param.Name);
        if (ChoicesByOperator.TryGetValue(key, out var byOp))
            return byOp;
        if (ChoicesByName.TryGetValue(param.Name, out var byName))
            return byName;

        var d = param.Default?.Trim();
        if (d is "true" or "false")
            return [C("false", "false"), C("true", "true")];

        return [];
    }

    public static string TooltipText(OperatorDef? op, OperatorParamDef param)
    {
        if (!string.IsNullOrWhiteSpace(param.Description))
            return param.Description.Trim();

        var key = (op?.Type ?? "", param.Name);
        if (ByOperator.TryGetValue(key, out var tip))
            return tip;

        var choices = FixedChoices(op, param);
        if (choices.Count > 0)
            return $"可选值：{string.Join("、", choices.Select(c => c.Label))}";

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