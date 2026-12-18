using System.Collections.ObjectModel;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Globalization;
using System.Windows;
using System.Windows.Threading;
using Microsoft.Win32;
using PlatformFoundation.Logging;
using PlatformMonitor.Viewer;
using PlatformMonitor.Viewer.Native;

namespace PlatformMotion.Operator;

public partial class MainWindow : Window
{
    private readonly ObservableCollection<AxisRow> _axes = [];
    private readonly DispatcherTimer _timer;
    private bool _attached;
    private string _configPath = "";
    private MotionUnitContext _motionUnits = MotionUnitContext.Default;

    public MainWindow()
    {
        InitializeComponent();
        AxesGrid.ItemsSource = _axes;
        _configPath = ResolveDefaultConfigPath();
        ConfigPathBox.Text = _configPath;
        ReloadMotionUnitsFromConfig();
        LoggingHost.Initialize("PlatformMotion.Operator", _configPath);
        AppLog.Info("Operator", "启动");
        RefreshLinkInfo();
        _timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(80) };
        _timer.Tick += (_, _) => PollSnapshot();
        Loaded += async (_, _) => await AutoConnectOnLoadAsync();
        Closed += (_, _) =>
        {
            _timer.Stop();
            DisconnectInternal();
            LoggingHost.Shutdown();
        };
    }

    private async Task AutoConnectOnLoadAsync()
    {
        if (_attached)
            return;
        RefreshLinkInfo();
        var (ok, status) = await MonitorAutoConnect.ConnectAsync(reportStatus: s => StatusText.Text = s)
            .ConfigureAwait(true);
        if (!ok)
        {
            StatusText.Text = status;
            return;
        }
        _attached = true;
        _timer.Start();
        StatusText.Text = status;
        PollSnapshot();
    }

    private int ParseAxis() =>
        int.TryParse(AxisBox.Text.Trim(), out var a) ? a : 0;

    private int ParseLimitAxis() =>
        int.TryParse(LimitAxisBox.Text.Trim(), out var a) ? a : 0;

    private float ParseFloat(string text, float fallback) =>
        float.TryParse(text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : fallback;

    private float ParseOptionalFloat(string text) =>
        string.IsNullOrWhiteSpace(text)
            ? -1f
            : float.TryParse(text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : -1f;

    private bool RequireAttached()
    {
        if (_attached)
            return true;
        StatusText.Text = "正在等待 Monitor…";
        return false;
    }

    private void AfterPipe(int pipeRc, string action)
    {
        PollSnapshot();
        if (pipeRc < 0)
        {
            StatusText.Text = $"{action}：管道失败 rc={pipeRc}";
            OperationLog.Record("Motion", action, detail: new { pipeRc }, result: OperationResult.Fail);
            return;
        }
        var snap = PmonSnapshotView.Create();
        MonitorClientNative.PMON_Client_ReadSnapshot(ref snap);
        var msg = snap.Utf8LastMessage;
        if (pipeRc != 0)
        {
            StatusText.Text = $"{action} 失败 rc={pipeRc} | {msg}";
            AppLog.Warn("Motion", StatusText.Text);
            OperationLog.Record("Motion", action, detail: new { pipeRc, msg }, result: OperationResult.Fail);
        }
        else
        {
            StatusText.Text = $"{action} 成功 | {msg}";
            OperationLog.Record("Motion", action, detail: new { msg });
        }
    }

    private void OnJogNegDown(object sender, System.Windows.Input.MouseButtonEventArgs e) => StartJog(-1);
    private void OnJogPosDown(object sender, System.Windows.Input.MouseButtonEventArgs e) => StartJog(1);

    private void StartJog(int direction)
    {
        if (!RequireAttached())
            return;
        var axis = ParseAxis();
        var spd = ParseFloat(SpeedBox.Text, 50f);
        AfterPipe(MonitorClientNative.PMON_Client_Jog(axis, direction, spd), "Jog");
    }

    private void OnJogRelease(object sender, EventArgs e)
    {
        if (!_attached)
            return;
        var axis = ParseAxis();
        MonitorClientNative.PMON_Client_StopEx(0, axis);
        PollSnapshot();
    }

    private void OnStopAxis(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        AfterPipe(MonitorClientNative.PMON_Client_StopEx(0, ParseAxis()), "StopAxis");
    }

    private void OnStopAll(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        AfterPipe(MonitorClientNative.PMON_Client_StopEx(1, -1), "StopAll");
    }

    private void OnDatum(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var axis = ParseAxis();
        var mode = int.TryParse(DatumModeBox.Text.Trim(), out var m) ? m : 3;
        if (mode == 0)
        {
            StatusText.Text =
                "模式 0 仅清除控制器轴错误，不会产生回零动作；请改用 3(正向找原点) 或 4(反向找原点) 等。";
        }

        var spd = ParseFloat(SpeedBox.Text, 0f);
        if (spd > 0f)
            _ = MonitorClientNative.PMON_Client_SetAxisParams(axis, spd, -1f, -1f, -1f);

        AfterPipe(MonitorClientNative.PMON_Client_Datum(axis, mode), "Datum");
    }

    private void OnMoveRel(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var axis = ParseAxis();
        var delta = ParseFloat(MoveRelDeltaBox.Text, 0f);
        var spd = ParseFloat(SpeedBox.Text, 100f);
        AfterPipe(MonitorClientNative.PMON_Client_MoveRel(axis, delta, spd), "MoveRel");
    }

    private void OnMoveAbs(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var snap = PmonSnapshotView.Create();
        if (MonitorClientNative.PMON_Client_ReadSnapshot(ref snap) != 0)
        {
            StatusText.Text = "读快照失败";
            return;
        }
        var axis = ParseAxis();
        var n = (int)snap.AxisCount;
        if (axis < 0 || axis >= n)
        {
            StatusText.Text = "轴号超出范围";
            return;
        }
        var target = ParseFloat(MoveAbsTargetBox.Text, snap.Axes[axis].Mpos);
        var positions = new float[n];
        for (var i = 0; i < n; i++)
            positions[i] = snap.Axes[i].Mpos;
        positions[axis] = target;
        var spd = ParseFloat(SpeedBox.Text, 100f);
        AfterPipe(MonitorClientNative.PMON_Client_MoveAbs(n, positions, spd), "MoveAbs");
    }

    private void OnApplyAxisParams(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var axis = ParseAxis();
        var rc = MonitorClientNative.PMON_Client_SetAxisParams(axis,
            ParseOptionalFloat(ParamSpeedBox.Text),
            ParseOptionalFloat(ParamAccelBox.Text),
            ParseOptionalFloat(ParamDecelBox.Text),
            ParseOptionalFloat(ParamUnitsBox.Text));
        AfterPipe(rc, "SetAxisParams");
    }

    private void OnSetTable(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var idx = int.TryParse(TableIndexBox.Text.Trim(), out var i) ? i : 0;
        var val = ParseFloat(TableValueBox.Text, 0f);
        AfterPipe(MonitorClientNative.PMON_Client_SetTable(idx, val), "SetTable");
    }

    private void OnSetVr(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var idx = int.TryParse(TableIndexBox.Text.Trim(), out var i) ? i : 0;
        var val = ParseFloat(TableValueBox.Text, 0f);
        AfterPipe(MonitorClientNative.PMON_Client_SetVr(idx, val), "SetVr");
    }

    private void OnSetOutOn(object sender, RoutedEventArgs e) => SetOut(1);
    private void OnSetOutOff(object sender, RoutedEventArgs e) => SetOut(0);

    private void SetOut(int value)
    {
        if (!RequireAttached())
            return;
        var bit = int.TryParse(OutBitBox.Text.Trim(), out var b) ? b : 0;
        AfterPipe(MonitorClientNative.PMON_Client_SetOp(bit, value), "SetOp");
    }

    private void OnReadLimits(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var axis = ParseLimitAxis();
        var sb = new StringBuilder(256);
        var rc = MonitorClientNative.PMON_Client_ReadLimits(axis, sb, sb.Capacity);
        if (rc != 0)
        {
            AfterPipe(rc, "ReadLimits");
            return;
        }
        try
        {
            using var doc = JsonDocument.Parse(sb.ToString());
            var r = doc.RootElement;
            LimitFwdInBox.Text = r.GetProperty("fwdIn").GetInt32().ToString(CultureInfo.InvariantCulture);
            LimitRevInBox.Text = r.GetProperty("revIn").GetInt32().ToString(CultureInfo.InvariantCulture);
            LimitDatumInBox.Text = r.GetProperty("datumIn").GetInt32().ToString(CultureInfo.InvariantCulture);
            LimitFsBox.Text = r.GetProperty("fsLimit").GetDouble().ToString("G9", CultureInfo.InvariantCulture);
            LimitRsBox.Text = r.GetProperty("rsLimit").GetDouble().ToString("G9", CultureInfo.InvariantCulture);
            StatusText.Text = $"轴{axis} 限位已读取";
            OperationLog.Record("Motion", "ReadLimits", $"axis{axis}", new { json = sb.ToString() });
        }
        catch (Exception ex)
        {
            StatusText.Text = "解析限位 JSON 失败: " + ex.Message;
        }
    }

    private static bool TryLimitIntField(string text, out int value)
    {
        value = MonitorClientNative.LimitOmitI;
        if (string.IsNullOrWhiteSpace(text))
            return false;
        if (int.TryParse(text.Trim(), out var v))
        {
            value = v;
            return true;
        }
        return false;
    }

    private static bool TryLimitFloatField(string text, out float value)
    {
        value = MonitorClientNative.LimitOmitF;
        if (string.IsNullOrWhiteSpace(text))
            return false;
        if (float.TryParse(text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out var v))
        {
            value = v;
            return true;
        }
        return false;
    }

    private void OnWriteLimits(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        var axis = ParseLimitAxis();
        var fwd = MonitorClientNative.LimitOmitI;
        var rev = MonitorClientNative.LimitOmitI;
        var dat = MonitorClientNative.LimitOmitI;
        var fs = MonitorClientNative.LimitOmitF;
        var rs = MonitorClientNative.LimitOmitF;
        _ = TryLimitIntField(LimitFwdInBox.Text, out fwd);
        _ = TryLimitIntField(LimitRevInBox.Text, out rev);
        _ = TryLimitIntField(LimitDatumInBox.Text, out dat);
        _ = TryLimitFloatField(LimitFsBox.Text, out fs);
        _ = TryLimitFloatField(LimitRsBox.Text, out rs);
        if (fwd == MonitorClientNative.LimitOmitI && rev == MonitorClientNative.LimitOmitI &&
            dat == MonitorClientNative.LimitOmitI && fs == MonitorClientNative.LimitOmitF && rs == MonitorClientNative.LimitOmitF)
        {
            StatusText.Text = "请至少填写一项要写入的限位字段";
            return;
        }
        AfterPipe(MonitorClientNative.PMON_Client_SetLimits(axis, fwd, rev, dat, fs, rs), "SetLimits");
    }

    private void OnPollLimitsVerify(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        AfterPipe(MonitorClientNative.PMON_Client_PollAllManual(), "PollAllManual");
    }

    private void OnReconnect(object sender, RoutedEventArgs e)
    {
        if (!RequireAttached())
            return;
        AfterPipe(MonitorClientNative.PMON_Client_Reconnect(), "Reconnect");
    }

    private void OnPing(object sender, RoutedEventArgs e)
    {
        var sb = new StringBuilder(256);
        var rc = MonitorClientNative.PMON_Client_Ping(sb, sb.Capacity);
        StatusText.Text = rc == 0 ? "Ping: " + sb : $"Ping rc={rc}";
    }

    private void OnOpenLogViewer(object sender, RoutedEventArgs e)
    {
        var exe = Path.Combine(AppContext.BaseDirectory, "PlatformFoundation.LogViewer.exe");
        if (!File.Exists(exe))
        {
            StatusText.Text = "未找到 LogViewer（与 Operator 同目录发布）";
            return;
        }
        Process.Start(new ProcessStartInfo(exe) { UseShellExecute = true });
    }

    private void ReloadMotionUnitsFromConfig()
    {
        _configPath = ConfigPathBox.Text.Trim();
        if (!MotionDisplayUnits.TryLoadFromConfigFile(_configPath, out _motionUnits))
            _motionUnits = MotionUnitContext.Default;
        AxisUnitLegendText.Text = MotionDisplayUnits.AxisStateLegend(_motionUnits);
        ColMpos.Header = MotionDisplayUnits.ColumnHeaderMpos(_motionUnits);
        ColMspeed.Header = MotionDisplayUnits.ColumnHeaderMspeed(_motionUnits);
    }

    private static string ResolveDefaultConfigPath()
    {
        var baseDir = AppContext.BaseDirectory;
        var candidates = new[]
        {
            Path.Combine(baseDir, "config", "appsettings.json"),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "config", "appsettings.json")),
        };
        foreach (var c in candidates)
        {
            if (File.Exists(c))
                return c;
        }
        return candidates[0];
    }

    private void RefreshLinkInfo()
    {
        _configPath = ConfigPathBox.Text.Trim();
        try
        {
            if (!File.Exists(_configPath))
            {
                LinkInfoText.Text = "配置不存在";
                return;
            }
            using var doc = JsonDocument.Parse(File.ReadAllText(_configPath));
            var motion = doc.RootElement.GetProperty("motion");
            LinkInfoText.Text =
                $"link={motion.GetProperty("link")}  ep={motion.GetProperty("endpoint")}  axes={motion.GetProperty("axisCount")}";
        }
        catch (Exception ex)
        {
            LinkInfoText.Text = ex.Message;
        }
    }

    private void OnBrowseConfig(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog { Filter = "JSON|*.json" };
        if (dlg.ShowDialog() == true)
        {
            ConfigPathBox.Text = dlg.FileName;
            RefreshLinkInfo();
        }
    }

    private void DisconnectInternal()
    {
        _timer.Stop();
        if (_attached)
            MonitorClientNative.PMON_Client_Detach();
        _attached = false;
    }

    private void PollSnapshot()
    {
        if (!_attached)
            return;
        var snap = PmonSnapshotView.Create();
        var rc = MonitorClientNative.PMON_Client_ReadSnapshot(ref snap);
        if (rc != 0)
            return;
        while (_axes.Count < (int)snap.AxisCount)
            _axes.Add(new AxisRow { Axis = _axes.Count });
        while (_axes.Count > (int)snap.AxisCount && _axes.Count > 0)
            _axes.RemoveAt(_axes.Count - 1);
        for (var i = 0; i < (int)snap.AxisCount; i++)
        {
            var a = snap.Axes[i];
            var row = _axes[i];
            row.Mpos = a.Mpos;
            row.Mspeed = a.Mspeed;
            row.MposText = MotionDisplayUnits.FormatPosition(a.Mpos, i, _motionUnits);
            row.MspeedText = MotionDisplayUnits.FormatSpeed(a.Mspeed, i, _motionUnits);
            row.IdleText = a.Idle != 0 ? "Y" : "N";
            row.Alarm = a.Alarm;
        }
        AxesGrid.Items.Refresh();
        DiBitsText.Text = $"DI 位图: 0x{snap.DigitalInBits:X8}  |  连接={snap.Connected}  急停={snap.EstopActive}";
    }
}

public sealed class AxisRow
{
    public int Axis { get; set; }
    public float Mpos { get; set; }
    public float Mspeed { get; set; }
    public string MposText { get; set; } = "";
    public string MspeedText { get; set; } = "";
    public string IdleText { get; set; } = "";
    public int Alarm { get; set; }
}