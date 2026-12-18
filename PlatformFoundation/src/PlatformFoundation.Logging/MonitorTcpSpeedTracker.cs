namespace PlatformFoundation.Logging;

/// <summary>MPOS 差分估算刀尖速度（仅作 MSPEED 不可用时的后备）；时间戳优先用 Monitor 快照 us。</summary>
public sealed class MonitorTcpSpeedTracker
{
    private const double EmaAlpha = 0.35;
    private readonly Queue<(double X, double Y, double Z, ulong TimestampUs)> _recent = new();
    private double? _speedMmPerSec;
    private ulong _lastAdvanceUs;
    private long _wallFallbackSeq;

    public int WindowMs { get; set; } = 400;

    public void Reset()
    {
        _recent.Clear();
        _speedMmPerSec = null;
        _lastAdvanceUs = 0;
        _wallFallbackSeq = 0;
    }

    public void Advance(TcpOffsetKinematics4 kin, int rotAxis, float[] mpos, int axisCount, ulong timestampUs)
    {
        if (axisCount < 3 || mpos.Length < 3)
        {
            _speedMmPerSec = null;
            return;
        }

        if (timestampUs == 0 || timestampUs <= _lastAdvanceUs)
        {
            _wallFallbackSeq++;
            timestampUs = (ulong)_wallFallbackSeq * 100_000UL;
        }
        else
            _lastAdvanceUs = timestampUs;

        var rDeg = rotAxis >= 0 && rotAxis < axisCount ? mpos[rotAxis] : 0f;
        kin.ForwardTcp(mpos[0], mpos[1], mpos[2], rDeg, out var tx, out var ty, out var tz);

        _recent.Enqueue((tx, ty, tz, timestampUs));
        var windowUs = (ulong)Math.Clamp(WindowMs, 50, 60_000) * 1000UL;
        while (_recent.Count > 1)
        {
            var oldest = _recent.Peek();
            if (timestampUs - oldest.TimestampUs <= windowUs)
                break;
            _recent.Dequeue();
        }

        while (_recent.Count > 512)
            _recent.Dequeue();

        if (_recent.Count >= 2)
        {
            var first = _recent.Peek();
            var dxw = tx - first.X;
            var dyw = ty - first.Y;
            var dzw = tz - first.Z;
            var dist = Math.Sqrt(dxw * dxw + dyw * dyw + dzw * dzw);
            var spanUs = timestampUs > first.TimestampUs ? timestampUs - first.TimestampUs : 0UL;
            if (spanUs > 0)
            {
                var spanSec = spanUs / 1_000_000.0;
                if (spanSec > 1e-6)
                {
                    var windowSpeed = dist / spanSec;
                    _speedMmPerSec = _speedMmPerSec is double prev
                        ? prev + EmaAlpha * (windowSpeed - prev)
                        : windowSpeed;
                }
            }
        }
    }

    public bool TryGetMmPerSec(out double speed)
    {
        if (_speedMmPerSec is double v)
        {
            speed = v;
            return true;
        }

        speed = 0;
        return false;
    }
}