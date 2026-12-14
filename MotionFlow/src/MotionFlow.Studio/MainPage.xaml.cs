using System.Reflection;
using System.Text;
using CommunityToolkit.Maui.Storage;
using MotionFlow.Core;
using MotionFlow.Interop;
using MotionFlow.Studio.Services;
using PlatformFoundation.Logging;

namespace MotionFlow.Studio;

public partial class MainPage : ContentPage
{
    private readonly FlowEditorContext _ctx = new();
    private OperatorDef? _catalogSelection;
    private string? _currentFlowPath;
    private bool _suppressRecentSelect;
    private FlowRunSession? _flowRunSession;
    private string? _flowCorrelationId;

    public MainPage()
    {
        InitializeComponent();
        GraphView.RequestOpenConfig += OnRequestOpenConfig;
        GraphView.RequestOpenEdgeData += OnRequestOpenEdgeData;
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        if (CatalogView.ItemsSource is not null)
            return;

        StudioLogging.EnsureInitialized();
        NativeLibraryBootstrap.Ensure();
        PlatformConfigService.ConfigChanged += OnPlatformConfigChanged;
        LogEffectiveMotionConfig();
        var nativePath = Path.Combine(AppContext.BaseDirectory, "MotionOperatorNative.dll");
        if (!File.Exists(nativePath))
            AppendLog($"本地目录无 DLL: {nativePath}");
        else
            AppendLog($"Native DLL: {nativePath}");

        try
        {
            var ver = NativeMotion.PtrToString(NativeMotion.MOTION_GetVersion());
            AppendLog($"Native: {ver}");
            _ctx.Catalog = OperatorCatalog.LoadFromNative();
        }
        catch (DllNotFoundException)
        {
            AppendLog("警告: 未找到 MotionOperatorNative.dll");
            _ctx.Catalog = OperatorCatalog.Fallback();
        }

        var studioVer = Assembly.GetExecutingAssembly()
            .GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion ?? "?";
        AppendLog($"MotionFlow Studio {studioVer}");

        CatalogView.ItemsSource = OperatorCatalogGrouping.BuildGroups(_ctx.Catalog);
        _ctx.Document = FlowDocument.CreateDefaultMotionChain();
        _ctx.AppendLog = AppendLog;
        GraphView.Bind(_ctx, () => _catalogSelection);
        StatusLabel.Text = _ctx.Document.Name;
        RefreshRecentFlowsList();
        _ = InitializeStartupFlowAsync();
    }

    protected override void OnDisappearing()
    {
        PlatformConfigService.ConfigChanged -= OnPlatformConfigChanged;
        base.OnDisappearing();
    }

    private void OnPlatformConfigChanged()
    {
        MainThread.BeginInvokeOnMainThread(() =>
        {
            FlowGlobals.ApplyToolFromPlatformConfigIfDefault(_ctx.Document.Globals);
            LogEffectiveMotionConfig();
            AppendLog("全局配置已更新（PlatformConfig 重载）");
            GraphView.Bind(_ctx, () => _catalogSelection);
        });
    }

    /// <summary>命令行指定文件优先；否则自动打开最近一次流程。</summary>
    private async Task InitializeStartupFlowAsync()
    {
        if (await TryStartupCommandLineAsync())
            return;

        var recent = RecentFlowsStore.Load();
        if (recent.Count == 0 || !File.Exists(recent[0].Path))
            return;

        await LoadFlowFromPathAsync(recent[0].Path, "自动加载最近流程");
    }

    private void RefreshRecentFlowsList()
    {
        RecentFlowsView.ItemsSource = RecentFlowsStore.Load();
    }

    private async Task<bool> TryStartupCommandLineAsync()
    {
        var path = StudioStartup.FlowPathToLoad;
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            return false;

        if (!await LoadFlowFromPathAsync(path, "命令行加载"))
            return false;

        if (StudioStartup.RunInBackground)
            await RunFlowInBackgroundAsync();
        return true;
    }

