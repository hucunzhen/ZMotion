using System.Windows;
using PlatformFoundation.Logging;

namespace PlatformFoundation.LogViewer;

public partial class App : Application
{
    public static StartupOptions Cli { get; } = new();

    protected override void OnStartup(StartupEventArgs e)
    {
        Cli.Parse(e.Args);
        DispatcherUnhandledException += (_, args) =>
        {
            MessageBox.Show(args.Exception.Message, "日志浏览器错误", MessageBoxButton.OK, MessageBoxImage.Warning);
            args.Handled = true;
        };
        base.OnStartup(e);
    }
}

public sealed class StartupOptions
{
    public string LogRoot { get; set; } = LogPaths.DefaultLogRoot();
    public string? AppName { get; set; }
    public string? Query { get; set; }
    public bool AuditMode { get; set; }

    public void Parse(string[] args)
    {
        for (var i = 0; i < args.Length; i++)
        {
            var a = args[i];
            if (a == "--logRoot" && i + 1 < args.Length)
                LogRoot = LogPaths.ResolveLogRoot(args[++i]);
            else if (a == "--app" && i + 1 < args.Length)
                AppName = args[++i];
            else if (a == "--q" && i + 1 < args.Length)
                Query = args[++i];
            else if (a == "--mode" && i + 1 < args.Length)
            {
                var mode = args[++i];
                AuditMode = string.Equals(mode, "audit", StringComparison.OrdinalIgnoreCase);
            }
        }
    }
}