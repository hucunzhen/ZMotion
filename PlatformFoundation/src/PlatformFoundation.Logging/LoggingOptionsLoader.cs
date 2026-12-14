using System.Text.Json;

namespace PlatformFoundation.Logging;

public static class LoggingOptionsLoader
{
    public static LoggingOptions Load(string? configFilePath)
    {
        var options = new LoggingOptions();
        if (string.IsNullOrWhiteSpace(configFilePath) || !File.Exists(configFilePath))
            return MigrateLegacyFlatKeys(options, null);

        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(configFilePath));
            if (!doc.RootElement.TryGetProperty("logging", out var logging))
                return options;

            if (logging.TryGetProperty("directory", out var dir))
                options.Directory = dir.GetString() ?? "";

            if (logging.TryGetProperty("app", out var app))
                ApplyApp(options.App, app);
            else
                MigrateLegacyFlatKeys(options, logging);

            if (logging.TryGetProperty("audit", out var audit))
                ApplyAudit(options.Audit, audit);

            return options;
        }
        catch
        {
            return options;
        }
    }

    private static LoggingOptions MigrateLegacyFlatKeys(LoggingOptions options, JsonElement? legacyLogging)
    {
        if (legacyLogging is not { } logging)
            return options;
        if (logging.TryGetProperty("level", out var level))
            options.App.Level = ParseLevel(level.GetString());
        if (logging.TryGetProperty("maxFileMb", out var mb))
            options.App.MaxFileMb = mb.GetInt32();
        return options;
    }

    private static void ApplyApp(AppLogOptions app, JsonElement el)
    {
        if (el.TryGetProperty("enabled", out var en))
            app.Enabled = en.ValueKind == JsonValueKind.True;
        if (el.TryGetProperty("level", out var level))
            app.Level = ParseLevel(level.GetString());
        if (el.TryGetProperty("maxFileMb", out var mb))
            app.MaxFileMb = mb.GetInt32();
        if (el.TryGetProperty("maxDays", out var days))
            app.MaxDays = days.GetInt32();
    }

    private static void ApplyAudit(AuditLogOptions audit, JsonElement el)
    {
        if (el.TryGetProperty("enabled", out var en))
            audit.Enabled = en.ValueKind == JsonValueKind.True;
        if (el.TryGetProperty("maxFileMb", out var mb))
            audit.MaxFileMb = mb.GetInt32();
        if (el.TryGetProperty("maxDays", out var days))
            audit.MaxDays = days.GetInt32();
    }

    private static LogLevel ParseLevel(string? name)
    {
        return name?.Trim().ToLowerInvariant() switch
        {
            "trace" => LogLevel.Trace,
            "debug" => LogLevel.Debug,
            "warn" or "warning" => LogLevel.Warn,
            "error" => LogLevel.Error,
            _ => LogLevel.Info,
        };
    }
}