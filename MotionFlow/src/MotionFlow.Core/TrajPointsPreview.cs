using System.Globalization;
using System.Text;
using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>未运行或报告无快照时，按算子参数本地生成点列预览（与 Native Traj 参数一致）。</summary>
public static class TrajPointsPreview
{
    public static string? TryGenerate(FlowNode? node, string portName)
    {
        if (node is null || !string.Equals(portName, "pointsJson", StringComparison.Ordinal))
            return null;

        return node.Type switch
        {
            "Traj.Helix" => GenerateHelix(node.Params),
            _ => null
        };
    }

    /// <summary>配置窗摘要：不生成完整点列 JSON。</summary>
    public static string? TryDescribe(FlowNode? node, string portName)
    {
        if (node is null || !string.Equals(portName, "pointsJson", StringComparison.Ordinal))
            return null;
        if (node.Type == "Traj.Helix")
            return DescribeHelix(node.Params);
        return null;
    }

    private static string DescribeHelix(IReadOnlyDictionary<string, string> p)
    {
        var turns = Math.Max(ParseDouble(p, "turns", 1.0), 0.01);
        var stepDeg = Math.Max(ParseDouble(p, "stepAngleDeg", 5.0), 0.1);
        var thetaEnd = turns * 2.0 * Math.PI;
        var step = stepDeg * Math.PI / 180.0;
        var pointCount = Math.Max(1, (int)Math.Floor(thetaEnd / step) + 1);
        var radius = ParseDouble(p, "radius", 5.0);
        var pitch = ParseDouble(p, "pitch", 2.0);
        return $"（螺旋线参数预览）约 {pointCount} 点 · 圈数={turns.ToString("G4", CultureInfo.InvariantCulture)} · " +
               $"stepAngleDeg={stepDeg.ToString("G4", CultureInfo.InvariantCulture)} · R={radius} · pitch={pitch}\n" +
               "运行后或单击数据连线查看完整 pointsJson。";
    }

    private static string? GenerateHelix(IReadOnlyDictionary<string, string> p)
    {
        var axisCount = ParseInt(p, "axisCount", 4);
        if (!TryParsePoint(p.GetValueOrDefault("centerJson"), axisCount, out var center))
            center = Enumerable.Repeat(0.0, axisCount).ToArray();

        var plane = p.GetValueOrDefault("plane") ?? "XY";
        GetPlaneAxes(plane, out var ax, out var ay);
        var helixAxis = ParseInt(p, "helixAxis", 2);
        var cx = center[ax];
        var cy = center[ay];
        var z0 = helixAxis >= 0 && helixAxis < axisCount ? center[helixAxis] : 0.0;
        var radius = ParseDouble(p, "radius", 5.0);
        var pitch = ParseDouble(p, "pitch", 2.0);
        var turns = Math.Max(ParseDouble(p, "turns", 1.0), 0.01);
        var stepDeg = Math.Max(ParseDouble(p, "stepAngleDeg", 5.0), 0.1);
        var normalAxis = ParseInt(p, "normalAxis", 3);
        var normalOffsetDeg = ParseDouble(p, "normalOffsetDeg", 0.0);
        var thetaEnd = turns * 2.0 * Math.PI;
        var step = stepDeg * Math.PI / 180.0;

        var rows = new List<double[]>();
        for (var th = 0.0; th <= thetaEnd + 1e-9; th += step)
        {
            var row = (double[])center.Clone();
            row[ax] = cx + radius * Math.Cos(th);
            row[ay] = cy + radius * Math.Sin(th);
            if (helixAxis >= 0 && helixAxis < axisCount)
                row[helixAxis] = z0 + pitch * th / (2.0 * Math.PI);
            if (normalAxis >= 0 && normalAxis < axisCount)
                row[normalAxis] = th * 180.0 / Math.PI + normalOffsetDeg;
            rows.Add(row);
        }

        return SerializePoints(rows);
    }

    private static void GetPlaneAxes(string plane, out int ax, out int ay)
    {
        if (plane == "YZ") { ax = 1; ay = 2; return; }
        if (plane is "ZX" or "XZ") { ax = 2; ay = 0; return; }
        ax = 0; ay = 1;
    }

    private static bool TryParsePoint(string? json, int axisCount, out double[] point)
    {
        point = [];
        if (string.IsNullOrWhiteSpace(json))
            return false;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return false;
            var list = doc.RootElement.EnumerateArray().Select(e => e.GetDouble()).ToArray();
            point = new double[axisCount];
            for (var i = 0; i < axisCount; i++)
                point[i] = i < list.Length ? list[i] : 0;
            return true;
        }
        catch
        {
            return false;
        }
    }

    private static string SerializePoints(IReadOnlyList<double[]> rows)
    {
        var sb = new StringBuilder();
        sb.Append('[');
        for (var i = 0; i < rows.Count; i++)
        {
            if (i > 0) sb.Append(',');
            sb.Append('[');
            for (var a = 0; a < rows[i].Length; a++)
            {
                if (a > 0) sb.Append(',');
                sb.Append(rows[i][a].ToString("G17", CultureInfo.InvariantCulture));
            }
            sb.Append(']');
        }
        sb.Append(']');
        return sb.ToString();
    }

    private static int ParseInt(IReadOnlyDictionary<string, string> p, string key, int def)
        => p.TryGetValue(key, out var s) && int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v)
            ? v : def;

    private static double ParseDouble(IReadOnlyDictionary<string, string> p, string key, double def)
        => p.TryGetValue(key, out var s) && double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var v)
            ? v : def;
}