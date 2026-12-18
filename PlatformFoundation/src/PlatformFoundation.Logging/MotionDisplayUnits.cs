using System.Globalization;
using System.Text.Json;

namespace PlatformFoundation.Logging;

/// <summary>ZMotion 用户单位：SetUnits 后 MPOS/DPOS/MSPEED 与算子 speed 口径（平移 mm、旋转 °）。</summary>
public readonly record struct MotionUnitContext(int AxisCount, int RotAxis)
{
    public static MotionUnitContext Default => new(4, 3);

    public bool IsRotaryAxis(int axis) => axis == RotAxis;

    public string PositionUnit(int axis) => IsRotaryAxis(axis) ? "°" : "mm";

    public string SpeedUnit(int axis) => IsRotaryAxis(axis) ? "°/s" : "mm/s";

    public string AccelUnit(int axis) => IsRotaryAxis(axis) ? "°/s²" : "mm/s²";
}

public static class MotionDisplayUnits
{
    public static bool TryLoadFromConfigFile(string? path, out MotionUnitContext ctx)
    {
        ctx = MotionUnitContext.Default;
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            return false;
        try
        {
            var json = File.ReadAllText(path);
            return TryLoadFromJson(json, out ctx);
        }
        catch
        {
            return false;
        }
    }

    public static bool TryLoadFromJson(string json, out MotionUnitContext ctx)
    {
        ctx = MotionUnitContext.Default;
        try
        {
            using var doc = JsonDocument.Parse(json);
            return TryLoadFromRoot(doc.RootElement, out ctx);
        }
        catch
        {
            return false;
        }
    }

    public static bool TryLoadFromRoot(JsonElement root, out MotionUnitContext ctx)
    {
        ctx = MotionUnitContext.Default;
        if (!root.TryGetProperty("motion", out var motion))
            return false;
        var axisCount = 4;
        if (motion.TryGetProperty("axisCount", out var ac) && ac.TryGetInt32(out var n) && n > 0)
            axisCount = n;
        ctx = new MotionUnitContext(axisCount, ParseRotAxis(motion));
        return true;
    }

    public static int ParseRotAxis(JsonElement motion)
    {
        if (!motion.TryGetProperty("rotAxis", out var r))
            return 3;
        if (r.ValueKind == JsonValueKind.Number && r.TryGetInt32(out var n))
            return n;
        if (r.ValueKind == JsonValueKind.String && int.TryParse(r.GetString(), NumberStyles.Integer,
                CultureInfo.InvariantCulture, out var s))
            return s;
        return 3;
    }

    public static string FormatPosition(float value, int axis, MotionUnitContext ctx, int decimals = 3) =>
        value.ToString("F" + decimals, CultureInfo.InvariantCulture) + " " + ctx.PositionUnit(axis);

    public static string FormatSpeed(float value, int axis, MotionUnitContext ctx, int decimals = 3) =>
        value.ToString("F" + decimals, CultureInfo.InvariantCulture) + " " + ctx.SpeedUnit(axis);

    public static string AxisStateLegend(MotionUnitContext ctx) =>
        $"用户单位（SetUnits / motion.units）：平移轴 mm、mm/s；旋转轴 {ctx.RotAxis} 为 °、°/s。";

    public static string ColumnHeaderMpos(MotionUnitContext ctx) => "MPOS (mm/°)";

    public static string ColumnHeaderDpos(MotionUnitContext ctx) => "DPOS (mm/°)";

    public static string ColumnHeaderMspeed(MotionUnitContext ctx) => "MSPEED (mm/s、°/s)";

    public static double SynthesisLinearSpeedFromMspeed(float mspeedX, float mspeedY, float mspeedZ) =>
        Math.Sqrt(mspeedX * mspeedX + mspeedY * mspeedY + mspeedZ * mspeedZ);

    public static double TcpSpeedMmPerSecFromMspeed(
        TcpOffsetKinematics4 kin,
        float mpos0, float mpos1, float mpos2, float rotMposDeg,
        float ms0, float ms1, float ms2, float rotMsDegPerSec) =>
        kin.TcpSpeedMmPerSecFromJointMspeed(
            mpos0, mpos1, mpos2, rotMposDeg, ms0, ms1, ms2, rotMsDegPerSec);

    public static string FormatLinearSpeedMmPerSec(double mmPerSec, int decimals = 3) =>
        double.IsFinite(mmPerSec)
            ? mmPerSec.ToString("F" + decimals, CultureInfo.InvariantCulture) + " mm/s"
            : "—";

