using System.Globalization;
using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal static class ConfigValidator
{
    private static readonly HashSet<string> SampleKinds = new(StringComparer.OrdinalIgnoreCase)
    {
        "table", "vr", "axisMpos", "axisDpos", "axisMspeed", "axisStatus",
        "digitalIn", "digitalOut", "remainBuffer", "param",
    };

    private static readonly HashSet<string> EventSources = new(StringComparer.OrdinalIgnoreCase)
    {
        "estop", "digitalIn", "sample", "axisIdle", "axisAlarm", "table", "vr", "remainBuffer", "param",
    };

    public static IReadOnlyList<string> Validate(JsonNode root)
    {
        var errors = new List<string>();
        if (root is not JsonObject)
        {
            errors.Add("根节点必须是 JSON 对象（{ ... }）。");
            return errors;
        }

        if (root["motion"] is JsonObject motion)
            ValidateMotion(motion, errors);

        if (root["monitor"] is JsonObject monitor)
            ValidateMonitor(monitor, errors);

        if (root["io"] is JsonObject io)
            ValidatePositiveInt(io, "io", "estopInBit", 0, 31, errors);

        return errors;
    }

    private static void ValidateMotion(JsonObject motion, List<string> errors)
    {
        if (motion.TryGetPropertyValue("backend", out var backendNode) && backendNode is JsonValue bv)
        {
            var s = bv.GetValue<string>();
            if (!string.Equals(s, "direct", StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(s, "monitor", StringComparison.OrdinalIgnoreCase))
                errors.Add("motion.backend 只能是 direct 或 monitor。");
        }

        ValidatePositiveInt(motion, "motion", "axisCount", 1, 32, errors);
        ValidatePositiveInt(motion, "motion", "timeoutMs", 1, 3_600_000, errors);
        ValidatePositiveInt(motion, "motion", "units", 1, int.MaxValue, errors);

        if (motion.TryGetPropertyValue("toolOffsetJson", out var tool) && tool is JsonValue tv)
        {
            var raw = tv.GetValue<string>();
            try
            {
                _ = JsonNode.Parse(raw);
            }
            catch
            {
                errors.Add("motion.toolOffsetJson 必须是合法 JSON（如 [0,0,50]）。");
            }
        }

        ValidateOptionalPositiveNumberJsonArray(motion, "axisAccelJson", errors);
        ValidateOptionalPositiveNumberJsonArray(motion, "axisDecelJson", errors);
    }

    private static void ValidateOptionalPositiveNumberJsonArray(JsonObject motion, string key, List<string> errors)
    {
        if (!motion.TryGetPropertyValue(key, out var node) || node is not JsonValue jv)
            return;
        var raw = jv.GetValue<string>();
        try
        {
            var arr = JsonNode.Parse(raw);
            if (arr is not JsonArray ja)
            {
                errors.Add($"motion.{key} 必须是 JSON 数组（如 [10000,10000,10000,10000]）。");
                return;
            }
            foreach (var el in ja)
            {
                if (el is null)
                    continue;
                if (!double.TryParse(el.ToString(), NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ||
                    d <= 0)
                    errors.Add($"motion.{key} 各项须为正数。");
            }
        }
        catch
        {
            errors.Add($"motion.{key} 必须是合法 JSON 数组。");
        }
    }

    private static void ValidateMonitor(JsonObject monitor, List<string> errors)
    {
        ValidateIndexedCatalog(monitor, "events", "eventCount", validateEvent: true, errors);
        ValidateIndexedCatalog(monitor, "samples", "sampleCount", validateEvent: false, errors);

        if (monitor["samples"] is JsonObject samples)
        {
            foreach (var prop in samples)
            {
                if (prop.Value is not JsonObject item)
                    continue;
                if (item.ContainsKey("enabled"))
                    errors.Add($"monitor.samples[\"{prop.Key}\"] 不应包含 enabled（请在 Monitor 监视器勾选采集）。");
                if (item.TryGetPropertyValue("kind", out var kindNode) && kindNode is JsonValue kv)
                {
                    var kind = kv.GetValue<string>();
                    if (!SampleKinds.Contains(kind))
                        errors.Add($"monitor.samples[\"{prop.Key}\"].kind 未知：{kind}");
                }
            }
        }

        if (monitor["events"] is JsonObject events)
        {
            foreach (var prop in events)
            {
                if (prop.Value is not JsonObject item)
                    continue;
                if (item.TryGetPropertyValue("source", out var srcNode) && srcNode is JsonValue sv)
                {
                    var source = sv.GetValue<string>();
                    if (!EventSources.Contains(source))
                        errors.Add($"monitor.events[\"{prop.Key}\"].source 未知：{source}");
                }
            }
        }
    }

    private static void ValidateIndexedCatalog(JsonObject monitor, string mapKey, string countKey, bool validateEvent,
        List<string> errors)
    {
        if (monitor[mapKey] is not JsonObject map)
            return;

        var keys = map.Select(p => p.Key).ToList();
        if (keys.Count == 0)
            return;

        var indices = new List<int>();
        foreach (var k in keys)
        {
            if (!int.TryParse(k, NumberStyles.Integer, CultureInfo.InvariantCulture, out var idx) || idx < 0)
            {
                errors.Add($"monitor.{mapKey} 的键必须是数字字符串（如 \"0\"、\"1\"），无效键：\"{k}\"。");
                continue;
            }
            indices.Add(idx);
        }

        indices.Sort();
        for (var i = 0; i < indices.Count; i++)
        {
            if (indices[i] != i)
            {
                errors.Add($"monitor.{mapKey} 的索引必须从 0 连续到 {indices.Count - 1}，当前缺少或多出中间序号。");
                break;
            }
        }

        if (monitor.TryGetPropertyValue(countKey, out var countNode))
        {
            if (!TryGetInt(countNode, out var declared))
            {
                errors.Add($"monitor.{countKey} 必须是整数。");
                return;
            }

            if (declared != indices.Count)
                errors.Add($"monitor.{countKey}={declared} 与 monitor.{mapKey} 条目数 {indices.Count} 不一致。");
        }
        else if (indices.Count > 0)
            errors.Add($"monitor.{mapKey} 有 {indices.Count} 项，但未设置 monitor.{countKey}。");

        if (validateEvent)
            return;
    }

    private static void ValidatePositiveInt(JsonObject obj, string section, string key, int min, int max,
        List<string> errors)
    {
        if (!obj.TryGetPropertyValue(key, out var node))
            return;
        if (!TryGetInt(node, out var v) || v < min || v > max)
            errors.Add($"{section}.{key} 必须是 {min}～{max} 的整数。");
    }

    private static bool TryGetInt(JsonNode? node, out int value)
    {
        value = 0;
        if (node is not JsonValue jv)
            return false;
        if (jv.TryGetValue<int>(out value))
            return true;
        if (jv.TryGetValue<long>(out var l) && l >= int.MinValue && l <= int.MaxValue)
        {
            value = (int)l;
            return true;
        }
        return int.TryParse(jv.ToString(), NumberStyles.Integer, CultureInfo.InvariantCulture, out value);
    }

    /// <summary>保存前同步 eventCount / sampleCount，避免手改目录后忘改计数。</summary>
    public static void SyncCatalogCounts(JsonNode root)
    {
        if (root["monitor"] is not JsonObject monitor)
            return;
        SyncCount(monitor, "events", "eventCount");
        SyncCount(monitor, "samples", "sampleCount");
    }

    private static void SyncCount(JsonObject monitor, string mapKey, string countKey)
    {
        if (monitor[mapKey] is not JsonObject map || map.Count == 0)
            return;
        monitor[countKey] = map.Count;
    }
}