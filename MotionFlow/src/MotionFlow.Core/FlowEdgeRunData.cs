using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>最近一次 Native 运行后，数据连线上游端口的输出快照。</summary>
public sealed class FlowWireSnapshot
{
    public string? TextValue { get; init; }
    public string? PointRef { get; init; }
}

public static class FlowEdgeRunData
{
    public static string EdgeKey(FlowEdge edge)
        => $"{edge.From}\0{edge.To}\0{edge.FromPort}\0{edge.ToPort}";

    public static Dictionary<string, FlowWireSnapshot> ParseWireSnapshots(string? reportJson)
    {
        var map = new Dictionary<string, FlowWireSnapshot>(StringComparer.Ordinal);
        if (string.IsNullOrWhiteSpace(reportJson))
            return map;

        try
        {
            using var doc = JsonDocument.Parse(reportJson);
            if (!doc.RootElement.TryGetProperty("dataWires", out var wires)
                || wires.ValueKind != JsonValueKind.Array)
                return map;

            foreach (var w in wires.EnumerateArray())
            {
                var from = w.TryGetProperty("from", out var f) ? f.GetString() ?? "" : "";
                var to = w.TryGetProperty("to", out var t) ? t.GetString() ?? "" : "";
                var fromPort = w.TryGetProperty("fromPort", out var fp) ? fp.GetString() ?? "" : "";
                var toPort = w.TryGetProperty("toPort", out var tp) ? tp.GetString() ?? "" : "";
                var pointRef = w.TryGetProperty("pointRef", out var pr) ? pr.GetString() : null;
                var value = w.TryGetProperty("value", out var v) ? v.GetString() : null;
                var key = $"{from}\0{to}\0{fromPort}\0{toPort}";
                map[key] = new FlowWireSnapshot { TextValue = value, PointRef = pointRef };
            }
        }
        catch
        {
            // ignore
        }

        return map;
    }

    public static Dictionary<string, string> ParseFromReport(string? reportJson)
    {
        var map = new Dictionary<string, string>(StringComparer.Ordinal);
        if (string.IsNullOrWhiteSpace(reportJson))
            return map;

        try
        {
            using var doc = JsonDocument.Parse(reportJson);
            if (!doc.RootElement.TryGetProperty("dataWires", out var wires)
                || wires.ValueKind != JsonValueKind.Array)
                return map;

            foreach (var w in wires.EnumerateArray())
            {
                var from = w.TryGetProperty("from", out var f) ? f.GetString() ?? "" : "";
                var to = w.TryGetProperty("to", out var t) ? t.GetString() ?? "" : "";
                var fromPort = w.TryGetProperty("fromPort", out var fp) ? fp.GetString() ?? "" : "";
                var toPort = w.TryGetProperty("toPort", out var tp) ? tp.GetString() ?? "" : "";
                var pointRef = w.TryGetProperty("pointRef", out var pr) ? pr.GetString() : null;
                var value = w.TryGetProperty("value", out var v) ? v.GetString() ?? "" : "";
                if (!string.IsNullOrEmpty(pointRef))
                    value = $"{{pointRef:{pointRef}}}";
                var key = $"{from}\0{to}\0{fromPort}\0{toPort}";
                map[key] = value;
            }
        }
        catch
        {
            // ignore malformed report
        }

        return map;
    }
}