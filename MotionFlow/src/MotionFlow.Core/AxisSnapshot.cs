using System.Text.Json;

namespace MotionFlow.Core;

public sealed class AxisSample
{
    public int Axis { get; init; }
    public double Position { get; init; }
    public double? Velocity { get; init; }
}

public static class AxisSnapshotParser
{
    public static IReadOnlyList<AxisSample> ParseJson(string json)
    {
        if (string.IsNullOrWhiteSpace(json))
            return [];

        using var doc = JsonDocument.Parse(json);
        if (doc.RootElement.ValueKind != JsonValueKind.Array)
            return [];

        var list = new List<AxisSample>();
        foreach (var el in doc.RootElement.EnumerateArray())
        {
            var axis = el.TryGetProperty("axis", out var a) && a.TryGetInt32(out var ai) ? ai : list.Count;
            var pos = el.TryGetProperty("position", out var p) && p.TryGetDouble(out var pd) ? pd : 0;
            double? vel = el.TryGetProperty("velocity", out var v) && v.TryGetDouble(out var vd) ? vd : null;
            list.Add(new AxisSample { Axis = axis, Position = pos, Velocity = vel });
        }
        return list;
    }
}