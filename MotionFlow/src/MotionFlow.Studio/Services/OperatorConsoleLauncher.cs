using Microsoft.Win32;

namespace MotionFlow.Studio.Services;

/// <summary>启动 Platform Foundation 操作台（PlatformMotion.Operator.exe）。</summary>
public static class OperatorConsoleLauncher
{
    public static bool TryLaunch(out string? failureHint)
    {
        failureHint = null;
        var exe = ResolveOperatorExe();
        if (exe is null || !File.Exists(exe))
        {
            failureHint = BuildNotFoundHint();
            return false;
        }

        var workDir = Path.GetDirectoryName(exe)!;
        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
        {
            FileName = exe,
            WorkingDirectory = workDir,
            UseShellExecute = true
        });
        return true;
    }

    public static bool TryLaunch() => TryLaunch(out _);

    public static string? ResolveOperatorExe()
    {
        var candidates = new List<string>();

        void TryAdd(string? path)
        {
            if (string.IsNullOrWhiteSpace(path))
                return;
            try
            {
                path = Path.GetFullPath(path);
            }
            catch
            {
                return;
            }

            if (File.Exists(path) && !candidates.Contains(path, StringComparer.OrdinalIgnoreCase))
                candidates.Add(path);
        }

        foreach (var root in InstallEnvironment.PlatformFoundationInstallRoots())
            TryAdd(Path.Combine(root, "PlatformMotion.Operator.exe"));

        foreach (var root in InstallEnvironment.ReadRoots(InstallEnvironment.MotionFlowStudioHome))
            TryAdd(Path.Combine(root, "PlatformMotion.Operator.exe"));

        TryAdd(Path.Combine(AppContext.BaseDirectory, "PlatformMotion.Operator.exe"));

        foreach (var installRoot in ResolvePlatformFoundationInstallDirsFromRegistryAndPf())
            TryAdd(Path.Combine(installRoot, "PlatformMotion.Operator.exe"));

        foreach (var ancestor in AncestorDirectories(AppContext.BaseDirectory, 14))
        {
            TryAdd(Path.Combine(ancestor, "PlatformMotion.Operator.exe"));

            var zmotion = Directory.Exists(Path.Combine(ancestor, "PlatformFoundation"))
                ? ancestor
                : Directory.Exists(Path.Combine(ancestor, "ZMotion", "PlatformFoundation"))
                    ? Path.Combine(ancestor, "ZMotion")
                    : null;
            if (zmotion is null)
                continue;

            var operatorRoot = Path.Combine(zmotion, "PlatformFoundation", "src", "PlatformMotion.Operator");
            foreach (var rel in OperatorBinRelativePaths)
                TryAdd(Path.Combine(operatorRoot, rel));

            foreach (var rel in OperatorDistRelativePaths)
                TryAdd(Path.Combine(zmotion, "PlatformFoundation", rel));
        }

        return candidates.FirstOrDefault();
    }

    private static IEnumerable<string> ResolvePlatformFoundationInstallDirsFromRegistryAndPf()
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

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
            {
                var d = v.Trim();
                if (seen.Add(d))
                    yield return d;
            }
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

    private static readonly string[] InstalledProductFolderNames =
    [
        "Platform Foundation",
        "PlatformConfig Editor",
    ];

    private static string BuildNotFoundHint() =>
        "未找到 PlatformMotion.Operator.exe（操作台）。\n\n" +
        "请安装 Platform Foundation，或在 Studio 输出目录旁放置操作台。\n\n" +
        InstallEnvironment.EnvDiagnosticsForHint() + "\n\n" +
        $"Studio 运行目录：\n{AppContext.BaseDirectory}";

    private static IEnumerable<string> AncestorDirectories(string start, int maxDepth)
    {
        var current = start;
        for (var i = 0; i < maxDepth; i++)
        {
            yield return current;
            var parent = Directory.GetParent(current)?.FullName;
            if (string.IsNullOrEmpty(parent) || parent == current)
                yield break;
            current = parent;
        }
    }

    private static readonly string[] OperatorBinRelativePaths =
    [
        @"bin\x64\Release\net9.0-windows\win-x64\PlatformMotion.Operator.exe",
        @"bin\x64\Debug\net9.0-windows\win-x64\PlatformMotion.Operator.exe",
        @"bin\x64\Release\net9.0-windows\PlatformMotion.Operator.exe",
        @"bin\x64\Debug\net9.0-windows\PlatformMotion.Operator.exe",
        @"bin\Release\net9.0-windows\PlatformMotion.Operator.exe",
        @"bin\Debug\net9.0-windows\PlatformMotion.Operator.exe",
    ];

    private static readonly string[] OperatorDistRelativePaths =
    [
        @"dist\installer-publish\PlatformMotion.Operator.exe",
        @"dist\PlatformFoundation-Release-win-x64\PlatformMotion.Operator.exe",
    ];
}