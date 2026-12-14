using System.Text;
using System.Text.Json;
using PlatformFoundation.Logging.Parsing;

namespace PlatformFoundation.Logging.Catalog;

public static class LogFileReader
{
    /// <summary>与正在写入的日志（Studio/Monitor）并存读取。</summary>
    public static IEnumerable<string> ReadSharedLines(string filePath)
    {
        if (!File.Exists(filePath))
            yield break;
        using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read,
            FileShare.ReadWrite | FileShare.Delete);
        using var reader = new StreamReader(fs, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        while (true)
        {
            var line = reader.ReadLine();
            if (line is null)
                break;
            yield return line;
        }
    }

    public static IEnumerable<AppLogLine> ReadAppLogLines(string filePath, int maxLines = 100_000)
    {
        var n = 0;
        foreach (var raw in ReadSharedLines(filePath))
        {
            n++;
            if (n > maxLines)
                yield break;
            yield return AppLogLine.Parse(raw, n);
        }
    }

    public static IEnumerable<(int lineNumber, AuditRecord record, string raw)> ReadAuditLines(string filePath, int maxLines = 100_000)
    {
        var n = 0;
        foreach (var raw in ReadSharedLines(filePath))
        {
            n++;
            if (n > maxLines)
                yield break;
            if (string.IsNullOrWhiteSpace(raw))
                continue;
            AuditRecord? record = null;
            try
            {
                record = JsonSerializer.Deserialize<AuditRecord>(raw, JsonOpts);
            }
            catch
            {
                // keep raw only
            }

            if (record != null)
                yield return (n, record, raw);
            else
            {
                yield return (n, new AuditRecord
                {
                    Ts = DateTimeOffset.MinValue,
                    Action = "(parse error)",
                    Cat = "",
                    App = "",
                    User = "",
                    Result = "",
                }, raw);
            }
        }
    }

    public static IReadOnlyList<string> ListDailyFiles(string folder, string extension)
    {
        if (!Directory.Exists(folder))
            return [];
        return Directory.GetFiles(folder, "*" + extension)
            .OrderByDescending(File.GetLastWriteTimeUtc)
            .Select(Path.GetFileName)
            .Where(n => n != null)
            .Cast<string>()
            .ToList();
    }

    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        PropertyNameCaseInsensitive = true,
    };
}