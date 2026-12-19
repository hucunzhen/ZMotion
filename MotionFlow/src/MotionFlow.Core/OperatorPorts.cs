using System.Text.Json.Serialization;

namespace MotionFlow.Core;

/// <summary>算子端口元数据（UI + 连线），来自 catalog JSON 的 ports。</summary>
public sealed class OperatorPortDef
{
    [JsonPropertyName("name")]
    public string Name { get; set; } = "";

    [JsonPropertyName("displayName")]
    public string DisplayName { get; set; } = "";

    [JsonPropertyName("direction")]
    public string DirectionRaw { get; set; } = "in";

    [JsonPropertyName("kind")]
    public string KindRaw { get; set; } = "exec";

    [JsonIgnore]
    public PortDirection Direction =>
        string.Equals(DirectionRaw, "out", StringComparison.OrdinalIgnoreCase)
        || string.Equals(DirectionRaw, "output", StringComparison.OrdinalIgnoreCase)
            ? PortDirection.Output
            : PortDirection.Input;

    [JsonIgnore]
    public PortKind Kind =>
        string.Equals(KindRaw, "data", StringComparison.OrdinalIgnoreCase)
            ? PortKind.Data
            : PortKind.Exec;
}

public enum PortDirection { Input, Output }

public enum PortKind
{
    Exec,
    Data
}

public static class OperatorPorts
{
    public static IReadOnlyList<OperatorPortDef> For(string operatorType)
    {
        if (OperatorCatalog.TryGet(operatorType, out var def) && def?.Ports is { Count: > 0 })
            return def.Ports;
        return DefaultExecPorts();
    }

    public static IReadOnlyList<OperatorPortDef> DefaultExecPorts() =>
    [
        new() { Name = "execIn", DisplayName = "执行入", DirectionRaw = "in", KindRaw = "exec" },
        new() { Name = "execOut", DisplayName = "执行出", DirectionRaw = "out", KindRaw = "exec" }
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
