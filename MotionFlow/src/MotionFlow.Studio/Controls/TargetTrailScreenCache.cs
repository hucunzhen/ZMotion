using Microsoft.Maui.Graphics;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Controls;

/// <summary>3D 轨迹屏幕路径缓存：相机不变时只追加新点，避免每帧全量投影。</summary>
internal sealed class TargetTrailScreenCache
{
    private const int MaxPointsProjected = 20000;

    private PathF _path = new();
    private int _builtCount;
    private int _trailVersion = -1;
    private double _yaw;
    private double _pitch;
    private float _panX;
    private float _panY;
    private float _zoom;
    private float _cx;
    private float _cy;

    public PathF Path => _path;
    public int BuiltCount => _builtCount;

    public void Sync(IReadOnlyList<ReadAxesLiveTelemetry.TargetPose> trail, int trailVersion, float cx, float cy,
        OrbitCamera cam)
    {
        if (trail.Count == 0)
        {
            Reset();
            return;
        }

        var fullRebuild = _builtCount == 0
                          || trailVersion != _trailVersion
                          || trail.Count < _builtCount
                          || CameraMoved(cam, cx, cy);

        var projectFrom = 0;
        if (trail.Count > MaxPointsProjected)
        {
            projectFrom = trail.Count - MaxPointsProjected;
            if (fullRebuild || _builtCount <= projectFrom)
                fullRebuild = true;
        }

        if (fullRebuild)
        {
            _path = new PathF();
            var first = Perspective3D.Project(
                new Vec3(trail[projectFrom].X, trail[projectFrom].Y, trail[projectFrom].Z), cx, cy, cam);
            _path.MoveTo(first.X, first.Y);
            for (var i = projectFrom + 1; i < trail.Count; i++)
            {
                var p = trail[i];
                var pr = Perspective3D.Project(new Vec3(p.X, p.Y, p.Z), cx, cy, cam);
                _path.LineTo(pr.X, pr.Y);
            }

            _builtCount = trail.Count;
            SnapshotCamera(trailVersion, cx, cy, cam);
            return;
        }

        if (trail.Count <= _builtCount)
            return;

        if (_builtCount == 0 || _builtCount < projectFrom)
        {
            _path = new PathF();
            var first = Perspective3D.Project(
                new Vec3(trail[projectFrom].X, trail[projectFrom].Y, trail[projectFrom].Z), cx, cy, cam);
            _path.MoveTo(first.X, first.Y);
            _builtCount = projectFrom + 1;
        }

        for (var i = Math.Max(_builtCount, projectFrom + 1); i < trail.Count; i++)
        {
            var p = trail[i];
            var pr = Perspective3D.Project(new Vec3(p.X, p.Y, p.Z), cx, cy, cam);
            _path.LineTo(pr.X, pr.Y);
        }

        _builtCount = trail.Count;
        _trailVersion = trailVersion;
    }

    public void Invalidate() => Reset();

    private void Reset()
    {
        _path = new PathF();
        _builtCount = 0;
        _trailVersion = -1;
    }

    private bool CameraMoved(OrbitCamera cam, float cx, float cy)
        => Math.Abs(cam.YawDeg - _yaw) > 1e-9
           || Math.Abs(cam.PitchDeg - _pitch) > 1e-9
           || Math.Abs(cam.PanX - _panX) > 1e-3f
           || Math.Abs(cam.PanY - _panY) > 1e-3f
           || Math.Abs(cam.Zoom - _zoom) > 1e-4f
           || Math.Abs(cx - _cx) > 0.5f
           || Math.Abs(cy - _cy) > 0.5f;

    private void SnapshotCamera(int trailVersion, float cx, float cy, OrbitCamera cam)
    {
        _trailVersion = trailVersion;
        _yaw = cam.YawDeg;
        _pitch = cam.PitchDeg;
        _panX = cam.PanX;
        _panY = cam.PanY;
        _zoom = cam.Zoom;
        _cx = cx;
        _cy = cy;
    }
}