    public static string FormatMonitorSampleValue(byte kind, float value, int sampleAxis, MotionUnitContext ctx)
    {
        var v = value.ToString("G9", CultureInfo.InvariantCulture);
        return kind switch
        {
            3 or 4 or 5 => FormatAxisSampleKind(kind, value, sampleAxis, ctx),
            14 or 15 => FormatLimitPosition(value, sampleAxis, ctx),
            7 or 8 => v,
            9 => v + " 段",
            _ => v,
        };
    }

    private static string FormatAxisSampleKind(byte kind, float value, int axis, MotionUnitContext ctx)
    {
        if (axis < 0)
            axis = 0;
        return kind switch
        {
            3 => FormatPosition(value, axis, ctx),
            4 => FormatPosition(value, axis, ctx),
            5 => FormatSpeed(value, axis, ctx),
            _ => value.ToString("G9", CultureInfo.InvariantCulture),
        };
    }

    private static string FormatLimitPosition(float value, int axis, MotionUnitContext ctx)
    {
        if (axis < 0)
            return value.ToString("G9", CultureInfo.InvariantCulture);
        return FormatPosition(value, axis, ctx);
    }

    public static int ParseAxisFromLimitPollKey(string? pollKey)
    {
        if (string.IsNullOrEmpty(pollKey))
            return -1;
        var colon = pollKey.IndexOf(':');
        if (colon <= 0)
            return -1;
        return int.TryParse(pollKey[..colon], NumberStyles.Integer, CultureInfo.InvariantCulture, out var a) ? a : -1;
    }

    public static string? ConfigFieldUnitHint(string objectJsonPath, string fieldKey)
    {
        var path = string.IsNullOrEmpty(objectJsonPath) ? fieldKey : objectJsonPath + "." + fieldKey;
        if (path.Equals("motion.units", StringComparison.OrdinalIgnoreCase))
            return "脉冲/用户单位（默认 1000≈1mm）";
        if (path.Equals("motion.axisCount", StringComparison.OrdinalIgnoreCase))
            return "轴数 1–32";
        if (path.Equals("motion.toolOffsetJson", StringComparison.OrdinalIgnoreCase))
            return "TCP 偏置 [x,y,z] mm";
        if (path.Equals("motion.rotAxis", StringComparison.OrdinalIgnoreCase))
            return "旋转轴索引（该轴用 °、°/s）";
        if (path.Equals("motion.rotAbout", StringComparison.OrdinalIgnoreCase))
            return "旋转所绕 TCP 轴 X/Y/Z";
        if (path.Equals("motion.axisAccelJson", StringComparison.OrdinalIgnoreCase) ||
            path.Equals("motion.axisDecelJson", StringComparison.OrdinalIgnoreCase))
            return "各轴加速度；mm/s² 或 °/s²，与 axisCount 等长";
        if (path.Equals("motion.timeoutMs", StringComparison.OrdinalIgnoreCase))
            return "ms";
        if (path.Equals("motion.backend", StringComparison.OrdinalIgnoreCase))
            return "monitor | direct";
        if (fieldKey.Equals("pollIntervalMs", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("defaultMediumPollMs", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("defaultSlowPollMs", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("pollPeriodMs", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("attachTimeoutMs", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("autoReconnectIntervalMs", StringComparison.OrdinalIgnoreCase))
            return "ms";
        if (path.Contains("samples", StringComparison.OrdinalIgnoreCase) &&
            fieldKey.Equals("axis", StringComparison.OrdinalIgnoreCase))
            return "轴号";
        if (path.Contains("samples", StringComparison.OrdinalIgnoreCase) &&
            fieldKey.Equals("kind", StringComparison.OrdinalIgnoreCase))
            return "axisMpos→mm/°；axisMspeed→mm/s、°/s";
        if (fieldKey.Equals("bit", StringComparison.OrdinalIgnoreCase))
            return "DI/DO 位号";
        if (fieldKey.Equals("index", StringComparison.OrdinalIgnoreCase))
            return "TABLE/VR 索引";
        if (fieldKey.Equals("fsLimit", StringComparison.OrdinalIgnoreCase) ||
            fieldKey.Equals("rsLimit", StringComparison.OrdinalIgnoreCase))
            return "软限位 mm 或 °";
        return null;
    }

}