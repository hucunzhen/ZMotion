using Microsoft.Maui.Graphics;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Controls;

/// <summary>目标点：条纹球；3D 坐标系恒为关节轴 0–2，轴3（度）为绕 Z 的朝向针。</summary>
public sealed class StripedTargetSphereDrawable : IDrawable
{
    private const float SphereWorldRadius = 2.8f;

    private readonly TargetTrailScreenCache _trailCache = new();

    public OrbitCamera Camera { get; } = new();
    public Func<ReadAxesLiveTelemetry.TargetPose?>? GetPose { get; set; }
    public Func<IReadOnlyList<ReadAxesLiveTelemetry.TargetPose>>? GetTrail { get; set; }
    public Func<int>? GetTrailVersion { get; set; }

    public void InvalidateTrailCache() => _trailCache.Invalidate();

    public void Draw(ICanvas canvas, RectF dirtyRect)
    {
        canvas.Antialias = true;
        var bg = Color.FromArgb("#F1F5F9");
        canvas.FillColor = bg;
        canvas.FillRectangle(dirtyRect);

        var cx = dirtyRect.Center.X;
        var cy = dirtyRect.Center.Y;
        var cam = Camera;

        var pose = GetPose?.Invoke();
        IReadOnlyList<ReadAxesLiveTelemetry.TargetPose> trail = GetTrail?.Invoke() ?? [];
        var trailVersion = GetTrailVersion?.Invoke() ?? 0;

        SceneCoordinateAxes.Draw(canvas, cx, cy, cam, trail, pose);

        if (pose is null && trail.Count == 0)
        {
            canvas.FontSize = 12;
            canvas.FillColor = Color.FromArgb("#94A3B8");
            canvas.DrawString("等待 XYZ / R 轴数据…", dirtyRect, HorizontalAlignment.Center, VerticalAlignment.Center);
            DrawHint(canvas, dirtyRect);
            return;
        }

        if (trail.Count > 0)
        {
            _trailCache.Sync(trail, trailVersion, cx, cy, cam);
            if (_trailCache.BuiltCount > 1)
            {
                canvas.StrokeColor = Color.FromArgb("#2563EB");
                canvas.StrokeSize = 2.2f;
                canvas.DrawPath(_trailCache.Path);
            }
        }

        if (pose is not null)
        {
            var center = new Vec3(pose.Value.X, pose.Value.Y, pose.Value.Z);
            var rRad = pose.Value.RDeg * Math.PI / 180;
            DrawTargetSphereLight(canvas, center, rRad, cx, cy, cam);
        }

        DrawHint(canvas, dirtyRect);
    }

    private static void DrawHint(ICanvas canvas, RectF dirtyRect)
    {
        canvas.FontSize = 10;
        canvas.FillColor = Color.FromArgb("#94A3B8");
        canvas.DrawString("左键旋转 · 右键拖动 · 滚轮缩放", dirtyRect.X + 8, dirtyRect.Y + 6, dirtyRect.Width - 16, 16,
            HorizontalAlignment.Right, VerticalAlignment.Top);
    }

    /// <summary>轻量当前位置标记（圆盘 + 条纹 + 朝向针），避免每帧重绘整颗经纬网格球。</summary>
    private static void DrawTargetSphereLight(ICanvas canvas, Vec3 center, double rRad, float cx, float cy,
        OrbitCamera cam)
    {
        var hub = Perspective3D.Project(center, cx, cy, cam);
        var screenR = Perspective3D.RadiusOnScreen(SphereWorldRadius, hub.DepthScale, cam);
        if (screenR < 5)
            screenR = 5;

        canvas.FillColor = Color.FromRgba(59, 130, 246, 0.22f);
        canvas.FillCircle(hub.X, hub.Y, screenR);

        canvas.StrokeColor = Color.FromArgb("#1D4ED8");
        canvas.StrokeSize = 2;
        canvas.DrawCircle(hub.X, hub.Y, screenR);

        const int stripes = 6;
        for (var i = 0; i < stripes; i++)
        {
            var a0 = rRad + i * Math.PI / stripes;
            var a1 = a0 + Math.PI / stripes * 0.72;
            var arc = new PathF();
            var steps = 8;
            for (var s = 0; s <= steps; s++)
            {
                var t = a0 + (a1 - a0) * s / steps;
                var rim = new Vec3(center.X + SphereWorldRadius * Math.Cos(t),
                    center.Y + SphereWorldRadius * Math.Sin(t), center.Z);
                var pr = Perspective3D.Project(rim, cx, cy, cam);
                if (s == 0)
                    arc.MoveTo(pr.X, pr.Y);
                else
                    arc.LineTo(pr.X, pr.Y);
            }

            canvas.StrokeColor = i % 2 == 0
                ? Color.FromRgba(29, 78, 216, 0.75f)
                : Color.FromRgba(51, 65, 85, 0.45f);
            canvas.StrokeSize = i % 2 == 0 ? 1.6f : 1f;
            canvas.DrawPath(arc);
        }

        canvas.FillColor = Color.FromRgba(255, 255, 255, 0.4f);
        canvas.FillCircle(hub.X - screenR * 0.25f, hub.Y - screenR * 0.25f, screenR * 0.28f);

        var tipLocal = new Vec3(SphereWorldRadius * 1.2 * Math.Cos(rRad), SphereWorldRadius * 1.2 * Math.Sin(rRad), 0);
        var tip = Perspective3D.Project(center.Plus(tipLocal), cx, cy, cam);
        canvas.StrokeColor = Color.FromArgb("#DC2626");
        canvas.StrokeSize = 2.5f;
        canvas.DrawLine(hub.X, hub.Y, tip.X, tip.Y);
        canvas.FillColor = Color.FromArgb("#DC2626");
        canvas.FillCircle(tip.X, tip.Y, 4);
    }
}