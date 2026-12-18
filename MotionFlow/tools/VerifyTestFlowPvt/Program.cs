using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using MotionFlow.Core;
using MotionFlow.Interop;

var staticOnly = args.Any(a => a.Equals("--static-only", StringComparison.OrdinalIgnoreCase));
var flowArg = args.FirstOrDefault(a => !a.StartsWith("--", StringComparison.Ordinal));
var flowPath = flowArg is not null
    ? Path.GetFullPath(flowArg)
    : Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "samples", "test.flow.json"));

if (!File.Exists(flowPath))
{
    Console.Error.WriteLine("Flow not found: " + flowPath);
    return 2;
}

var configRoot = ResolveConfigRoot();
if (configRoot is not null)
{
    Environment.SetEnvironmentVariable("PLATFORM_FOUNDATION_HOME", configRoot);
    Environment.SetEnvironmentVariable("ZMOTION_CONFIG_ROOT", configRoot);
}

if (!EnsurePlatformMonitor(configRoot, out var monitorNote))
{
    Console.Error.WriteLine(monitorNote);
    return 7;
}
Console.WriteLine(monitorNote);

NativeLibraryBootstrap.Ensure();
string? cfgPath = null;
if (configRoot is not null)
{
    var appsettings = Path.Combine(configRoot, "config", "appsettings.json");
    if (File.Exists(appsettings))
        cfgPath = appsettings;
}
cfgPath ??= Environment.GetEnvironmentVariable("MOTIONFLOW_APPSETTINGS");
cfgPath = string.IsNullOrWhiteSpace(cfgPath) ? null : Path.GetFullPath(cfgPath);
MotionAppConfigLoader.LoadDefaultConfig(cfgPath);
var cfgFile = MotionAppConfigLoader.LastLoadedPath;
var cfgRc = MotionAppConfigLoader.LastLoadResult;
Console.WriteLine("Config: " + (cfgFile ?? "(none)") + " (load rc=" + cfgRc + ")");
if (cfgRc != 0)
{
    Console.Error.WriteLine(
        "FAIL: appsettings 未加载（motion.backend 会退回 direct/sim，E2E 无效）。设置 ZMOTION_CONFIG_ROOT=" +
        configRoot + " 并确认 config\\appsettings.json 存在。");
    return 13;
}

var doc = FlowDocument.FromJson(File.ReadAllText(flowPath));
if (!FlowTestValidators.TryValidate(doc, out var semanticErr))
{
    Console.Error.WriteLine("SEMANTIC FAIL: " + semanticErr);
    return 8;
}
Console.WriteLine("SEMANTIC OK (flow graph / TcpSpeed inputMode)");

if (RunPvtTrajectoryPlanTest() != 0)
    return 9;

if (staticOnly)
{
    Console.WriteLine("STATIC PASS: semantics + PvtTrajectoryPlanTest (no simulator / Monitor E2E)");
    return 0;
}

PatchFlowForAutomatedE2E(doc);
var dispatch = doc.Nodes.FirstOrDefault(n => n.Type == "Motion.DispatchPathBuffer");
var readAxes = doc.Nodes.FirstOrDefault(n => n.Type == "Motion.ReadAxes");
if (dispatch is null || readAxes is null)
{
    Console.Error.WriteLine("Flow must contain Motion.DispatchPathBuffer and Motion.ReadAxes");
    return 2;
}

double vCmd = ParseDouble(dispatch.Params.GetValueOrDefault("speed"), 10);
var refreshMs = ParseInt(readAxes.Params.GetValueOrDefault("refreshMs"), 100);
var tcpWindowMs = ParseInt(readAxes.Params.GetValueOrDefault("tcpSpeedWindowMs"), 400);
if (!TcpOffsetKinematics4.TryFromDocument(doc, out var kin))
    TcpOffsetKinematics4.TryFromFlowParams(doc.Globals.ToDictionary(), out kin!);

