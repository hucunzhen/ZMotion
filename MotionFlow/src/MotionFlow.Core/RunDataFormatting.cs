using System.Globalization;
using System.Text;
using System.Text.Json;

namespace MotionFlow.Core;

public static class RunDataFormatting
{
    private const int ConfigPrettyMaxChars = 16_000;
    private const int ConfigHugePayloadChars = 48_000;
    private const int ConfigMaxPointsToPrettyPrint = 24;

    private const int EdgePrettyMaxChars = 28_000;
    private const int EdgeHugePayloadChars = 64_000;
    private const int EdgeMaxPointsToPrettyPrint = 80;

    public static string FormatPayload(string? payload)
    {
        if (string.IsNullOrWhiteSpace(payload))
            return "（无数据：尚未运行、该步失败，或未接执行线导致轨迹算子未执行；圆柱螺旋线可先根据参数预览）";
        var trimmed = payload.Trim();
        if ((trimmed.StartsWith('{') && trimmed.EndsWith('}'))
            || (trimmed.StartsWith('[') && trimmed.EndsWith(']')))
        {
            try
            {
                using var doc = JsonDocument.Parse(trimmed);
                return JsonSerializer.Serialize(doc, new JsonSerializerOptions { WriteIndented = true });
            }
            catch
            {
                // fall through
            }
        }

        return payload;
    }

    /// <summary>连线/端口数据窗：后台格式化 + 控制 Editor 文本量，避免 WinUI 卡顿。</summary>
    public static string FormatForEdgeDataView(string? payload)
    {
        if (string.IsNullOrWhiteSpace(payload))
            return FormatPayload(payload);

        if (payload.Length >= EdgeHugePayloadChars)
            return HugeEdgePayloadNotice(payload);

        var trimmed = payload.Trim();
        if (trimmed.StartsWith('[') && trimmed.EndsWith(']'))
        {
            var approx = EstimateTopLevelRows(trimmed);
            if (approx > EdgeMaxPointsToPrettyPrint)
            {
                try
                {
                    using var doc = JsonDocument.Parse(trimmed);
                    if (doc.RootElement.ValueKind == JsonValueKind.Array &&
                        TrySummarizePointArray(doc.RootElement, out var summary, EdgeMaxPointsToPrettyPrint,
                            "点列共 {0} 点（全文过大，窗口内为摘要；可用「复制完整 JSON」）"))
                        return summary;
                }
                catch
                {
                    // fall through
                }

                return HugeEdgePayloadNotice(payload);
            }
        }

        var pretty = FormatPayload(payload);
        if (pretty.Length <= EdgePrettyMaxChars)
            return pretty;
        return pretty[..EdgePrettyMaxChars] +
               $"\n…（已截断显示，窗口内约 {EdgePrettyMaxChars:N0} 字符；全文 {pretty.Length:N0} 字符，请用「复制完整 JSON」）";
    }

    private static string HugeEdgePayloadNotice(string payload)
    {
        var len = payload.Length;
        var trimmed = payload.Trim();
        if (trimmed.StartsWith('[') && trimmed.EndsWith(']'))
        {
            var approx = EstimateTopLevelRows(trimmed);
            return $"（点列 JSON 约 {approx:N0} 点 · {len:N0} 字符）\n" +
                   "在窗口内展开全文会导致 WinUI 编辑器严重卡顿，故仅显示摘要。\n" +
                   "请使用下方「复制完整 JSON」获取全文，或在外部工具中查看。";
        }

        return $"（数据约 {len:N0} 字符，窗口内不展开全文）\n" +
               "请使用「复制完整 JSON」获取完整内容。";
    }

