using MotionFlow.Core;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Pages;

public partial class EdgeDataPage : ContentPage
{
    private string? _fullPayload;
    private int _loadVersion;

    public EdgeDataPage(FlowEditorContext ctx, FlowEdge edge, string? payload)
    {
        InitializeComponent();
        var from = ctx.FindNode(edge.From);
        var to = ctx.FindNode(edge.To);
        var fromName = ctx.FindOperator(from?.Type ?? "")?.DisplayName ?? from?.Type ?? edge.From;
        var toName = ctx.FindOperator(to?.Type ?? "")?.DisplayName ?? to?.Type ?? edge.To;
        TitleLabel.Text = $"{fromName}  →  {toName}";
        MetaLabel.Text =
            $"数据连线 · 出端口 {edge.FromPort} → 入端口 {edge.ToPort}\n上游节点 id={edge.From}  ·  下游 id={edge.To}";
        if (payload is not null)
            _ = LoadPayloadAsync(payload);
        else
            DataEditor.Text = "正在加载数据…";
    }

    public void SetPayload(string? payload, double[][]? pointSeries = null)
        => _ = LoadPayloadAsync(payload, pointSeries);

    private async Task LoadPayloadAsync(string? payload, double[][]? pointSeries = null)
    {
        var version = ++_loadVersion;
        _fullPayload = payload;
        CopyFullButton.IsVisible = pointSeries is not null || payload is { Length: > 4000 };
        DataEditor.Text = "正在加载数据…";
        var text = await Task.Run(() => pointSeries is not null
            ? PointSeriesFormatting.Describe(pointSeries)
            : RunDataFormatting.FormatForEdgeDataView(payload)).ConfigureAwait(false);
        if (version != _loadVersion)
            return;
        await MainThread.InvokeOnMainThreadAsync(() => DataEditor.Text = text);
    }

    private async void OnCopyFull(object? sender, EventArgs e)
    {
        if (string.IsNullOrEmpty(_fullPayload))
            return;
        await Clipboard.Default.SetTextAsync(_fullPayload);
        CopyFullButton.Text = "已复制";
        _ = Task.Run(async () =>
        {
            await Task.Delay(1500).ConfigureAwait(false);
            await MainThread.InvokeOnMainThreadAsync(() => CopyFullButton.Text = "复制完整 JSON");
        });
    }

    private void OnClose(object? sender, EventArgs e) => StudioWindows.ClosePage(this);
}