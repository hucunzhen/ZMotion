using System.Globalization;
using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>
/// 与 Native <c>TcpOffsetKinematics4</c>（PlatformZMotion）一致：MPOS 0–2=回转中心，rotAxis 绕 rotAbout（常为 Z）转，偏置随 R 转。
/// </summary>
public sealed class TcpOffsetKinematics4
{
    public double OffsetX { get; private init; }
    public double OffsetY { get; private init; }
    public double OffsetZ { get; private init; }
    public int RotAxis { get; private init; } = 3;
    public char RotAbout { get; private init; } = 'Z';

    /// <summary>刀尖几何只读 PlatformConfig 的 motion.toolOffsetJson / rotAxis / rotAbout。</summary>
    public static bool TryFromDocument(FlowDocument? doc, out TcpOffsetKinematics4 kin)
    {
        _ = doc;
        var p = new Dictionary<string, string>(StringComparer.Ordinal);
        FlowGlobals.MergePlatformConfigToolInto(p);
        return TryFromFlowParams(p, out kin);
    }

    public static bool TryFromFlowParams(IReadOnlyDictionary<string, string>? p, out TcpOffsetKinematics4 kin)
    {
        var rotAxis = 3;
        var rotAbout = 'Z';
        var ox = 0.0;
        var oy = 0.0;
        var oz = 0.0;
        if (p is not null)
        {
            if (p.TryGetValue("rotAxis", out var ra) &&
                int.TryParse(ra, NumberStyles.Integer, CultureInfo.InvariantCulture, out var rot))
                rotAxis = rot;
            if (p.TryGetValue("rotAbout", out var rb) && !string.IsNullOrEmpty(rb))
                rotAbout = char.ToUpperInvariant(rb[0]);
            if (p.TryGetValue("toolOffsetJson", out var tj))
                TryParseOffsetJson(tj, out ox, out oy, out oz);
        }

        kin = new TcpOffsetKinematics4
        {
            RotAxis = rotAxis,
            RotAbout = rotAbout,
            OffsetX = ox,
            OffsetY = oy,
            OffsetZ = oz
        };
        return true;
    }

    public static bool IsTcpTrailSpace(IReadOnlyDictionary<string, string>? p)
    {
        if (p is null || !p.TryGetValue("trailSpace", out var s))
            return false;
        return string.Equals(s, "tcp", StringComparison.OrdinalIgnoreCase)
               || string.Equals(s, "tip", StringComparison.OrdinalIgnoreCase)
               || string.Equals(s, "endEffector", StringComparison.OrdinalIgnoreCase);
    }

    public void ForwardTcp(double j0, double j1, double j2, double rotDeg, out double tx, out double ty, out double tz)
    {
        RotatedOffset(rotDeg, out var ox, out var oy, out var oz);
        tx = j0 + ox;
        ty = j1 + oy;
        tz = j2 + oz;
    }

    public void ForwardTcpVelocity(
        double j0, double j1, double j2, double rotDeg,
        double ms0, double ms1, double ms2, double rotMsDegPerSec,
        out double vx, out double vy, out double vz)
    {
        _ = j0;
        _ = j1;
        _ = j2;
        RotatedOffset(rotDeg, out var ox, out var oy, out var oz);
        var omegaRad = rotMsDegPerSec * Math.PI / 180.0;
        OffsetVelocityFromAngularRate(omegaRad, ox, oy, oz, out var vox, out var voy, out var voz);
        vx = ms0 + vox;
        vy = ms1 + voy;
        vz = ms2 + voz;
    }

    public double? FromMspeedSample(ReadAxesHistorySync.PosePoint pose, double[]? v)
    {
        if (v is not { Length: 4 } || !v.All(double.IsFinite)) return null;
        double speed = TcpSpeedMmPerSecFromJointMspeed(pose.X, pose.Y, pose.Z, pose.RDeg,
            v[0], v[1], v[2], v[3]);
        return double.IsFinite(speed) ? speed : null;
    }

    public double TcpSpeedMmPerSecFromJointMspeed(
        double j0, double j1, double j2, double rotDeg,
        double ms0, double ms1, double ms2, double rotMsDegPerSec)
    {
        ForwardTcpVelocity(j0, j1, j2, rotDeg, ms0, ms1, ms2, rotMsDegPerSec, out var vx, out var vy, out var vz);
        return Math.Sqrt(vx * vx + vy * vy + vz * vz);
    }

    private void OffsetVelocityFromAngularRate(
        double omegaRad, double ox, double oy, double oz,
        out double vox, out double voy, out double voz)
    {
        switch (char.ToUpperInvariant(RotAbout))
        {
            case 'X':
                vox = 0;
                voy = -omegaRad * oz;
                voz = omegaRad * oy;
                return;
            case 'Y':
                vox = omegaRad * oz;
                voy = 0;
                voz = -omegaRad * ox;
                return;
            default:
                vox = -omegaRad * oy;
                voy = omegaRad * ox;
                voz = 0;
                break;
        }
    }

    public ReadAxesHistorySync.PosePoint JointTrailToTcp(ReadAxesHistorySync.PosePoint joint)
    {
        ForwardTcp(joint.X, joint.Y, joint.Z, joint.RDeg, out var tx, out var ty, out var tz);
        return new ReadAxesHistorySync.PosePoint(tx, ty, tz, joint.RDeg);
    }

    private void RotatedOffset(double thetaDeg, out double ox, out double oy, out double oz)
    {
        var r = thetaDeg * Math.PI / 180.0;
        var c = Math.Cos(r);
        var s = Math.Sin(r);
        var lx = OffsetX;
        var ly = OffsetY;
        var lz = OffsetZ;
        switch (char.ToUpperInvariant(RotAbout))
        {
            case 'Y':
                ox = lx * c + lz * s;
                oy = ly;
                oz = -lx * s + lz * c;
                return;
            case 'X':
                ox = lx;
                oy = ly * c - lz * s;
                oz = ly * s + lz * c;
                return;
            default:
                ox = lx * c - ly * s;
                oy = lx * s + ly * c;
                oz = lz;
                break;
        }
    }

    private static bool TryParseOffsetJson(string json, out double ox, out double oy, out double oz)
    {
        ox = oy = oz = 0;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return false;
            var i = 0;
            foreach (var n in doc.RootElement.EnumerateArray())
            {
                if (!n.TryGetDouble(out var d))
                    continue;
                switch (i++)
                {
                    case 0: ox = d; break;
                    case 1: oy = d; break;
                    case 2: oz = d; break;
                }
            }
            return i > 0;
        }
        catch (JsonException)
        {
            return false;
        }
    }
}