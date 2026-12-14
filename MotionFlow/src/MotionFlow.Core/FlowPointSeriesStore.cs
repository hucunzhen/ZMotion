using System.Globalization;
using System.Text;
using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>运行后点列二进制视图（ref → 行），避免在 UI 与算子链上反复 JSON 编解码。</summary>
public sealed class FlowPointSeriesStore
{
    private readonly Dictionary<string, double[][]> _byRef = new(StringComparer.Ordinal);

    public IReadOnlyDictionary<string, double[][]> All => _byRef;

    public void Clear() => _byRef.Clear();

    public bool TryGet(string pointRef, out double[][] rows)
    {
        if (_byRef.TryGetValue(pointRef, out var r) && r.Length > 0)
        {
            rows = r;
            return true;
        }
        rows = [];
        return false;
    }

    public static string RefKey(string nodeId, string portName) => $"{nodeId}:{portName}";

    public void LoadFromReport(string? reportJson)
    {
        Clear();
        if (string.IsNullOrWhiteSpace(reportJson))
            return;

        try
        {
            using var doc = JsonDocument.Parse(reportJson);
            if (!doc.RootElement.TryGetProperty("pointSeries", out var series)
                || series.ValueKind != JsonValueKind.Array)
                return;

            foreach (var item in series.EnumerateArray())
            {
                var id = item.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
                if (string.IsNullOrEmpty(id) || !item.TryGetProperty("rows", out var rowsEl))
                    continue;
                var rows = ParseRows(rowsEl);
                if (rows.Length > 0)
                    _byRef[id] = rows;
            }
        }
        catch
        {
            Clear();
        }
    }

    private static double[][] ParseRows(JsonElement rowsEl)
    {
        if (rowsEl.ValueKind != JsonValueKind.Array)
            return [];
        var list = new List<double[]>();
        foreach (var row in rowsEl.EnumerateArray())
        {
            if (row.ValueKind != JsonValueKind.Array)
                continue;
            list.Add(row.EnumerateArray().Select(e => e.GetDouble()).ToArray());
        }
        return list.ToArray();
    }
}

public static class PointSeriesFormatting
{
    public static string Describe(double[][] rows)
    {
        if (rows.Length == 0)
            return "（空点列）";
        var axisCount = rows[0].Length;
        var sb = new StringBuilder();
        sb.Append("点列 ").Append(rows.Length).Append(" 行 × ").Append(axisCount).Append(" 轴（内存视图，非 JSON 串）");
        sb.AppendLine();
        AppendSample(sb, rows, 0, Math.Min(4, rows.Length), "首");
        if (rows.Length > 8)
            sb.AppendLine("  …");
        if (rows.Length > 4)
            AppendSample(sb, rows, Math.Max(0, rows.Length - 2), Math.Min(2, rows.Length), "末");
        return sb.ToString();
    }

    private static void AppendSample(StringBuilder sb, double[][] rows, int start, int count, string label)
    {
        for (var i = 0; i < count && start + i < rows.Length; i++)
        {
            var idx = start + i;
            sb.Append("  ").Append(label).Append('[').Append(idx).Append("] ");
            sb.Append('[');
            for (var a = 0; a < rows[idx].Length; a++)
            {
                if (a > 0) sb.Append(", ");
                sb.Append(rows[idx][a].ToString("G6", CultureInfo.InvariantCulture));
            }
            sb.AppendLine("]");
        }
    }
}