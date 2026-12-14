using System.Globalization;
using System.Text.Json;

namespace MotionFlow.Core;

/// <summary>与 Native <c>TcpOffsetKinematics4</c> 一致：枢轴 0–2 + 旋转角（度）+ 工具偏置 → 刀尖 XYZ。</summary>
public sealed class TcpOffsetKinematics4
{
    public double OffsetX { get; private init; }
    public double OffsetY { get; private init; }
    public double OffsetZ { get; private init; }
    public int RotAxis { get; private init; } = 3;
    public char RotAbout { get; private init; } = 'Z';

    public static bool TryFromDocument(FlowDocument? doc, out TcpOffsetKinematics4 kin)
    {
        if (doc is null)
        {
            var dict = new Dictionary<string, string>(StringComparer.Ordinal);
            FlowGlobals.MergePlatformConfigToolInto(dict);
            return TryFromFlowParams(dict, out kin);
        }
        var p = doc.Globals.ToDictionary();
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