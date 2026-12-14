using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>Native 报告中的各节点数据端口快照（用于查看轨迹算子点列等）。</summary>
public static class FlowRunNodePortOutputs
{
    public static Dictionary<string, Dictionary<string, string>> ParseFromReport(string? reportJson)
    {
        var map = new Dictionary<string, Dictionary<string, string>>(StringComparer.Ordinal);
        if (string.IsNullOrWhiteSpace(reportJson))
            return map;

        try
        {
            using var doc = JsonDocument.Parse(reportJson);
            var root = doc.RootElement;

            if (root.TryGetProperty("nodePortOutputs", out var nodes) && nodes.ValueKind == JsonValueKind.Array)
            {
                foreach (var n in nodes.EnumerateArray())
                    MergeNodePorts(map, n);
            }

            MergeStepOutputs(root, map);
        }
        catch
        {
            // ignore malformed report
        }

        return map;
    }

    private static void MergeStepOutputs(JsonElement root, Dictionary<string, Dictionary<string, string>> map)
    {
        if (!root.TryGetProperty("steps", out var steps) || steps.ValueKind != JsonValueKind.Array)
            return;

        foreach (var step in steps.EnumerateArray())
        {
            if (step.TryGetProperty("rc", out var rcEl) && rcEl.TryGetInt32(out var rc) && rc != 0)
                continue;
            var id = step.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
            if (string.IsNullOrEmpty(id))
                continue;
            if (!step.TryGetProperty("outputs", out var outs) || outs.ValueKind != JsonValueKind.Object)
                continue;

            if (!map.TryGetValue(id, out var portMap))
            {
                portMap = new Dictionary<string, string>(StringComparer.Ordinal);
                map[id] = portMap;
            }

            foreach (var prop in outs.EnumerateObject())
            {
                var val = ReadPortToken(prop.Name, prop.Value);
                if (!string.IsNullOrEmpty(val))
                    portMap[prop.Name == "pointRef" ? "pointsJson" : prop.Name] = val;
            }
        }
    }

    private static void MergeNodePorts(Dictionary<string, Dictionary<string, string>> map, JsonElement n)
    {
        var id = n.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
        if (string.IsNullOrEmpty(id) || !n.TryGetProperty("ports", out var ports)
                                      || ports.ValueKind != JsonValueKind.Object)
            return;

        if (!map.TryGetValue(id, out var portMap))
        {
            portMap = new Dictionary<string, string>(StringComparer.Ordinal);
            map[id] = portMap;
        }

        foreach (var prop in ports.EnumerateObject())
        {
            var val = ReadPortToken(prop.Name, prop.Value);
            if (!string.IsNullOrEmpty(val))
                portMap[prop.Name] = val;
        }
    }

    private static string? ReadPortToken(string name, JsonElement value)
    {
        if (value.ValueKind == JsonValueKind.String)
            return value.GetString();
        if (value.ValueKind == JsonValueKind.Object && value.TryGetProperty("pointRef", out var pr))
            return pr.GetString();
        return null;
    }

    public static string? ResolvePort(Dictionary<string, Dictionary<string, string>> byNode, string nodeId,
        string portName)
    {
        if (!byNode.TryGetValue(nodeId, out var ports))
            return null;
        if (!string.IsNullOrEmpty(portName) && ports.TryGetValue(portName, out var exact))
            return exact;
        foreach (var key in new[] { "pointsJson", "pointsIn", "metricsJson", "result", "axisDataJson" })
        {
            if (ports.TryGetValue(key, out var v))
                return v;
        }
        return null;
    }
}