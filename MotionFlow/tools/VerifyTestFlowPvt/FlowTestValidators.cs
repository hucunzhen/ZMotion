using MotionFlow.Core;

/// <summary>无需真机即可失败的流程语义检查（补 E2E 测不出的配置错误）。</summary>
static class FlowTestValidators
{
    /// <summary>Arc3Point→TcpSpeed 时 inputMode 必须为 joint。</summary>
    public static bool TryValidate(FlowDocument doc, out string error)
    {
        error = "";
        var tcpNode = doc.Nodes.FirstOrDefault(n => n.Type == "Traj.TcpSpeed4Axis");
        if (tcpNode is null)
            return true;

        var mode = tcpNode.Params.GetValueOrDefault("inputMode", "joint") ?? "joint";
        if (!mode.Equals("tcp", StringComparison.OrdinalIgnoreCase))
            return true;

        if (!UpstreamIncludesArc3Point(doc, tcpNode.Id))
            return true;

        error =
            "Traj.Arc3Point 输出的路点是枢轴(mm)，但 Traj.TcpSpeed4Axis 为 inputMode=tcp（会把枢轴当刀尖 XYZ 逆解）。" +
            "PVT 规划/实测刀尖速度会远低于 dispatch.speed（曾出现 ≈0.05 mm/s @ vCmd=10）。" +
            "请改为 inputMode=joint，或改为在刀尖空间定义三点圆弧。";
        return false;
    }

    private static bool UpstreamIncludesArc3Point(FlowDocument doc, string tcpNodeId)
    {
        var arcIds = doc.Nodes.Where(n => n.Type == "Traj.Arc3Point").Select(n => n.Id).ToHashSet();
        if (arcIds.Count == 0)
            return false;

        var seen = new HashSet<string> { tcpNodeId };
        var q = new Queue<string>();
        q.Enqueue(tcpNodeId);
        while (q.Count > 0)
        {
            var id = q.Dequeue();
            if (arcIds.Contains(id))
                return true;
            foreach (var e in doc.Edges)
            {
                if (!e.To.Equals(id, StringComparison.OrdinalIgnoreCase))
                    continue;
                if (seen.Add(e.From))
                    q.Enqueue(e.From);
            }
        }

        return false;
    }
}