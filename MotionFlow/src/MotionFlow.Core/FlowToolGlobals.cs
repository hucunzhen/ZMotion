using System.Globalization;
using MotionFlow.Interop;

namespace MotionFlow.Core;

/// <summary>刀尖偏置、旋转轴、旋转方向只读 PlatformConfig 的 motion.*，流程 JSON 不覆盖。</summary>
public sealed class FlowGlobals
{
    public const string ToolOffsetJsonKey = "toolOffsetJson";
    public const string RotAxisKey = "rotAxis";
    public const string RotAboutKey = "rotAbout";

    public string ToolOffsetJson { get; set; } = "[0,0,0]";
    public string RotAxis { get; set; } = "3";
    public string RotAbout { get; set; } = "Z";

    public Dictionary<string, string> ToDictionary() => new(StringComparer.Ordinal)
    {
        [ToolOffsetJsonKey] = ToolOffsetJson ?? "[0,0,0]",
        [RotAxisKey] = RotAxis ?? "3",
        [RotAboutKey] = RotAbout ?? "Z"
    };

    public static FlowGlobals CreateDefault() => new();

    public void Normalize()
    {
        if (string.IsNullOrWhiteSpace(ToolOffsetJson))
            ToolOffsetJson = "[0,0,0]";
        if (string.IsNullOrWhiteSpace(RotAxis))
            RotAxis = "3";
        if (string.IsNullOrWhiteSpace(RotAbout))
            RotAbout = "Z";
    }

    public static void MigrateNodeParamsInto(FlowDocument doc)
    {
        if (doc.Globals is not null && !string.IsNullOrWhiteSpace(doc.Globals.ToolOffsetJson)
            && doc.Globals.ToolOffsetJson != "[0,0,0]")
            return;

        foreach (var node in doc.Nodes)
        {
            if (!node.Params.TryGetValue(ToolOffsetJsonKey, out var tj) || string.IsNullOrWhiteSpace(tj))
                continue;
            doc.Globals ??= CreateDefault();
            doc.Globals.ToolOffsetJson = tj;
            if (node.Params.TryGetValue(RotAxisKey, out var ra))
                doc.Globals.RotAxis = ra;
            if (node.Params.TryGetValue(RotAboutKey, out var rb))
                doc.Globals.RotAbout = rb;
            break;
        }
    }

    public static int ParseRotAxis(FlowGlobals? g) =>
        g is null || !int.TryParse(g.RotAxis, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? 3 : v;

    public static bool IsToolParamName(string? name) =>
        name is ToolOffsetJsonKey or RotAxisKey or RotAboutKey;

    public static bool UsesDefaultToolOnly(FlowGlobals? g)
    {
        if (g is null)
            return true;
        g.Normalize();
        return string.Equals(g.ToolOffsetJson?.Trim(), "[0,0,0]", StringComparison.Ordinal)
               || string.IsNullOrWhiteSpace(g.ToolOffsetJson);
    }

    /// <summary>流程 globals 仍为默认偏置时，从 PlatformConfig motion.* 填充。</summary>
    public static void ApplyToolFromPlatformConfigIfDefault(FlowGlobals globals)
    {
        if (!UsesDefaultToolOnly(globals))
            return;
        if (!PlatformConfigService.TryGetToolSettings(out var tool))
            return;
        globals.ToolOffsetJson = tool.ToolOffsetJson;
        globals.RotAxis = tool.RotAxis;
        globals.RotAbout = tool.RotAbout;
        globals.Normalize();
    }

    [Obsolete("Use ApplyToolFromPlatformConfigIfDefault")]
    public static void ApplyToolFromAppsettingsIfDefault(FlowGlobals globals)
        => ApplyToolFromPlatformConfigIfDefault(globals);

    public static void MergePlatformConfigToolInto(Dictionary<string, string> target)
    {
        if (!PlatformConfigService.TryGetToolSettings(out var tool))
            return;
        var offset = target.GetValueOrDefault(ToolOffsetJsonKey);
        if (string.IsNullOrWhiteSpace(offset) || offset == "[0,0,0]")
            target[ToolOffsetJsonKey] = tool.ToolOffsetJson;
        if (!target.TryGetValue(RotAxisKey, out var ra) || string.IsNullOrWhiteSpace(ra))
            target[RotAxisKey] = tool.RotAxis;
        if (!target.TryGetValue(RotAboutKey, out var rb) || string.IsNullOrWhiteSpace(rb))
            target[RotAboutKey] = tool.RotAbout;
    }

    [Obsolete("Use MergePlatformConfigToolInto")]
    public static void MergeAppsettingsToolInto(Dictionary<string, string> target)
        => MergePlatformConfigToolInto(target);
}