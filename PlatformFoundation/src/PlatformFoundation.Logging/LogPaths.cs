namespace PlatformFoundation.Logging;

public static class LogPaths
{
    public const string DefaultRootFolderName = "PlatformFoundation";
    public const string LogsSubfolder = "logs";

    public static string DefaultLogRoot()
    {
        var baseDir = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        return Path.Combine(baseDir, DefaultRootFolderName, LogsSubfolder);
    }

    public static string ResolveLogRoot(string? configuredDirectory)
    {
        if (!string.IsNullOrWhiteSpace(configuredDirectory))
            return Path.GetFullPath(configuredDirectory.Trim());
        return DefaultLogRoot();
    }

    public static string AppLogFolder(string logRoot, string applicationName) =>
        Path.Combine(logRoot, SanitizeAppName(applicationName), "app");

    public static string AuditLogFolder(string logRoot, string applicationName) =>
        Path.Combine(logRoot, SanitizeAppName(applicationName), "audit");

    public static string AppLogFilePath(string logRoot, string applicationName, DateOnly date) =>
        Path.Combine(AppLogFolder(logRoot, applicationName), $"{date:yyyy-MM-dd}.log");

    public static string AuditLogFilePath(string logRoot, string applicationName, DateOnly date) =>
        Path.Combine(AuditLogFolder(logRoot, applicationName), $"{date:yyyy-MM-dd}.oplog");

    public static string SanitizeAppName(string applicationName)
    {
        if (string.IsNullOrWhiteSpace(applicationName))
            return "Unknown";
        foreach (var c in Path.GetInvalidFileNameChars())
            applicationName = applicationName.Replace(c, '_');
        return applicationName;
    }

    public static IReadOnlyList<string> ListApplicationNames(string logRoot)
    {
        if (!Directory.Exists(logRoot))
            return [];
        return Directory.GetDirectories(logRoot)
            .Select(Path.GetFileName)
            .Where(n => !string.IsNullOrEmpty(n))
            .OrderBy(n => n, StringComparer.OrdinalIgnoreCase)
            .Cast<string>()
            .ToList();
    }
}