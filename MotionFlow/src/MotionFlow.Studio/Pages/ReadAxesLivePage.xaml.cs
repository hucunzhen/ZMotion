using System.Globalization;
using Microsoft.Maui.Controls;
using MotionFlow.Core;
using MotionFlow.Interop;
using PlatformFoundation.Logging;
using TcpOffsetKinematics4 = MotionFlow.Core.TcpOffsetKinematics4;
using MotionFlow.Studio.Controls;
using MotionFlow.Studio.Services;
using GfxPoint = Microsoft.Maui.Graphics.PointF;

namespace MotionFlow.Studio.Pages;

/// <summary>流程运行时自动弹出的轴状态采集：仅 3D 目标轨迹（条纹球 + 路径）。</summary>
public partial class ReadAxesLivePage : ContentPage
{
    private readonly FlowEditorContext _ctx;
    private readonly string _nodeId;
    private readonly StripedTargetSphereDrawable _targetDrawable = new();

    public string NodeId => _nodeId;

    private IDispatcherTimer? _timer;
    private int _nativeTrailCursor;
    private bool _collectionEnded;
    private int _uiRefreshIntervalMs = 33;
    private bool _pointerDown;
    private bool _rotateDrag;
    private bool _panDrag;
    private GfxPoint _lastPointer;
#if WINDOWS
    private bool _winInputHooked;
#endif

    public ReadAxesLivePage(FlowEditorContext ctx, string nodeId)
    {
        InitializeComponent();
        _ctx = ctx;
        _nodeId = nodeId;

        _targetDrawable.GetPose = () =>
            _ctx.LiveAxisTelemetry.TryGetTargetPose(_nodeId, out var p) ? p : null;
        _targetDrawable.GetTrail = () =>
        {
            if (_ctx.LiveAxisTelemetry.TryGetTargetTrailForRender(_nodeId, out var t, out _))
                return t;
            return [];
        };
        _targetDrawable.GetTrailVersion = () =>
            _ctx.LiveAxisTelemetry.TryGetTargetTrailForRender(_nodeId, out _, out var v) ? v : 0;
        TargetView.Drawable = _targetDrawable;
        BindHeader();
        AttachOrbitGestures();
    }

    public void BeginCollection()
    {
        _collectionEnded = false;
        _nativeTrailCursor = 0;
        _ctx.LiveAxisTelemetry.ResetNode(_nodeId);
        _targetDrawable.InvalidateTrailCache();
        BindHeader();
        SyncTrailFromNative();
        RefreshData();
        StartTimer();
        StatusLabel.Text = "采集中…";
    }

    public void MarkCollectionEnded()
    {
        if (_collectionEnded)
            return;
        _collectionEnded = true;
        StopTimer();
        RefreshData();
        StatusLabel.Text += "  ·  本步采集已结束（窗口可保留查看）";
    }

    private void InvalidateTarget()
    {
        if (MainThread.IsMainThread)
            TargetView.Invalidate();
        else
            MainThread.BeginInvokeOnMainThread(() => TargetView.Invalidate());
    }

    private void BindHeader()
    {
        var node = _ctx.FindNode(_nodeId);
        if (node is null)
        {
            TitleLabel.Text = $"id={_nodeId}";
            return;
        }

        var refreshMs = ParseInt(node.Params, "refreshMs", 0);
        var axisCount = ParseInt(node.Params, "axisCount", 4);
        var inclVel = string.Equals(node.Params.GetValueOrDefault("includeVelocity"), "true",
            StringComparison.OrdinalIgnoreCase);
        _uiRefreshIntervalMs = refreshMs <= 0 ? 33 : Math.Clamp(refreshMs / 2, 8, 33);
        var tcpTrail = TcpOffsetKinematics4.IsTcpTrailSpace(node.Params);
        var spaceLabel = tcpTrail ? "3D 刀尖 TCP（motion.toolOffsetJson）" : "3D 坐标 轴0–2（关节位置）";
        TitleLabel.Text = refreshMs <= 0
            ? $"轴状态 · {axisCount} 轴  ·  {spaceLabel}（单次采集 · Native）"
            : $"轴状态 · {axisCount} 轴  ·  {spaceLabel}  ·  Native 后台 {refreshMs} ms  ·  界面 {_uiRefreshIntervalMs} ms  ·  {(inclVel ? "含速度" : "不含速度")}";
    }

