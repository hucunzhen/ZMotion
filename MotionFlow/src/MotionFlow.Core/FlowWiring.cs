namespace MotionFlow.Core;

/// <summary>数据连线与节点参数关系（与 Native ApplyDataInputs 一致）。</summary>
public static class FlowWiring
{
    public static bool IsDataEdge(FlowEdge edge)
        => string.Equals(edge.Kind, "data", StringComparison.OrdinalIgnoreCase);

    public static string TargetParamName(FlowEdge edge)
        => string.IsNullOrEmpty(edge.ToPort) ? "pointsJson" : edge.ToPort;

    public static string SourcePortName(FlowEdge edge)
        => string.IsNullOrEmpty(edge.FromPort) ? "pointsJson" : edge.FromPort;

    public static IEnumerable<FlowEdge> DataEdgesInto(FlowDocument doc, string nodeId)
        => doc.Edges.Where(e => e.To == nodeId && IsDataEdge(e));

    public static HashSet<string> WiredInputParamNames(FlowDocument doc, string nodeId)
        => DataEdgesInto(doc, nodeId).Select(TargetParamName).ToHashSet(StringComparer.OrdinalIgnoreCase);

    public static bool IsParamWired(FlowDocument doc, string nodeId, string paramName)
        => WiredInputParamNames(doc, nodeId).Contains(paramName);

    /// <summary>保存/下发：去掉由数据线接入的参数，只保留本地配置。</summary>
    public static FlowDocument ForPersistence(FlowDocument source)
    {
        var json = source.ToJsonInternal(indented: false, stripWiredParams: false);
        var doc = FlowDocument.FromJson(json);
        foreach (var node in doc.Nodes)
        {
            foreach (var port in WiredInputParamNames(doc, node.Id))
                node.Params.Remove(port);
        }
        return doc;
    }
}