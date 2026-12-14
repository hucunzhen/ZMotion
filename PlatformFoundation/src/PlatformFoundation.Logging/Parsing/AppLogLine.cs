using System.Text.RegularExpressions;

namespace PlatformFoundation.Logging.Parsing;

public sealed partial class AppLogLine
{
    public int SourceLineNumber { get; init; }
    public string Raw { get; init; } = "";
    public DateTimeOffset? Timestamp { get; init; }
    public string? Level { get; init; }
    public string? Category { get; init; }
    public string? Message { get; init; }
    public bool Parsed { get; init; }

    private static readonly Regex LinePattern = AppLogLineRegex();

    public static AppLogLine Parse(string raw, int lineNumber = 0)
    {
        var m = LinePattern.Match(raw);
        if (!m.Success)
        {
            return new AppLogLine
            {
                SourceLineNumber = lineNumber,
                Raw = raw,
                Message = raw,
                Parsed = false,
            };
        }

        DateTimeOffset? ts = null;
        if (DateTimeOffset.TryParse(m.Groups["ts"].Value, out var parsedTs))
            ts = parsedTs;

        return new AppLogLine
        {
            SourceLineNumber = lineNumber,
            Raw = raw,
            Timestamp = ts,
            Level = m.Groups["level"].Value,
            Category = m.Groups["cat"].Value,
            Message = m.Groups["msg"].Value,
            Parsed = true,
        };
    }

    [GeneratedRegex(@"^(?<ts>\S+)\s+\[(?<level>[^\]]+)\]\s+\[(?<cat>[^\]]*)\]\s+(?<msg>.*)$")]
    private static partial Regex AppLogLineRegex();
}