using MotionFlow.Interop;
using System.Text.Json;
using Pose = MotionFlow.Core.ReadAxesHistorySync.PosePoint;

namespace MotionFlow.Core;

public static partial class SimulatorPathCheck
{
    public static FlowDocument Prepare(string key = "Ellipse")
    {
        if (!System.Diagnostics.Process.GetProcessesByName("zsimu").Any())
            throw new InvalidOperationException("请先启动本机 zsimu");
        if (NativeRuntimeAxes.IsConnected)
            throw new InvalidOperationException("请先断开当前连接");
        var probe = SimulatorTcpFlow.Create(350);
        if (probe.Nodes.Single(n => n.Id == "feedback").Params["axisCount"] != "4")
            throw new InvalidOperationException("此测试适用于 XYZ + R 四轴仿真器");
        var initial = FlowRunner.RunJson(probe.ToJson());
        if (!initial.Success || NativeRuntimeAxes.IsConnected)
            throw new InvalidOperationException("起点采集失败 " + initial.Error);
        var samples = History();
        var start = samples[^1];
        if (samples.Any(p => Distance(p, start) > 0.01 || Math.Abs(p.RDeg-start.RDeg) > 0.01))
            throw new InvalidOperationException("仿真轴尚未静止");
        var flow = SimulatorTcpFlow.Create(250);
        var spec = Curves[key];
        flow.Name = $"zsimu · {spec.Name} TCP 检查";
        var read = flow.Nodes.Single(n => n.Id == "feedback");
        read.Params["refreshMs"] = "5";
        var cx = start.X + spec.StartShift;
        var center = JsonSerializer.Serialize(new[] { cx, start.Y, start.Z, start.RDeg });
        var curve = new FlowNode { Id="curve", Type="Traj."+key, X=260, Y=30,
            Params = { ["centerJson"]=center, ["width"]=spec.Width.ToString(), ["height"]=spec.Height.ToString(),
                ["segments"]="72", ["axisCount"]=read.Params["axisCount"], ["plane"]="XY" } };
        if (key == "SineWave") curve.Params["cycles"]="2";
        if (key == "Rose") curve.Params["order"]="3";
        flow.Nodes.Add(curve);
        flow.Nodes.Add(new FlowNode { Id="dispatch", Type="Motion.DispatchPathBuffer", X=260, Y=170,
            Params = { ["axisCount"]=read.Params["axisCount"], ["speed"]="5", ["interpMode"]="pvt",
                ["pvtTickMs"]="1",
                ["useTcpPathLength"]="true",
                ["unwrapRotAxis"]="false", ["append"]="false", ["waitComplete"]="true" } });
        flow.Edges.RemoveAll(e => e.From == "feedback");
        flow.Edges.AddRange([
            new() { From="feedback", To="curve" },
            new() { From="curve", To="dispatch" },
            new() { From="curve", To="dispatch", Kind="data", FromPort="pointsJson", ToPort="pointsJson" },
            new() { From="dispatch", To="observe" }
        ]);
        return flow;
    }

    static IReadOnlyList<Pose> History()
    {
        if (!ReadAxesHistorySync.TryParse(NativeReadAxesHistory.Sync("feedback", 0), out var sync)
            || sync.NewPoses.Count < 3 || sync.NewPoses.Any(p =>
                !double.IsFinite(p.X+p.Y+p.Z+p.RDeg)))
            throw new InvalidOperationException("MPOS 样本不足或无效");
        return sync.NewPoses;
    }

    public static double Distance(Pose a, Pose b) =>
        Math.Sqrt(Math.Pow(a.X-b.X,2) + Math.Pow(a.Y-b.Y,2) + Math.Pow(a.Z-b.Z,2));

