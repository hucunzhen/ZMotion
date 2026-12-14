using System.Text.Json;
#if WINDOWS
using Microsoft.Win32;
#endif

namespace PlatformFoundation.Logging;

/// <summary>
/// 与 native PlatformConfigPath / MotionFlow AppsettingsPathResolver 一致的 appsettings.json 定位。
/// </summary>
public static class AppsettingsPathResolver
{
    public const string PlatformFoundationHome = "PLATFORM_FOUNDATION_HOME";
    public const string ZMotionConfigRoot = "ZMOTION_CONFIG_ROOT";

    private static readonly string[] InstalledProductFolderNames =
    [
        "Platform Foundation",
        "PlatformConfig Editor",
    ];

    public static string? Resolve()
    {
        foreach (var path in CandidatePaths())
        {
            if (!File.Exists(path))
                continue;
            var redirected = TryPathsConfigRoot(path);
            if (!string.IsNullOrEmpty(redirected) && File.Exists(redirected))
                return Path.GetFullPath(redirected);
            return Path.GetFullPath(path);
        }
        return null;
    }

    public static IEnumerable<string> CandidatePaths()
    {
        var zroot = Environment.GetEnvironmentVariable(ZMotionConfigRoot);
        if (!string.IsNullOrWhiteSpace(zroot))
        {
            var trimmed = zroot.Trim();
            if (trimmed.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
                yield return trimmed;
            else
                yield return Path.Combine(trimmed, "appsettings.json");
        }

        foreach (var envName in new[] { PlatformFoundationHome, "PLATFORM_CONFIG_EDITOR_HOME", "MOTIONFLOW_STUDIO_HOME" })
        {
            var home = Environment.GetEnvironmentVariable(envName);
            if (!string.IsNullOrWhiteSpace(home))
                yield return Path.Combine(home.Trim(), "config", "appsettings.json");
        }

        yield return Path.Combine(AppContext.BaseDirectory, "config", "appsettings.json");

        foreach (var installCfg in EnumerateInstalledConfigFiles())
            yield return installCfg;

        foreach (var workspaceCfg in EnumerateWorkspacePlatformFoundationConfig())
            yield return workspaceCfg;
    }

    public static string? TryPathsConfigRoot(string appsettingsPath)
    {
        if (!File.Exists(appsettingsPath))
            return null;
        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(appsettingsPath));
            var root = doc.RootElement;
            if (root.TryGetProperty("paths", out var paths) &&
                paths.TryGetProperty("configRoot", out var cr))
            {
                var s = cr.GetString()?.Trim();
                if (!string.IsNullOrEmpty(s))
                    return Path.Combine(s, "appsettings.json");
            }
            if (root.TryGetProperty("configRoot", out var legacy) && legacy.ValueKind == JsonValueKind.String)
            {
                var s = legacy.GetString()?.Trim();
                if (!string.IsNullOrEmpty(s))
                    return Path.Combine(s, "appsettings.json");
            }
        }
        catch
        {
            // ignore
        }
        return null;
    }

    private static IEnumerable<string> EnumerateWorkspacePlatformFoundationConfig()
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var dir = AppContext.BaseDirectory;
        for (var depth = 0; depth < 14 && !string.IsNullOrEmpty(dir); depth++)
        {
            foreach (var rel in new[]
                     {
                         Path.Combine("PlatformFoundation", "config", "appsettings.json"),
                         Path.Combine("ZMotion", "PlatformFoundation", "config", "appsettings.json"),
                     })
            {
                var cand = Path.Combine(dir, rel);
                if (!File.Exists(cand))
                    continue;
                try
                {
                    cand = Path.GetFullPath(cand);
                }
                catch
                {
                    continue;
                }
                if (seen.Add(cand))
                    yield return cand;
            }
            dir = Directory.GetParent(dir)?.FullName;
        }
    }

    private static IEnumerable<string> EnumerateInstalledConfigFiles()
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var dir in DiscoverInstallRoots())
        {
            var cfg = Path.Combine(dir, "config", "appsettings.json");
            if (!File.Exists(cfg))
                continue;
            try
            {
                cfg = Path.GetFullPath(cfg);
            }
            catch
            {
                continue;
            }
            if (seen.Add(cfg))
                yield return cfg;
        }
    }

    private static IEnumerable<string> DiscoverInstallRoots()
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

#if WINDOWS
        foreach (var reg in RegistryInstallPaths())
        {
            if (Directory.Exists(reg) && seen.Add(reg))
                yield return reg;
        }

        foreach (var root in ProgramFilesRoots())
        {
            foreach (var name in InstalledProductFolderNames)
            {
                var dir = Path.Combine(root, name);
                if (Directory.Exists(dir) && seen.Add(dir))
                    yield return dir;
            }
        }
#else
        _ = seen;
        yield break;
#endif
    }

#if WINDOWS
    private static IEnumerable<string> RegistryInstallPaths()
    {
        string? ReadKey(RegistryKey hive, string subPath)
        {
            try
            {
                using var key = hive.OpenSubKey(subPath);
                return key?.GetValue("InstallPath") as string;
            }
            catch
            {
                return null;
            }
        }

        foreach (var sub in new[]
                 {
                     @"Software\PlatformFoundation\Platform Foundation",
                     @"Software\PlatformFoundation\PlatformConfig Editor",
                 })
        {
            var v = ReadKey(Registry.LocalMachine, sub) ?? ReadKey(Registry.CurrentUser, sub);
            if (!string.IsNullOrWhiteSpace(v))
                yield return v.Trim();
        }
    }

    private static IEnumerable<string> ProgramFilesRoots()
    {
        var roots = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void add(string? p)
        {
            if (!string.IsNullOrWhiteSpace(p) && Directory.Exists(p))
                roots.Add(p);
        }

        add(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles));
        add(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86));
        return roots;
    }
#endif
}