Console.WriteLine("=== VerifyTestFlowPvt (real flow + Monitor dispatch + ReadAxes trail) ===");
Console.WriteLine($"Flow: {flowPath}");
Console.WriteLine($"vCmd(dispatch)={vCmd} mm/s  refreshMs={refreshMs}  tcpWindowMs={tcpWindowMs}");
Console.WriteLine($"ReadAxes node={readAxes.Id}  interp={dispatch.Params.GetValueOrDefault("interpMode", "line")}");

var pvtLines = new List<string>();
string? tcpSpeedMsg = null;
string? dispatchMsg = null;
NativeReadAxesHistory.ClearAll();

const int flowTimeoutSec = 90;
var t0 = DateTime.UtcNow;
using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(flowTimeoutSec));
NativeFlowRunResult result;
try
{
    result = await Task.Run(() => FlowRunner.RunJson(doc.ToJson(), onLogLine: line =>
    {
        Console.WriteLine(line);
        if (line.Contains("PVT plan", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("PVT seg", StringComparison.OrdinalIgnoreCase))
            pvtLines.Add(line);
        if (line.Contains("Traj.TcpSpeed4Axis", StringComparison.Ordinal) && line.Contains("points="))
            tcpSpeedMsg = line;
        if (line.Contains("buffer#", StringComparison.OrdinalIgnoreCase) ||
            (line.Contains("轨迹下发", StringComparison.Ordinal) && line.Contains("消息:")) ||
            line.Contains("via PlatformMonitor", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("buffer#0 sim", StringComparison.OrdinalIgnoreCase))
            dispatchMsg = line;
    }), cts.Token);
}
catch (OperationCanceledException)
{
    Console.Error.WriteLine($"FlowRun 超时（>{flowTimeoutSec}s）：正常 test.flow 约 1 分钟内结束；超时多为 Monitor 未连上或 PVT 未 idle。");
    return 5;
}
var wallSec = (DateTime.UtcNow - t0).TotalSeconds;

Console.WriteLine();
Console.WriteLine($"FlowRun success={result.Success} nodes={result.ExecutedNodes}/{result.TotalNodes} wall={wallSec:F1}s");
if (!result.Success)
{
    Console.Error.WriteLine("Error: " + result.Error);
    return 1;
}

if (tcpSpeedMsg is not null)
{
    Console.WriteLine("CHECK " + tcpSpeedMsg.Trim());
    var m = System.Text.RegularExpressions.Regex.Match(tcpSpeedMsg, @"points=(\d+)");
    if (m.Success && int.TryParse(m.Groups[1].Value, out var nPts) && nPts > 200)
    {
        Console.Error.WriteLine($"FAIL: TcpSpeed 路点过多 ({nPts})，PVT 下发会超时；应≈tcpLen/stepMm（~32）。");
        return 6;
    }
}

if (dispatchMsg is not null)
{
    Console.WriteLine("CHECK " + dispatchMsg.Trim());
    if (dispatchMsg.Contains(" sim ", StringComparison.Ordinal) ||
        dispatchMsg.Contains("buffer#0 sim", StringComparison.OrdinalIgnoreCase))
    {
        Console.Error.WriteLine(
            "FAIL: 轨迹下发走了本地 sim 路径而非 PlatformMonitor/ZMotion（常见原因：未 LoadConfig、motion.backend 非 monitor）。");
        return 10;
    }
    if (!dispatchMsg.Contains("PlatformMonitor", StringComparison.OrdinalIgnoreCase) &&
        !dispatchMsg.Contains("pvt", StringComparison.OrdinalIgnoreCase) &&
        !dispatchMsg.Contains("queued", StringComparison.OrdinalIgnoreCase))
    {
        Console.Error.WriteLine("FAIL: 轨迹下发未体现 Monitor PVT/真卡下发，E2E 无效。");
        return 10;
    }
}

foreach (var pl in pvtLines)
{
    var actPlan = System.Text.RegularExpressions.Regex.Match(pl, @"act/plan=([\d.]+)");
    if (actPlan.Success &&
        double.TryParse(actPlan.Groups[1].Value, NumberStyles.Float, CultureInfo.InvariantCulture, out var ratio) &&
        ratio > 1.45)
    {
        Console.Error.WriteLine($"FAIL: PVT act/plan={ratio:F2} 过高（密点/路点空间错误）；见 Monitor 日志: {pl.Trim()}");
        return 11;
    }
}

foreach (var pl in pvtLines.Take(8))
    Console.WriteLine("LOG " + pl);
if (pvtLines.Count > 8)
    Console.WriteLine($"LOG ... ({pvtLines.Count} PVT-related lines)");

var syncJson = NativeReadAxesHistory.Sync(readAxes.Id, 0);
if (!ReadAxesHistorySync.TryParse(syncJson, out var sync) || sync.NewPoses.Count < 4)
{
    Console.Error.WriteLine("ReadAxes trail too short or sync failed");
    return 3;
}

const int minTrailSamples = 12;
if (sync.NewPoses.Count < minTrailSamples)
{
    Console.Error.WriteLine(
        $"FAIL: ReadAxes 仅 {sync.NewPoses.Count} 个样本（需≥{minTrailSamples}）；多为未真运动、sim 路径或 Monitor 未采样。");
    return 3;
}

var dtSec = sync.SamplePeriodMs > 0 ? sync.SamplePeriodMs / 1000.0 : refreshMs / 1000.0;
var tcpPts = sync.NewPoses.Select(p =>
{
    kin.ForwardTcp(p.X, p.Y, p.Z, p.RDeg, out var tx, out var ty, out var tz);
    return (x: tx, y: ty, z: tz);
}).ToList();

double TcpLen(IReadOnlyList<(double x, double y, double z)> pts)
{
    var len = 0.0;
    for (var i = 1; i < pts.Count; i++)
    {
        var dx = pts[i].x - pts[i - 1].x;
        var dy = pts[i].y - pts[i - 1].y;
        var dz = pts[i].z - pts[i - 1].z;
        len += Math.Sqrt(dx * dx + dy * dy + dz * dz);
    }
    return len;
}

var lTcp = TcpLen(tcpPts);
var spanSec = (tcpPts.Count - 1) * dtSec;
var vAvgSample = spanSec > 1e-6 ? lTcp / spanSec : 0;

var windowSamples = Math.Max(1, (int)Math.Round(tcpWindowMs / (dtSec * 1000.0)));
var windowSpeeds = new List<double>();
for (var i = windowSamples; i < tcpPts.Count; i++)
{
    var winLen = 0.0;
    for (var j = i - windowSamples + 1; j <= i; j++)
    {
        var dx = tcpPts[j].x - tcpPts[j - 1].x;
        var dy = tcpPts[j].y - tcpPts[j - 1].y;
        var dz = tcpPts[j].z - tcpPts[j - 1].z;
        winLen += Math.Sqrt(dx * dx + dy * dy + dz * dz);
    }
    var winT = windowSamples * dtSec;
    if (winT > 1e-6)
        windowSpeeds.Add(winLen / winT);
}

windowSpeeds.Sort();
var vMed = windowSpeeds.Count > 0 ? windowSpeeds[windowSpeeds.Count / 2] : 0;
var vP95 = windowSpeeds.Count > 0 ? windowSpeeds[(int)(windowSpeeds.Count * 0.95)] : 0;

// 运动段：去掉首尾刀尖几乎不动的采样
int i0 = 0, i1 = tcpPts.Count - 1;
const double moveEps = 0.02;
for (; i0 < i1; i0++)
{
    var dx = tcpPts[i0 + 1].x - tcpPts[i0].x;
    var dy = tcpPts[i0 + 1].y - tcpPts[i0].y;
    var dz = tcpPts[i0 + 1].z - tcpPts[i0].z;
    if (Math.Sqrt(dx * dx + dy * dy + dz * dz) > moveEps)
        break;
}
for (; i1 > i0; i1--)
{
    var dx = tcpPts[i1].x - tcpPts[i1 - 1].x;
    var dy = tcpPts[i1].y - tcpPts[i1 - 1].y;
    var dz = tcpPts[i1].z - tcpPts[i1 - 1].z;
    if (Math.Sqrt(dx * dx + dy * dy + dz * dz) > moveEps)
        break;
}
var movePts = tcpPts.Skip(i0).Take(i1 - i0 + 1).ToList();
var lMove = TcpLen(movePts);
var moveSpan = (movePts.Count - 1) * dtSec;
var vMove = moveSpan > 1e-6 ? lMove / moveSpan : 0;

Console.WriteLine();
Console.WriteLine("--- Measured TCP speed (from Monitor MPOS trail) ---");
Console.WriteLine($"  trail samples={sync.Total}  Δt={dtSec * 1000:F0}ms  L_tcp(trail)={lTcp:F3}mm");
Console.WriteLine($"  vAvg(all samples)     = {vAvgSample:F3} mm/s  vs vCmd err={(vAvgSample / vCmd - 1) * 100:F2}%");
Console.WriteLine($"  vMove(trim stationary)= {vMove:F3} mm/s  vs vCmd err={(vMove / vCmd - 1) * 100:F2}%");
Console.WriteLine($"  vTcp window={tcpWindowMs}ms median={vMed:F3} p95={vP95:F3} mm/s");

const double minMoveLenMm = 8.0;
if (lMove < minMoveLenMm)
{
    Console.Error.WriteLine(
        $"FAIL: 运动段刀尖路程仅 {lMove:F2}mm（需≥{minMoveLenMm}mm）；未真实跑完 test.flow 半圆。");
    return 12;
}

const double minFracOfVCmd = 0.5;
if (vMove < vCmd * minFracOfVCmd && vMed < vCmd * minFracOfVCmd)
{
    Console.Error.WriteLine(
        $"FAIL: 实测刀尖 vMove={vMove:F3} vMed={vMed:F3} mm/s < {minFracOfVCmd * 100:F0}%×vCmd={vCmd}（曾见 inputMode=tcp 误配≈0.05 mm/s）。");
    return 4;
}

// 全程平均含「当前 MPOS → 圆弧起点」引入段；圆弧巡航用滑动窗中位数。
var cruise = windowSpeeds.Count >= 3 ? vMed : vMove;
const double maxRelErr = 0.12;
var relErr = Math.Abs(cruise / vCmd - 1.0);
var pass = relErr <= maxRelErr;
Console.WriteLine(pass
    ? $"\nPASS: |vCruise/vCmd-1|={relErr * 100:F2}% <= {maxRelErr * 100:F0}% (vMed={vMed:F3}, vMove={vMove:F3})"
    : $"\nFAIL: |vCruise/vCmd-1|={relErr * 100:F2}% > {maxRelErr * 100:F0}% (vMed={vMed:F3}, vMove={vMove:F3})");

return pass ? 0 : 4;

static double ParseDouble(string? s, double def) =>
    double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : def;

static int ParseInt(string? s, int def) =>
    int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : def;

/// <summary>
/// 原版 test.flow：maxMonitorMs=600000、waitComplete 空=等 motion idle，自动化可挂到 10 分钟。
/// </summary>
static void PatchFlowForAutomatedE2E(FlowDocument doc)
{
    foreach (var n in doc.Nodes)
    {
        // motion.backend=monitor 时必须只经 Monitor 连卡，禁止 Flow 再 OpenEth（否则会卡在 PVT WaitAxesIdle）。
        if (n.Type == "Motion.Connect")
        {
            if (!n.Params.TryGetValue("endpoint", out var ep) || string.IsNullOrWhiteSpace(ep))
                n.Params["endpoint"] = "127.0.0.1";
            n.Params["link"] = "monitor";
        }
        if (n.Type == "Motion.ReadAxes")
        {
            n.Params["stopInBit"] = "-1";
            n.Params["maxMonitorMs"] = "90000";
        }
        if (n.Type is "Motion.DispatchPathBuffer" or "Motion.DispatchPath" or "Motion.DispatchPathSync")
        {
            n.Params["waitComplete"] = "true";
            n.Params["logCommands"] = "verbose";
            // 仿真器 MPOS 常为多圈累积；unwrap 会把路点平移到 -1440° 等绝对值，MultiMovePvtAbs 易 rc=30001。
            n.Params["unwrapRotAxis"] = "true";
        }
    }
    doc.Edges.RemoveAll(e =>
        e.ToPort.Equals("stopInBit", StringComparison.OrdinalIgnoreCase));
}

static string FindMotionFlowRoot()
{
    var dir = AppContext.BaseDirectory;
    for (var i = 0; i < 10; i++)
    {
        if (File.Exists(Path.Combine(dir, "MotionFlow.sln")) ||
            Directory.Exists(Path.Combine(dir, "src", "MotionFlow.Core")))
            return dir;
        var parent = Path.GetFullPath(Path.Combine(dir, ".."));
        if (parent == dir)
            break;
        dir = parent;
    }
    return Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "..", ".."));
}

