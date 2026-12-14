using System.Text.Json;
using System.Text.Json.Serialization;

namespace PlatformFoundation.Logging;

public static class OperationLog
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
    };

    private static LoggingHost? _host;

    internal static void Bind(LoggingHost host) => _host = host;

    public static string CurrentWindowsUser()
    {
        try
        {
            return Environment.UserName;
        }
        catch
        {
            return "unknown";
        }
    }

    public static void Record(
        string category,
        string action,
        string? target = null,
        object? detail = null,
        OperationResult result = OperationResult.Ok,
        string? correlationId = null)
    {
        if (_host == null)
            return;
        var entry = new AuditRecord
        {
            Ts = DateTimeOffset.Now,
            App = _host.ApplicationName,
            User = CurrentWindowsUser(),
            Cat = category,
            Action = action,
            Target = target,
            Detail = detail,
            Result = result == OperationResult.Ok ? "ok" : "fail",
            Corr = correlationId,
        };
        var json = JsonSerializer.Serialize(entry, JsonOptions);
        _host.WriteAudit(json);
    }
}

public sealed class AuditRecord
{
    public DateTimeOffset Ts { get; set; }
    public string App { get; set; } = "";
    public string User { get; set; } = "";
    public string Cat { get; set; } = "";
    public string Action { get; set; } = "";
    public string? Target { get; set; }
    public object? Detail { get; set; }
    public string Result { get; set; } = "ok";
    public string? Corr { get; set; }

    public string Summary =>
        string.IsNullOrEmpty(Target) ? Action : $"{Action} → {Target}";
}