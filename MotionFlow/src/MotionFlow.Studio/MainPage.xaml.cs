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
    private Pages.ReadAxesLivePage? _trail;

    private void OnToggleTrail(object? sender, EventArgs e)
    {
        if (_trail is null) { AppendLog("请运行含 Motion.ReadAxes 的流程"); return; }
        TrailHost.IsVisible = !TrailHost.IsVisible;
    }

    private async Task StartSimulatorPreviewAsync(bool checkPath)
    {
        try
        {
            if (checkPath)
            {
                IsEnabled = false;
                try
                {
                    var batch = await SimulatorPathCheck.RunBatchAsync(async flow =>
                    {
                        _ctx.Document = flow;
                        GraphView.Bind(_ctx, () => _catalogSelection);
                        NativeFlowRunResult? completed = null;
                        IsEnabled = true;
                        try { await RunFlowInBackgroundAsync(result => completed = result); }
                        finally { IsEnabled = false; }
                        return completed ?? throw new InvalidOperationException("流程未完成，请查看 Studio 日志");
                    }, message => { StatusLabel.Text = message; AppendLog(message); });
                    StatusLabel.Text = batch.ToString();
                    AppendLog(batch.ToString());
                }
                finally { IsEnabled = true; }
                return;
            }
            _ctx.Document = SimulatorTcpFlow.Create();
            GraphView.Bind(_ctx, () => _catalogSelection);
            StatusLabel.Text = _ctx.Document.Name;
            await RunFlowInBackgroundAsync();
        }
        catch (Exception ex)
        {
            AppendLog("仿真采集失败：" + ex.Message);
            if (checkPath) SimulatorPathCheck.FailureReport(ex.Message);
        }
    }

    private readonly FlowEditorContext _ctx = new();
    private OperatorDef? _catalogSelection;
    private string? _currentFlowPath;
    private string? _flowFolderPath;
    private bool _suppressRecentSelect;
    private bool _suppressFlowFolderSelect;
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
        var savedFolder = FlowFolderStore.LoadFolder();
        if (savedFolder is not null)
            SetFlowFolder(savedFolder);
        if (Environment.GetCommandLineArgs().Contains("--tcp-integration"))
            _ = StartSimulatorPreviewAsync(true);
        else if (Environment.GetCommandLineArgs().Contains("--tcp-simulator"))
            _ = StartSimulatorPreviewAsync(false);
        else
            _ = InitializeStartupFlowAsync();
    }

    protected override void OnDisappearing()
    {
        _trail?.MarkCollectionEnded();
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
            var parent = Path.GetDirectoryName(fullPath);
            if (!string.IsNullOrEmpty(parent) && Directory.Exists(parent))
                SetFlowFolder(parent, highlightPath: fullPath);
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

    private void SetFlowFolder(string folderPath, string? highlightPath = null)
    {
        folderPath = Path.GetFullPath(folderPath);
        _flowFolderPath = folderPath;
        FlowFolderStore.SaveFolder(folderPath);
        FlowFolderLabel.Text = folderPath;
        FlowFolderView.ItemsSource = FlowDirectoryService.ListFlows(folderPath);
        UpdateFlowFolderActionButtons();

        if (string.IsNullOrWhiteSpace(highlightPath))
            return;

        highlightPath = Path.GetFullPath(highlightPath);
        if (FlowFolderView.ItemsSource is not IEnumerable<FlowDirectoryEntry> entries)
            return;
        var match = entries.FirstOrDefault(e =>
            string.Equals(e.FullPath, highlightPath, StringComparison.OrdinalIgnoreCase));
        if (match is null)
            return;
        _suppressFlowFolderSelect = true;
        FlowFolderView.SelectedItem = match;
        _suppressFlowFolderSelect = false;
        UpdateFlowFolderActionButtons();
    }

    private void RefreshFlowFolderList(string? highlightPath = null)
    {
        if (string.IsNullOrWhiteSpace(_flowFolderPath) || !Directory.Exists(_flowFolderPath))
        {
            FlowFolderView.ItemsSource = null;
            FlowFolderLabel.Text = "未选择目录";
            UpdateFlowFolderActionButtons();
            return;
        }

        SetFlowFolder(_flowFolderPath, highlightPath);
    }

    private void UpdateFlowFolderActionButtons()
    {
        var hasSelection = FlowFolderView.SelectedItem is FlowDirectoryEntry;
        CopyFlowInFolderButton.IsEnabled = hasSelection;
        DeleteFlowInFolderButton.IsEnabled = hasSelection;
    }

    private async void OnOpenFlowFolder(object? sender, EventArgs e)
    {
        var pick = await FolderPicker.Default.PickAsync("选择流程目录");
        var folder = pick.Folder?.Path;
        if (!pick.IsSuccessful || string.IsNullOrWhiteSpace(folder))
            return;
        SetFlowFolder(folder);
        AppendLog($"流程目录: {folder}");
        OperationLog.Record("Flow", "OpenFlowFolder", folder);
    }

    private async void OnFlowFolderFlowSelected(object? sender, SelectionChangedEventArgs e)
    {
        UpdateFlowFolderActionButtons();
        if (_suppressFlowFolderSelect)
            return;
        if (FlowFolderView.SelectedItem is not FlowDirectoryEntry entry)
            return;
        await LoadFlowFromPathAsync(entry.FullPath, "目录打开");
        _suppressFlowFolderSelect = true;
        FlowFolderView.SelectedItem = entry;
        _suppressFlowFolderSelect = false;
    }

    private async void OnCopyFlowInFolder(object? sender, EventArgs e)
    {
        if (FlowFolderView.SelectedItem is not FlowDirectoryEntry entry)
        {
            await DisplayAlert("复制流程", "请先在流程目录列表中选择要复制的文件。", "确定");
            return;
        }

        var suggested = FlowDirectoryService.SuggestCopyFileName(entry.FullPath);
        var newName = await DisplayPromptAsync(
            "复制流程",
            $"在「{Path.GetFileName(_flowFolderPath ?? entry.FullPath)}」目录下保存为：",
            initialValue: suggested,
            maxLength: 200,
            keyboard: Keyboard.Text);

        if (string.IsNullOrWhiteSpace(newName))
            return;

        try
        {
            var dest = FlowDirectoryService.CopyFlowAs(entry.FullPath, newName);
            RefreshFlowFolderList(dest);
            AppendLog($"已复制: {dest}");
            OperationLog.Record("Flow", "CopyFlow", dest, new { entry.FullPath, newName });
        }
        catch (Exception ex)
        {
            AppendLog("复制失败: " + ex.Message);
            OperationLog.Record("Flow", "CopyFlow", entry.FullPath, result: OperationResult.Fail);
            await DisplayAlert("复制失败", ex.Message, "确定");
        }
    }

    private async void OnDeleteFlowInFolder(object? sender, EventArgs e)
    {
        if (FlowFolderView.SelectedItem is not FlowDirectoryEntry entry)
        {
            await DisplayAlert("删除流程", "请先在流程目录列表中选择要删除的文件。", "确定");
            return;
        }

        if (!await DisplayAlert("删除流程",
                $"确定删除？\n{entry.FileName}\n\n此操作不可恢复。",
                "删除", "取消"))
            return;

        try
        {
            FlowDirectoryService.DeleteFlow(entry.FullPath);
            RecentFlowsStore.Remove(entry.FullPath);
            RefreshRecentFlowsList();
            if (string.Equals(_currentFlowPath, entry.FullPath, StringComparison.OrdinalIgnoreCase))
            {
                _currentFlowPath = null;
                StatusLabel.Text = _ctx.Document.Name + "（未保存）";
            }

            _suppressFlowFolderSelect = true;
            FlowFolderView.SelectedItem = null;
            _suppressFlowFolderSelect = false;
            RefreshFlowFolderList();
            UpdateFlowFolderActionButtons();
            AppendLog($"已删除: {entry.FullPath}");
            OperationLog.Record("Flow", "DeleteFlow", entry.FullPath);
        }
        catch (Exception ex)
        {
            AppendLog("删除失败: " + ex.Message);
            OperationLog.Record("Flow", "DeleteFlow", entry.FullPath, result: OperationResult.Fail);
            await DisplayAlert("删除失败", ex.Message, "确定");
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

    private void OnCatalogDragStarting(object? sender, DragStartingEventArgs e)
    {
        if (sender is not Element el || el.BindingContext is not OperatorDef def)
        {
            e.Cancel = true;
            return;
        }

        _catalogSelection = def;
        GraphView.SetCatalogSelection(def);
        e.Data.Properties[OperatorDragDrop.OperatorTypeKey] = def.Type;
        e.Data.Text = string.IsNullOrWhiteSpace(def.DisplayName) ? def.Type : def.DisplayName;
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

    private async Task RunFlowInBackgroundAsync(Action<NativeFlowRunResult>? completed = null)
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
        _trail?.MarkCollectionEnded();
        _trail = null;
        TrailHost.Content = null;
        TrailHost.IsVisible = false;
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
            completed?.Invoke(result);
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
                _trail?.MarkCollectionEnded();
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
            if (step.IsStart && _trail is null)
            {
                _trail = new Pages.ReadAxesLivePage(_ctx, step.Id);
                TrailHost.Content = _trail;
                TrailHost.IsVisible = true;
                _trail.BeginCollection();
            }
            else if (step.IsStart)
                StudioWindows.OpenReadAxesLive(_ctx, step.Id);
            else if (step.IsComplete && _trail?.NodeId == step.Id)
                _trail.MarkCollectionEnded();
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