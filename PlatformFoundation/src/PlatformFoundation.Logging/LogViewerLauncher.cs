namespace PlatformFoundation.Logging;

public static class LogViewerLauncher
{
    public static bool TryLaunch(string? fromApp = null, string? searchQuery = null)
    {
        var exe = ResolveLogViewerExe();
        if (exe == null || !File.Exists(exe))
            return false;
        var args = new List<string>();
        if (!string.IsNullOrWhiteSpace(fromApp))
            args.Add($"--app \"{fromApp}\"");
        if (!string.IsNullOrWhiteSpace(searchQuery))
            args.Add($"--q \"{searchQuery}\"");
        var psi = new System.Diagnostics.ProcessStartInfo
        {
            FileName = exe,
            Arguments = string.Join(" ", args),
            UseShellExecute = true,
        };
        System.Diagnostics.Process.Start(psi);
        return true;
    }

    public static string? ResolveLogViewerExe()
    {
        var baseDir = AppContext.BaseDirectory;
        var c1 = Path.Combine(baseDir, "PlatformFoundation.LogViewer.exe");
        if (File.Exists(c1))
            return c1;
        var candidates = new[]
        {
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..",
                "PlatformFoundation.LogViewer", "bin", "Release", "net9.0-windows", "PlatformFoundation.LogViewer.exe")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "..", "PlatformFoundation",
                "src", "PlatformFoundation.LogViewer", "bin", "Release", "net9.0-windows",
                "PlatformFoundation.LogViewer.exe")),
        };
        foreach (var c in candidates)
        {
            if (File.Exists(c))
                return c;
        }
        return null;
    }
}