static string? ResolveConfigRoot()
{
    foreach (var name in new[] { "ZMOTION_CONFIG_ROOT", "PLATFORM_FOUNDATION_HOME" })
    {
        var v = Environment.GetEnvironmentVariable(name);
        if (!string.IsNullOrWhiteSpace(v) && Directory.Exists(v))
            return Path.GetFullPath(v);
    }
    var motionFlowRoot = FindMotionFlowRoot();
    var zmotionRoot = Directory.Exists(motionFlowRoot) ? Path.GetDirectoryName(motionFlowRoot) : null;
    var guess = zmotionRoot is not null
        ? Path.Combine(zmotionRoot, "PlatformFoundation")
        : Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "..", "PlatformFoundation"));
    return Directory.Exists(guess) ? guess : null;
}

static string? FindPlatformMonitorExe()
{
    var roots = new List<string> { AppContext.BaseDirectory };
    var motionFlowRoot = FindMotionFlowRoot();
    var zmotionRoot = Directory.Exists(motionFlowRoot) ? Path.GetDirectoryName(motionFlowRoot) : null;
    if (!string.IsNullOrEmpty(zmotionRoot))
        roots.Add(Path.Combine(zmotionRoot, "PlatformFoundation", "native", "PlatformMonitorHost"));
    foreach (var root in roots)
    {
        if (!Directory.Exists(root))
            continue;
        try
        {
            var hit = Directory
                .EnumerateFiles(root, "PlatformMonitor.exe", SearchOption.AllDirectories)
                .FirstOrDefault(p => p.Contains("Release", StringComparison.OrdinalIgnoreCase));
            if (hit is not null)
                return hit;
        }
        catch
        {
            // ignore
        }
    }
    return null;
}

