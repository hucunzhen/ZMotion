using Microsoft.Maui.Controls;
using Microsoft.UI.Xaml.Input;
using MotionFlow.Core;
using MotionFlow.Studio.Graph;
using MotionFlow.Studio.Services;
using GfxPoint = Microsoft.Maui.Graphics.PointF;

namespace MotionFlow.Studio.Controls;

public partial class FlowGraphView : ContentView
{
    private readonly FlowGraphEditor _editor = new();
    private readonly FlowGraphDrawable _drawable = new();
    private FlowEditorContext? _ctx;
    private Action? _liveTelemetryHandler;
    private OperatorDef? _catalogSelection;
    private DateTime _lastTap = DateTime.MinValue;
    private GfxPoint _lastTapPos;
    private bool _pointerDown;
    private GfxPoint _pressWorld;
    private bool _suppressEdgeOpen;
    private string? _openConfigAfterReleaseNodeId;
    private DateTime _lastLiveGraphInvalidate = DateTime.MinValue;
    private DateTime _lastEdgeContextMenuUtc = DateTime.MinValue;
    private bool _rightPanActive;
    private GfxPoint _lastPanScreen;
    private bool _rightPanMoved;
#if WINDOWS
    private bool _winWheelHooked;
#endif

    public event Action<string>? RequestOpenConfig;
    public event Action<FlowEdge>? RequestOpenEdgeData;

    public FlowGraphView()
    {
        InitializeComponent();
        _drawable.Editor = _editor;
        GraphCanvas.Drawable = _drawable;
        _editor.Invalidated += () => GraphCanvas.Invalidate();

        var pointer = new PointerGestureRecognizer();
        pointer.PointerPressed += OnPointerPressed;
        pointer.PointerMoved += OnPointerMoved;
        pointer.PointerReleased += OnPointerReleased;
        pointer.PointerExited += OnPointerExited;
        GraphCanvas.GestureRecognizers.Add(pointer);

        var rightTap = new TapGestureRecognizer { Buttons = ButtonsMask.Secondary };
        rightTap.Tapped += OnRightTapped;
        GraphCanvas.GestureRecognizers.Add(rightTap);

        var drop = new DropGestureRecognizer();
        drop.DragOver += OnGraphDragOver;
        drop.Drop += OnGraphDrop;
        GraphCanvas.GestureRecognizers.Add(drop);
        GraphCanvas.HandlerChanged += OnGraphCanvasHandlerChanged;
    }

#if WINDOWS
    private void OnGraphCanvasHandlerChanged(object? sender, EventArgs e)
    {
        if (_winWheelHooked)
            return;
        if (GraphCanvas.Handler?.PlatformView is not Microsoft.UI.Xaml.UIElement el)
            return;
        el.PointerWheelChanged += OnWinPointerWheelChanged;
        _winWheelHooked = true;
    }

    private void OnWinPointerWheelChanged(object sender, Microsoft.UI.Xaml.Input.PointerRoutedEventArgs e)
    {
        var el = (Microsoft.UI.Xaml.UIElement)sender;
        var pt = e.GetCurrentPoint(el);
        ApplyWheelZoom(pt.Properties.MouseWheelDelta, new Point(pt.Position.X, pt.Position.Y));
        e.Handled = true;
    }
#endif

    public void Bind(FlowEditorContext context, Func<OperatorDef?> getCatalogSelection)
    {
        _ctx = context;
        _editor.Document = context.Document;
        _editor.CatalogLookup = context.FindOperator;
        _editor.LiveLegendLines = id => context.LiveAxisTelemetry.GetLegendLines(id);
        _getCatalog = getCatalogSelection;
        if (_liveTelemetryHandler is not null)
            context.LiveAxisTelemetry.Changed -= _liveTelemetryHandler;
        _liveTelemetryHandler = () => MainThread.BeginInvokeOnMainThread(InvalidateGraphThrottled);
        context.LiveAxisTelemetry.Changed += _liveTelemetryHandler;
        context.InvalidateGraph = () => MainThread.BeginInvokeOnMainThread(() =>
        {
            GraphCanvas.Invalidate();
            _editor.CatalogLookup = context.FindOperator;
            _editor.LiveLegendLines = id => context.LiveAxisTelemetry.GetLegendLines(id);
        });
    }

