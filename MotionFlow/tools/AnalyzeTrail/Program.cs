using System.Text.Json;
using MotionFlow.Core;
using MotionFlow.Interop;

NativeLibraryBootstrap.Ensure();
var flowPath = args.Length > 0 ? args[0] : @"D:\work\MotionFlow\samples\local-helix-read.flow.json";
var readNodeId = args.Length > 1 ? args[1] : "r1";

NativeReadAxesHistory.ClearAll();
Console.WriteLine("Run: " + flowPath);
var result = FlowRunner.RunFile(flowPath);
Console.WriteLine($"Done success={result.Success} nodes={result.ExecutedNodes}/{result.TotalNodes} err={result.Error}");
if (result.ReportJson.Contains("monitor", StringComparison.OrdinalIgnoreCase))
{
    var idx = result.ReportJson.IndexOf("monitor", StringComparison.OrdinalIgnoreCase);
    var snippet = result.ReportJson.Substring(Math.Max(0, idx - 40), Math.Min(120, result.ReportJson.Length - Math.Max(0, idx - 40)));
    Console.WriteLine("report snippet: " + snippet);
}

var syncJson = NativeReadAxesHistory.Sync(readNodeId, 0);
if (!ReadAxesHistorySync.TryParse(syncJson, out var sync))
{
    Console.WriteLine("Sync parse failed");
    return 1;
}

Console.WriteLine($"Trail points (native): {sync.Total}");
if (sync.NewPoses.Count < 3)
{
    Console.WriteLine("Too few points");
    return 2;
}

var pts = sync.NewPoses.Select(p => (p.X, p.Y, p.Z)).ToList();
AnalyzePolyline(pts, "native trail XYZ");

var helixJson = TrajPointsPreview.TryGenerate(new FlowNode
{
    Type = "Traj.Helix",
    Params = new Dictionary<string, string>
    {
        ["axisCount"] = "4",
        ["centerJson"] = "[0,0,0,0]",
        ["radius"] = "50",
        ["pitch"] = "2",
        ["turns"] = "2",
        ["helixAxis"] = "2",
        ["plane"] = "XY",
        ["stepAngleDeg"] = "5"
    }
}, "pointsJson");
if (helixJson is not null)
    AnalyzeHelixJson(helixJson);

return 0;

static void AnalyzeHelixJson(string json)
{
    using var doc = JsonDocument.Parse(json);
    var pts = new List<(double x, double y, double z)>();
    foreach (var row in doc.RootElement.EnumerateArray())
    {
        var i = 0;
        double x = 0, y = 0, z = 0;
        foreach (var n in row.EnumerateArray())
        {
            var v = n.GetDouble();
            if (i == 0) x = v;
            else if (i == 1) y = v;
            else if (i == 2) z = v;
            i++;
        }
        pts.Add((x, y, z));
    }
    AnalyzePolyline(pts, "Traj.Helix plan");
}

static void AnalyzePolyline(List<(double x, double y, double z)> pts, string label)
{
    var segLens = new List<double>();
    var angles = new List<double>();
    for (var i = 1; i < pts.Count; i++)
    {
        var dx = pts[i].x - pts[i - 1].x;
        var dy = pts[i].y - pts[i - 1].y;
        var dz = pts[i].z - pts[i - 1].z;
        segLens.Add(Math.Sqrt(dx * dx + dy * dy + dz * dz));
    }
    for (var i = 2; i < pts.Count; i++)
    {
        var v1 = (pts[i - 1].x - pts[i - 2].x, pts[i - 1].y - pts[i - 2].y, pts[i - 1].z - pts[i - 2].z);
        var v2 = (pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y, pts[i].z - pts[i - 1].z);
        var l1 = Len(v1);
        var l2 = Len(v2);
        if (l1 < 1e-9 || l2 < 1e-9) continue;
        var dot = (v1.Item1 * v2.Item1 + v1.Item2 * v2.Item2 + v1.Item3 * v2.Item3) / (l1 * l2);
        dot = Math.Clamp(dot, -1, 1);
        angles.Add(Math.Acos(dot) * 180 / Math.PI);
    }

    Console.WriteLine();
    Console.WriteLine("=== " + label + " ===");
    Console.WriteLine($"  points: {pts.Count}");
    Console.WriteLine($"  seg len  min={segLens.Min():F4} avg={segLens.Average():F4} max={segLens.Max():F4}");
    if (angles.Count > 0)
        Console.WriteLine($"  turn angle (deg) at vertices: max={angles.Max():F2} p95={Percentile(angles, 0.95):F2} avg={angles.Average():F2}");
    var dup = segLens.Count(l => l < 1e-6);
    Console.WriteLine($"  zero-length segments: {dup}");
}

static double Len((double, double, double) v) => Math.Sqrt(v.Item1 * v.Item1 + v.Item2 * v.Item2 + v.Item3 * v.Item3);

static double Percentile(List<double> values, double p)
{
    if (values.Count == 0) return 0;
    var list = values.OrderBy(x => x).ToList();
    var idx = (int)Math.Round((list.Count - 1) * p);
    return list[Math.Clamp(idx, 0, list.Count - 1)];
}