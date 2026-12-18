using System.Linq;
using Microsoft.Maui.Graphics;
using MotionFlow.Core;
using GfxPoint = Microsoft.Maui.Graphics.PointF;
using CorePoint = MotionFlow.Core.PointF;

namespace MotionFlow.Studio.Graph;

public sealed class FlowGraphEditor
{
    public FlowDocument Document { get; set; } = new();
    public string? SelectedNodeId { get; set; }
    public FlowEdge? SelectedEdge { get; set; }
    public (string nodeId, string portName)? LinkDragFrom { get; private set; }
    public GfxPoint LinkDragEnd { get; private set; }
    public string? DragNodeId { get; private set; }
    private GfxPoint _dragStartWorld;
    private double _nodeStartX, _nodeStartY;

    public event Action? Invalidated;

    /// <summary>由画布绑定，将节点类型解析为目录项（中文名与提示）。</summary>
    public Func<string, OperatorDef?>? CatalogLookup { get; set; }

    /// <summary>运行中 ReadAxes 节点下方实时轴读数（图例行）。</summary>
    public Func<string, IReadOnlyList<string>>? LiveLegendLines { get; set; }

    /// <summary>画布视图缩放（命中与绘制共用）。</summary>
    public float ViewZoom { get; set; } = 1f;

    /// <summary>视图平移（屏幕像素，先于缩放应用）。</summary>
    public float ViewPanX { get; set; }

    public float ViewPanY { get; set; }

    public void Invalidate() => Invalidated?.Invoke();

    public void Draw(ICanvas canvas, RectF _)
    {
        canvas.Antialias = true;
        canvas.SaveState();
        canvas.Translate(ViewPanX, ViewPanY);
        canvas.Scale(ViewZoom, ViewZoom);

        canvas.FillColor = Color.FromArgb("#E8ECF0");
        canvas.FillRectangle(0, 0, 2400, 1400);

        DrawGrid(canvas);

        foreach (var edge in Document.Edges)
            DrawEdge(canvas, edge);

        if (LinkDragFrom is { } drag)
        {
            var fromNode = Document.Nodes.FirstOrDefault(n => n.Id == drag.nodeId);
            if (fromNode is not null)
            {
                var port = OperatorPorts.For(fromNode.Type)
                    .FirstOrDefault(p => p.Name == drag.portName && p.Direction == PortDirection.Output);
                if (port is not null)
                {
                    var start = ToMaui(PortCenter(fromNode, port));
                    var end = LinkDragEnd;
                    canvas.StrokeColor = port.Kind == PortKind.Exec
                        ? Color.FromArgb("#2563EB")
                        : Color.FromArgb("#D97706");
                    canvas.StrokeSize = 2;
                    DrawBezier(canvas, start, end);
                }
            }
        }

        foreach (var node in Document.Nodes)
            DrawNode(canvas, node);

        canvas.RestoreState();
    }

    private static void DrawBezier(ICanvas canvas, GfxPoint a, GfxPoint b)
    {
        var dx = (float)(Math.Abs(b.X - a.X) * 0.5);
        var path = new PathF();
        path.MoveTo((float)a.X, (float)a.Y);
        path.CurveTo((float)a.X + dx, (float)a.Y, (float)b.X - dx, (float)b.Y, (float)b.X, (float)b.Y);
        canvas.DrawPath(path);
    }

    private static void DrawGrid(ICanvas canvas)
    {
        canvas.StrokeColor = Color.FromArgb("#D8DEE6");
        canvas.StrokeSize = 1;
        for (var x = 0; x < 2400; x += 40)
            canvas.DrawLine(x, 0, x, 1400);
        for (var y = 0; y < 1400; y += 40)
            canvas.DrawLine(0, y, 2400, y);
    }

    private void DrawEdge(ICanvas canvas, FlowEdge edge)
    {
        if (!TryGetEdgeEndpoints(edge, out var a, out var b))
            return;

        var isExec = OperatorPorts.IsExecEdge(edge);
        var isSelected = SelectedEdge is not null && EdgesMatch(SelectedEdge, edge);
        canvas.StrokeColor = isSelected
            ? Color.FromArgb("#DC2626")
            : isExec ? Color.FromArgb("#2563EB") : Color.FromArgb("#D97706");
        canvas.StrokeSize = isSelected ? 4f : isExec ? 2.5f : 2f;
        DrawBezier(canvas, a, b);
    }

