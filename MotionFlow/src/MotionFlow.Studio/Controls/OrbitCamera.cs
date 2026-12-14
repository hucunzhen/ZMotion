namespace MotionFlow.Studio.Controls;

/// <summary>透视视图的交互相机（左键旋转、右键平移、滚轮缩放）。</summary>
public sealed class OrbitCamera
{
    public double YawDeg { get; set; } = 42;
    public double PitchDeg { get; set; } = -28;
    public float PanX { get; set; }
    public float PanY { get; set; }
    public float Zoom { get; set; } = 1f;

    public const float MinZoom = 0.2f;
    public const float MaxZoom = 12f;

    public void AddRotation(double deltaYawDeg, double deltaPitchDeg)
    {
        YawDeg += deltaYawDeg;
        PitchDeg = Math.Clamp(PitchDeg + deltaPitchDeg, -88, 88);
    }

    public void AddPan(float dx, float dy)
    {
        PanX += dx;
        PanY += dy;
    }

    public void ApplyWheel(float delta)
    {
        if (Math.Abs(delta) < 0.01f)
            return;
        var factor = delta > 0 ? 1.08f : 1f / 1.08f;
        Zoom = Math.Clamp(Zoom * factor, MinZoom, MaxZoom);
    }
}