    private Func<OperatorDef?>? _getCatalog;

    private GfxPoint ScreenWithScroll(Point pos)
        => new((float)(pos.X + GraphScroll.ScrollX), (float)(pos.Y + GraphScroll.ScrollY));

    private GfxPoint ToWorld(Point pos)
    {
        var s = ScreenWithScroll(pos);
        var z = Math.Max(_editor.ViewZoom, 0.05f);
        return new GfxPoint((s.X - _editor.ViewPanX) / z, (s.Y - _editor.ViewPanY) / z);
    }

    private void ApplyWheelZoom(int wheelDelta, Point posOnCanvas)
    {
        if (wheelDelta == 0)
            return;
        var s = ScreenWithScroll(posOnCanvas);
        var z0 = Math.Max(_editor.ViewZoom, 0.05f);
        var wx = (s.X - _editor.ViewPanX) / z0;
        var wy = (s.Y - _editor.ViewPanY) / z0;
        var factor = wheelDelta > 0 ? 1.12f : 1f / 1.12f;
        var z1 = Math.Clamp(z0 * factor, 0.25f, 4f);
        _editor.ViewZoom = z1;
        _editor.ViewPanX = s.X - wx * z1;
        _editor.ViewPanY = s.Y - wy * z1;
        GraphCanvas.Invalidate();
    }

    private GfxPoint ToWorld(TappedEventArgs e)
    {
        var pos = e.GetPosition(GraphCanvas) ?? new Point(0, 0);
        return ToWorld(pos);
    }

    private GfxPoint ToWorld(PointerEventArgs e)
    {
        var pos = e.GetPosition(GraphCanvas) ?? new Point(0, 0);
        return ToWorld(pos);
    }

    private static bool IsSecondaryPointer(PointerEventArgs e)
    {
        if (e.PlatformArgs?.PointerRoutedEventArgs is PointerRoutedEventArgs pra)
            return pra.GetCurrentPoint(null).Properties.IsRightButtonPressed;
        return false;
    }

    private void OnPointerPressed(object? sender, PointerEventArgs e)
    {
        if (IsSecondaryPointer(e))
        {
            _pointerDown = false;
            _rightPanActive = true;
            _rightPanMoved = false;
            _lastPanScreen = ScreenWithScroll(e.GetPosition(GraphCanvas) ?? new Point(0, 0));
            _suppressEdgeOpen = true;
            _openConfigAfterReleaseNodeId = null;
            _editor.CancelLinkDrag();
            return;
        }

        _pointerDown = true;
        _rightPanActive = false;
        var world = ToWorld(e);
        _pressWorld = world;
        _suppressEdgeOpen = false;

        var now = DateTime.UtcNow;
        var isDouble = (now - _lastTap).TotalMilliseconds < 350
                       && Math.Abs(world.X - _lastTapPos.X) < 8
                       && Math.Abs(world.Y - _lastTapPos.Y) < 8;
        _lastTap = now;
        _lastTapPos = world;

        _editor.OnPointerDown(world, isRightButton: false, isDouble);
        // 勿在 PointerPressed 时开窗：WinUI 会把同一次双击的 MouseUp 送到新窗体，误触「完成」导致一闪即关
        if (isDouble && _editor.SelectedNodeId is not null)
        {
            _openConfigAfterReleaseNodeId = _editor.SelectedNodeId;
            _suppressEdgeOpen = true;
        }
    }

