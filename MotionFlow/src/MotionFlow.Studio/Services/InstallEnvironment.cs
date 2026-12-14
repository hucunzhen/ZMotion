namespace MotionFlow.Studio.Services;

/// <summary>
/// 安装程序写入的系统环境变量；Studio / 配置编辑器据此定位路径。
/// </summary>
internal static class InstallEnvironment
{
    public const string PlatformFoundationHome = "PLATFORM_FOUNDATION_HOME";
    public const string PlatformConfigEditorHome = "PLATFORM_CONFIG_EDITOR_HOME";
    public const string ZMotionConfigRoot = "ZMOTION_CONFIG_ROOT";
    public const string MotionFlowStudioHome = "MOTIONFLOW_STUDIO_HOME";

    public static IEnumerable<string> ReadRoots(params string[] variableNames)
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var list = new List<string>();
        foreach (var name in variableNames)
        {
            var v = Environment.GetEnvironmentVariable(name);
            if (string.IsNullOrWhiteSpace(v))
                continue;
            string full;
            try
            {
                full = Path.GetFullPath(v.Trim());
            }
            catch
            {
                continue;
            }
            if (Directory.Exists(full) && seen.Add(full))
                list.Add(full);
        }
        return list;
    }

    public static IEnumerable<string> PlatformFoundationInstallRoots()
        => ReadRoots(PlatformFoundationHome, PlatformConfigEditorHome);

    public static string? ResolveConfigDirectory()
    {
        var zroot = Environment.GetEnvironmentVariable(ZMotionConfigRoot);
        if (!string.IsNullOrWhiteSpace(zroot))
        {
            try
            {
                var full = Path.GetFullPath(zroot.Trim());
                if (Directory.Exists(full))
                    return full;
            }
            catch
            {
                // fall through
            }
        }

        foreach (var root in PlatformFoundationInstallRoots())
        {
            var config = Path.Combine(root, "config");
            if (Directory.Exists(config))
                return config;
        }

        var studio = Environment.GetEnvironmentVariable(MotionFlowStudioHome);
        if (!string.IsNullOrWhiteSpace(studio))
        {
            try
            {
                var config = Path.Combine(Path.GetFullPath(studio.Trim()), "config");
                if (Directory.Exists(config))
                    return config;
            }
            catch
            {
                // ignore
            }
        }

        return null;
    }

    public static string EnvDiagnosticsForHint()
    {
        var lines = new List<string>
        {
            $"{PlatformFoundationHome}={Environment.GetEnvironmentVariable(PlatformFoundationHome) ?? "（未设置）"}",
            $"{PlatformConfigEditorHome}={Environment.GetEnvironmentVariable(PlatformConfigEditorHome) ?? "（未设置）"}",
            $"{ZMotionConfigRoot}={Environment.GetEnvironmentVariable(ZMotionConfigRoot) ?? "（未设置）"}",
            $"{MotionFlowStudioHome}={Environment.GetEnvironmentVariable(MotionFlowStudioHome) ?? "（未设置）"}",
        };
        return string.Join('\n', lines);
    }
}