    private async Task<bool> LoadFlowFromPathAsync(string fullPath, string? logPrefix = null)
    {
        try
        {
            fullPath = Path.GetFullPath(fullPath);
            _ctx.Document = FlowDocument.FromJson(await File.ReadAllTextAsync(fullPath));
            _currentFlowPath = fullPath;
            GraphView.Bind(_ctx, () => _catalogSelection);
            StatusLabel.Text = Path.GetFileName(fullPath);
            RecentFlowsStore.Remember(fullPath);
            RefreshRecentFlowsList();
            AppendLog($"{logPrefix ?? "已加载"}: {fullPath}");
            OperationLog.Record("Flow", "LoadFlow", fullPath);
            return true;
        }
        catch (Exception ex)
        {
            AppendLog("加载失败: " + ex.Message);
            AppLog.Warn("Flow", "加载失败: " + ex.Message);
            OperationLog.Record("Flow", "LoadFlow", fullPath, result: OperationResult.Fail);
            return false;
        }
    }

    private async void OnRecentFlowSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (_suppressRecentSelect)
            return;
        if (RecentFlowsView.SelectedItem is not RecentFlowEntry entry)
            return;
        await LoadFlowFromPathAsync(entry.Path, "最近打开");
        _suppressRecentSelect = true;
        RecentFlowsView.SelectedItem = null;
        _suppressRecentSelect = false;
    }

    private void OnRequestOpenEdgeData(FlowEdge edge) => StudioWindows.OpenEdgeData(_ctx, edge);

    private void OnRequestOpenConfig(string nodeId)
    {
        var node = _ctx.FindNode(nodeId);
        if (node is null)
            return;
        var def = _ctx.Catalog.FirstOrDefault(c => c.Type == node.Type);
        StudioWindows.OpenOperatorConfig(_ctx, nodeId, def);
    }

    private void LogEffectiveMotionConfig()
    {
        var path = MotionAppConfigLoader.LastLoadedPath ?? MotionFlow.Interop.AppsettingsPathResolver.Resolve();
        var rc = MotionAppConfigLoader.LastLoadResult;
        if (string.IsNullOrEmpty(path))
        {
            AppendLog("全局配置: 未找到 Platform Foundation 的 appsettings.json");
            AppendLog("  请先安装 PlatformConfig Editor / Platform Foundation，或设置 ZMOTION_CONFIG_ROOT 指向其 config 目录。");
            AppendLog(InstallEnvironment.EnvDiagnosticsForHint());
            return;
        }

        AppendLog($"全局配置: {path} (PlatformConfig rc={rc})");
        if (PlatformConfigService.TryGetToolSettings(out var tool))
        {
            AppendLog(
                $"  motion.toolOffsetJson={tool.ToolOffsetJson}  rotAxis={tool.RotAxis}  rotAbout={tool.RotAbout}");
            if (tool.ToolOffsetJson.Trim() is "[0,0,0]" or "0,0,0")
                AppendLog("  提示: 当前偏置仍为 [0,0,0]，请在配置编辑器保存 motion 节点后完全重启 Studio。");
        }
        else
            AppendLog("  未能解析 motion.toolOffsetJson");
    }

    private void AppendLog(string line)
    {
        if (LoggingHost.IsInitialized)
            AppLog.Info("Flow", line);

        void Write()
        {
            LogEditor.Text += line + Environment.NewLine;
            LogEditor.CursorPosition = LogEditor.Text.Length;
        }

        if (MainThread.IsMainThread)
            Write();
        else
            MainThread.BeginInvokeOnMainThread(Write);
    }

    private void OnOpenLogViewer(object? sender, EventArgs e) => StudioLogging.OpenLogViewer();

    private void OnOpenConfigEditor(object? sender, EventArgs e)
    {
        if (ConfigEditorLauncher.TryLaunch(out var hint))
        {
            OperationLog.Record("Studio", "OpenConfigEditor");
            var exe = ConfigEditorLauncher.ResolveConfigEditorExe();
            var cfg = ConfigEditorLauncher.ResolveAppsettingsPathForEditor(exe);
            AppendLog(string.IsNullOrEmpty(cfg)
                ? $"已启动配置编辑器: {exe}"
                : $"已启动配置编辑器: {exe}\n  配置文件: {cfg}");
            return;
        }

        DisplayAlert("配置编辑器", hint ?? "未找到 PlatformConfig.Editor.exe。", "确定");
    }

    private void OnOpenOperatorConsole(object? sender, EventArgs e)
    {
        if (OperatorConsoleLauncher.TryLaunch(out var hint))
        {
            var exe = OperatorConsoleLauncher.ResolveOperatorExe();
            AppendLog(string.IsNullOrEmpty(exe) ? "已启动操作台" : $"已启动操作台: {exe}");
            return;
        }

        DisplayAlert("操作台", hint ?? "未找到 PlatformMotion.Operator.exe。", "确定");
    }

    private void OnOpenMonitorViewer(object? sender, EventArgs e)
    {
        if (MonitorViewerLauncher.TryLaunch(out var hint))
        {
            var exe = MonitorViewerLauncher.ResolveViewerExe();
            AppendLog(string.IsNullOrEmpty(exe) ? "已启动监视器" : $"已启动监视器: {exe}");
            return;
        }

        DisplayAlert("监视器", hint ?? "未找到 PlatformMonitor.Viewer.exe。", "确定");
    }

    private void OnCatalogSelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        _catalogSelection = CatalogView.SelectedItem as OperatorDef;
        GraphView.SetCatalogSelection(_catalogSelection);
    }

    private void OnNewFlow(object? sender, EventArgs e)
    {
        _ctx.Document = FlowDocument.CreateDefaultMotionChain();
        _currentFlowPath = null;
        LogEditor.Text = "";
        GraphView.Bind(_ctx, () => _catalogSelection);
        StatusLabel.Text = _ctx.Document.Name;
        OperationLog.Record("Flow", "NewFlow", _ctx.Document.Name);
    }

    private async void OnOpenFlow(object? sender, EventArgs e)
    {
        var file = await FilePicker.Default.PickAsync(new PickOptions
        {
            PickerTitle = "打开流程",
            FileTypes = FlowFileTypes
        });
        if (file is null)
            return;
        await LoadFlowFromPathAsync(file.FullPath);
    }

    private async void OnSaveFlow(object? sender, EventArgs e)
    {
        var json = _ctx.Document.ToJson();
        if (!string.IsNullOrWhiteSpace(_currentFlowPath))
        {
            try
            {
                await File.WriteAllTextAsync(_currentFlowPath, json, Encoding.UTF8);
                RecentFlowsStore.Remember(_currentFlowPath);
                RefreshRecentFlowsList();
                StatusLabel.Text = Path.GetFileName(_currentFlowPath);
                AppendLog($"已保存: {_currentFlowPath}");
                OperationLog.Record("Flow", "SaveFlow", _currentFlowPath);
            }
            catch (Exception ex)
            {
                AppendLog("保存失败: " + ex.Message);
                AppLog.Warn("Flow", "保存失败: " + ex.Message);
                OperationLog.Record("Flow", "SaveFlow", _currentFlowPath, result: OperationResult.Fail);
            }
            return;
        }

        var fileName = _ctx.Document.Name + ".flow.json";
        using var ms = new MemoryStream(Encoding.UTF8.GetBytes(json));
        var result = await FileSaver.Default.SaveAsync(fileName, ms, default);
        if (result.IsSuccessful && !string.IsNullOrWhiteSpace(result.FilePath))
        {
            _currentFlowPath = result.FilePath;
            RecentFlowsStore.Remember(result.FilePath);
            RefreshRecentFlowsList();
            StatusLabel.Text = Path.GetFileName(_currentFlowPath);
            AppendLog($"已保存: {result.FilePath}");
            OperationLog.Record("Flow", "SaveFlow", result.FilePath);
        }
    }

    private async void OnRunFlow(object? sender, EventArgs e) => await RunFlowInBackgroundAsync();

    private void OnPauseFlow(object? sender, EventArgs e)
    {
        _flowRunSession?.Pause();
        AppendLog("已请求暂停（当前算子完成后停住）");
        OperationLog.Record("Flow", "PauseFlow", correlationId: _flowCorrelationId);
    }

    private void OnResumeFlow(object? sender, EventArgs e)
    {
        _flowRunSession?.Resume();
        AppendLog("已继续运行");
        OperationLog.Record("Flow", "ResumeFlow", correlationId: _flowCorrelationId);
    }

    private void OnInterruptFlow(object? sender, EventArgs e)
    {
        _flowRunSession?.Interrupt();
        AppendLog("已请求中断流程（不停轴）");
        OperationLog.Record("Flow", "InterruptFlow", correlationId: _flowCorrelationId);
    }

    private void OnStopFlow(object? sender, EventArgs e)
    {
        _flowRunSession?.StopWithMotion();
        AppendLog("已请求停止（流程结束并减速停轴）");
        OperationLog.Record("Flow", "StopFlow", correlationId: _flowCorrelationId);
    }

    private void ApplyFlowRunChrome(bool running)
    {
        RunFlowButton.IsEnabled = !running;
        PauseFlowButton.IsEnabled = running;
        ResumeFlowButton.IsEnabled = running;
        InterruptFlowButton.IsEnabled = running;
        StopFlowButton.IsEnabled = running;
    }

    private Task SetFlowRunChromeAsync(bool running) =>
        MainThread.InvokeOnMainThreadAsync(() => ApplyFlowRunChrome(running));

    private void SetFlowRunChrome(bool running)
    {
        if (MainThread.IsMainThread)
            ApplyFlowRunChrome(running);
        else
            _ = SetFlowRunChromeAsync(running);
    }

    private async Task RunFlowInBackgroundAsync()
    {
        if (_flowRunSession?.IsRunning == true)
        {
            AppendLog("流程正在运行");
            return;
        }

        FlowGlobals.ApplyToolFromPlatformConfigIfDefault(_ctx.Document.Globals);
        var json = _ctx.Document.ToJson(indented: false);
        var catalog = _ctx.Catalog;
        _flowCorrelationId = Guid.NewGuid().ToString("N");
        var flowLabel = string.IsNullOrWhiteSpace(_currentFlowPath)
            ? _ctx.Document.Name
            : _currentFlowPath;
        OperationLog.Record("Flow", "RunFlowStart", flowLabel, correlationId: _flowCorrelationId);
        AppendLog("—— 运行 Native 引擎 ——");
        StudioDiagnostics.LogFlowNativeStart(json.Length, _ctx.Document.Nodes.Count);
        _ctx.LiveAxisTelemetry.ClearAll();
        NativeReadAxesHistory.ClearAll();

        _flowRunSession?.Dispose();
        _flowRunSession = new FlowRunSession();
        using var estopGuard = new MonitorEStopFlowGuard();
        estopGuard.Start(_flowRunSession, AppendLog, _flowCorrelationId);
        await SetFlowRunChromeAsync(running: true).ConfigureAwait(true);
        try
        {
            var result = await _flowRunSession.StartAsync(json, catalog, AppendLog, OnFlowStepJson)
                .ConfigureAwait(true);
            StudioDiagnostics.LogFlowNativeResult(result);
            var reportJson = result.ReportJson;
            await Task.Run(() =>
            {
                try
                {
                    var sw = System.Diagnostics.Stopwatch.StartNew();
                    StudioDiagnostics.LogReportHydrateStart(reportJson?.Length ?? 0);
                    _ctx.PointSeries.LoadFromReport(reportJson ?? "");
                    _ctx.LastRunWireSnapshots = FlowEdgeRunData.ParseWireSnapshots(reportJson ?? "");
                    _ctx.LastRunEdgeData = FlowEdgeRunData.ParseFromReport(reportJson ?? "");
                    _ctx.LastRunNodePortOutputs = FlowRunNodePortOutputs.ParseFromReport(reportJson ?? "");
                    StudioDiagnostics.LogReportHydrateEnd(
                        _ctx.LastRunWireSnapshots?.Count ?? 0,
                        _ctx.LastRunEdgeData?.Count ?? 0,
                        _ctx.LastRunNodePortOutputs?.Count ?? 0,
                        sw.ElapsedMilliseconds);
                }
                catch (OutOfMemoryException ex)
                {
                    StudioDiagnostics.Error(ex, "FlowNative", "Report hydrate OOM",
                        new { reportJson?.Length });
                    throw;
                }
                catch (Exception ex)
                {
                    StudioDiagnostics.Error(ex, "FlowNative", "Report hydrate 失败",
                        new { reportJson?.Length });
                    throw;
                }
            }).ConfigureAwait(true);
            await MainThread.InvokeOnMainThreadAsync(() => GraphView.RefreshCanvas()).ConfigureAwait(true);
            if (result.StoppedByUser)
            {
                AppendLog($"已中断: {result.ExecutedNodes}/{result.TotalNodes} 节点");
                OperationLog.Record("Flow", "RunFlowEnd", "interrupted",
                    new { result.ExecutedNodes, result.TotalNodes },
                    OperationResult.Ok, _flowCorrelationId);
            }
            else if (result.Success)
            {
                AppendLog($"成功: {result.ExecutedNodes}/{result.TotalNodes} 节点");
                OperationLog.Record("Flow", "RunFlowEnd", "success",
                    new { result.ExecutedNodes, result.TotalNodes },
                    OperationResult.Ok, _flowCorrelationId);
            }
            else
            {
                AppendLog($"失败: {result.Error}");
                OperationLog.Record("Flow", "RunFlowEnd", "fail",
                    new { result.Error, result.ExecutedNodes, result.TotalNodes },
                    OperationResult.Fail, _flowCorrelationId);
            }
        }
        catch (Exception ex)
        {
            AppendLog("错误: " + ex.Message);
            StudioDiagnostics.Error(ex, "Flow", "运行异常");
            OperationLog.Record("Flow", "RunFlowEnd", "exception",
                new { ex.Message }, OperationResult.Fail, _flowCorrelationId);
        }
        finally
        {
            await MainThread.InvokeOnMainThreadAsync(() =>
            {
                ApplyFlowRunChrome(running: false);
                StudioWindows.NotifyAllReadAxesLiveCompleted();
            }).ConfigureAwait(true);
        }
    }

    private void OnFlowStepJson(string stepJson)
    {
        if (!FlowRunStepInfo.TryParse(stepJson, out var step))
            return;
        if (!string.Equals(step.Type, "Motion.ReadAxes", StringComparison.Ordinal))
            return;

        MainThread.BeginInvokeOnMainThread(() =>
        {
            if (step.IsStart)
                StudioWindows.OpenReadAxesLive(_ctx, step.Id);
            else if (step.IsComplete)
                StudioWindows.NotifyReadAxesLiveCompleted(step.Id);
        });
    }

    /// <summary>WinUI 仅支持单段扩展名（如 .json），不可用 .flow.json。</summary>
    private static FilePickerFileType FlowFileTypes => new(new Dictionary<DevicePlatform, IEnumerable<string>>
    {
        { DevicePlatform.WinUI, [".json"] }
    });
}