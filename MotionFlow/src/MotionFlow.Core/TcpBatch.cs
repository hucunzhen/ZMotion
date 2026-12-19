using MotionFlow.Interop;
using System.Net;
using System.Text;

namespace MotionFlow.Core;

public static partial class SimulatorPathCheck
{
    private record CurveSpec(string Name, int Width, int Height, double StartShift);
    private static readonly Dictionary<string,CurveSpec> Curves = new()
    {
        ["Ellipse"] = new("椭圆",10,6,-5),
        ["SineWave"] = new("正弦波",10,3,5),
        ["FigureEight"] = new("八字形",8,4,0),
        ["Rose"] = new("玫瑰线",8,6,-4)
    };

    public static string[] Selection(string? value)
    {
        var keys = (value ?? "Ellipse").Split(',',StringSplitOptions.TrimEntries);
        if (keys.Any(k => !Curves.ContainsKey(k)))
            throw new ArgumentException("未选择轨迹或轨迹类型无效");
        return keys.Distinct().ToArray();
    }

    public record BatchResult(int Passed, int Total, string Report)
    {
        public override string ToString() => $"TCP 测试通过 {Passed}/{Total} · {Report}";
    }

    public static async Task<BatchResult> RunBatchAsync(
        Func<FlowDocument,Task<NativeFlowRunResult>> execute, Action<string> progress)
    {
        var keys = Selection(Environment.GetEnvironmentVariable("MOTION_TCP_CURVES"));
        string dir = NewFolder();
        int passed = 0;
        bool stopped = false;
        var rows = new StringBuilder();
        for (int i = 0; i < keys.Length; ++i)
        {
            string key = keys[i], name = Curves[key].Name;
            if (stopped)
            {
                rows.Append($"<tr><td>{name}</td><td colspan='4'>未执行</td></tr>");
                continue;
            }
            progress($"[{i+1}/{keys.Length}] {name} · 准备采集");
            var folder = Directory.CreateDirectory(Path.Combine(dir,key)).FullName;
            try
            {
                var flow = await Task.Run(() => Prepare(key));
                var result = await execute(flow);
                if (result.StoppedByUser) throw new OperationCanceledException("用户中断");
                var assessment = Evaluate(flow,result,folder);
                progress(name + " · " + assessment);
                if (assessment.Passed) passed++;
                rows.Append($"<tr><td><a href='{key}/report.html'>{name} ↗</a></td>" +
                    $"<td>{Verdict(assessment.PathResult.Passed)}</td><td>{Verdict(assessment.Speed.Passed)}</td>" +
                    $"<td>{assessment.PathResult.Deviation:F4} mm</td><td>{assessment.Speed.Ratio:P2}</td></tr>");
            }
            catch (Exception ex)
            {
                stopped = true;
                progress(name+" · 采集终止："+ex.Message);
                rows.Append($"<tr><td>{name}</td><td colspan='4'>未完成 · {WebUtility.HtmlEncode(ex.Message)}</td></tr>");
            }
        }
        string report = Save(dir,$"""
            <h1>TCP 仿真测试汇总 · 缓冲下发 · PVT 插补 · MSPEED · 通过 {passed}/{keys.Length}</h1>
            <section><table><tr><th>轨迹与明细</th><th>轨迹</th><th>速度</th><th>最大偏差</th><th>巡航达标样本占比</th></tr>
            {rows}</table><p>点击轨迹名称查看曲线、异常时段与逐点 CSV。</p></section>
            """);
        return new(passed,keys.Length,report);
    }
}
