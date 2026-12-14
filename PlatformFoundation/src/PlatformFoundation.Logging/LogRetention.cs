namespace PlatformFoundation.Logging;

internal static class LogRetention
{
    public static void Prune(string logRoot, string applicationName, int maxDaysApp, int maxDaysAudit)
    {
        if (maxDaysApp > 0)
            PruneFolder(LogPaths.AppLogFolder(logRoot, applicationName), ".log", maxDaysApp);
        if (maxDaysAudit > 0)
            PruneFolder(LogPaths.AuditLogFolder(logRoot, applicationName), ".oplog", maxDaysAudit);
    }

    private static void PruneFolder(string folder, string extension, int maxDays)
    {
        if (!Directory.Exists(folder))
            return;
        var cutoff = DateTime.UtcNow.Date.AddDays(-maxDays);
        foreach (var file in Directory.EnumerateFiles(folder, "*" + extension))
        {
            var name = Path.GetFileName(file);
            if (name.Length >= 10 && DateOnly.TryParse(name.AsSpan(0, 10), out var fileDate))
            {
                if (fileDate < DateOnly.FromDateTime(cutoff))
                {
                    try
                    {
                        File.Delete(file);
                    }
                    catch
                    {
                        // ignore locked files
                    }
                }
                continue;
            }

            if (File.GetLastWriteTimeUtc(file) < cutoff)
            {
                try
                {
                    File.Delete(file);
                }
                catch
                {
                    // ignored
                }
            }
        }
    }
}