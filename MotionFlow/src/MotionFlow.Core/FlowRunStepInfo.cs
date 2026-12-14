using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>解析 Native 逐步回调的单步 JSON。</summary>
public static class FlowRunStepInfo
{
    public readonly record struct ParsedStep(string Id, string Type, bool IsStart, bool IsComplete);

    public static bool TryParse(string stepJson, out ParsedStep step)
    {
        step = default;
        if (string.IsNullOrWhiteSpace(stepJson))
            return false;

        try
        {
            using var doc = JsonDocument.Parse(stepJson);
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object)
                return false;

            var id = root.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
            var type = root.TryGetProperty("type", out var typeEl) ? typeEl.GetString() ?? "" : "";
            if (string.IsNullOrEmpty(id) || string.IsNullOrEmpty(type))
                return false;

            var isStart = root.TryGetProperty("event", out var evEl) &&
                          evEl.ValueKind == JsonValueKind.String &&
                          evEl.GetString() == "start";
            var isComplete = !isStart && root.TryGetProperty("rc", out _);
            step = new ParsedStep(id, type, isStart, isComplete);
            return true;
        }
        catch (JsonException)
        {
            return false;
        }
    }
}