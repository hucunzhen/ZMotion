using System.Collections.ObjectModel;
using System.ComponentModel;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using System.Linq;
using System.Windows;
using System.Windows.Threading;
using Microsoft.Win32;
using PlatformFoundation.Logging;
using PlatformMonitor.Viewer.Native;

namespace PlatformMonitor.Viewer;

public partial class MainWindow : Window
{
    private readonly ObservableCollection<AxisRow> _axes = [];
    private readonly ObservableCollection<SampleRow> _samples = [];
    private readonly ObservableCollection<EventRow> _events = [];
    private readonly ObservableCollection<LimitRow> _limits = [];
    private readonly DispatcherTimer _timer;
    private readonly PmonSnapshotView _snapshot = PmonSnapshotView.Create();
    private bool _attached;
    private string _configPath = "";
    private MotionUnitContext _motionUnits = MotionUnitContext.Default;
    private TcpOffsetKinematics4 _tcpKin = TcpOffsetKinematics4.Default;
    private readonly MonitorTcpSpeedTracker _tcpSpeed = new();

    public MainWindow()
    {
        InitializeComponent();
        AxesGrid.ItemsSource = _axes;
        SamplesGrid.ItemsSource = _samples;
        EventsGrid.ItemsSource = _events;
        LimitsGrid.ItemsSource = _limits;
        _configPath = ResolveDefaultConfigPath();
        ConfigPathBox.Text = _configPath;
        LoggingHost.Initialize("PlatformMonitor.Viewer", _configPath);
        AppLog.Info("Viewer", "启动");
        RefreshLinkInfoFromConfig();
        ReloadMotionUnitsFromConfig();
        LoadSampleCatalogFromConfig();
        LoadLimitsFromConfig();
        _timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        _timer.Tick += (_, _) => PollSnapshot();
        Loaded += async (_, _) => await AutoConnectOnLoadAsync();
        Closed += (_, _) =>
        {
            _timer.Stop();
            DisconnectInternal();
            AppLog.Info("Viewer", "退出");
            LoggingHost.Shutdown();
        };
    }

    private async Task AutoConnectOnLoadAsync()
    {
        if (_attached)
            return;
        RefreshLinkInfoFromConfig();
        var (ok, status) = await MonitorAutoConnect.ConnectAsync(reportStatus: s => StatusText.Text = s)
            .ConfigureAwait(true);
        if (!ok)
        {
            StatusText.Text = status;
            AppLog.Warn("Monitor", status);
            return;
        }
        FinishConnectSnapshot(status);
        AppLog.Info("Monitor", "自动连接快照成功");
        OperationLog.Record("Monitor", "ConnectSnapshot", detail: "auto");
    }

    private void FinishConnectSnapshot(string statusText)
    {
        _attached = true;
        _timer.Start();
        StatusText.Text = statusText;
        PollSnapshot();
    }

