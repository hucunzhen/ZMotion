using MotionFlow.Core;

namespace MotionFlow.Studio.Services;

public sealed class FlowEditorContext
{
    public FlowDocument Document { get; set; } = FlowDocument.CreateDefaultMotionChain();
    public IReadOnlyList<OperatorDef> Catalog { get; set; } = OperatorCatalog.Fallback();
    public Action? InvalidateGraph { get; set; }
    public Action<string>? AppendLog { get; set; }

    public FlowNode? FindNode(string id)
        => Document.Nodes.FirstOrDefault(n => n.Id == id);

    public OperatorDef? FindOperator(string type)
        => Catalog.FirstOrDefault(c => c.Type == type);

    public Dictionary<string, string> LastRunEdgeData { get; set; } = [];
    public Dictionary<string, FlowWireSnapshot> LastRunWireSnapshots { get; set; } = [];
    public Dictionary<string, Dictionary<string, string>> LastRunNodePortOutputs { get; set; } = [];
    public FlowPointSeriesStore PointSeries { get; } = new();

    public ReadAxesLiveTelemetry LiveAxisTelemetry { get; } = new();

    public double[][]? ResolvePointSeriesForEdge(FlowEdge edge)
    {
        var key = FlowEdgeRunData.EdgeKey(edge);
        if (LastRunWireSnapshots.TryGetValue(key, out var snap) && !string.IsNullOrEmpty(snap.PointRef)
            && PointSeries.TryGet(snap.PointRef, out var rows))
            return rows;

        var port = FlowWiring.SourcePortName(edge);
        var refId = FlowPointSeriesStore.RefKey(edge.From, port);
        if (PointSeries.TryGet(refId, out rows))
            return rows;

        return null;
    }

    public double[][]? ResolvePointSeriesForPort(string nodeId, string portName)
    {
        var refId = FlowPointSeriesStore.RefKey(nodeId, portName);
        if (PointSeries.TryGet(refId, out var rows))
            return rows;
        return null;
    }

    public string? ResolveRunDataForEdge(FlowEdge edge)
    {
        var points = ResolvePointSeriesForEdge(edge);
        if (points is not null)
            return null;

        var key = FlowEdgeRunData.EdgeKey(edge);
        if (LastRunEdgeData.TryGetValue(key, out var wired) && !string.IsNullOrWhiteSpace(wired)
            && !wired.StartsWith("{pointRef:", StringComparison.Ordinal))
            return wired;
        var port = FlowWiring.SourcePortName(edge);
        var fromNode = FlowRunNodePortOutputs.ResolvePort(LastRunNodePortOutputs, edge.From, port);
        if (!string.IsNullOrWhiteSpace(fromNode) && !fromNode.StartsWith('{'))
            return fromNode;
        return TrajPointsPreview.TryGenerate(FindNode(edge.From), port);
    }

    public string? ResolveRunDataForPort(string nodeId, string portName)
    {
        if (ResolvePointSeriesForPort(nodeId, portName) is not null)
            return null;

        var fromRun = FlowRunNodePortOutputs.ResolvePort(LastRunNodePortOutputs, nodeId, portName);
        if (!string.IsNullOrWhiteSpace(fromRun))
            return fromRun;
        return TrajPointsPreview.TryGenerate(FindNode(nodeId), portName);
    }

    public string? ResolveRunDataPreviewForEdge(FlowEdge edge)
    {
        var points = ResolvePointSeriesForEdge(edge);
        if (points is not null)
            return PointSeriesFormatting.Describe(points);

        var key = FlowEdgeRunData.EdgeKey(edge);
        if (LastRunEdgeData.TryGetValue(key, out var wired) && !string.IsNullOrWhiteSpace(wired))
            return wired;
        var port = FlowWiring.SourcePortName(edge);
        var fromNode = FlowRunNodePortOutputs.ResolvePort(LastRunNodePortOutputs, edge.From, port);
        if (!string.IsNullOrWhiteSpace(fromNode))
            return fromNode;
        return TrajPointsPreview.TryDescribe(FindNode(edge.From), port)
               ?? TrajPointsPreview.TryGenerate(FindNode(edge.From), port);
    }

    public string? ResolveRunDataPreviewForPort(string nodeId, string portName)
    {
        var points = ResolvePointSeriesForPort(nodeId, portName);
        if (points is not null)
            return PointSeriesFormatting.Describe(points);

        var fromRun = FlowRunNodePortOutputs.ResolvePort(LastRunNodePortOutputs, nodeId, portName);
        if (!string.IsNullOrWhiteSpace(fromRun))
            return fromRun;
        return TrajPointsPreview.TryDescribe(FindNode(nodeId), portName)
               ?? TrajPointsPreview.TryGenerate(FindNode(nodeId), portName);
    }
}