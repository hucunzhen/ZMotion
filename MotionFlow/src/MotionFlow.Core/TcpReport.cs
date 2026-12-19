using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Text;
using Pose = MotionFlow.Core.ReadAxesHistorySync.PosePoint;
using static System.FormattableString;

namespace MotionFlow.Core;

public static partial class SimulatorPathCheck
{
    public record SpeedTrace(double Target, double Tolerance, double Required, double Limit,
        double[]?[] Axes, double[] Speeds, bool[] Cruise, double Ratio)
    {
        public double Peak => Speeds.Max();
        public bool InBand(double v) => Math.Abs(v - Target) <= Target * Tolerance;
        public bool Passed => Ratio >= Required && Peak <= Limit;
    }

    public static SpeedTrace MeasureSpeed(IReadOnlyList<Pose> joints, double[]?[] axes,
        TcpOffsetKinematics4 kin, double target, double tolerance = 0.10,
        double required = 0.90, double peakFactor = 1.20)
    {
        int n = joints.Count;
        if (n < 2 || n != axes.Length || !double.IsFinite(target) || target <= 0)
            throw new InvalidOperationException("MSPEED 与 MPOS 样本不匹配或目标速度无效");
        var path = ReadAxesTrailTransform.MapPoses(joints,kin);
        var distance = new double[n];
        var speeds = new double[n];
        var cruise = new bool[n];
        for (int i=0; i<n; i++)
        {
            speeds[i] = kin.FromMspeedSample(joints[i],axes[i])
                ?? throw new InvalidOperationException($"第 {i+1} 点缺少有效的四轴 MSPEED");
            if (i>0) distance[i] = distance[i-1] + Distance(path[i],path[i-1]);
        }
        int good=0, total=0;
        for (int i=0; i<n; i++)
        {
            if (distance[^1] <= 0 || distance[i] < 0.05*distance[^1] || distance[i] > 0.95*distance[^1]) continue;
            cruise[i] = true;
            total++;
            if (Math.Abs(speeds[i]-target) <= tolerance*target) good++;
        }
        return new(target,tolerance,required,target*peakFactor,axes,speeds,cruise,total>0 ? (double)good/total : 0);
    }

    public record Assessment(Metrics PathResult, SpeedTrace Speed, string FileName)
    {
        public bool Passed => PathResult.Passed && Speed.Passed;
        public override string ToString() => $"轨迹{Verdict(PathResult.Passed)} · 速度{Verdict(Speed.Passed)} · 达标样本 {Speed.Ratio:P1} · 峰值 {Speed.Peak:F3} mm/s · 最大偏差 {PathResult.Deviation:F3} mm";
    }

    static string Verdict(bool ok) => ok ? "通过" : "未通过";
    static string NewFolder()
    {
        var root = Environment.GetEnvironmentVariable("MOTION_TCP_REPORT_ROOT")
            ?? Path.Combine(AppContext.BaseDirectory,"TestReports");
        return Directory.CreateDirectory(Path.Combine(root,DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")
            + "-" + Environment.ProcessId)).FullName;
    }

    static string Save(string dir, string body, bool open = true)
    {
        var file = Path.Combine(dir,"report.html");
        File.WriteAllText(file, """
            <!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>MotionFlow · TCP 测试报告</title>
            <style>
            body{background:#edf2f6;color:#193349;font:16px/1.65 "Microsoft YaHei",sans-serif;margin:auto;max-width:1080px;padding:32px}
            section,article{background:white;padding:18px 24px;border-radius:14px;margin:14px 0}
            h1,h2,p{margin:6px 0}h2{font-size:19px}strong{font-size:24px}
            .ok,a{color:#04766c}.bad{color:#bb372d}small{color:#526b80}svg{display:block;width:100%;height:auto}
            main{display:grid;grid-template-columns:1fr 1fr;gap:16px}table{border-collapse:collapse;width:100%}
            td,th{padding:6px;text-align:left;border-bottom:1px solid #dee6ee}a{margin-right:22px}
            @media(max-width:740px){main{display:block}}@media print{section,main{break-inside:avoid}}
            </style>
            """ + $"<small>MOTIONFLOW　/　ZSIMU　 ·　{DateTime.Now:yyyy-MM-dd HH:mm:ss}</small>"+body+"</html>");
        Console.WriteLine("TCP report: "+file);
        if (open && Environment.GetEnvironmentVariable("MOTION_TCP_OPEN_REPORT") == "1")
        {
            try { Process.Start(new ProcessStartInfo(file) { UseShellExecute=true }); }
            catch (Exception e) { Console.Error.WriteLine(e.Message); }
        }
        return file;
    }