    private int EstimateMonitorSampleSlots(JsonElement monitor, int sampleCount)
    {
        var enabledCatalog = sampleCount;
        if (monitor.TryGetProperty("samples", out var samplesObj) && samplesObj.ValueKind == JsonValueKind.Object)
        {
            var maxIdx = samplesObj.EnumerateObject()
                .Select(p => int.TryParse(p.Name, out var n) ? n : -1)
                .Where(n => n >= 0)
                .DefaultIfEmpty(sampleCount - 1)
                .Max();
            var catalogEntries = Math.Max(sampleCount, maxIdx + 1);
            enabledCatalog = MonitorSampleStateStore.CountEnabledCatalog(_configPath, catalogEntries);
        }
        else
            enabledCatalog = MonitorSampleStateStore.CountEnabledCatalog(_configPath, sampleCount);
        var limitsOn = true;
        if (monitor.TryGetProperty("limitsEnabled", out var le) && !JsonBoolTrue(le))
            limitsOn = false;
        var limitAxes = 0;
        var limitFields = 6;
        if (limitsOn && monitor.TryGetProperty("limitAxes", out var la) && la.ValueKind == JsonValueKind.String)
        {
            foreach (var part in la.GetString()!.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
            {
                if (part.Length > 0)
                    limitAxes++;
            }
        }
        if (limitsOn && monitor.TryGetProperty("limitFields", out var lf) && lf.ValueKind == JsonValueKind.String)
        {
            limitFields = 0;
            foreach (var part in lf.GetString()!.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
            {
                if (part.Length > 0)
                    limitFields++;
            }
            if (limitFields == 0)
                limitFields = 6;
        }
        return enabledCatalog + (limitsOn ? limitAxes * limitFields : 0);
    }

    private int EstimateHotSnapshotSlots(JsonElement monitor, int sampleCount)
    {
        var hotCatalog = 0;
        if (monitor.TryGetProperty("samples", out var samplesObj) && samplesObj.ValueKind == JsonValueKind.Object)
        {
            foreach (var prop in samplesObj.EnumerateObject())
            {
                if (!int.TryParse(prop.Name, out var idx))
                    continue;
                var el = prop.Value;
                if (!MonitorSampleStateStore.IsEnabled(_configPath, idx))
                    continue;
                var isHot = !el.TryGetProperty("hot", out var h) || JsonBoolTrue(h);
                if (!isHot && el.TryGetProperty("kind", out var k) && k.ValueKind == JsonValueKind.String)
                {
                    var kind = k.GetString() ?? "";
                    isHot = kind.Equals("digitalIn", StringComparison.OrdinalIgnoreCase) ||
                        kind.Equals("remainBuffer", StringComparison.OrdinalIgnoreCase) ||
                        kind.Equals("param", StringComparison.OrdinalIgnoreCase);
                }
                if (isHot)
                    hotCatalog++;
            }
        }
        else
            hotCatalog = sampleCount;
        return hotCatalog;
    }

    private static bool JsonBoolTrue(JsonElement el)
    {
        return el.ValueKind switch
        {
            JsonValueKind.True => true,
            JsonValueKind.False => false,
            JsonValueKind.Number => el.TryGetInt32(out var n) && n != 0,
            JsonValueKind.String => el.GetString() is { } s &&
                !s.Equals("0", StringComparison.OrdinalIgnoreCase) &&
                !s.Equals("false", StringComparison.OrdinalIgnoreCase) &&
                !s.Equals("off", StringComparison.OrdinalIgnoreCase) &&
                !s.Equals("no", StringComparison.OrdinalIgnoreCase),
            _ => false,
        };
    }

    private void LoadLimitsFromConfig()
    {
        _limits.Clear();
        _configPath = ConfigPathBox.Text.Trim();
        try
        {
            if (!File.Exists(_configPath))
                return;
            using var doc = JsonDocument.Parse(File.ReadAllText(_configPath, Encoding.UTF8));
            if (!doc.RootElement.TryGetProperty("monitor", out var mon))
                return;
            if (mon.TryGetProperty("limitsEnabled", out var le) && !JsonBoolTrue(le))
                return;
            if (!mon.TryGetProperty("limitAxes", out var la) || la.ValueKind != JsonValueKind.String)
                return;
            var axes = la.GetString()!
                .Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Select(s => int.TryParse(s, out var a) ? a : -1)
                .Where(a => a >= 0)
                .ToList();
            if (axes.Count == 0)
                return;
            var fields = "fwdIn,revIn,datumIn,fsLimit,rsLimit,fwdHard,revHard,fsExceeded,rsExceeded";
            if (mon.TryGetProperty("limitFields", out var lf) && lf.ValueKind == JsonValueKind.String &&
                !string.IsNullOrWhiteSpace(lf.GetString()))
            {
                fields = lf.GetString()!;
            }
            var fieldTokens = fields
                .Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Where(s => s.Length > 0)
                .ToList();
            foreach (var axis in axes)
            {
                foreach (var ft in fieldTokens)
                {
                    _limits.Add(new LimitRow
                    {
                        Name = LimitDisplayName(axis, ft),
                        PollKey = $"{axis}:{ft.Trim().ToLowerInvariant()}",
                        KindText = LimitFieldLabel(ft),
                        PollTierText = "手动",
                    });
                }
            }
        }
        catch (Exception ex)
        {
            StatusText.Text = "限位表解析失败: " + ex.Message;
        }
    }

    private static string LimitFieldLabel(string fieldToken)
    {
        var f = fieldToken.Trim().ToLowerInvariant();
        return f switch
        {
            "fwdin" => "fwdIn",
            "revin" => "revIn",
            "datumin" => "datumIn",
            "fslimit" => "FsLimit",
            "rslimit" => "RsLimit",
            "fwdhard" => "fwdHard",
            "revhard" => "revHard",
            "fsexceeded" => "fsExceeded",
            "rsexceeded" => "rsExceeded",
            _ => fieldToken,
        };
    }

    private static string LimitDisplayName(int axis, string fieldToken) =>
        $"轴{axis} {LimitFieldLabel(fieldToken)}";

    private static bool SparseLimitMatchesRow(LimitRow lr, PmonSparseSampleView sp)
    {
        if (sp.CatalogId != ushort.MaxValue)
            return false;
        if (lr.Name == sp.Utf8Name)
            return true;
        if (string.IsNullOrEmpty(lr.PollKey))
            return false;
        var colon = lr.PollKey.IndexOf(':');
        if (colon <= 0)
            return false;
        var axisStr = lr.PollKey[..colon];
        if (!sp.Utf8Name.StartsWith($"轴{axisStr} ", StringComparison.Ordinal))
            return false;
        return KindLabel(sp.Kind).Equals(lr.KindText, StringComparison.OrdinalIgnoreCase);
    }

    private int _cfgPollIntervalMs = 10;
    private int _cfgDefaultMediumPollMs = 100;

    private void LoadMonitorPollMsFromConfig(JsonElement mon, JsonElement root)
    {
        _cfgPollIntervalMs = 10;
        _cfgDefaultMediumPollMs = 100;
        if (mon.TryGetProperty("pollIntervalMs", out var pi) && pi.TryGetInt32(out var fast) && fast > 0)
            _cfgPollIntervalMs = fast;
        else if (root.TryGetProperty("io", out var io) &&
                 io.TryGetProperty("digitalInPollMs", out var dip) && dip.TryGetInt32(out var di) && di > 0)
            _cfgPollIntervalMs = di;
        if (mon.TryGetProperty("defaultMediumPollMs", out var dm) && dm.TryGetInt32(out var med) && med > 0)
            _cfgDefaultMediumPollMs = Math.Max(med, _cfgPollIntervalMs);
        else
            _cfgDefaultMediumPollMs = Math.Max(_cfgDefaultMediumPollMs, _cfgPollIntervalMs);
    }

    private int EffectivePeriodicMs(JsonElement el)
    {
        if (el.TryGetProperty("pollPeriodMs", out var pp) && pp.TryGetInt32(out var ms) && ms > 0)
            return Math.Max(ms, _cfgPollIntervalMs);
        return Math.Max(_cfgDefaultMediumPollMs, _cfgPollIntervalMs);
    }

    private string FormatPollTier(JsonElement el)
    {
        var tier = ResolvePollTier(el);
        return tier switch
        {
            "手动" => "手动",
            "高频" => $"高频({_cfgPollIntervalMs}ms)",
            "周期" => $"周期({EffectivePeriodicMs(el)}ms)",
            _ => tier,
        };
    }

    private void ReloadMotionUnitsFromConfig()
    {
        _configPath = ConfigPathBox.Text.Trim();
        if (!MotionDisplayUnits.TryLoadFromConfigFile(_configPath, out _motionUnits))
            _motionUnits = MotionUnitContext.Default;
        if (!TcpOffsetKinematics4.TryLoadFromConfigFile(_configPath, out _tcpKin))
            _tcpKin = TcpOffsetKinematics4.Default;
        _tcpSpeed.Reset();
        var inv = System.Globalization.CultureInfo.InvariantCulture;
        AxisUnitLegendText.Text = MotionDisplayUnits.AxisStateLegend(_motionUnits) +
                                  "  XYZ合成=√(MSPEED₀²+MSPEED₁²+MSPEED₂²)；刀尖 TCP=MSPEED 速度正解(平移+ω×偏置)，偏置 "
                                  + _tcpKin.OffsetX.ToString("0.###", inv) + ","
                                  + _tcpKin.OffsetY.ToString("0.###", inv) + ","
                                  + _tcpKin.OffsetZ.ToString("0.###", inv)
                                  + "（当前 appsettings）。";
        AxesGroupHeader.Text = "轴状态";
        ColMpos.Header = MotionDisplayUnits.ColumnHeaderMpos(_motionUnits);
        ColDpos.Header = MotionDisplayUnits.ColumnHeaderDpos(_motionUnits);
        ColMspeed.Header = MotionDisplayUnits.ColumnHeaderMspeed(_motionUnits);
    }

    private void LoadSampleCatalogFromConfig()
    {
        _samples.Clear();
        _configPath = ConfigPathBox.Text.Trim();
        ReloadMotionUnitsFromConfig();
        try
        {
            if (!File.Exists(_configPath))
                return;
            var statePath = MonitorSampleStateStore.StatePathForConfig(_configPath);
            var stateFileExists = File.Exists(statePath);
            using var doc = JsonDocument.Parse(File.ReadAllText(_configPath, Encoding.UTF8));
            if (!doc.RootElement.TryGetProperty("monitor", out var mon) ||
                !mon.TryGetProperty("samples", out var samplesObj) ||
                samplesObj.ValueKind != JsonValueKind.Object)
                return;
            LoadMonitorPollMsFromConfig(mon, doc.RootElement);
            var rows = samplesObj.EnumerateObject()
                .Select(p => (Idx: int.TryParse(p.Name, out var n) ? n : int.MaxValue, Prop: p))
                .Where(x => x.Idx != int.MaxValue)
                .OrderBy(x => x.Idx)
                .ToList();
            foreach (var (idx, prop) in rows)
            {
                var el = prop.Value;
                var enabled = MonitorSampleStateStore.IsEnabled(_configPath, idx);
                if (!stateFileExists && el.TryGetProperty("enabled", out var legacyEn) && !JsonBoolTrue(legacyEn))
                {
                    MonitorSampleStateStore.SetEnabled(_configPath, idx, false);
                    enabled = false;
                }
                var sampleAxis = -1;
                if (el.TryGetProperty("axis", out var ax) && ax.TryGetInt32(out var ai))
                    sampleAxis = ai;
                var row = new SampleRow
                {
                    CatalogIndex = idx,
                    Name = el.TryGetProperty("name", out var nm) ? nm.GetString() ?? "" : "",
                    KindText = el.TryGetProperty("kind", out var k) ? k.GetString() ?? "" : "",
                    PollTierText = FormatPollTier(el),
                    Enabled = enabled,
                    CanToggle = true,
                    SampleAxis = sampleAxis,
                };
                _samples.Add(row);
            }
        }
        catch (Exception ex)
        {
            StatusText.Text = "点位目录解析失败: " + ex.Message;
        }
    }

    private void OnRefreshSampleCatalog(object sender, RoutedEventArgs e)
    {
        RefreshLinkInfoFromConfig();
        ReloadMotionUnitsFromConfig();
        LoadSampleCatalogFromConfig();
        LoadLimitsFromConfig();
        PollSnapshot();
    }

    private void OnReloadMonitorConfig(object sender, RoutedEventArgs e)
    {
        var msg = new StringBuilder(256);
        var path = ConfigPathBox.Text.Trim();
        if (string.IsNullOrEmpty(path))
            path = _configPath;
        var rc = MonitorClientNative.PMON_Client_ReloadConfigPathMsg(path, msg, msg.Capacity);
        if (rc < 0)
        {
            StatusText.Text = "ReloadConfig：无法连接 Monitor 管道";
            return;
        }
        if (rc != 0)
        {
            var detail = msg.Length > 0 ? msg.ToString() : "";
            StatusText.Text = string.IsNullOrEmpty(detail) ? $"ReloadConfig 失败 rc={rc}" : $"ReloadConfig 失败：{detail}";
            return;
        }
        ReloadMotionUnitsFromConfig();
        LoadSampleCatalogFromConfig();
        LoadLimitsFromConfig();
        PollSnapshot();
        StatusText.Text = "Monitor 已重新加载 appsettings（含 motion.toolOffsetJson）";
        OperationLog.Record("Monitor", "ReloadConfig", _configPath);
    }

    private async void OnRestartMonitor(object sender, RoutedEventArgs e)
    {
        RefreshLinkInfoFromConfig();
        var path = ConfigPathBox.Text.Trim();
        if (string.IsNullOrEmpty(path))
            path = _configPath;

        var confirm = MessageBox.Show(
            "将结束本机 PlatformMonitor.exe 并用当前 appsettings 重新启动，快照会短暂断开。\n\n" +
            "与「重载采集配置」不同：适合修改 motion 连接参数、轴加减速等需完整重启进程的配置。\n\n" +
            "若 MotionFlow 正在运行并占用运动独占，重启后需在 Flow 侧重连或释放独占。\n\n继续？",
            "重启 Monitor",
            MessageBoxButton.YesNo,
            MessageBoxImage.Question,
            MessageBoxResult.No);
        if (confirm != MessageBoxResult.Yes)
            return;

        RestartMonitorButton.IsEnabled = false;
        try
        {
            DisconnectInternal();
            AppLog.Info("Monitor", $"RestartMonitor config={path}");
            var (ok, status) = await MonitorProcessRestart.RestartAndConnectAsync(
                    path,
                    reportStatus: s => StatusText.Text = s)
                .ConfigureAwait(true);
            if (!ok)
            {
                StatusText.Text = status;
                AppLog.Warn("Monitor", "RestartMonitor failed: " + status);
                OperationLog.Record("Monitor", "RestartMonitor", detail: "failed: " + status);
                return;
            }

            FinishConnectSnapshot(status);
            ReloadMotionUnitsFromConfig();
            LoadSampleCatalogFromConfig();
            LoadLimitsFromConfig();
            AppLog.Info("Monitor", "RestartMonitor ok");
            OperationLog.Record("Monitor", "RestartMonitor", detail: path);
        }
        finally
        {
            RestartMonitorButton.IsEnabled = true;
        }
    }

    private static string ResolvePollTier(JsonElement el)
    {
        if (el.TryGetProperty("pollMode", out var pm) && pm.ValueKind == JsonValueKind.String)
        {
            var m = pm.GetString()?.ToLowerInvariant() ?? "";
            if (m is "once" or "manual" or "ondemand" or "on_demand")
                return "手动";
            if (m is "fast" or "high")
                return "高频";
            if (m is "periodic" or "slow" or "medium")
                return "周期";
        }
        if (el.TryGetProperty("pollPeriodMs", out var pp) && pp.TryGetInt32(out var ms))
        {
            if (ms < 0)
                return "手动";
            if (ms <= 20)
                return "高频";
            return "周期";
        }
        if (el.TryGetProperty("hot", out var h) && JsonBoolTrue(h))
            return "高频";
        if (el.TryGetProperty("kind", out var k) && k.ValueKind == JsonValueKind.String)
        {
            var kind = k.GetString() ?? "";
            if (kind.Equals("digitalIn", StringComparison.OrdinalIgnoreCase) ||
                kind.Equals("remainBuffer", StringComparison.OrdinalIgnoreCase) ||
                kind.Equals("param", StringComparison.OrdinalIgnoreCase))
                return "高频";
            if (kind.Equals("table", StringComparison.OrdinalIgnoreCase) ||
                kind.Equals("vr", StringComparison.OrdinalIgnoreCase))
                return "手动";
            if (kind.StartsWith("axis", StringComparison.OrdinalIgnoreCase))
                return "周期";
        }
        return "周期";
    }

    private void OnPollAllManualOnce(object sender, RoutedEventArgs e)
    {
        if (!_attached)
        {
            StatusText.Text = "正在等待 Monitor…";
            return;
        }
        var rc = MonitorClientNative.PMON_Client_PollAllManual();
        if (rc < 0)
        {
            StatusText.Text = $"无法连接 Monitor 管道 rc={rc}";
            return;
        }
        if (rc != 0)
        {
            StatusText.Text = rc == 1
                ? "手动采集失败：控制器未连接"
                : $"手动采集失败 rc={rc}（需更新 PlatformMonitorClient.dll？）";
            PollSnapshot();
            return;
        }
        PollSnapshot();
        var manualN = _samples.Count(r => r.Enabled && r.PollTierText == "手动") + _limits.Count;
        StatusText.Text = manualN > 0
            ? $"手动采集完成（catalog 手动 + 限位，共约 {manualN} 项）"
            : "没有可手动采集的点位（检查采集勾选与 limitsEnabled）";
        AppLog.Info("Monitor", $"PollAllManual rc={rc} approxItems={manualN}（详见日志 PlatformMonitor app/audit）");
        OperationLog.Record("Monitor", "PollAllManualOnce", detail: new { manualN, rc },
            result: rc == 0 ? OperationResult.Ok : OperationResult.Fail);
    }

    private void OnSampleEnabledToggle(object sender, RoutedEventArgs e)
    {
        if (sender is not System.Windows.Controls.CheckBox { DataContext: SampleRow row })
            return;
        var enable = row.Enabled;
        var rc = MonitorClientNative.PMON_Client_SetSampleCatalogEnabled(row.CatalogIndex, enable ? 1 : 0);
        if (rc < 0)
        {
            row.Enabled = !enable;
            StatusText.Text = "无法连接 Monitor 管道";
            return;
        }
        if (rc != 0)
        {
            row.Enabled = !enable;
            StatusText.Text = $"切换采集失败 rc={rc}（启用总数≤128，热区槽≤24）";
            RefreshLinkInfoFromConfig();
            return;
        }
        MonitorSampleStateStore.SetEnabled(_configPath, row.CatalogIndex, enable);
        RefreshLinkInfoFromConfig();
        PollSnapshot();
        OperationLog.Record("Monitor", enable ? "EnableSample" : "DisableSample", row.Name,
            new { row.CatalogIndex });
    }

    private static string ResolveDefaultConfigPath()
    {
        return AppsettingsPathResolver.Resolve()
               ?? Path.Combine(AppContext.BaseDirectory, "config", "appsettings.json");
    }

    private void RefreshLinkInfoFromConfig()
    {
        _configPath = ConfigPathBox.Text.Trim();
        try
        {
            if (!File.Exists(_configPath))
            {
                LinkInfoText.Text = "配置文件不存在";
                return;
            }
            using var doc = JsonDocument.Parse(File.ReadAllText(_configPath));
            var root = doc.RootElement;
            var link = root.GetProperty("motion").GetProperty("link").GetString() ?? "?";
            var ep = root.GetProperty("motion").GetProperty("endpoint").GetString() ?? "?";
            var sampleCount = 0;
            var eventCount = 0;
            var totalSamples = 0;
            var sampleWarn = "";
            if (root.TryGetProperty("monitor", out var mon))
            {
                if (mon.TryGetProperty("sampleCount", out var sc))
                    sampleCount = sc.GetInt32();
                if (mon.TryGetProperty("eventCount", out var ec))
                    eventCount = ec.GetInt32();
                totalSamples = EstimateMonitorSampleSlots(mon, sampleCount);
                var hotSlots = EstimateHotSnapshotSlots(mon, sampleCount);
                if (totalSamples > 128)
                    sampleWarn = $"  ⚠ 启用采集={totalSamples}>128";
                else if (hotSlots > 24)
                    sampleWarn = $"  ⚠ 热区槽={hotSlots}>24（事件引用须 hot:true；限位在稀疏区）";
            }
            LinkInfoText.Text =
                $"link={link}  endpoint={ep}  目录={sampleCount}  事件={eventCount}  v4 稀疏≤128{sampleWarn}";
        }
        catch (Exception ex)
        {
            LinkInfoText.Text = "配置解析失败: " + ex.Message;
        }
    }

    private void OnBrowseConfig(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Filter = "JSON|*.json|All|*.*",
            FileName = Path.GetFileName(_configPath),
            InitialDirectory = Path.GetDirectoryName(_configPath) ?? "",
        };
        if (dlg.ShowDialog() == true)
        {
            ConfigPathBox.Text = dlg.FileName;
            RefreshLinkInfoFromConfig();
            LoadSampleCatalogFromConfig();
            LoadLimitsFromConfig();
            OperationLog.Record("Config", "SelectConfigFile", dlg.FileName);
        }
    }

    private void DisconnectInternal()
    {
        _timer.Stop();
        if (_attached)
        {
            MonitorClientNative.PMON_Client_Detach();
            _attached = false;
            OperationLog.Record("Monitor", "DisconnectSnapshot");
        }
    }

    private void UpdateExclusiveUi(PmonSnapshotView snap)
    {
        if (snap.SnapshotVersion < 5)
        {
            ExclusiveInfoText.Text = "独占租约：Monitor/Client 版本过旧（快照 v5）";
            return;
        }
        if (snap.ExclusiveActive == 0)
        {
            ExclusiveInfoText.Text = "运动独占：当前无持有者（任意客户端可申请独占后下发运动指令）";
            return;
        }
        var label = snap.Utf8ExclusiveLabel;
        var proc = snap.Utf8ExclusiveProcess;
        var who = string.IsNullOrWhiteSpace(label) ? $"pid {snap.ExclusiveHolderPid}" : $"{label} (pid {snap.ExclusiveHolderPid})";
        if (!string.IsNullOrWhiteSpace(proc))
            who += $" · {proc}";
        ExclusiveInfoText.Text = $"运动独占：{who}";
    }

    private void OnForceReleaseExclusive(object sender, RoutedEventArgs e)
    {
        if (!_attached)
        {
            StatusText.Text = "未连接快照";
            return;
        }
        var rc = MonitorClientNative.PMON_Client_ForceReleaseExclusive();
        if (rc < 0)
        {
            StatusText.Text = $"强制释放失败（管道 rc={rc}）";
            return;
        }
        if (rc != 0)
        {
            StatusText.Text = $"强制释放被拒绝 rc={rc}";
            return;
        }
        PollSnapshot();
        StatusText.Text = "已强制释放运动独占";
        OperationLog.Record("Monitor", "ForceReleaseExclusive");
    }

    private void OnPing(object sender, RoutedEventArgs e)
    {
        var sb = new StringBuilder(256);
        var rc = MonitorClientNative.PMON_Client_Ping(sb, sb.Capacity);
        StatusText.Text = rc == 0 ? "Ping: " + sb : $"Ping 失败 rc={rc}";
        if (rc != 0)
            AppLog.Warn("Monitor", $"Ping rc={rc}");
    }

    private void OnOpenLogViewer(object sender, RoutedEventArgs e)
    {
        if (!LogViewerLauncher.TryLaunch("PlatformMonitor.Viewer"))
        {
            MessageBox.Show(
                "找不到 PlatformFoundation.LogViewer.exe。\n请先编译 PlatformFoundation.LogViewer，或与 Viewer 放在同一目录。",
                "日志浏览器");
            return;
        }
        OperationLog.Record("Viewer", "OpenLogViewer");
    }

    private void OnAckSelectedEventLatch(object sender, RoutedEventArgs e)
    {
        if (EventsGrid.SelectedItem is not EventRow row)
        {
            StatusText.Text = "请先在事件表中选中一行";
            return;
        }
        TryAckEventLatch(row.EventIndex, row.Name);
    }

    private void OnAckAllEventLatch(object sender, RoutedEventArgs e)
    {
        if (!_attached)
        {
            StatusText.Text = "正在等待 Monitor…";
            return;
        }
        var snap = PmonSnapshotView.Create();
        if (MonitorClientNative.PMON_Client_ReadSnapshot(ref snap) != 0)
        {
            StatusText.Text = "ReadSnapshot 失败";
            return;
        }
        var cleared = 0;
        for (var i = 0; i < (int)snap.EventCount; i++)
        {
            if (snap.Events[i].Latched == 0)
                continue;
            if (TryAckEventLatch(i, snap.Events[i].Utf8Name, refreshUi: false))
                cleared++;
        }
        PollSnapshot();
        StatusText.Text = cleared > 0 ? $"已清除 {cleared} 个事件的 Latch" : "当前无 Latch=Y 的事件";
        if (cleared > 0)
            OperationLog.Record("Monitor", "AckAllEventLatch", detail: new { cleared });
    }

    private bool TryAckEventLatch(int eventIndex, string name, bool refreshUi = true)
    {
        var pipeRc = MonitorClientNative.PMON_Client_AckEvent(eventIndex);
        if (pipeRc < 0)
        {
            StatusText.Text =
                pipeRc switch
                {
                    -1 => "AckEvent：无法连接 Monitor 管道（Monitor 是否在运行？）",
                    -2 or -3 => $"AckEvent 管道通信失败 rc={pipeRc}",
                    _ => $"AckEvent 失败 rc={pipeRc}",
                };
            AppLog.Warn("Monitor", StatusText.Text);
            return false;
        }
        if (pipeRc != 0)
        {
            StatusText.Text = $"AckEvent「{name}」(# {eventIndex}) 被拒绝 rc={pipeRc}";
            AppLog.Warn("Monitor", StatusText.Text);
            OperationLog.Record("Monitor", "AckEventLatch", $"{name}#{eventIndex}", new { eventIndex },
                OperationResult.Fail);
            return false;
        }
        if (refreshUi)
        {
            PollSnapshot();
            StatusText.Text = $"已清除事件「{name}」(# {eventIndex}) 的 Latch";
        }
        OperationLog.Record("Monitor", "AckEventLatch", $"{name}#{eventIndex}", new { eventIndex });
        return true;
    }

    private void PollSnapshot()
    {
        if (!_attached)
            return;
        var snap = _snapshot;
        var rc = 3;
        for (var attempt = 0; attempt < 16 && rc == 3; attempt++)
        {
            rc = MonitorClientNative.PMON_Client_ReadSnapshot(ref snap);
            if (rc == 3)
                Thread.SpinWait(100);
        }
        if (rc != 0)
        {
            StatusText.Text = $"ReadSnapshot rc={rc}";
            AppLog.Debug("Monitor", StatusText.Text);
            return;
        }

        UpdateExclusiveUi(snap);

        while (_axes.Count < (int)snap.AxisCount)
            _axes.Add(new AxisRow { Axis = _axes.Count });
        while (_axes.Count > (int)snap.AxisCount && _axes.Count > 0)
            _axes.RemoveAt(_axes.Count - 1);

        for (var i = 0; i < (int)snap.AxisCount; i++)
        {
            var a = snap.Axes[i];
            var row = _axes[i];
            row.Axis = i;
            row.Mpos = a.Mpos;
            row.Dpos = a.Dpos;
            row.Mspeed = a.Mspeed;
            row.MposText = MotionDisplayUnits.FormatPosition(a.Mpos, i, _motionUnits);
            row.DposText = MotionDisplayUnits.FormatPosition(a.Dpos, i, _motionUnits);
            row.MspeedText = MotionDisplayUnits.FormatSpeed(a.Mspeed, i, _motionUnits);
            row.IdleText = a.Idle != 0 ? "Y" : "N";
            row.Alarm = a.Alarm;
        }

        if ((int)snap.AxisCount >= 3)
        {
            var syn = MotionDisplayUnits.SynthesisLinearSpeedFromMspeed(
                snap.Axes[0].Mspeed, snap.Axes[1].Mspeed, snap.Axes[2].Mspeed);
            XyzSynthesisSpeedText.Text =
                "XYZ 合成速度：" + MotionDisplayUnits.FormatLinearSpeedMmPerSec(syn);
            var rotAxis = _tcpKin.RotAxis;
            var rotMpos = rotAxis >= 0 && rotAxis < (int)snap.AxisCount ? snap.Axes[rotAxis].Mpos : 0f;
            var rotMs = rotAxis >= 0 && rotAxis < (int)snap.AxisCount ? snap.Axes[rotAxis].Mspeed : 0f;
            var msMag = Math.Abs(snap.Axes[0].Mspeed) + Math.Abs(snap.Axes[1].Mspeed) + Math.Abs(snap.Axes[2].Mspeed) +
                        Math.Abs(rotMs);
            double tcpDisplay;
            if (msMag > 1e-4f)
            {
                tcpDisplay = MotionDisplayUnits.TcpSpeedMmPerSecFromMspeed(
                    _tcpKin,
                    snap.Axes[0].Mpos, snap.Axes[1].Mpos, snap.Axes[2].Mpos, rotMpos,
                    snap.Axes[0].Mspeed, snap.Axes[1].Mspeed, snap.Axes[2].Mspeed, rotMs);
            }
            else
            {
                var mpos = new float[(int)snap.AxisCount];
                for (var i = 0; i < (int)snap.AxisCount; i++)
                    mpos[i] = snap.Axes[i].Mpos;
                _tcpSpeed.Advance(_tcpKin, rotAxis, mpos, mpos.Length, snap.TimestampUs);
                tcpDisplay = _tcpSpeed.TryGetMmPerSec(out var tcpSp) ? tcpSp : double.NaN;
            }

            var inv = System.Globalization.CultureInfo.InvariantCulture;
            var offsetNote = "  偏置["
                + _tcpKin.OffsetX.ToString("0.###", inv) + ","
                + _tcpKin.OffsetY.ToString("0.###", inv) + ","
                + _tcpKin.OffsetZ.ToString("0.###", inv) + "]";
            TcpSpeedText.Text = double.IsFinite(tcpDisplay)
                ? "刀尖 TCP 速度：" + MotionDisplayUnits.FormatLinearSpeedMmPerSec(tcpDisplay) + offsetNote
                : "刀尖 TCP 速度：—" + offsetNote;
        }
        else
        {
            XyzSynthesisSpeedText.Text = "XYZ 合成速度：—（轴数不足 3）";
            TcpSpeedText.Text = "刀尖 TCP 速度：—";
        }

        if (_samples.Count == 0)
            LoadSampleCatalogFromConfig();

        foreach (var row in _samples)
        {
            row.ValueText = "—";
            row.OkText = "";
        }
        void ApplySampleReading(SampleRow row, byte kind, float value, int ok, byte stale)
        {
            row.KindText = KindLabel(kind);
            if (ok == 0)
            {
                row.ValueText = "—";
                row.OkText = "✗";
                return;
            }
            var axis = row.SampleAxis >= 0 ? row.SampleAxis : 0;
            row.ValueText = MotionDisplayUnits.FormatMonitorSampleValue(kind, value, axis, _motionUnits) +
                            (stale != 0 ? " ~" : "");
            row.OkText = stale != 0 ? "~" : "✓";
        }

        for (var i = 0; i < (int)snap.SampleCount; i++)
        {
            var s = snap.Samples[i];
            var row = _samples.FirstOrDefault(r => r.Name == s.Utf8Name);
            if (row is null)
                continue;
            ApplySampleReading(row, s.Kind, s.Value, s.Ok, 0);
        }
        if (snap.SnapshotVersion >= 4)
        {
            for (var i = 0; i < (int)snap.SparseSampleCount; i++)
            {
                var sp = snap.SparseSamples[i];
                if (sp.CatalogId == ushort.MaxValue)
                    continue;
                var row = _samples.FirstOrDefault(r => r.CatalogIndex == sp.CatalogId);
                if (row is null)
                    continue;
                ApplySampleReading(row, sp.Kind, sp.Value, sp.Ok, sp.Stale);
            }
        }
        foreach (var lr in _limits)
        {
            lr.ValueText = "—";
            lr.OkText = "";
        }
        if (snap.SnapshotVersion >= 4)
        {
            for (var i = 0; i < (int)snap.SparseSampleCount; i++)
            {
                var sp = snap.SparseSamples[i];
                if (sp.CatalogId != ushort.MaxValue)
                    continue;
                var lr = _limits.FirstOrDefault(r => r.Name == sp.Utf8Name)
                         ?? _limits.FirstOrDefault(r => SparseLimitMatchesRow(r, sp));
                if (lr is null)
                    continue;
                if (sp.Ok == 0)
                {
                    lr.ValueText = "—";
                    lr.OkText = "✗";
                }
                else
                {
                    var axis = MotionDisplayUnits.ParseAxisFromLimitPollKey(lr.PollKey);
                    lr.ValueText = MotionDisplayUnits.FormatMonitorSampleValue(sp.Kind, sp.Value, axis, _motionUnits) +
                                   (sp.Stale != 0 ? " ~" : "");
                    lr.OkText = sp.Stale != 0 ? "~" : "✓";
                    lr.KindText = KindLabel(sp.Kind);
                }
            }
        }
        if (_limits.Count == 0 && snap.SnapshotVersion >= 4)
            LoadLimitsFromConfig();

        while (_events.Count < (int)snap.EventCount)
            _events.Add(new EventRow());
        while (_events.Count > (int)snap.EventCount && _events.Count > 0)
            _events.RemoveAt(_events.Count - 1);

        for (var i = 0; i < (int)snap.EventCount; i++)
        {
            var ev = snap.Events[i];
            var row = _events[i];
            row.EventIndex = i;
            row.Name = ev.Utf8Name;
            row.LevelText = ev.Level != 0 ? "1" : "0";
            row.LatchText = ev.Latched != 0 ? "Y" : "N";
            row.FireCount = ev.FireCount;
            row.QueueSeqHint = snap.EventQueueSeq.ToString();
        }
        var estop = snap.EstopActive != 0 ? "急停" : "正常";
        var conn = snap.Connected != 0 ? "控制器已连接" : "控制器未连接";
        StatusText.Text =
            $"{conn} | {estop} | seq={snap.Sequence} v={snap.SnapshotVersion} | DI=0x{snap.DigitalInBits:X} | evQ={snap.EventQueueSeq} | {snap.Utf8LastMessage}";
    }

    private static string KindLabel(byte kind) => kind switch
    {
        1 => "table",
        2 => "vr",
        3 => "axisMpos",
        4 => "axisDpos",
        5 => "axisMspeed",
        6 => "axisStatus",
        7 => "digitalIn",
        8 => "digitalOut",
        9 => "remainBuffer",
        10 => "param",
        11 => "limitFwdIn",
        12 => "limitRevIn",
        13 => "limitDatumIn",
        14 => "fsLimit",
        15 => "rsLimit",
        16 => "limitFwdHard",
        17 => "limitRevHard",
        18 => "fsExceeded",
        19 => "rsExceeded",
        _ => kind.ToString(),
    };
}

public sealed class AxisRow : BindableRow
{
    private int _axis;
    private float _mpos;
    private float _dpos;
    private float _mspeed;
    private string _mposText = "";
    private string _dposText = "";
    private string _mspeedText = "";
    private string _idleText = "";
    private int _alarm;

