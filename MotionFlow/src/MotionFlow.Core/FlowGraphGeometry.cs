namespace MotionFlow.Core;

public static class FlowGraphGeometry
{
    public const double NodeWidth = 168;
    public const double NodeHeader = 28;
    public const double PortRowHeight = 22;
    public const double PortHitRadius = 12;

    public static double NodeHeight(string operatorType)
    {
        var ports = OperatorPorts.For(operatorType);
        var rows = Math.Max(ports.Count(p => p.Direction == PortDirection.Input),
            ports.Count(p => p.Direction == PortDirection.Output));
        return NodeHeader + Math.Max(1, rows) * PortRowHeight + 8;
    }

    public static PointF PortCenter(FlowNode node, OperatorPortDef port, double height)
    {
        var inputs = OperatorPorts.For(node.Type).Where(p => p.Direction == PortDirection.Input).ToList();
        var outputs = OperatorPorts.For(node.Type).Where(p => p.Direction == PortDirection.Output).ToList();
        var list = port.Direction == PortDirection.Input ? inputs : outputs;
        var index = list.FindIndex(p => p.Name == port.Name);
        if (index < 0)
            index = 0;
        var y = node.Y + NodeHeader + index * PortRowHeight + PortRowHeight * 0.5;
        var x = port.Direction == PortDirection.Input
            ? node.X
            : node.X + NodeWidth;
        return new PointF((float)x, (float)y);
    }
}

public readonly struct PointF(float x, float y)
{
    public float X { get; } = x;
    public float Y { get; } = y;
}