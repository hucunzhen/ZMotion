using Microsoft.Win32;
using MotionFlow.Interop;

namespace MotionFlow.Studio.Services;

public static class ConfigEditorLauncher
{
    public static bool TryLaunch(out string? failureHint)
    {
        failureHint = null;
        var exe = ResolveConfigEditorExe();
        if (exe is null || !File.Exists(exe))
        {
            failureHint = BuildNotFoundHint();
            return false;
        }

        var workDir = Path.GetDirectoryName(exe)!;
        var configPath = ResolveAppsettingsPathForEditor(exe);
        var args = string.IsNullOrEmpty(configPath) ? "" : $"--config \"{configPath}\"";

        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
        {
            FileName = exe,
            Arguments = args,
            WorkingDirectory = workDir,
            UseShellExecute = true
        });
        return true;
    }

    public static bool TryLaunch() => TryLaunch(out _);

    public static string? ResolveConfigEditorExe()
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
            TryAdd(Path.Combine(root, "PlatformConfig.Editor.exe"));

        foreach (var root in InstallEnvironment.ReadRoots(InstallEnvironment.MotionFlowStudioHome))
            TryAdd(Path.Combine(root, "PlatformConfig.Editor.exe"));

        TryAdd(Path.Combine(AppContext.BaseDirectory, "PlatformConfig.Editor.exe"));

        foreach (var installRoot in ResolvePlatformFoundationInstallDirsFromRegistryAndPf())
            TryAdd(Path.Combine(installRoot, "PlatformConfig.Editor.exe"));

        foreach (var ancestor in AncestorDirectories(AppContext.BaseDirectory, 14))
        {
            TryAdd(Path.Combine(ancestor, "PlatformConfig.Editor.exe"));

            var zmotion = Directory.Exists(Path.Combine(ancestor, "PlatformFoundation"))
                ? ancestor
                : Directory.Exists(Path.Combine(ancestor, "ZMotion", "PlatformFoundation"))
                    ? Path.Combine(ancestor, "ZMotion")
                    : null;
            if (zmotion is null)
                continue;

            var editorRoot = Path.Combine(zmotion, "PlatformFoundation", "src", "PlatformConfig.Editor");
            foreach (var rel in EditorBinRelativePaths)
                TryAdd(Path.Combine(editorRoot, rel));

            foreach (var rel in EditorDistRelativePaths)
                TryAdd(Path.Combine(zmotion, "PlatformFoundation", rel));
        }

        return candidates.FirstOrDefault();
    }

    public static string? ResolveAppsettingsPathForEditor(string? editorExe = null)
    {
        var resolved = AppsettingsPathResolver.Resolve();
        if (!string.IsNullOrEmpty(resolved) && File.Exists(resolved))
            return resolved;

        if (!string.IsNullOrWhiteSpace(editorExe))
        {
            var editorDir = Path.GetDirectoryName(editorExe);
            if (!string.IsNullOrEmpty(editorDir))
            {
                var beside = Path.Combine(editorDir, "config", "appsettings.json");
                if (File.Exists(beside))
                    return beside;
            }
        }

        return resolved;
    }

    private static IEnumerable<string> ResolvePlatformFoundationInstallDirsFromRegistryAndPf()
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        void TryAdd(string? dir)
        {
            if (string.IsNullOrWhiteSpace(dir))
                return;
            try
            {
                dir = Path.GetFullPath(dir.Trim());
            }
            catch
            {
                return;
            }
            if (Directory.Exists(dir))
                seen.Add(dir);
        }

        foreach (var reg in RegistryInstallPaths())
            TryAdd(reg);

        foreach (var root in ProgramFilesRoots())
        {
            foreach (var name in InstalledProductFolderNames)
                TryAdd(Path.Combine(root, name));
        }

        return seen;
    }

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
                yield return v;
        }
    }

    private static IEnumerable<string> ProgramFilesRoots()
    {
        var roots = new List<string>();
        void add(string? p)
        {
            if (!string.IsNullOrWhiteSpace(p) && Directory.Exists(p))
                roots.Add(p);
        }

        add(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles));
        add(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86));
        add(@"D:\Program Files");
        add(@"D:\Program Files (x86)");
        return roots.Distinct(StringComparer.OrdinalIgnoreCase);
    }

    private static readonly string[] InstalledProductFolderNames =
    [
        "Platform Foundation",
        "PlatformConfig Editor",
    ];

    private static string BuildNotFoundHint()
    {
        return "未找到 PlatformConfig.Editor.exe。\n\n" +
               "请安装 Platform Foundation，安装程序会写入系统环境变量（需重启 Studio 后生效）：\n" +
               $"  {InstallEnvironment.PlatformFoundationHome}\n" +
               $"  {InstallEnvironment.ZMotionConfigRoot}\n" +
               $"  {InstallEnvironment.PlatformConfigEditorHome}\n\n" +
               "当前环境变量：\n" +
               InstallEnvironment.EnvDiagnosticsForHint() + "\n\n" +
               "也可手动设置（管理员 CMD）：\n" +
               $"  setx {InstallEnvironment.PlatformFoundationHome} \"D:\\Program Files\\Platform Foundation\" /M\n" +
               $"  setx {InstallEnvironment.ZMotionConfigRoot} \"D:\\Program Files\\Platform Foundation\\config\" /M\n\n" +
               $"Studio 运行目录：\n{AppContext.BaseDirectory}";
    }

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

    private static readonly string[] EditorBinRelativePaths =
    [
        @"bin\x64\Debug\net9.0-windows\PlatformConfig.Editor.exe",
        @"bin\x64\Debug\net9.0-windows\win-x64\PlatformConfig.Editor.exe",
        @"bin\x64\Release\net9.0-windows\PlatformConfig.Editor.exe",
        @"bin\x64\Release\net9.0-windows\win-x64\PlatformConfig.Editor.exe",
        @"bin\Debug\net9.0-windows\PlatformConfig.Editor.exe",
        @"bin\Release\net9.0-windows\PlatformConfig.Editor.exe",
    ];

    private static readonly string[] EditorDistRelativePaths =
    [
        @"dist\installer-publish\PlatformConfig.Editor.exe",
        @"dist\PlatformFoundation-Release-win-x64\PlatformConfig.Editor.exe",
        @"dist\PlatformConfig.Editor-Release-win-x64\PlatformConfig.Editor.exe",
    ];
}