static bool EnsurePlatformMonitor(string? configRoot, out string note)
{
    var exe = FindPlatformMonitorExe();
    var forceRestart = string.Equals(Environment.GetEnvironmentVariable("MOTIONFLOW_E2E"), "1",
        StringComparison.OrdinalIgnoreCase);
    var running = Process.GetProcessesByName("PlatformMonitor");
    if (running.Length > 0)
    {
        if (!forceRestart && exe is not null)
        {
            note = "PlatformMonitor: already running";
            return true;
        }

        foreach (var p in running)
        {
            try { p.Kill(entireProcessTree: true); }
            catch { /* ignore */ }
        }
        Thread.Sleep(1000);
    }

    exe ??= FindPlatformMonitorExe();

    if (exe is null)
    {
        note = "PlatformMonitor.exe not found. Build PlatformFoundation.sln (PlatformMonitorHost Release|x64) or run run-e2e-test.flow.ps1.";
        return false;
    }

    var args = new List<string>();
    if (configRoot is not null)
    {
        var appsettings = Path.Combine(configRoot, "config", "appsettings.json");
        if (File.Exists(appsettings))
            args.AddRange(new[] { "--config", appsettings });
    }

    var psi = new ProcessStartInfo(exe)
    {
        UseShellExecute = false,
        CreateNoWindow = true,
        WindowStyle = ProcessWindowStyle.Minimized
    };
    foreach (var a in args)
        psi.ArgumentList.Add(a);
    TryDeployZMotionDllsNextTo(Path.GetDirectoryName(exe)!);

    if (Process.Start(psi) is null)
    {
        note = "Failed to start PlatformMonitor: " + exe;
        return false;
    }

    for (var i = 0; i < 40; i++)
    {
        Thread.Sleep(250);
        if (Process.GetProcessesByName("PlatformMonitor").Length > 0)
        {
            // 等 OpenEth / autoReconnect 连上仿真器，否则 SetAxisParams 会 rc=1 board not connected。
            Thread.Sleep(6000);
            note = "Started PlatformMonitor: " + exe;
            return true;
        }
    }

    note = "PlatformMonitor did not stay running after start: " + exe;
    return false;
}

