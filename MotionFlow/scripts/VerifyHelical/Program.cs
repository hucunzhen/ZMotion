using System.Text.Json;
using MotionFlow.Interop;

// 用法：先启动 zsimu，再：
//   dotnet run --project VerifyHelical.csproj
// 可选环境变量 MOTION_ZMOTION_BIN 指向含 zauxdll 的目录。

var ip = args.Length > 0 ? args[0] : "127.0.0.1";
CopyNativeDeps();

Console.WriteLine("MotionFlow helical 验证");
Console.WriteLine($"1) Motion.Connect simulator {ip}");

var connectRc = NativeMotion.MOTION_Runtime_InvokeOperator("Motion.Connect",
    $$"""{"link":"simulator","endpoint":"{{ip}}","timeoutMs":"5000","units":"1000"}""");
if (connectRc != 0)
{
    Console.WriteLine("连接失败: " + NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastError()));
    return 2;
}
Console.WriteLine(NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastMessage()));

Console.WriteLine("2) MOTION_VerifyHelicalSpTest");
var json = NativeMotion.PtrToString(NativeMotion.MOTION_VerifyHelicalSpTest());
Console.WriteLine(json);

try
{
    using var doc = JsonDocument.Parse(json);
    var root = doc.RootElement;
    if (root.TryGetProperty("verdict", out var v))
        Console.WriteLine("\n>>> " + v.GetString());
    if (root.TryGetProperty("helicalEffective", out var he) && root.TryGetProperty("directSpEffective", out var de))
        Console.WriteLine($"helicalEffective={he} directSpEffective={de}");
}
catch
{
    // raw text already printed
}

NativeMotion.MOTION_Runtime_InvokeOperator("Motion.Disconnect", "{}");
return 0;

static void CopyNativeDeps()
{
    var root = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "..", ".."));
    var nativeDll = Path.Combine(root, "native", "MotionOperatorNative", "x64", "Release", "MotionOperatorNative.dll");
    if (!File.Exists(nativeDll))
        nativeDll = Path.Combine(root, "native", "MotionOperatorNative", "x64", "Debug", "MotionOperatorNative.dll");
    var zm = Path.Combine(root, "native", "third_party", "zmotion");
    var pf = Path.GetFullPath(Path.Combine(root, "..", "PlatformFoundation", "native"));
    var platformDlls = new[]
    {
        nativeDll,
        Path.Combine(zm, "zauxdll.dll"),
        Path.Combine(zm, "zmotion.dll"),
        Path.Combine(pf, "PlatformConfig", "x64", "Release", "PlatformConfig.dll"),
        Path.Combine(pf, "PlatformMonitorClient", "x64", "Release", "PlatformMonitorClient.dll"),
    };
    foreach (var f in platformDlls)
    {
        if (!File.Exists(f))
            continue;
        var dest = Path.Combine(AppContext.BaseDirectory, Path.GetFileName(f));
        File.Copy(f, dest, true);
    }
}