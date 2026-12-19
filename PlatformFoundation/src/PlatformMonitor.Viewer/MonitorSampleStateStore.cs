using System.IO;
using System.Linq;
using System.Text.Json;

namespace PlatformMonitor.Viewer;

/// <summary>
/// 采集开关仅存于监视器侧，与 appsettings 同目录的 monitor-sample-state.json（不由全局配置编辑器维护）。
/// </summary>
internal static class MonitorSampleStateStore
{
    public static string StatePathForConfig(string appsettingsPath) =>
        Path.Combine(Path.GetDirectoryName(Path.GetFullPath(appsettingsPath))!, "monitor-sample-state.json");

    public static bool IsEnabled(string appsettingsPath, int catalogIndex, bool defaultValue = true)
    {
        var map = LoadDisabledSet(appsettingsPath);
        return map.TryGetValue(catalogIndex, out var on) ? on : defaultValue;
    }

    public static void SetEnabled(string appsettingsPath, int catalogIndex, bool enabled)
    {
        var path = StatePathForConfig(appsettingsPath);
        var disabled = LoadDisabledIndices(path);
        if (enabled)
            disabled.Remove(catalogIndex);
        else
            disabled.Add(catalogIndex);
        SaveDisabledIndices(path, disabled);
    }

    public static int CountEnabledCatalog(string appsettingsPath, int catalogEntryCount)
    {
        var n = 0;
        for (var i = 0; i < catalogEntryCount; i++)
        {
            if (IsEnabled(appsettingsPath, i))
                n++;
        }
        return n;
    }

    private static Dictionary<int, bool> LoadDisabledSet(string appsettingsPath)
    {
        var path = StatePathForConfig(appsettingsPath);
        var disabled = LoadDisabledIndices(path);
        var map = new Dictionary<int, bool>();
        foreach (var i in disabled)
            map[i] = false;
        return map;
    }

    private static HashSet<int> LoadDisabledIndices(string statePath)
    {
        var set = new HashSet<int>();
        if (!File.Exists(statePath))
            return set;
        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(statePath));
            if (!doc.RootElement.TryGetProperty("samples", out var samples) ||
                samples.ValueKind != JsonValueKind.Object)
                return set;
            foreach (var prop in samples.EnumerateObject())
            {
                if (!int.TryParse(prop.Name, out var idx))
                    continue;
                if (prop.Value.ValueKind == JsonValueKind.False)
                    set.Add(idx);
                else if (prop.Value.ValueKind == JsonValueKind.Number && prop.Value.TryGetInt32(out var n) && n == 0)
                    set.Add(idx);
                else if (prop.Value.ValueKind == JsonValueKind.String &&
                         prop.Value.GetString() is "0" or "false" or "False")
                    set.Add(idx);
            }
        }
        catch
        {
            // 损坏的状态文件：当作全部启用
        }
        return set;
    }

    private static void SaveDisabledIndices(string statePath, HashSet<int> disabled)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(statePath)!);
        using var stream = File.Create(statePath);
        using var writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Indented = true });
        writer.WriteStartObject();
        writer.WriteNumber("version", 1);
        writer.WriteStartObject("samples");
        foreach (var idx in disabled.OrderBy(i => i))
            writer.WriteBoolean(idx.ToString(), false);
        writer.WriteEndObject();
        writer.WriteEndObject();
    }
}