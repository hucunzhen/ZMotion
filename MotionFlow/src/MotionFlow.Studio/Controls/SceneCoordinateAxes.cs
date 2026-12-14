using System.Globalization;
using Microsoft.Maui.Graphics;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Controls;

/// <summary>关节前三轴 0/1/2 为坐标系（与 ReadAxes 位姿一致：数据轴0→屏内 X、轴1→Y 深、轴2→Z 上）。</summary>
internal static class SceneCoordinateAxes
{
    public static void Draw(ICanvas canvas, float cx, float cy, OrbitCamera cam,
        IReadOnlyList<ReadAxesLiveTelemetry.TargetPose> trail, ReadAxesLiveTelemetry.TargetPose? pose)
    {
        var (axisLen, tickStep) = ComputeScale(trail, pose);
        const double tickHalf = 0.35;

        canvas.Font = Microsoft.Maui.Graphics.Font.Default;
        DrawAxis(canvas, cx, cy, cam, new Vec3(1, 0, 0), axisLen, tickStep, tickHalf,
            Color.FromArgb("#DC2626"), "轴0", new Vec3(0, 0, 1));
        DrawAxis(canvas, cx, cy, cam, new Vec3(0, 1, 0), axisLen, tickStep, tickHalf,
            Color.FromArgb("#15803D"), "轴1", new Vec3(0, 0, 1));
        DrawAxis(canvas, cx, cy, cam, new Vec3(0, 0, 1), axisLen, tickStep, tickHalf,
            Color.FromArgb("#1D4ED8"), "轴2", new Vec3(1, 0, 0));

        var o = Perspective3D.Project(new Vec3(0, 0, 0), cx, cy, cam);
        canvas.FillColor = Color.FromArgb("#64748B");
        canvas.FillCircle(o.X, o.Y, 3.5f);
    }

    private static (double axisLen, double tickStep) ComputeScale(
        IReadOnlyList<ReadAxesLiveTelemetry.TargetPose> trail, ReadAxesLiveTelemetry.TargetPose? pose)
    {
        var has = pose is not null || trail.Count > 0;
        if (!has)
            return (48, 12);

        var minX = double.PositiveInfinity;
        var minY = double.PositiveInfinity;
        var minZ = double.PositiveInfinity;
        var maxX = double.NegativeInfinity;
        var maxY = double.NegativeInfinity;
        var maxZ = double.NegativeInfinity;

        void Acc(ReadAxesLiveTelemetry.TargetPose p)
        {
            minX = Math.Min(minX, p.X);
            minY = Math.Min(minY, p.Y);
            minZ = Math.Min(minZ, p.Z);
            maxX = Math.Max(maxX, p.X);
            maxY = Math.Max(maxY, p.Y);
            maxZ = Math.Max(maxZ, p.Z);
        }

        if (pose is not null)
            Acc(pose.Value);
        foreach (var p in trail)
            Acc(p);

        var spanX = maxX - minX;
        var spanY = maxY - minY;
        var spanZ = maxZ - minZ;
        var span = Math.Max(spanX, Math.Max(spanY, spanZ));
        var extent = Math.Max(
            Math.Max(Math.Abs(minX), Math.Abs(maxX)),
            Math.Max(Math.Max(Math.Abs(minY), Math.Abs(maxY)), Math.Max(Math.Abs(minZ), Math.Abs(maxZ))));
        if (extent < 1e-6)
            extent = Math.Max(span, 1);

        var axisLen = Math.Clamp(Math.Max(span * 0.45, extent * 0.22), 6, Math.Max(extent * 1.2, 12));
        var tickStep = NiceStep(axisLen / 5);
        return (axisLen, tickStep);
    }

    private static double NiceStep(double rough)
    {
        if (rough <= 0 || double.IsNaN(rough) || double.IsInfinity(rough))
            return 1;
        var exp = Math.Floor(Math.Log10(rough));
        var mag = Math.Pow(10, exp);
        var norm = rough / mag;
        var nice = norm switch
        {
            <= 1 => 1,
            <= 2 => 2,
            <= 5 => 5,
            _ => 10
        };
        return nice * mag;
    }

    private static void DrawAxis(ICanvas canvas, float cx, float cy, OrbitCamera cam, Vec3 dir, double length,
        double tickStep, double tickHalfLen, Color color, string axisName, Vec3 tickPerp)
    {
        var origin = new Vec3(0, 0, 0);
        var endWorld = new Vec3(dir.X * length, dir.Y * length, dir.Z * length);
        var o = Perspective3D.Project(origin, cx, cy, cam);
        var tip = Perspective3D.Project(endWorld, cx, cy, cam);

        canvas.StrokeColor = color.WithAlpha(0.35f);
        canvas.StrokeSize = 1.2f;
        canvas.StrokeDashPattern = [4, 4];
        var neg = Perspective3D.Project(new Vec3(-dir.X * length * 0.35, -dir.Y * length * 0.35, -dir.Z * length * 0.35),
            cx, cy, cam);
        canvas.DrawLine(neg.X, neg.Y, tip.X, tip.Y);
        canvas.StrokeDashPattern = null;

        canvas.StrokeColor = color;
        canvas.StrokeSize = 2.2f;
        canvas.DrawLine(o.X, o.Y, tip.X, tip.Y);

        canvas.FontSize = 11;
        canvas.FillColor = color;
        canvas.DrawString(axisName, tip.X + 4, tip.Y - 14, 36, 16, HorizontalAlignment.Left, VerticalAlignment.Top);

        canvas.FontSize = 9;
        for (var t = tickStep; t <= length + tickStep * 0.01; t += tickStep)
        {
            var along = new Vec3(dir.X * t, dir.Y * t, dir.Z * t);
            var a1 = along.Plus(new Vec3(tickPerp.X * tickHalfLen, tickPerp.Y * tickHalfLen, tickPerp.Z * tickHalfLen));
            var a2 = along.Plus(new Vec3(-tickPerp.X * tickHalfLen, -tickPerp.Y * tickHalfLen, -tickPerp.Z * tickHalfLen));
            var p1 = Perspective3D.Project(a1, cx, cy, cam);
            var p2 = Perspective3D.Project(a2, cx, cy, cam);
            canvas.StrokeColor = color.WithAlpha(0.85f);
            canvas.StrokeSize = 1.2f;
            canvas.DrawLine(p1.X, p1.Y, p2.X, p2.Y);

            var pm = Perspective3D.Project(along, cx, cy, cam);
            var label = FormatTick(t);
            canvas.FillColor = Color.FromArgb("#475569");
            canvas.DrawString(label, pm.X + 3, pm.Y + 2, 40, 12, HorizontalAlignment.Left, VerticalAlignment.Top);
        }
    }

    private static string FormatTick(double v) =>
        Math.Abs(v) >= 1000
            ? v.ToString("0", CultureInfo.InvariantCulture)
            : Math.Abs(v) >= 10
                ? v.ToString("0", CultureInfo.InvariantCulture)
                : v.ToString("0.##", CultureInfo.InvariantCulture);
}