    private bool TryGetEdgeEndpoints(FlowEdge edge, out GfxPoint a, out GfxPoint b)
    {
        a = default;
        b = default;
        var fromNode = Document.Nodes.FirstOrDefault(n => n.Id == edge.From);
        var toNode = Document.Nodes.FirstOrDefault(n => n.Id == edge.To);
        if (fromNode is null || toNode is null)
            return false;

        var fromPort = OperatorPorts.For(fromNode.Type)
            .FirstOrDefault(p => p.Name == (string.IsNullOrEmpty(edge.FromPort) ? "execOut" : edge.FromPort)
                                 && p.Direction == PortDirection.Output)
            ?? OperatorPorts.For(fromNode.Type).First(p => p.Direction == PortDirection.Output);
        var toPort = OperatorPorts.For(toNode.Type)
            .FirstOrDefault(p => p.Name == (string.IsNullOrEmpty(edge.ToPort) ? "execIn" : edge.ToPort)
                               && p.Direction == PortDirection.Input)
            ?? OperatorPorts.For(toNode.Type).First(p => p.Direction == PortDirection.Input);

        a = ToMaui(PortCenter(fromNode, fromPort));
        b = ToMaui(PortCenter(toNode, toPort));
        return true;
    }

    private int LiveLegendRowCount(FlowNode node)
    {
        if (!string.Equals(node.Type, "Motion.ReadAxes", StringComparison.Ordinal))
            return 0;
        return LiveLegendLines?.Invoke(node.Id).Count ?? 0;
    }

    private double GetNodeHeight(FlowNode node)
        => FlowGraphGeometry.NodeHeight(node.Type) + LiveLegendRowCount(node) * 12;

    private CorePoint PortCenter(FlowNode node, OperatorPortDef port)
    {
        var p = FlowGraphGeometry.PortCenter(node, port, GetNodeHeight(node));
        var inset = LiveLegendRowCount(node) * 12;
        return new CorePoint(p.X, p.Y + inset);
    }

    private void DrawNode(ICanvas canvas, FlowNode node)
    {
        var h = GetNodeHeight(node);
        var rect = new RectF((float)node.X, (float)node.Y, (float)FlowGraphGeometry.NodeWidth, (float)h);
        var selected = node.Id == SelectedNodeId;

        canvas.FillColor = selected ? Color.FromArgb("#DBEAFE") : Colors.White;
        canvas.FillRectangle(rect);
        canvas.StrokeColor = selected ? Color.FromArgb("#2563EB") : Color.FromArgb("#94A3B8");
        canvas.StrokeSize = selected ? 2 : 1;
        canvas.DrawRectangle(rect);

        canvas.FillColor = Color.FromArgb("#1E293B");
        canvas.FontSize = 12;
        var title = CatalogLookup?.Invoke(node.Type)?.DisplayName;
        if (string.IsNullOrWhiteSpace(title))
            title = node.Type;
        canvas.DrawString(title, rect.X + 8, rect.Y + 4, rect.Width - 16, (float)FlowGraphGeometry.NodeHeader,
            HorizontalAlignment.Left, VerticalAlignment.Center);

        if (string.Equals(node.Type, "Motion.ReadAxes", StringComparison.Ordinal))
        {
            var liveLines = LiveLegendLines?.Invoke(node.Id);
            if (liveLines is { Count: > 0 })
            {
                canvas.FontSize = 9;
                canvas.FillColor = Color.FromArgb("#0F766E");
                var y = (float)(rect.Y + FlowGraphGeometry.NodeHeader);
                foreach (var line in liveLines.Take(8))
                {
                    canvas.DrawString(line, rect.X + 8, y, rect.Width - 16, 11,
                        HorizontalAlignment.Left, VerticalAlignment.Top);
                    y += 11;
                }
            }
        }

        foreach (var port in OperatorPorts.For(node.Type))
        {
            var c = ToMaui(PortCenter(node, port));
            canvas.FillColor = port.Kind == PortKind.Exec ? Color.FromArgb("#2563EB") : Color.FromArgb("#D97706");
            canvas.FillCircle((float)c.X, (float)c.Y, 5);
            canvas.FillColor = Colors.White;
            canvas.FontSize = 10;
            var labelX = port.Direction == PortDirection.Input ? c.X + 8 : c.X - 8;
            var align = port.Direction == PortDirection.Input
                ? HorizontalAlignment.Left
                : HorizontalAlignment.Right;
            canvas.DrawString(port.DisplayName, (float)(labelX - 40), (float)(c.Y - 8), 80, 16f, align, VerticalAlignment.Center);
        }
    }