    private void AttachOrbitGestures()
    {
#if WINDOWS
        TargetView.HandlerChanged += OnTargetViewHandlerChanged;
        OnTargetViewHandlerChanged(null, EventArgs.Empty);
#else
        var pointer = new PointerGestureRecognizer();
        pointer.PointerPressed += OnMauiPointerPressed;
        pointer.PointerMoved += OnMauiPointerMoved;
        pointer.PointerReleased += EndPointerDrag;
        pointer.PointerExited += EndPointerDrag;
        TargetView.GestureRecognizers.Add(pointer);
#endif
    }

    private void OnTargetViewHandlerChanged(object? sender, EventArgs e)
    {
#if WINDOWS
        if (_winInputHooked)
            return;
        if (TargetView.Handler?.PlatformView is not Microsoft.UI.Xaml.UIElement element)
            return;
        element.PointerPressed += OnWinPointerPressed;
        element.PointerMoved += OnWinPointerMoved;
        element.PointerReleased += OnWinPointerReleased;
        element.PointerCaptureLost += OnWinPointerReleased;
        element.PointerWheelChanged += OnWinPointerWheelChanged;
        _winInputHooked = true;
#endif
    }

#if WINDOWS
    private void OnWinPointerPressed(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        var el = (Microsoft.UI.Xaml.UIElement)sender;
        var pt = e.GetCurrentPoint(el);
        var props = pt.Properties;
        if (!props.IsLeftButtonPressed && !props.IsRightButtonPressed)
            return;

        _pointerDown = true;
        _rotateDrag = props.IsLeftButtonPressed;
        _panDrag = props.IsRightButtonPressed;
        _lastPointer = new GfxPoint((float)pt.Position.X, (float)pt.Position.Y);
        el.CapturePointer(e.Pointer);
        e.Handled = true;
    }

    private void OnWinPointerMoved(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        if (!_pointerDown)
            return;
        var el = (Microsoft.UI.Xaml.UIElement)sender;
        var pt = e.GetCurrentPoint(el);
        ApplyPointerDelta(new GfxPoint((float)pt.Position.X, (float)pt.Position.Y));
        e.Handled = true;
    }

    private void OnWinPointerReleased(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        var el = (Microsoft.UI.Xaml.UIElement)sender;
        el.ReleasePointerCapture(e.Pointer);
        EndPointerDrag(sender, EventArgs.Empty);
        e.Handled = true;
    }

    private void OnWinPointerWheelChanged(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        var delta = e.GetCurrentPoint((Microsoft.UI.Xaml.UIElement)sender).Properties.MouseWheelDelta;
        _targetDrawable.Camera.ApplyWheel(delta);
        _targetDrawable.InvalidateTrailCache();
        TargetView.Invalidate();
        e.Handled = true;
    }
#else
    private static GfxPoint MauiPointerLocation(PointerEventArgs e, View view)
    {
        var pos = e.GetPosition(view) ?? new Microsoft.Maui.Graphics.Point(0, 0);
        return new GfxPoint((float)pos.X, (float)pos.Y);
    }

    private void OnMauiPointerPressed(object? sender, PointerEventArgs e)
    {
        if (sender is not View view)
            return;
        _pointerDown = true;
        _rotateDrag = true;
        _panDrag = false;
        _lastPointer = MauiPointerLocation(e, view);
    }

    private void OnMauiPointerMoved(object? sender, PointerEventArgs e)
    {
        if (!_pointerDown || sender is not View view)
            return;
        ApplyPointerDelta(MauiPointerLocation(e, view));
    }
#endif

    private void ApplyPointerDelta(GfxPoint loc)
    {
        var dx = loc.X - _lastPointer.X;
        var dy = loc.Y - _lastPointer.Y;
        _lastPointer = loc;

        if (_rotateDrag)
            _targetDrawable.Camera.AddRotation(dx * 0.35, -dy * 0.35);
        else if (_panDrag)
            _targetDrawable.Camera.AddPan(dx, dy);

        if (_rotateDrag || _panDrag)
        {
            _targetDrawable.InvalidateTrailCache();
            TargetView.Invalidate();
        }
    }