    private void OnPointerMoved(object? sender, PointerEventArgs e)
    {
        if (_rightPanActive)
        {
            var screen = ScreenWithScroll(e.GetPosition(GraphCanvas) ?? new Point(0, 0));
            var dx = screen.X - _lastPanScreen.X;
            var dy = screen.Y - _lastPanScreen.Y;
            _lastPanScreen = screen;
            if (Math.Abs(dx) > 0.5f || Math.Abs(dy) > 0.5f)
            {
                _rightPanMoved = true;
                _editor.ViewPanX += dx;
                _editor.ViewPanY += dy;
                GraphCanvas.Invalidate();
            }

            return;
        }

        var world = ToWorld(e);
        if (!_pointerDown)
        {
            UpdateHoverTooltip(world);
            return;
        }
        _editor.OnPointerMove(world);
        if (Math.Abs(world.X - _pressWorld.X) > 6 || Math.Abs(world.Y - _pressWorld.Y) > 6)
            _suppressEdgeOpen = true;
    }

    private void UpdateHoverTooltip(GfxPoint world)
    {
        if (_ctx is not null && _editor.HitTestEdge(world, out var edge) && edge is not null
            && !OperatorPorts.IsExecEdge(edge))
        {
            var key = FlowEdgeRunData.EdgeKey(edge);
            if (_ctx.LastRunEdgeData.TryGetValue(key, out var val) && !string.IsNullOrWhiteSpace(val))
            {
                var preview = val.Length > 120 ? val[..120] + "…" : val;
                ToolTipProperties.SetText(GraphCanvas, "点击查看数据\n" + preview);
                return;
            }

            ToolTipProperties.SetText(GraphCanvas, "数据连线（运行后可点击查看数据）");
            return;
        }

        if (_ctx is null || !_editor.HitTestNode(world, out var nodeId) || nodeId is null)
        {
            ToolTipProperties.SetText(GraphCanvas, null);
            return;
        }

        var node = _ctx.FindNode(nodeId);
        if (node is null)
        {
            ToolTipProperties.SetText(GraphCanvas, null);
            return;
        }

        var tip = _ctx.FindOperator(node.Type)?.TooltipText ?? node.Type;
        ToolTipProperties.SetText(GraphCanvas, tip);
    }

    private void OnPointerReleased(object? sender, PointerEventArgs e)
    {
        if (IsSecondaryPointer(e) || _rightPanActive)
        {
            if (_rightPanMoved)
                _lastEdgeContextMenuUtc = DateTime.UtcNow;
            _rightPanActive = false;
            _pointerDown = false;
            _openConfigAfterReleaseNodeId = null;
            return;
        }

        if (!_pointerDown)
            return;
        _pointerDown = false;
        var world = ToWorld(e);
        _editor.OnPointerUp(world);
        if (_openConfigAfterReleaseNodeId is { } configNodeId)
        {
            _openConfigAfterReleaseNodeId = null;
            var nodeId = configNodeId;
            MainThread.BeginInvokeOnMainThread(async () =>
            {
                await Task.Delay(16);
                RequestOpenConfig?.Invoke(nodeId);
            });
            return;
        }

        if ((DateTime.UtcNow - _lastEdgeContextMenuUtc).TotalMilliseconds < 600)
            return;
        TryOpenSelectedEdgeData(world);
        TryOpenDataOutputPort(world);
    }

    private void TryOpenDataOutputPort(GfxPoint releaseWorld)
    {
        if (_suppressEdgeOpen || _ctx is null)
            return;
        if (Math.Abs(releaseWorld.X - _pressWorld.X) > 8 || Math.Abs(releaseWorld.Y - _pressWorld.Y) > 8)
            return;
        if (_editor.SelectedEdge is not null)
            return;
        if (!_editor.TryHitDataOutputPort(releaseWorld, out var nodeId, out var portName))
            return;
        StudioWindows.OpenPortData(_ctx, nodeId!, portName!);
    }

