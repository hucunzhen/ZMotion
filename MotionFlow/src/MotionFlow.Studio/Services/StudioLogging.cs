using Microsoft.Maui.Controls;
using MotionFlow.Interop;
using PlatformFoundation.Logging;

namespace MotionFlow.Studio.Services;

internal static class StudioLogging
{
    private static bool _initialized;

    public static void EnsureInitialized()
    {
        if (_initialized || LoggingHost.IsInitialized)
        {
            _initialized = true;
            return;
        }

        var configPath = ResolveAppsettingsPath();
        LoggingHost.Initialize("MotionFlow.Studio", configPath);
        _initialized = true;
        AppLog.Info("Studio", "启动");
    }

    public static string? ResolveAppsettingsPath() => MotionFlow.Interop.AppsettingsPathResolver.Resolve();

    public static void OpenLogViewer()
    {
        if (!LogViewerLauncher.TryLaunch("MotionFlow.Studio"))
        {
            var page = Application.Current?.Windows.FirstOrDefault()?.Page;
            if (page != null)
            {
                MainThread.BeginInvokeOnMainThread(() =>
                    page.DisplayAlert("日志浏览器",
                        "未找到 PlatformFoundation.LogViewer.exe，请先编译 PlatformFoundation.LogViewer 或与 Studio 放在同一目录。",
                        "确定"));
            }
            return;
        }
        OperationLog.Record("Studio", "OpenLogViewer");
    }
}