    public int Axis { get => _axis; set => SetField(ref _axis, value); }
    public float Mpos { get => _mpos; set => SetField(ref _mpos, value); }
    public float Dpos { get => _dpos; set => SetField(ref _dpos, value); }
    public float Mspeed { get => _mspeed; set => SetField(ref _mspeed, value); }
    public string MposText { get => _mposText; set => SetField(ref _mposText, value); }
    public string DposText { get => _dposText; set => SetField(ref _dposText, value); }
    public string MspeedText { get => _mspeedText; set => SetField(ref _mspeedText, value); }
    public string IdleText { get => _idleText; set => SetField(ref _idleText, value); }
    public int Alarm { get => _alarm; set => SetField(ref _alarm, value); }
}

public sealed class SampleRow : BindableRow
{
    public int CatalogIndex { get; set; }
    public int SampleAxis { get; set; } = -1;
    public bool Enabled { get; set; } = true;
    public bool CanToggle { get; set; } = true;
    public string Name { get; set; } = "";
    public string PollTierText { get; set; } = "";

    private string _kindText = "";
    private string _valueText = "";
    private string _okText = "";

    public string KindText { get => _kindText; set => SetField(ref _kindText, value); }
    public string ValueText { get => _valueText; set => SetField(ref _valueText, value); }
    public string OkText { get => _okText; set => SetField(ref _okText, value); }
}

public sealed class LimitRow : BindableRow
{
    public string Name { get; set; } = "";
    /** ASCII 键 axis:field，与 Monitor pollKey 一致。 */
    public string PollKey { get; set; } = "";
    public string PollTierText { get; set; } = "手动";

    private string _kindText = "";
    private string _valueText = "—";
    private string _okText = "";

    public string KindText { get => _kindText; set => SetField(ref _kindText, value); }
    public string ValueText { get => _valueText; set => SetField(ref _valueText, value); }
    public string OkText { get => _okText; set => SetField(ref _okText, value); }
}

public sealed class EventRow : BindableRow
{
    public int EventIndex { get; set; }

    private string _name = "";
    private string _levelText = "";
    private string _latchText = "";
    private uint _fireCount;
    private string _queueSeqHint = "";

    public string Name { get => _name; set => SetField(ref _name, value); }
    public string LevelText { get => _levelText; set => SetField(ref _levelText, value); }
    public string LatchText { get => _latchText; set => SetField(ref _latchText, value); }
    public uint FireCount { get => _fireCount; set => SetField(ref _fireCount, value); }
    public string QueueSeqHint { get => _queueSeqHint; set => SetField(ref _queueSeqHint, value); }
}

public abstract class BindableRow : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected void SetField<T>(ref T field, T value, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
    }
}