    public static string FailureReport(string reason) => Save(NewFolder(),
        "<h1 class=bad>TCP 测试未完成</h1><section>轨迹与速度无法验收。<p>"+WebUtility.HtmlEncode(reason)+"</p></section>");

    static Assessment WriteReport(Metrics path,SpeedTrace speed,IReadOnlyList<Pose> raw,
        Pose[] plan,IReadOnlyList<Pose> actual,double[] errors,TcpOffsetKinematics4 kin, CurveSpec spec, string? directory)
    {
        string dir=directory ?? NewFolder();
        string Status(int i) => 
            speed.Speeds[i]>speed.Limit ? "超速" : !speed.Cruise[i] ? "非巡航" :
            speed.InBand(speed.Speeds[i]) ? "达标" : speed.Speeds[i]<speed.Target ? "偏低" : "偏高";
        string XYZ(Pose p) => Invariant($"{p.X:F6},{p.Y:F6},{p.Z:F6}");
        var csv=new StringBuilder("采样序号,MPOS_X,MPOS_Y,MPOS_Z,R_deg,TCP_X,TCP_Y,TCP_Z,轨迹偏差_mm,轨迹点判定,目标_mm_s,TCP_MSPEED_mm_s,速度判定,MSPEED_X_mm_s,MSPEED_Y_mm_s,MSPEED_Z_mm_s,MSPEED_R_deg_s\n");
        for(int i=0;i<actual.Count;i++)
        {
            var v=speed.Speeds[i].ToString("F6",CultureInfo.InvariantCulture);
            csv.AppendLine(Invariant($"{i+1},{XYZ(raw[i])},{raw[i].RDeg:F6},{XYZ(actual[i])},{errors[i]:F6},{Verdict(errors[i]<=0.25)},{speed.Target},{v},{Status(i)},{string.Join(",",speed.Axes[i]!.Select(x => x.ToString("F6",CultureInfo.InvariantCulture)))}"));
        }
        File.WriteAllText(Path.Combine(dir,"samples.csv"),csv.ToString(),new UTF8Encoding(true));
        File.WriteAllLines(Path.Combine(dir,"plan.csv"),new[]{"TCP_X,TCP_Y,TCP_Z"}.Concat(plan.Select(XYZ)),new UTF8Encoding(true));
        string Badge(bool ok) => $"<strong class='{(ok?"ok":"bad")}'>{Verdict(ok)}</strong>";
        var all=plan.Concat(actual).ToArray();
        double x0=all.Min(p=>p.X),y0=all.Min(p=>p.Y),w=all.Max(p=>p.X)-x0,h=all.Max(p=>p.Y)-y0;
        double scale=Math.Min(400/Math.Max(w,0.001),220/Math.Max(h,0.001));
        string XY(Pose p) => Invariant($"{230+(p.X-x0-w/2)*scale:F2},{130-(p.Y-y0-h/2)*scale:F2}");
        string Line(IEnumerable<string> pts,string color,int width=2) =>
            $"<polyline points='{string.Join(" ",pts)}' fill='none' stroke='{color}' stroke-width='{width}'/>";
        double ymax=Math.Max(speed.Limit*1.12,speed.Peak*1.05);
        string V(double t,double v) => Invariant($"{30+410*t/(actual.Count-1):F2},{230-210*v/ymax:F2}");
        string Rule(double v,string c) => Line([V(0,v),V((actual.Count-1),v)],c);
        var ids=Enumerable.Range(0,actual.Count).ToArray();
        var bad=ids.Where(i=>Status(i) is "超速" or "偏低" or "偏高").ToArray();
        string Dot(string xy) => $"<g transform='translate({xy})'><circle r='2' fill='#c73829'/></g>";
        var intervals=new StringBuilder();
        for(int i=0;i<actual.Count;i++)
        {
            string reason=Status(i);
            if(reason is not ("偏低" or "偏高" or "超速")) continue;
            int first=i;
            while(i+1<actual.Count && Status(i+1)==reason) i++;
            var values=speed.Speeds[first..(i+1)];
            intervals.Append($"<tr><td>{reason}</td><td>{first+1}–{i+1}</td><td>{values.Min():F3}–{values.Max():F3} mm/s</td><td>{values.Length}</td></tr>");
        }
        var worst=Array.IndexOf(errors,errors.Max());
        var peak=Array.IndexOf(speed.Speeds,speed.Peak);
        var table=new StringBuilder();
        void Row(string label,string value,string limit,bool ok) =>
            table.Append($"<tr><td>{label}</td><td>{value}</td><td>{limit}</td><td class='{(ok?"ok":"bad")}'>{Verdict(ok)}</td></tr>");
        Row("轨迹样本",$"{actual.Count} 点","≥ 50",actual.Count>=50);
        Row("最大空间偏差",$"{path.Deviation:F4} mm · 第 {worst+1} 点","≤ 0.25 mm",path.Deviation<=0.25);
        Row("覆盖间隙",$"{path.CoverageGap:F4} mm","≤ 0.50 mm",path.CoverageGap<=0.5);
        Row("起点 / 终点偏差",$"{Distance(plan[0],actual[0]):F4} / {path.EndError:F4} mm","均 ≤ 0.10 mm",Distance(plan[0],actual[0])<=0.1 && path.EndError<=0.1);
        Row("轨迹长度",$"{path.Length:F3} mm",$"参考 {path.ReferenceLength:F3} mm ±10%",path.LengthOk);
        Row("路径顺序与起点",path.Ordered?"正常":"异常","按序经过参考点",path.Ordered);
        Row("巡航达标样本占比",$"{speed.Ratio:P2}",$"≥ {speed.Required:P0}",speed.Ratio>=speed.Required);
        Row("MSPEED 采样峰值",$"{speed.Peak:F3} mm/s · 第 {peak+1} 点",$"≤ {speed.Limit:F2} mm/s",speed.Peak<=speed.Limit);
        Row("巡航样本",$"{speed.Cruise.Count(c => c)} 个","按路程划分",speed.Cruise.Any(c => c));
        string body=$"""
            <h1>{spec.Name} TCP 测试　{Badge(path.Passed && speed.Passed)}</h1>
            <p>本机仿真 · 缓冲下发 · PVT 插补 · XY {spec.Width} × {spec.Height} mm · {plan.Length} 个参考点 · {actual.Count} 个反馈点 · MSPEED</p>
            <main><article><h2>轨迹　{Badge(path.Passed)}</h2>
            <small>XY 等比例投影 · 灰色为计划，绿色为反馈，红色为超差</small>
            <svg viewBox="0 0 460 260">{Line(plan.Select(XY),"#afbdce",7)}{Line(actual.Select(XY),"#00847b")}{string.Concat(ids.Where(i=>errors[i]>0.25).Select(i=>Dot(XY(actual[i]))))}</svg>
            最大偏差 {path.Deviation:F4} mm · 三维距离</article>
            <article><h2>速度　{Badge(speed.Passed)}</h2>
            <small>横轴为采样序号，蓝色为 TCP 速度，绿色为目标及容差边界，红点为异常</small>
            <svg viewBox="0 0 460 260" font-size="12">{Rule(0,"#bac6d0")}{Rule(speed.Target,"#07866b")}{Rule(speed.Target*(1-speed.Tolerance),"#aedacc")}{Rule(speed.Target*(1+speed.Tolerance),"#aedacc")}
            {Line(ids.Select(i=>V(i,speed.Speeds[i])),"#265bad")}
            {string.Concat(bad.Select(i=>Dot(V(i,speed.Speeds[i]))))}
            <text x="0" y="14">mm/s</text><text x="4" y="{(230-210*speed.Target/ymax).ToString("F1",CultureInfo.InvariantCulture)}">{speed.Target:F1}</text>
            <text x="22" y="250">1</text><text x="390" y="250">{actual.Count}</text></svg>
            巡航达标 {speed.Ratio:P2} · 异常样本 {bad.Length} 个</article></main>
            <section><h2>验收明细</h2><table><tr><th>检查项</th><th>实测</th><th>标准</th><th>结果</th></tr>{table}</table></section>
            <section><h2>速度异常样本</h2><table><tr><th>类型</th><th>采样序号</th><th>速度范围</th><th>样本数</th></tr>{(bad.Length==0 ? "<tr><td colspan=4>无异常样本</td></tr>" : intervals.ToString())}</table></section>
            <section><h2>数据与方法</h2><a href="samples.csv">逐点反馈与判定 CSV</a><a href="plan.csv">参考轨迹 CSV</a>
            <p>工具偏置 ({kin.OffsetX}, {kin.OffsetY}, {kin.OffsetZ}) mm · 轴 {kin.RotAxis} 绕 {kin.RotAbout} 旋转。MPOS 经工具偏置换算为 TCP，逐点计算至三维参考折线的最近距离。</p>
            <p>目标 {speed.Target:F2} mm/s，容差 ±{speed.Tolerance:P0}。速度由 XYZ 轴 MSPEED 和旋转轴角速度对工具偏置的贡献合成。行程 5%–95% 内按样本数计算达标率，全程检查采样峰值。无控制器时间戳，不做时间加权或主机采样间隔验收。采样峰值不代表连续运动的绝对峰值。</p></section>
            """;
        return new(path,speed,Save(dir,body,directory is null));
    }
}