    private void EndPointerDrag(object? sender, EventArgs e)
    {
        _pointerDown = false;
        _rotateDrag = false;
        _panDrag = false;
    }

    private string BuildTcpSpeedLabel(int tcpSpeedWindowMs, int samplePeriodMs)
    {
        if (!_ctx.LiveAxisTelemetry.TryGetTcpSpeedMmPerSec(_nodeId, out var tcpSp))
            return "刀尖 TCP 速度: — mm/s（等待第二帧采样…）";

        var win = tcpSp.ToString("0.0", CultureInfo.InvariantCulture);
        var sb = new System.Text.StringBuilder();
        sb.Append("刀尖 TCP 速度: ").Append(win).Append(" mm/s（滑动窗 ").Append(tcpSpeedWindowMs)
            .Append(" ms · 采样 ").Append(samplePeriodMs).Append(" ms · toolOffset）");
        if (_ctx.LiveAxisTelemetry.TryGetTcpSessionAverageMmPerSec(_nodeId, out var avgSp, out var segs) && segs >= 2)
        {
            sb.Append("  ·  全程均速 ").Append(avgSp.ToString("0.0", CultureInfo.InvariantCulture))
                .Append(" mm/s（").Append(segs).Append(" 段）");
        }

        return sb.ToString();
    }

    private void ReadParamsFromNode(out int axisCount, out bool includeVelocity, out int refreshMs,
        out int maxTrailPoses, out int tcpSpeedWindowMs)
    {
        var node = _ctx.FindNode(_nodeId);
        var p = node?.Params;
        axisCount = ParseInt(p, "axisCount", 4);
        includeVelocity = string.Equals(p?.GetValueOrDefault("includeVelocity"), "true",
            StringComparison.OrdinalIgnoreCase);
        refreshMs = ParseInt(p, "refreshMs", 1000);
        if (refreshMs > 0)
            refreshMs = Math.Clamp(refreshMs, 1, 3_600_000);
        maxTrailPoses = Math.Max(0, ParseInt(p, "maxTrailPoses", ReadAxesLiveTelemetry.DefaultMaxTargetTrailPoses));
        tcpSpeedWindowMs = Math.Clamp(ParseInt(p, "tcpSpeedWindowMs", ReadAxesLiveTelemetry.DefaultTcpSpeedWindowMs),
            50, 60_000);
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        if (!_collectionEnded)
            BeginCollection();
    }

    protected override void OnDisappearing()
    {
        StopTimer();
        base.OnDisappearing();
    }

