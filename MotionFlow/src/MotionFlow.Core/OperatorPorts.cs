namespace MotionFlow.Core;

/// <summary>算子端口元数据（UI + 连线），非算子实现。</summary>
public sealed class OperatorPortDef
{
    public string Name { get; init; } = "";
    public string DisplayName { get; init; } = "";
    public PortDirection Direction { get; init; }
    public PortKind Kind { get; init; }
}

public enum PortDirection { Input, Output }

public enum PortKind
{
    Exec,
    Data
}

public static class OperatorPorts
{
    private static readonly Dictionary<string, IReadOnlyList<OperatorPortDef>> ByType = new()
    {
        ["Motion.Simulator.Start"] = DefaultExecPorts(),
        ["Motion.Simulator.Stop"] = DefaultExecPorts(),
        ["Motion.Connect"] =
        [
            new() { Name = "execIn", DisplayName = "执行入", Direction = PortDirection.Input, Kind = PortKind.Exec },
            new() { Name = "execOut", DisplayName = "执行出", Direction = PortDirection.Output, Kind = PortKind.Exec },
            new() { Name = "session", DisplayName = "会话", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.Disconnect"] = DefaultExecPorts(),
        ["Motion.SetAxisParams"] = DefaultExecPorts(),
        ["Motion.SetSpeed"] = DefaultExecPorts(),
        ["Motion.DispatchPathSync"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Input, Kind = PortKind.Data },
            new() { Name = "result", DisplayName = "结果", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.DispatchPath"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Input, Kind = PortKind.Data },
            new() { Name = "result", DisplayName = "结果", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.DispatchPathBuffer"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Input, Kind = PortKind.Data },
            new() { Name = "result", DisplayName = "结果", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.ReadAxes"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "stopInBit", DisplayName = "停止IN", Direction = PortDirection.Input, Kind = PortKind.Data },
            new() { Name = "axisDataJson", DisplayName = "轴数据", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.ReadDigitalIn"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "bitsJson", DisplayName = "DI", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.ReadLimits"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "limitsJson", DisplayName = "限位", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Motion.SetLimits"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "limitsJson", DisplayName = "限位", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Data.LoadPoints"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Data.TransformPoints"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Flow.SetVariable"] =
        [
            .. DefaultExecPorts(),
            new() { Name = "value", DisplayName = "值", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Flow.Branch"] =
        [
            new() { Name = "execIn", DisplayName = "执行入", Direction = PortDirection.Input, Kind = PortKind.Exec },
            new() { Name = "execOutTrue", DisplayName = "真", Direction = PortDirection.Output, Kind = PortKind.Exec },
            new() { Name = "execOutFalse", DisplayName = "假", Direction = PortDirection.Output, Kind = PortKind.Exec },
            new() { Name = "branch", DisplayName = "分支", Direction = PortDirection.Output, Kind = PortKind.Data }
        ],
        ["Traj.Line"] = TrajOutOnly(),
        ["Traj.PolylineDensify"] = TrajInOut(),
        ["Traj.Rectangle"] = TrajOutOnly(),
        ["Traj.Circle"] = TrajOutOnly(),
        ["Traj.Arc3Point"] = TrajOutOnly(),
        ["Traj.Spline"] = TrajInOut(),
        ["Traj.BlendCorner"] = TrajInOut(),
        ["Traj.Resample"] = TrajInOut(),
        ["Traj.Rotate"] = TrajInOut(),
        ["Traj.Scale"] = TrajInOut(),
        ["Traj.Reverse"] = TrajInOut(),
        ["Traj.Concatenate"] = TrajOutOnly(),
        ["Traj.Spiral"] = TrajOutOnly(),
        ["Traj.Helix"] = TrajOutOnly(),
        ["Traj.OutwardNormalAxis"] = TrajInOut(),
        ["Traj.TcpSpeed4Axis"] = TrajInOut(),
        ["Traj.Zigzag"] = TrajOutOnly(),
        ["Traj.PathMetrics"] = TrajMetricsPorts(),
        ["Traj.FromCsv"] = TrajOutOnly()
    };

    public static IReadOnlyList<OperatorPortDef> For(string operatorType)
        => ByType.TryGetValue(operatorType, out var ports) ? ports : DefaultExecPorts();

    public static IReadOnlyList<OperatorPortDef> DefaultExecPorts() =>
    [
        new() { Name = "execIn", DisplayName = "执行入", Direction = PortDirection.Input, Kind = PortKind.Exec },
        new() { Name = "execOut", DisplayName = "执行出", Direction = PortDirection.Output, Kind = PortKind.Exec }
    ];

    private static IReadOnlyList<OperatorPortDef> TrajOutOnly() =>
    [
        .. DefaultExecPorts(),
        new() { Name = "pointsJson", DisplayName = "点列", Direction = PortDirection.Output, Kind = PortKind.Data }
    ];

    private static IReadOnlyList<OperatorPortDef> TrajInOut() =>
    [
        .. DefaultExecPorts(),
        new() { Name = "pointsIn", DisplayName = "点列入", Direction = PortDirection.Input, Kind = PortKind.Data },
        new() { Name = "pointsJson", DisplayName = "点列出", Direction = PortDirection.Output, Kind = PortKind.Data }
    ];

    private static IReadOnlyList<OperatorPortDef> TrajMetricsPorts() =>
    [
        .. DefaultExecPorts(),
        new() { Name = "pointsIn", DisplayName = "点列入", Direction = PortDirection.Input, Kind = PortKind.Data },
        new() { Name = "metricsJson", DisplayName = "度量", Direction = PortDirection.Output, Kind = PortKind.Data }
    ];

    public static bool IsExecEdge(FlowEdge edge)
    {
        if (string.Equals(edge.Kind, "data", StringComparison.OrdinalIgnoreCase))
            return false;
        if (string.Equals(edge.Kind, "exec", StringComparison.OrdinalIgnoreCase))
            return true;
        if (string.IsNullOrEmpty(edge.FromPort) && string.IsNullOrEmpty(edge.ToPort))
            return true;
        return edge.FromPort.StartsWith("exec", StringComparison.OrdinalIgnoreCase)
               || edge.ToPort.StartsWith("exec", StringComparison.OrdinalIgnoreCase);
    }
}