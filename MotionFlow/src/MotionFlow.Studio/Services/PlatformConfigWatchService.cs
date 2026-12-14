using MotionFlow.Interop;
using PlatformFoundation.Logging;

namespace MotionFlow.Studio.Services;

/// <summary>配置编辑器保存 appsettings 后，经 PCFG_Load 使 Studio / Native 立即读新值。</summary>
public sealed class PlatformConfigWatchService : IDisposable
{
    private FileSystemWatcher? _watcher;
    private readonly object _debounceGate = new();
    private CancellationTokenSource? _debounceCts;

    public void Start()
    {
        var path = PlatformConfigService.ConfigFilePath;
        if (string.IsNullOrEmpty(path) || !File.Exists(path))
            return;

        var dir = Path.GetDirectoryName(path);
        var file = Path.GetFileName(path);
        if (string.IsNullOrEmpty(dir) || string.IsNullOrEmpty(file))
            return;

        Stop();
        _watcher = new FileSystemWatcher(dir, file)
        {
            NotifyFilter = NotifyFilters.LastWrite | NotifyFilters.Size | NotifyFilters.FileName
        };
        _watcher.Changed += OnFsEvent;
        _watcher.Created += OnFsEvent;
        _watcher.Renamed += OnFsEvent;
        _watcher.EnableRaisingEvents = true;
        AppLog.Info("Studio", $"监视配置变更: {path}");
    }

    private void OnFsEvent(object sender, FileSystemEventArgs e) => ScheduleReload();

    private void ScheduleReload()
    {
        lock (_debounceGate)
        {
            _debounceCts?.Cancel();
            _debounceCts = new CancellationTokenSource();
            var token = _debounceCts.Token;
            _ = Task.Run(async () =>
            {
                try
                {
                    await Task.Delay(400, token).ConfigureAwait(false);
                    if (token.IsCancellationRequested)
                        return;
                    var rc = PlatformConfigService.Reload();
                    if (rc == 0)
                        AppLog.Info("Studio", "PlatformConfig 已重载（配置变更生效）");
                    else
                        AppLog.Warn("Studio", $"PlatformConfig 重载失败 rc={rc}");
                }
                catch (OperationCanceledException)
                {
                    // debounce
                }
                catch (Exception ex)
                {
                    AppLog.Warn("Studio", "配置监视重载异常: " + ex.Message);
                }
            }, token);
        }
    }

    public void Dispose()
    {
        Stop();
    }

    private void Stop()
    {
        if (_watcher is null)
            return;
        _watcher.EnableRaisingEvents = false;
        _watcher.Changed -= OnFsEvent;
        _watcher.Created -= OnFsEvent;
        _watcher.Renamed -= OnFsEvent;
        _watcher.Dispose();
        _watcher = null;
        _debounceCts?.Cancel();
    }
}