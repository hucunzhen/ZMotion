namespace PlatformFoundation.Logging;

public sealed class LoggingOptions
{
    public string Directory { get; set; } = "";
    public AppLogOptions App { get; set; } = new();
    public AuditLogOptions Audit { get; set; } = new();
}

public sealed class AppLogOptions
{
    public bool Enabled { get; set; } = true;
    public LogLevel Level { get; set; } = LogLevel.Info;
    public int MaxFileMb { get; set; } = 32;
    public int MaxDays { get; set; } = 14;
}

public sealed class AuditLogOptions
{
    public bool Enabled { get; set; } = true;
    public int MaxFileMb { get; set; } = 64;
    public int MaxDays { get; set; } = 90;
}