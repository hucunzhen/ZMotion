namespace MotionFlow.Studio.Controls;

internal readonly struct Vec3(double x, double y, double z)
{
    public double X { get; } = x;
    public double Y { get; } = y;
    public double Z { get; } = z;

    public Vec3 Plus(Vec3 o) => new(X + o.X, Y + o.Y, Z + o.Z);
    public Vec3 RotZ(double rad)
    {
        var c = Math.Cos(rad);
        var s = Math.Sin(rad);
        return new(X * c - Y * s, X * s + Y * c, Z);
    }
}

internal readonly struct Proj2(float x, float y, float depthScale)
{
    public float X { get; } = x;
    public float Y { get; } = y;
    public float DepthScale { get; } = depthScale;
}

/// <summary>透视投影：世界 (轴0, 轴1, 轴2) → 屏内 (X, Y 深, Z 上)，远小近大。</summary>
internal static class Perspective3D
{
    private const float BaseFocal = 420f;
    private const float MinDepth = 24f;

    public static Proj2 Project(Vec3 world, float centerSx, float centerSy, OrbitCamera? camera = null)
    {
        camera ??= DefaultCamera;
        var (x, y, z) = RotateYawPitch(world.X, world.Y, world.Z, camera.YawDeg, camera.PitchDeg);
        var depth = (float)(y + 120);
        if (depth < MinDepth)
            depth = MinDepth;
        var focal = BaseFocal * Math.Max(camera.Zoom, MinZoomFraction);
        var k = focal / depth;
        return new Proj2(
            centerSx + camera.PanX + (float)x * k,
            centerSy + camera.PanY - (float)z * k,
            k / focal);
    }

    private const float MinZoomFraction = 0.15f;
    private static readonly OrbitCamera DefaultCamera = new();

    public static float RadiusOnScreen(float worldRadius, float depthScale, OrbitCamera? camera = null)
    {
        camera ??= DefaultCamera;
        var focal = BaseFocal * Math.Max(camera.Zoom, MinZoomFraction);
        return worldRadius * depthScale * focal * 0.55f;
    }

    private static (double x, double y, double z) RotateYawPitch(double x, double y, double z, double yawDeg,
        double pitchDeg)
    {
        var yaw = yawDeg * Math.PI / 180;
        var pitch = pitchDeg * Math.PI / 180;
        var cy = Math.Cos(yaw);
        var sy = Math.Sin(yaw);
        var x1 = x * cy + y * sy;
        var y1 = -x * sy + y * cy;
        var z1 = z;
        var cp = Math.Cos(pitch);
        var sp = Math.Sin(pitch);
        var y2 = y1 * cp - z1 * sp;
        var z2 = y1 * sp + z1 * cp;
        return (x1, y2, z2);
    }
}