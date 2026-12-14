using System.Globalization;
using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>将 Native 引擎 report JSON 格式化为算子级日志行。</summary>
public static class FlowRunReportLog
{
    public static IEnumerable<string> FormatLines(string reportJson, IReadOnlyList<OperatorDef>? catalog = null)
    {
        if (string.IsNullOrWhiteSpace(reportJson))
            return [];

        JsonDocument doc;
        try
        {
            doc = JsonDocument.Parse(reportJson);
        }
        catch (JsonException)
        {
            return new[]
            {
                "（运行报告 JSON 无法解析，端口数据可能仍可通过 nodePortOutputs 读取）"
            };
        }

        using (doc)
        {
            if (!doc.RootElement.TryGetProperty("steps", out var steps) || steps.ValueKind != JsonValueKind.Array)
                return [];

            var lines = new List<string>();
            foreach (var step in steps.EnumerateArray())
            {
                foreach (var line in FormatStep(step, catalog))
                    lines.Add(line);
            }

            return lines;
        }
    }

    /// <summary>单步 JSON 对象（Native 逐步回调）。</summary>
    public static IEnumerable<string> FormatStep(string stepJsonObject, IReadOnlyList<OperatorDef>? catalog = null)
    {
        if (string.IsNullOrWhiteSpace(stepJsonObject))
            return [];

        try
        {
            using var doc = JsonDocument.Parse(stepJsonObject);
            if (doc.RootElement.ValueKind != JsonValueKind.Object)
                return [];
            return FormatStep(doc.RootElement, catalog).ToArray();
        }
        catch (JsonException)
        {
            var preview = stepJsonObject.Length > 120 ? stepJsonObject[..120] + "…" : stepJsonObject;
            return new[] { "（单步日志 JSON 无效，已跳过） " + preview };
        }
    }

    private static IEnumerable<string> FormatStep(JsonElement step, IReadOnlyList<OperatorDef>? catalog)
    {
        var id = step.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "?" : "?";
        var type = step.TryGetProperty("type", out var typeEl) ? typeEl.GetString() ?? "?" : "?";
        if (step.TryGetProperty("event", out var evEl) && evEl.GetString() == "start")
        {
            var name = catalog?.FirstOrDefault(c => c.Type == type)?.DisplayName ?? type;
            var startAt = FormatWallTime(step, "startEpochUs", "startTime");
            yield return string.IsNullOrWhiteSpace(startAt)
                ? $">> 开始 [{name}] id={id}"
                : $">> 开始 [{name}] id={id}  @ {startAt}";
            yield break;
        }

        var rc = step.TryGetProperty("rc", out var rcEl) && rcEl.TryGetInt32(out var rcVal) ? rcVal : -1;
        var message = step.TryGetProperty("message", out var msgEl) ? msgEl.GetString() ?? "" : "";
        var start = FormatWallTime(step, "startEpochUs", "startTime");
        var end = FormatWallTime(step, "endEpochUs", "endTime");
        var durationText = FormatDuration(step);

        var display = catalog?.FirstOrDefault(c => c.Type == type)?.DisplayName ?? type;
        var status = rc == 0 ? "OK" : $"FAIL(rc={rc})";

        yield return $"[{display}] id={id}";
        yield return $"  开始: {start}";
        yield return $"  结束: {end}  |  耗时: {durationText}  |  {status}";
        if (!string.IsNullOrWhiteSpace(message))
        {
            var parts = message.Split('\n');
            if (parts.Length == 1)
                yield return $"  消息: {message}";
            else
            {
                foreach (var part in parts)
                {
                    if (!string.IsNullOrWhiteSpace(part))
                        yield return $"  {part.Trim()}";
                }
            }
        }
    }

    private static string FormatWallTime(JsonElement step, string epochUsKey, string fallbackStringKey)
    {
        if (step.TryGetProperty(epochUsKey, out var epochEl))
        {
            if (epochEl.TryGetInt64(out var epochUs))
                return FormatEpochUsLocal(epochUs);
            if (epochEl.ValueKind == JsonValueKind.Number && epochEl.TryGetDouble(out var d))
                return FormatEpochUsLocal((long)d);
        }

        if (step.TryGetProperty(fallbackStringKey, out var stEl))
            return PadFractionToMicroseconds(stEl.GetString());
        return "";
    }

    /// <summary>把 Native 旧版仅 3 位小数的字符串尽量显示为 6 位（不足补 0）。</summary>
    private static string PadFractionToMicroseconds(string? s)
    {
        if (string.IsNullOrWhiteSpace(s))
            return "";
        var dot = s.LastIndexOf('.');
        if (dot < 0 || dot == s.Length - 1)
            return s;
        var frac = s[(dot + 1)..];
        if (frac.Length >= 6)
            return s;
        return s[..(dot + 1)] + frac.PadRight(6, '0');
    }

    private static string FormatEpochUsLocal(long epochUsUtc)
    {
        var dto = DateTimeOffset.UnixEpoch.AddMicroseconds(epochUsUtc).ToLocalTime();
        return dto.ToString("yyyy-MM-dd HH:mm:ss.ffffff", CultureInfo.InvariantCulture);
    }

    private static string FormatDuration(JsonElement step)
    {
        if (step.TryGetProperty("durationNs", out var nsEl) && nsEl.TryGetInt64(out var ns))
        {
            if (ns < 1_000)
                return $"{ns} ns";
            if (ns < 1_000_000)
            {
                var us = ns / 1000.0;
                return us.ToString("F3", CultureInfo.InvariantCulture) + " μs";
            }

            var msVal = ns / 1_000_000.0;
            return msVal.ToString("F3", CultureInfo.InvariantCulture) + " ms";
        }

        if (step.TryGetProperty("durationUs", out var usEl) && usEl.TryGetInt64(out var usInt))
            return $"{usInt} μs";

        if (step.TryGetProperty("durationMs", out var msEl) && msEl.TryGetInt64(out var msLegacy))
            return $"{msLegacy * 1000} μs";

        return "?";
    }
}