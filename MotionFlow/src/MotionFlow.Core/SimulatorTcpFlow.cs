using MotionFlow.Interop;
using System.Text.Json;

namespace MotionFlow.Core;

public static class SimulatorTcpFlow
{
    public static FlowDocument Create(int durationMs = 60000)
    {
        string Setting(string key) =>
            PlatformConfigService.TryGetMotionString(key, out var value) && !string.IsNullOrWhiteSpace(value)
                ? value : throw new InvalidOperationException($"缺少 motion.{key}");
        var link = Setting("link");
        var endpoint = Setting("endpoint");
        if (link != "simulator" || endpoint != "127.0.0.1")
            throw new InvalidOperationException("仅支持全局配置中的本机仿真器");
        // Reuse the configured monitor connection instead of opening a second Ethernet session.
        if (Setting("backend") == "monitor" && System.Diagnostics.Process.GetProcessesByName("PlatformMonitor").Length > 0)
            link = "monitor";
        var count = Setting("axisCount");
        var offset = JsonSerializer.Deserialize<double[]>(Setting("toolOffsetJson"));
        if (!int.TryParse(count, out var axes) || axes is < 4 or > 32 ||
            !int.TryParse(Setting("rotAxis"), out var r) || r < 3 || r >= axes ||
            Setting("rotAbout").ToUpperInvariant() is not ("X" or "Y" or "Z") ||
            offset is not { Length: 3 } || !offset.All(double.IsFinite))
            throw new InvalidOperationException("请检查全局轴数、旋转轴和工具偏置");
        return new FlowDocument {
            Version = 2, Name = "本机仿真 · MPOS → TCP",
            Nodes = [
                new() { Id="connect", Type="Motion.Connect", X=30, Y=30,
                    Params = { ["link"]=link, ["endpoint"]=endpoint,
                        ["timeoutMs"]=Setting("timeoutMs"), ["units"]=Setting("units") } },
                new() { Id="feedback", Type="Motion.ReadAxes", X=30, Y=170,
                    Params = { ["axisCount"]=count, ["positionSource"]="mpos",
                        ["trailSpace"]="tcp", ["includeVelocity"]="true", ["refreshMs"]="20" } },
                new() { Id="observe", Type="Flow.Delay", X=30, Y=310,
                    Params = { ["ms"]=durationMs.ToString() } },
                new() { Id="disconnect", Type="Motion.Disconnect", X=30, Y=450 }
            ],
            Edges = [
                new() { From="connect", To="feedback" },
                new() { From="feedback", To="observe" },
                new() { From="observe", To="disconnect" }
            ]
        };
    }
}
