using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>Native <c>MOTION_ReadAxesHistory_Sync</c> 返回的轨迹增量。</summary>
public static class ReadAxesHistorySync
{
    public readonly record struct PosePoint(double X, double Y, double Z, double RDeg);

    public readonly record struct Result(
        int Total,
        int TrailWindow,
        int AckTotal,
        int Version,
        int SamplePeriodMs,
        IReadOnlyList<PosePoint> NewPoses,
        string LatestAxesJson)
    {
        public double[]?[] Mspeed { get; init; } = [];
    }

    public static bool TryParse(string? json, out Result result)
    {
        result = default!;
        if (string.IsNullOrWhiteSpace(json))
            return false;

        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            var total = root.TryGetProperty("total", out var t) && t.TryGetInt32(out var ti) ? ti : 0;
            var trailWindow = root.TryGetProperty("trailWindow", out var tw) && tw.TryGetInt32(out var twi)
                ? twi
                : total;
            var ackTotal = root.TryGetProperty("ackTotal", out var a) && a.TryGetInt32(out var ai)
                ? ai
                : total;
            var version = root.TryGetProperty("version", out var v) && v.TryGetInt32(out var vi) ? vi : 0;
            var samplePeriodMs = root.TryGetProperty("samplePeriodMs", out var sp) && sp.TryGetInt32(out var spi)
                ? spi
                : 0;
            var poses = new List<PosePoint>();
            if (root.TryGetProperty("poses", out var arr) && arr.ValueKind == JsonValueKind.Array)
            {
                foreach (var row in arr.EnumerateArray())
                {
                    if (row.ValueKind != JsonValueKind.Array)
                        continue;
                    var i = 0;
                    double x = 0, y = 0, z = 0, r = 0;
                    foreach (var n in row.EnumerateArray())
                    {
                        if (!n.TryGetDouble(out var d))
                            continue;
                        switch (i++)
                        {
                            case 0: x = d; break;
                            case 1: y = d; break;
                            case 2: z = d; break;
                            case 3: r = d; break;
                        }
                    }
                    poses.Add(new PosePoint(x, y, z, r));
                }
            }

            var latest = "[]";
            if (root.TryGetProperty("latestAxes", out var latestEl))
                latest = latestEl.GetRawText();

            result = new Result(total, trailWindow, ackTotal, version, samplePeriodMs, poses, latest) {
                Mspeed = root.TryGetProperty("mspeed", out var speeds)
                    ? speeds.Deserialize<double[]?[]>() ?? [] : []
            };
            return true;
        }
        catch (JsonException)
        {
            return false;
        }
    }
}