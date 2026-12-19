using System.Windows;

namespace PlatformConfig.Editor;

public partial class App : Application
{
    /// <summary>由 --config 指定；MainWindow 优先打开此文件。</summary>
    public static string? StartupConfigPath { get; private set; }

    protected override void OnStartup(StartupEventArgs e)
    {
        var rc = ConfigMerger.TryRunMergeCli(e.Args);
        if (rc >= 0)
        {
            Shutdown(rc is 0 or 1 ? 0 : rc);
            return;
        }

        StartupConfigPath = ParseConfigArg(e.Args);
        new MainWindow().Show();
        base.OnStartup(e);
    }

    private static string? ParseConfigArg(string[] args)
    {
        for (var i = 0; i < args.Length; i++)
        {
            if (!string.Equals(args[i], "--config", StringComparison.OrdinalIgnoreCase))
                continue;
            if (i + 1 >= args.Length)
                return null;
            var p = args[i + 1].Trim().Trim('"');
            return string.IsNullOrEmpty(p) ? null : p;
        }
        return null;
    }
}