    private static int ParseInt(IReadOnlyDictionary<string, string>? p, string key, int def)
    {
        if (p is null || !p.TryGetValue(key, out var s) ||
            !int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v))
            return def;
        return v;
    }

    private void StartTimer()
    {
        if (_collectionEnded)
            return;
        StopTimer();
        _timer = Dispatcher.CreateTimer();
        _timer.Interval = TimeSpan.FromMilliseconds(_uiRefreshIntervalMs);
        _timer.Tick += (_, _) => RefreshData();
        _timer.Start();
    }

    private void StopTimer()
    {
        if (_timer is null)
            return;
        _timer.Stop();
        _timer = null;
    }

    private void RefreshData() => SyncTrailFromNative();

    private void SyncTrailFromNative()
    {
        try
        {
            SyncTrailFromNativeCore();
        }
        catch (Exception ex)
        {
            StudioDiagnostics.Error(ex, "ReadAxes", "SyncTrailFromNative 异常",
                new { _nodeId, _nativeTrailCursor });
            StatusLabel.Text = "轨迹同步异常（见 app 日志 ReadAxes）";
        }
    }

    private void SyncTrailFromNativeCore()
    {
        ReadParamsFromNode(out _, out var includeVelocity, out var refreshMs, out var maxTrailPoses,
            out var tcpSpeedWindowMs);

        var connected = NativeRuntimeAxes.IsConnected;

        var json = NativeReadAxesHistory.Sync(_nodeId, _nativeTrailCursor);
        if (!ReadAxesHistorySync.TryParse(json, out var sync))
        {
            StudioDiagnostics.LogReadAxesSync(_nodeId, _nativeTrailCursor, json?.Length, null, null,
                "TryParse failed");
            StatusLabel.Text = "轨迹同步失败（Native 缓冲）";
            return;
        }

        var prevCursor = _nativeTrailCursor;
        _nativeTrailCursor = sync.AckTotal > 0 ? sync.AckTotal : sync.Total;
        var node = _ctx.FindNode(_nodeId);
        var posesForUi = sync.NewPoses;
        if (node is not null && TcpOffsetKinematics4.IsTcpTrailSpace(node.Params)
            && TcpOffsetKinematics4.TryFromDocument(_ctx.Document, out var kin))
            posesForUi = ReadAxesTrailTransform.MapPoses(sync.NewPoses, kin);

        if (posesForUi.Count > 0 || !string.IsNullOrWhiteSpace(sync.LatestAxesJson))
            _ctx.LiveAxisTelemetry.AppendTrailPoses(_nodeId, posesForUi, sync.LatestAxesJson, includeVelocity,
                maxTrailPoses);

        var periodMs = sync.SamplePeriodMs > 0 ? sync.SamplePeriodMs : refreshMs;
        if (periodMs < 1)
            periodMs = 1;
        var sampleDtSec = periodMs / 1000.0;
        if (TcpOffsetKinematics4.TryFromDocument(_ctx.Document, out var tcpKin))
        {
            if (sync.NewPoses.Count > 0)
                _ctx.LiveAxisTelemetry.AdvanceTcpSpeedFromJoints(_nodeId, sync.NewPoses, tcpKin, sampleDtSec,
                    tcpSpeedWindowMs);
            else if (!string.IsNullOrWhiteSpace(sync.LatestAxesJson))
                _ctx.LiveAxisTelemetry.AdvanceTcpSpeedFromAxesJson(_nodeId, sync.LatestAxesJson, tcpKin, sampleDtSec,
                    tcpSpeedWindowMs);
        }

        var tcpSpeedText = BuildTcpSpeedLabel(tcpSpeedWindowMs, periodMs);
        if (MainThread.IsMainThread)
            TcpSpeedLabel.Text = tcpSpeedText;
        else
            MainThread.BeginInvokeOnMainThread(() => TcpSpeedLabel.Text = tcpSpeedText);

        _ctx.LiveAxisTelemetry.TryGetTargetTrail(_nodeId, out var uiTrail);
        StudioDiagnostics.LogReadAxesSync(_nodeId, prevCursor, json?.Length, sync, uiTrail?.Count);

        InvalidateTarget();

        var trailN = sync.Total;
        var windowN = sync.TrailWindow;
        var windowHint = windowN > 0 && windowN < trailN ? $"（窗 {windowN}）" : "";
        var connHint = connected ? "" : "  ·  板卡未连接（仍显示已缓冲轨迹）";
        if (_ctx.LiveAxisTelemetry.TryGetTargetPose(_nodeId, out var pose))
        {
            var units = MotionUnitContext.Default;
            if (MotionAppConfigLoader.ResolveConfigPath() is { } cfgPath)
                MotionDisplayUnits.TryLoadFromConfigFile(cfgPath, out units);
            else
                units = new MotionUnitContext(4, FlowGlobals.ParseRotAxis(_ctx.Document.Globals));
            var rot = units.RotAxis;
            var prefix = _collectionEnded ? "最后" : "采集中";
            string F(double v, int axis) =>
                MotionDisplayUnits.FormatPosition((float)v, axis, units, 4);
            StatusLabel.Text =
                $"{prefix} {DateTime.Now:HH:mm:ss.fff}  ·  轨迹 {trailN} 点{windowHint}  ·  " +
                $"轴0={F(pose.X, 0)} 轴1={F(pose.Y, 1)} 轴2={F(pose.Z, 2)} 轴{rot}(R)={F(pose.RDeg, rot)}{connHint}";
        }
        else
        {
            var prefix = _collectionEnded ? "最后更新" : "采集中";
            StatusLabel.Text =
                $"{prefix} {DateTime.Now:HH:mm:ss.fff}  ·  轨迹 {trailN} 点（等待 Native 采样…）{connHint}";
        }
    }

    private void OnHide(object? sender, EventArgs e) => StudioWindows.ClosePage(this);
}