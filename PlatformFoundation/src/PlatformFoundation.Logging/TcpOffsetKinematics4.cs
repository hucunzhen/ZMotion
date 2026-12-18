using System.Globalization;
using System.Text.Json;

namespace PlatformFoundation.Logging;

/// <summary>枢轴 0–2 + 旋转角（度）+ 工具偏置 → 刀尖 XYZ（与 MotionFlow / Native 口径一致）。</summary>
public sealed class TcpOffsetKinematics4
{
    public static TcpOffsetKinematics4 Default { get; } = new();

    public double OffsetX { get; init; }
    public double OffsetY { get; init; }
    public double OffsetZ { get; init; }
    public int RotAxis { get; init; } = 3;
    public char RotAbout { get; init; } = 'Z';

    public static bool TryLoadFromConfigFile(string? path, out TcpOffsetKinematics4 kin)
    {
        kin = Default;
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            return false;
        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(path));
            return TryLoadFromRoot(doc.RootElement, out kin);
        }
        catch
        {
            return false;
        }
    }

    public static bool TryLoadFromRoot(JsonElement root, out TcpOffsetKinematics4 kin)
    {
        kin = Default;
        if (!root.TryGetProperty("motion", out var motion))
            return false;
        var rotAxis = MotionDisplayUnits.ParseRotAxis(motion);
        var rotAbout = 'Z';
        if (motion.TryGetProperty("rotAbout", out var rb) && rb.ValueKind == JsonValueKind.String)
        {
            var s = rb.GetString();
            if (!string.IsNullOrEmpty(s))
                rotAbout = char.ToUpperInvariant(s[0]);
        }

        var ox = 0.0;
        var oy = 0.0;
        var oz = 0.0;
        if (motion.TryGetProperty("toolOffsetJson", out var tj))
        {
            if (tj.ValueKind == JsonValueKind.String)
                TryParseOffsetJson(tj.GetString() ?? "[]", out ox, out oy, out oz);
            else if (tj.ValueKind == JsonValueKind.Array)
                TryParseOffsetArray(tj, out ox, out oy, out oz);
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

    public void ForwardTcp(double j0, double j1, double j2, double rotDeg, out double tx, out double ty, out double tz)
    {
        RotatedOffset(rotDeg, out var ox, out var oy, out var oz);
        tx = j0 + ox;
        ty = j1 + oy;
        tz = j2 + oz;
    }

    /// <summary>
    /// 刀尖线速度：平移轴 MSPEED(mm/s、°/s 口径与 ZMotion MSPEED 一致) + ω×r_offset。
    /// ω=0 时 |v_tcp|=√(ms₀²+ms₁²+ms₂²)。
    /// </summary>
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

    private static bool TryParseOffsetArray(JsonElement arr, out double ox, out double oy, out double oz)
    {
        ox = oy = oz = 0;
        var i = 0;
        foreach (var n in arr.EnumerateArray())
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

    private static bool TryParseOffsetJson(string json, out double ox, out double oy, out double oz)
    {
        ox = oy = oz = 0;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return false;
            return TryParseOffsetArray(doc.RootElement, out ox, out oy, out oz);
        }
        catch (JsonException)
        {
            return false;
        }
    }
}