    public bool OnPointerDown(GfxPoint world, bool isRightButton, bool isDoubleTap)
    {
        if (isRightButton)
            return false;

        var portHit = HitTestPort(world, out var nodeId, out var portName, out var isOutput);
        if (portHit && isOutput)
        {
            LinkDragFrom = (nodeId!, portName!);
            LinkDragEnd = world;
            SelectedNodeId = nodeId;
            Invalidate();
            return true;
        }

        LinkDragFrom = null;

        if (HitTestEdge(world, out var hitEdge) && hitEdge is not null)
        {
            SelectedEdge = hitEdge;
            SelectedNodeId = null;
            DragNodeId = null;
            Invalidate();
            return true;
        }

        SelectedEdge = null;

        if (HitTestNode(world, out var nid))
        {
            SelectedNodeId = nid;
            if (isDoubleTap)
                return false;
            DragNodeId = nid;
            _dragStartWorld = world;
            var n = Document.Nodes.First(x => x.Id == nid);
            _nodeStartX = n.X;
            _nodeStartY = n.Y;
            Invalidate();
            return true;
        }

        SelectedNodeId = null;
        Invalidate();
        return false;
    }

    public void OnPointerMove(GfxPoint world)
    {
        if (LinkDragFrom is not null)
        {
            LinkDragEnd = world;
            Invalidate();
            return;
        }

        if (DragNodeId is null)
            return;
        var n = Document.Nodes.FirstOrDefault(x => x.Id == DragNodeId);
        if (n is null)
            return;
        n.X = _nodeStartX + (world.X - _dragStartWorld.X);
        n.Y = _nodeStartY + (world.Y - _dragStartWorld.Y);
        Invalidate();
    }

    public void OnPointerUp(GfxPoint world)
    {
        if (LinkDragFrom is { } drag)
        {
            if (HitTestPort(world, out var toNodeId, out var toPortName, out var isOutput) && !isOutput)
            {
                var fromNode = Document.Nodes.FirstOrDefault(n => n.Id == drag.nodeId);
                var toNode = Document.Nodes.FirstOrDefault(n => n.Id == toNodeId);
                if (fromNode is not null && toNode is not null && toNode.Id != fromNode.Id)
                    TryAddEdge(fromNode, drag.portName, toNode, toPortName!);
            }
            LinkDragFrom = null;
            Invalidate();
        }

        DragNodeId = null;
    }

    public void CancelLinkDrag()
    {
        LinkDragFrom = null;
        Invalidate();
    }

    private void TryAddEdge(FlowNode fromNode, string fromPortName, FlowNode toNode, string toPortName)
    {
        var outPort = OperatorPorts.For(fromNode.Type).FirstOrDefault(p => p.Name == fromPortName);
        var inPort = OperatorPorts.For(toNode.Type).FirstOrDefault(p => p.Name == toPortName);
        if (outPort is null || inPort is null || outPort.Kind != inPort.Kind)
            return;
        if (outPort.Direction != PortDirection.Output || inPort.Direction != PortDirection.Input)
            return;

        var kind = inPort.Kind == PortKind.Exec ? "exec" : "data";
        if (Document.Edges.Any(e =>
                e.From == fromNode.Id && e.To == toNode.Id &&
                e.FromPort == outPort.Name && e.ToPort == inPort.Name &&
                string.Equals(e.Kind, kind, StringComparison.OrdinalIgnoreCase)))
            return;

        if (inPort.Kind == PortKind.Data)
        {
            Document.Edges.RemoveAll(e =>
                e.To == toNode.Id && e.ToPort == inPort.Name &&
                string.Equals(e.Kind, "data", StringComparison.OrdinalIgnoreCase));
        }

        Document.Edges.Add(new FlowEdge
        {
            From = fromNode.Id,
            To = toNode.Id,
            FromPort = outPort.Name,
            ToPort = inPort.Name,
            Kind = kind
        });
        if (inPort.Kind == PortKind.Data)
            toNode.Params.Remove(inPort.Name);
    }

    public bool TryHitDataOutputPort(GfxPoint world, out string? nodeId, out string? portName)
    {
        const float hitRadius = 14f;
        foreach (var node in Document.Nodes)
        {
            var h = GetNodeHeight(node);
            foreach (var port in OperatorPorts.For(node.Type))
            {
                if (port.Direction != PortDirection.Output || port.Kind != PortKind.Data)
                    continue;
                var c = PortCenter(node, port);
                var dx = world.X - c.X;
                var dy = world.Y - c.Y;
                if (dx * dx + dy * dy <= hitRadius * hitRadius)
                {
                    nodeId = node.Id;
                    portName = port.Name;
                    return true;
                }
            }
        }

        nodeId = null;
        portName = null;
        return false;
    }

