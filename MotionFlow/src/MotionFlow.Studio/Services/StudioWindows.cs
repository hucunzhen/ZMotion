using MotionFlow.Core;
using MotionFlow.Studio.Pages;

namespace MotionFlow.Studio.Services;

/// <summary>独立非模态窗口：每个算子节点最多一个窗口；打开时置前。</summary>
public static class StudioWindows
{
    private static readonly Dictionary<string, Window> WindowByNodeId = new(StringComparer.Ordinal);
    private static int _cascade;

    public static void OpenOperatorConfig(FlowEditorContext ctx, string nodeId, OperatorDef? def)
    {
        var node = ctx.FindNode(nodeId);
        var title = def?.DisplayName ?? node?.Type ?? nodeId;
        OpenForNode(
            nodeId,
            () => new OperatorConfigPage(ctx, nodeId, def),
            $"算子配置 — {title}",
            480,
            580);
    }

    public static void OpenEdgeData(FlowEditorContext ctx, FlowEdge edge)
    {
        var wireKey = "wire:" + FlowEdgeRunData.EdgeKey(edge);
        if (WindowByNodeId.TryGetValue(wireKey, out var existing) && existing.Page is EdgeDataPage edgePage)
        {
            BringToFront(existing);
            _ = LoadEdgePayloadAsync(ctx, edge, edgePage);
            return;
        }

        OpenForNode(
            wireKey,
            () => new EdgeDataPage(ctx, edge, null),
            "连线数据",
            560,
            520);
        if (WindowByNodeId.TryGetValue(wireKey, out var opened) && opened.Page is EdgeDataPage page)
            _ = LoadEdgePayloadAsync(ctx, edge, page);
    }

    private static async Task LoadEdgePayloadAsync(FlowEditorContext ctx, FlowEdge edge, EdgeDataPage page)
    {
        var (payload, points) = await Task.Run(() =>
        {
            var ps = ctx.ResolvePointSeriesForEdge(edge);
            return (ctx.ResolveRunDataForEdge(edge), ps);
        }).ConfigureAwait(false);
        await MainThread.InvokeOnMainThreadAsync(() => page.SetPayload(payload, points));
    }

    public static void OpenPortData(FlowEditorContext ctx, string nodeId, string portName)
    {
        var key = $"port:{nodeId}:{portName}";
        if (WindowByNodeId.TryGetValue(key, out var existing) && existing.Page is PortDataPage portPage)
        {
            BringToFront(existing);
            _ = LoadPortPayloadAsync(ctx, nodeId, portName, portPage.SetPayload);
            return;
        }

        OpenForNode(
            key,
            () => new PortDataPage(ctx, nodeId, portName, null),
            "端口数据",
            560,
            520);
        if (WindowByNodeId.TryGetValue(key, out var opened) && opened.Page is PortDataPage page)
            _ = LoadPortPayloadAsync(ctx, nodeId, portName, page.SetPayload);
    }

    private static async Task LoadPortPayloadAsync(FlowEditorContext ctx, string nodeId, string portName,
        Action<string?> apply)
    {
        var payload = await Task.Run(() => ctx.ResolveRunDataForPort(nodeId, portName)).ConfigureAwait(false);
        await MainThread.InvokeOnMainThreadAsync(() => apply(payload));
    }

    private const string ControllerConsoleKey = "controller-console";

    /// <summary>控制器直接操作面板（单例窗口）。</summary>
    public static void OpenControllerConsole()
    {
        OpenForNode(
            ControllerConsoleKey,
            () => new ControllerConsolePage(),
            "控制器 — 直接操作",
            520,
            760);
    }

    private static string ReadAxesLiveKey(string nodeId) => "readaxes-live:" + nodeId;

    /// <summary>流程运行到 ReadAxes 时打开（或置前）只读采集窗。</summary>
    public static void OpenReadAxesLive(FlowEditorContext ctx, string nodeId)
    {
        var key = ReadAxesLiveKey(nodeId);
        if (WindowByNodeId.TryGetValue(key, out var existing) && existing.Page is ContentPage { Content: ReadAxesLivePage live })
        {
            live.BeginCollection();
            BringToFront(existing);
            return;
        }

        OpenForNode(
            key,
            () => {
                var view = new ReadAxesLivePage(ctx, nodeId);
                var page = new ContentPage { Content = view };
                page.Appearing += (_, _) => view.BeginCollection();
                page.Disappearing += (_, _) => view.MarkCollectionEnded();
                return page;
            },
            "轴状态采集",
            760,
            640);
    }

    public static void NotifyReadAxesLiveCompleted(string nodeId)
    {
        var key = ReadAxesLiveKey(nodeId);
        if (WindowByNodeId.TryGetValue(key, out var w) && w.Page is ContentPage { Content: ReadAxesLivePage page })
            page.MarkCollectionEnded();
    }

    /// <summary>整条流程结束时关闭所有轴采集窗的刷新（步骤结束回调的兜底）。</summary>
    public static void NotifyAllReadAxesLiveCompleted()
    {
        const string prefix = "readaxes-live:";
        foreach (var key in WindowByNodeId.Keys.ToList())
        {
            if (!key.StartsWith(prefix, StringComparison.Ordinal))
                continue;
            if (WindowByNodeId.TryGetValue(key, out var w) && w.Page is ContentPage { Content: ReadAxesLivePage page })
                page.MarkCollectionEnded();
        }
    }

    public static void ClosePage(Page page)
    {
        if (page.Window is not { } window)
            return;
        Application.Current?.CloseWindow(window);
    }

    private static void OpenForNode(string nodeId, Func<Page> createPage, string title, double width, double height)
    {
        if (WindowByNodeId.TryGetValue(nodeId, out var existing))
        {
            if (existing.Page is null || existing.Handler is null)
                WindowByNodeId.Remove(nodeId);
            else
            {
                BringToFront(existing);
                return;
            }
        }

        var page = createPage();
        var window = CreateWindow(page, title, width, height);
        WindowByNodeId[nodeId] = window;
        window.Destroying += (_, _) => WindowByNodeId.Remove(nodeId);
        Application.Current?.OpenWindow(window);
        RequestBringToFrontWhenReady(window);
    }

    private static Window CreateWindow(Page page, string title, double width, double height)
    {
        var offset = _cascade % 8;
        _cascade++;
        return new Window(page)
        {
            Title = title,
            Width = width,
            Height = height,
            MinimumWidth = 380,
            MinimumHeight = 320,
            X = 100 + offset * 28,
            Y = 80 + offset * 28
        };
    }

    /// <summary>新建窗口 Handler 可能尚未就绪，需在创建后与 HandlerChanged 时置前。</summary>
    private static void RequestBringToFrontWhenReady(Window window)
    {
        BringToFront(window);
        EventHandler? handler = null;
        handler = (_, _) =>
        {
            if (window.Handler is null)
                return;
            BringToFront(window);
            window.HandlerChanged -= handler!;
        };
        window.HandlerChanged += handler;
        MainThread.BeginInvokeOnMainThread(async () =>
        {
            await Task.Delay(80);
            BringToFront(window);
        });
    }

    private static void BringToFront(Window window)
    {
#if WINDOWS
        if (window.Handler?.PlatformView is Microsoft.UI.Xaml.Window native)
            native.Activate();
#endif
    }
}