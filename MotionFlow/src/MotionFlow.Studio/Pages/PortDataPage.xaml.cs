using MotionFlow.Core;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Pages;

public partial class PortDataPage : ContentPage
{
    private string? _fullPayload;
    private int _loadVersion;

    public PortDataPage(FlowEditorContext ctx, string nodeId, string portName, string? payload)
    {
        InitializeComponent();
        var node = ctx.FindNode(nodeId);
        var name = ctx.FindOperator(node?.Type ?? "")?.DisplayName ?? node?.Type ?? nodeId;
        var portDef = node is not null
            ? OperatorPorts.For(node.Type).FirstOrDefault(p => p.Name == portName)
            : null;
        var portTitle = portDef?.DisplayName ?? portName;
        TitleLabel.Text = $"{name} · {portTitle}";
        MetaLabel.Text = $"数据出端口 {portName}  ·  节点 id={nodeId}\n运行成功后此处为本次输出快照。";
        if (payload is not null)
            _ = LoadPayloadAsync(payload);
        else
            DataEditor.Text = "正在加载数据…";
    }

    public void SetPayload(string? payload) => _ = LoadPayloadAsync(payload);

    private async Task LoadPayloadAsync(string? payload)
    {
        var version = ++_loadVersion;
        _fullPayload = payload;
        DataEditor.Text = "正在加载数据…";
        var text = await Task.Run(() => RunDataFormatting.FormatForEdgeDataView(payload)).ConfigureAwait(false);
        if (version != _loadVersion)
            return;
        await MainThread.InvokeOnMainThreadAsync(() => DataEditor.Text = text);
    }

    private void OnClose(object? sender, EventArgs e) => StudioWindows.ClosePage(this);
}