    /// <summary>算子配置窗预览：大点列不整表排版，避免 WinUI Editor 卡顿。</summary>
    public static string FormatForConfigView(string? payload)
    {
        if (string.IsNullOrWhiteSpace(payload))
            return FormatPayload(payload);

        if (payload.Length >= ConfigHugePayloadChars)
            return HugePayloadNotice(payload.Length);

        var trimmed = payload.Trim();
        if (trimmed.Length > 20_000 && trimmed.StartsWith('[') && trimmed.EndsWith(']'))
        {
            var approx = EstimateTopLevelRows(trimmed);
            if (approx > ConfigMaxPointsToPrettyPrint)
            {
                return $"（点列 JSON 约 {approx} 点 · {trimmed.Length:N0} 字符，配置窗不解析全文）\n" +
                       "请单击画布上的数据连线打开「连线数据」查看完整内容。";
            }
        }

        if (trimmed.StartsWith('[') && trimmed.EndsWith(']'))
        {
            try
            {
                using var doc = JsonDocument.Parse(trimmed);
                if (doc.RootElement.ValueKind == JsonValueKind.Array &&
                    TrySummarizePointArray(doc.RootElement, out var summary, ConfigMaxPointsToPrettyPrint,
                        "（点列共 {0} 点，配置窗仅摘要）"))
                    return summary;
            }
            catch
            {
                // fall through
            }
        }

        var pretty = FormatPayload(payload);
        if (pretty.Length <= ConfigPrettyMaxChars)
            return pretty;
        return pretty[..ConfigPrettyMaxChars] + TruncateSuffix(pretty.Length);
    }

    private static string HugePayloadNotice(int length)
        => $"（点列/数据较大：约 {length:N0} 字符，配置窗不展开）\n" +
           "请单击画布上的数据连线，或运行后从「连线数据」窗口查看完整 JSON。";

    private static string TruncateSuffix(int totalLength)
        => $"\n…（已截断，全文约 {totalLength:N0} 字符；完整内容请点数据连线查看）";

    private static bool TrySummarizePointArray(JsonElement root, out string summary, int maxFullPrettyPoints,
        string summaryHeaderFormat)
    {
        summary = "";
        var rows = new List<JsonElement>();
        foreach (var el in root.EnumerateArray())
        {
            if (el.ValueKind != JsonValueKind.Array)
                return false;
            rows.Add(el);
        }

        var n = rows.Count;
        if (n == 0)
        {
            summary = "（空点列 []）";
            return true;
        }

        if (n <= maxFullPrettyPoints)
        {
            var pretty = JsonSerializer.Serialize(root, new JsonSerializerOptions { WriteIndented = true });
            var maxChars = maxFullPrettyPoints <= ConfigMaxPointsToPrettyPrint
                ? ConfigPrettyMaxChars
                : EdgePrettyMaxChars;
            if (pretty.Length <= maxChars)
            {
                summary = $"（共 {n} 点）\n{pretty}";
                return true;
            }
        }

        var sb = new StringBuilder();
        sb.AppendFormat(CultureInfo.InvariantCulture, summaryHeaderFormat, n);
        sb.AppendLine();
        AppendRowSample(sb, rows, 0, 5, "首");
        if (n > 10)
            sb.AppendLine("  …");
        AppendRowSample(sb, rows, Math.Max(0, n - 3), Math.Min(3, n), "末");
        summary = sb.ToString();
        return true;
    }

    private static void AppendRowSample(StringBuilder sb, List<JsonElement> rows, int start, int count, string label)
    {
        for (var i = 0; i < count && start + i < rows.Count; i++)
        {
            var idx = start + i;
            sb.Append("  ").Append(label).Append('[').Append(idx).Append("] ");
            sb.Append(CompactRow(rows[idx]));
            sb.AppendLine();
        }
    }

    private static int EstimateTopLevelRows(string json)
    {
        var rows = 1;
        for (var i = 0; i + 2 < json.Length; i++)
        {
            if (json[i] == ']' && json[i + 1] == ',' && json[i + 2] == '[')
                rows++;
        }
        return rows;
    }

    private static string CompactRow(JsonElement row)
    {
        var parts = new List<string>();
        foreach (var n in row.EnumerateArray())
            parts.Add(n.ValueKind == JsonValueKind.Number
                ? n.GetDouble().ToString("G6", CultureInfo.InvariantCulture)
                : n.ToString());
        return "[" + string.Join(", ", parts) + "]";
    }
}