static int RunPvtTrajectoryPlanTest()
{
    var motionFlow = FindMotionFlowRoot();
    var zmotion = Directory.Exists(motionFlow) ? Path.GetDirectoryName(motionFlow) : null;
    if (string.IsNullOrEmpty(zmotion))
    {
        Console.Error.WriteLine("WARN: skip PvtTrajectoryPlanTest (ZMotion root not found)");
        return 0;
    }

    var candidates = new[]
    {
        Path.Combine(zmotion, "PlatformFoundation", "native", "PlatformZMotion", "tests", "x64", "Release",
            "PvtTrajectoryPlanTest.exe"),
        Path.Combine(zmotion, "PlatformFoundation", "native", "PlatformZMotion", "tests", "x64", "Debug",
            "PvtTrajectoryPlanTest.exe")
    };
    var exe = candidates.FirstOrDefault(File.Exists);
    if (exe is null)
    {
        var script = Path.Combine(zmotion, "PlatformFoundation", "native", "PlatformZMotion", "tests",
            "run_pvt_plan_test.ps1");
        if (File.Exists(script))
        {
            Console.WriteLine(">> Build & run PvtTrajectoryPlanTest via " + script);
            var psi = new ProcessStartInfo
            {
                FileName = "powershell",
                ArgumentList = { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script },
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true
            };
            using var p = Process.Start(psi);
            if (p is null)
            {
                Console.Error.WriteLine("FAIL: could not start run_pvt_plan_test.ps1");
                return 9;
            }
            var stdout = p.StandardOutput.ReadToEnd();
            var stderr = p.StandardError.ReadToEnd();
            p.WaitForExit();
            Console.Write(stdout);
            if (!string.IsNullOrWhiteSpace(stderr))
                Console.Error.Write(stderr);
            if (p.ExitCode != 0)
            {
                Console.Error.WriteLine("FAIL: PvtTrajectoryPlanTest exit " + p.ExitCode);
                return 9;
            }

            return 0;
        }

        Console.Error.WriteLine(
            "FAIL: PvtTrajectoryPlanTest.exe not built; run PlatformFoundation/native/PlatformZMotion/tests/run_pvt_plan_test.ps1");
        return 9;
    }

    Console.WriteLine(">> Run " + exe);
    using var proc = Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false });
    if (proc is null)
    {
        Console.Error.WriteLine("FAIL: could not start PvtTrajectoryPlanTest");
        return 9;
    }
    proc.WaitForExit();
    var rc = proc.ExitCode;
    if (rc != 0)
    {
        Console.Error.WriteLine("FAIL: PvtTrajectoryPlanTest exit " + rc);
        return 9;
    }

    return 0;
}

static void TryDeployZMotionDllsNextTo(string targetDir)
{
  var motionFlow = FindMotionFlowRoot();
  var zauxDir = Path.Combine(motionFlow, "native", "third_party", "zmotion");
  foreach (var name in new[] { "zauxdll.dll", "zmotion.dll" })
  {
      var src = Path.Combine(zauxDir, name);
      if (!File.Exists(src))
          continue;
      try
      {
          File.Copy(src, Path.Combine(targetDir, name), overwrite: true);
      }
      catch
      {
          // ignore — Monitor 可能已在运行并占用 DLL
      }
  }
}