    public bool HitTestNode(GfxPoint world, out string? nodeId)
    {
        foreach (var node in Document.Nodes.OrderByDescending(n => n.Y))
        {
            var h = GetNodeHeight(node);
            if (world.X >= node.X && world.X <= node.X + FlowGraphGeometry.NodeWidth &&
                world.Y >= node.Y && world.Y <= node.Y + h)
            {
                nodeId = node.Id;
                return true;
            }
        }
        nodeId = null;
        return false;
    }

    private static bool EdgesMatch(FlowEdge a, FlowEdge b)
        => a.From == b.From && a.To == b.To && a.FromPort == b.FromPort && a.ToPort == b.ToPort
           && string.Equals(a.Kind, b.Kind, StringComparison.OrdinalIgnoreCase);

    public bool HitTestEdge(GfxPoint world, out FlowEdge? edge)
    {
        const float hit = 10f;
        foreach (var e in Document.Edges)
        {
            if (!TryGetEdgeEndpoints(e, out var a, out var b))
                continue;
            if (DistanceToBezier(world, a, b) <= hit)
            {
                edge = e;
                return true;
            }
        }
        edge = null;
        return false;
    }

    private static float DistanceToBezier(GfxPoint p, GfxPoint a, GfxPoint b)
    {
        var dx = (float)(Math.Abs(b.X - a.X) * 0.5);
        float min = float.MaxValue;
        float px = 0, py = 0, prevX = (float)a.X, prevY = (float)a.Y;
        for (var i = 1; i <= 24; i++)
        {
            var t = i / 24f;
            var u = 1f - t;
            px = u * u * u * (float)a.X + 3 * u * u * t * ((float)a.X + dx) + 3 * u * t * t * ((float)b.X - dx) +
                 t * t * t * (float)b.X;
            py = u * u * u * (float)a.Y + 3 * u * u * t * (float)a.Y + 3 * u * t * t * (float)b.Y +
                 t * t * t * (float)b.Y;
            var d = SegmentDistance(p.X, p.Y, prevX, prevY, px, py);
            if (d < min)
                min = d;
            prevX = px;
            prevY = py;
        }
        return min;
    }

    private static float SegmentDistance(float px, float py, float x1, float y1, float x2, float y2)
    {
        var dx = x2 - x1;
        var dy = y2 - y1;
        if (dx == 0 && dy == 0)
            return MathF.Sqrt((px - x1) * (px - x1) + (py - y1) * (py - y1));
        var t = Math.Clamp(((px - x1) * dx + (py - y1) * dy) / (dx * dx + dy * dy), 0f, 1f);
        var lx = x1 + t * dx;
        var ly = y1 + t * dy;
        return MathF.Sqrt((px - lx) * (px - lx) + (py - ly) * (py - ly));
    }

    private bool HitTestPort(GfxPoint world, out string? nodeId, out string? portName, out bool isOutput)
    {
        foreach (var node in Document.Nodes)
        {
            var h = GetNodeHeight(node);
            foreach (var port in OperatorPorts.For(node.Type))
            {
                var c = PortCenter(node, port);
                var dx = world.X - c.X;
                var dy = world.Y - c.Y;
                if (dx * dx + dy * dy <= FlowGraphGeometry.PortHitRadius * FlowGraphGeometry.PortHitRadius)
                {
                    nodeId = node.Id;
                    portName = port.Name;
                    isOutput = port.Direction == PortDirection.Output;
                    return true;
                }
            }
        }
        nodeId = null;
        portName = null;
        isOutput = false;
        return false;
    }

    public void AddNode(OperatorDef def, double x, double y)
    {
        Document.Nodes.Add(new FlowNode
        {
            Id = Guid.NewGuid().ToString("N")[..8],
            Type = def.Type,
            X = x,
            Y = y,
            Params = def.Params.ToDictionary(p => p.Name, p => p.Default ?? "")
        });
        Invalidate();
    }

    public void DeleteSelected()
    {
        if (SelectedNodeId is null)
            return;
        Document.Edges.RemoveAll(e => e.From == SelectedNodeId || e.To == SelectedNodeId);
        Document.Nodes.RemoveAll(n => n.Id == SelectedNodeId);
        SelectedNodeId = null;
        Invalidate();
    }

    public bool TryDeleteEdge(FlowEdge edge)
    {
        var idx = Document.Edges.FindIndex(e => EdgesMatch(e, edge));
        if (idx < 0)
            return false;
        Document.Edges.RemoveAt(idx);
        if (SelectedEdge is not null && EdgesMatch(SelectedEdge, edge))
            SelectedEdge = null;
        Invalidate();
        return true;
    }

    private static Point ToMaui(CorePoint p) => new(p.X, p.Y);
}