    public record Metrics(int Samples, double Deviation, double CoverageGap, double EndError, double Length, bool Ordered, double ReferenceLength)
    {
        public bool LengthOk => ReferenceLength > 0 && Math.Abs(Length / ReferenceLength - 1) <= 0.10;
        public bool Passed => Ordered && Samples >= 50 && Deviation <= 0.25 && CoverageGap <= 0.5 &&
            EndError <= 0.1 && LengthOk;
        public override string ToString() =>
            $"TCP {(Passed ? "通过" : "未通过")} · {Samples} 点 · 最大偏差 {Deviation:F3} mm · 覆盖间隙 {CoverageGap:F3} mm · 终点误差 {EndError:F3} mm · 长度 {Length:F2} mm · 顺序 {(Ordered ? "正常" : "异常")}";
    }

    public static Metrics Compare(IReadOnlyList<Pose> plan, IReadOnlyList<Pose> actual, double[]? errors = null)
    {
        static double Segment(Pose p, Pose a, Pose b)
        {
            double x=b.X-a.X, y=b.Y-a.Y, z=b.Z-a.Z;
            double d=x*x+y*y+z*z;
            if (d == 0) return Distance(p,a);
            double t=Math.Clamp(((p.X-a.X)*x+(p.Y-a.Y)*y+(p.Z-a.Z)*z)/d,0,1);
            return Distance(p, new Pose(a.X+t*x,a.Y+t*y,a.Z+t*z,0));
        }
        double deviation=0, length=0;
        for (int i=0; i<actual.Count; i++)
        {
            double nearest=double.PositiveInfinity;
            for (int j=1; j<plan.Count; j++)
                nearest=Math.Min(nearest,Segment(actual[i],plan[j-1],plan[j]));
            if (errors != null) errors[i] = nearest;
            deviation=Math.Max(deviation,nearest);
            if (i>0) length+=Distance(actual[i-1],actual[i]);
        }
        // Ordered checkpoints reject reversed or retraced runs of a closed path.
        int cursor = 0;
        foreach (var target in plan)
        {
            while (cursor < actual.Count && Distance(target, actual[cursor]) > 0.5)
                cursor++;
            if (cursor == actual.Count) break;
        }
        return new(actual.Count, deviation, plan.Max(p => actual.Min(q => Distance(p,q))),
            Distance(plan[^1],actual[^1]),length, cursor < actual.Count && Distance(plan[0],actual[0]) <= 0.1,
            plan.Zip(plan.Skip(1), Distance).Sum());
    }

    public static Assessment Evaluate(FlowDocument flow, NativeFlowRunResult result, string? directory = null)
    {
        if (!result.Success || result.ExecutedNodes != flow.Nodes.Count || NativeRuntimeAxes.IsConnected)
            throw new InvalidOperationException("仿真流程未正常完成 " + result.Error);
        var store = new FlowPointSeriesStore();
        store.LoadFromReport(result.ReportJson);
        var rows = store.All[FlowPointSeriesStore.RefKey("curve","pointsJson")];
        if (rows.Length != 73 || !TcpOffsetKinematics4.TryFromDocument(flow, out var kin))
            throw new InvalidOperationException("轨迹点列或工具配置无效");
        var plan = rows.Select(p => kin.JointTrailToTcp(new Pose(p[0],p[1],p[2],p[kin.RotAxis]))).ToArray();
        if (!ReadAxesHistorySync.TryParse(NativeReadAxesHistory.Sync("feedback", 0), out var history)
            || history.Total != history.NewPoses.Count || history.Total < 3)
            throw new InvalidOperationException("MPOS 数据缺失或已截断，无法验收");
        var actual = ReadAxesTrailTransform.MapPoses(history.NewPoses,kin);
        var target = double.Parse(flow.Nodes.Single(n => n.Id == "dispatch").Params["speed"],
            System.Globalization.CultureInfo.InvariantCulture);
        var errors = new double[actual.Count];
        var path = Compare(plan,actual,errors);
        var speed = MeasureSpeed(history.NewPoses,history.Mspeed,kin,target);
        var key = flow.Nodes.Single(n => n.Id == "curve").Type["Traj.".Length..];
        return WriteReport(path,speed,history.NewPoses,plan,actual,errors,kin,Curves[key],directory);
    }
}