    private void TryOpenSelectedEdgeData(GfxPoint releaseWorld)
    {
        if (_suppressEdgeOpen)
            return;
        if (Math.Abs(releaseWorld.X - _pressWorld.X) > 8 || Math.Abs(releaseWorld.Y - _pressWorld.Y) > 8)
            return;
        if (_editor.SelectedEdge is not { } edge)
            return;
        if (OperatorPorts.IsExecEdge(edge))
            return;
        RequestOpenEdgeData?.Invoke(edge);
    }

    private void OnPointerExited(object? sender, PointerEventArgs e)
    {
        if (_rightPanActive)
        {
            _rightPanActive = false;
            return;
        }

        if (!_pointerDown)
            return;
        _pointerDown = false;
        _openConfigAfterReleaseNodeId = null;
        _editor.CancelLinkDrag();
        _editor.OnPointerUp(ToWorld(e));
    }

    private async void OnRightTapped(object? sender, TappedEventArgs e)
    {
        if (_rightPanMoved)
            return;
        _lastEdgeContextMenuUtc = DateTime.UtcNow;
        _pointerDown = false;
        _rightPanActive = false;
        _suppressEdgeOpen = true;
        _openConfigAfterReleaseNodeId = null;
        _editor.CancelLinkDrag();

        var world = ToWorld(e);
        if (!_editor.HitTestEdge(world, out var edge) || edge is null)
            return;

        var isData = !OperatorPorts.IsExecEdge(edge);
        var host = Window?.Page ?? Application.Current?.Windows.FirstOrDefault()?.Page;
        if (host is null)
            return;
        var pick = isData
            ? await host.DisplayActionSheet("连线", "取消", "删除连线", "查看连线数据")
            : await host.DisplayActionSheet("连线", "取消", "删除连线");
        if (pick == "删除连线")
            _editor.TryDeleteEdge(edge);
        else if (pick == "查看连线数据")
            RequestOpenEdgeData?.Invoke(edge);
    }

    public void SetCatalogSelection(OperatorDef? def) => _catalogSelection = def;

    private void OnGraphDragOver(object? sender, DragEventArgs e)
    {
        if (e.Data.Properties.ContainsKey(OperatorDragDrop.OperatorTypeKey))
            e.AcceptedOperation = DataPackageOperation.Copy;
    }

    private void OnGraphDrop(object? sender, DropEventArgs e)
    {
        if (_ctx is null)
            return;
        if (!e.Data.Properties.TryGetValue(OperatorDragDrop.OperatorTypeKey, out var raw) ||
            raw is not string type)
            return;
        var def = _ctx.FindOperator(type);
        if (def is null)
            return;
        var pos = e.GetPosition(GraphCanvas) ?? new Point(0, 0);
        var world = ToWorld(pos);
        _editor.AddNode(def, Math.Max(0, world.X - 70), Math.Max(0, world.Y - 24));
        e.Handled = true;
    }

    private void OnAddFromCatalog(object? sender, EventArgs e)
    {
        var def = _catalogSelection ?? _getCatalog?.Invoke();
        if (def is null)
            return;
        _editor.AddNode(def, 120 + _editor.Document.Nodes.Count * 40, 120);
    }

    private void OnOpenConfig(object? sender, EventArgs e)
    {
        if (_editor.SelectedNodeId is not null)
            RequestOpenConfig?.Invoke(_editor.SelectedNodeId);
    }

    private void OnDeleteNode(object? sender, EventArgs e) => _editor.DeleteSelected();

    public FlowDocument Document => _editor.Document;

    public void RefreshCanvas() => GraphCanvas.Invalidate();

    private void InvalidateGraphThrottled()
    {
        var now = DateTime.UtcNow;
        if ((now - _lastLiveGraphInvalidate).TotalMilliseconds < 80)
            return;
        _lastLiveGraphInvalidate = now;
        GraphCanvas.Invalidate();
    }
}