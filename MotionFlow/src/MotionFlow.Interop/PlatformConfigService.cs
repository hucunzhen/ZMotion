namespace MotionFlow.Interop;

/// <summary>
/// 全局 motion/monitor 配置：经 <see cref="PlatformConfigInterop"/> 读进程内 ConfigStore。
/// 磁盘 appsettings.json 仅作持久化；保存后由 <see cref="Reload"/> 或文件监视拉取最新值。
/// </summary>
public static class PlatformConfigService
{
    private static readonly object Gate = new();
    private static bool _initialized;
    private static string? _configFilePath;

    public static event Action? ConfigChanged;

    public static string? ConfigFilePath
    {
        get
        {
            lock (Gate)
                return _configFilePath;
        }
    }

    public static int LastLoadResult { get; private set; }

    /// <summary>定位配置文件路径并 PCFG_Load + MOTION_App_LoadConfig。</summary>
    public static int Initialize(string? configFilePath = null)
    {
        NativeLibraryBootstrap.Ensure();
        lock (Gate)
        {
            _configFilePath = configFilePath ?? AppsettingsPathResolver.Resolve();
            if (!string.IsNullOrEmpty(_configFilePath))
                PlatformConfigInterop.PCFG_SetConfigPath(_configFilePath);

            LastLoadResult = PlatformConfigInterop.PCFG_Load();
            if (LastLoadResult != 0)
            {
                _initialized = false;
                return LastLoadResult;
            }

            LastLoadResult = NativeMotion.MOTION_App_LoadConfig(_configFilePath ?? "");
            _initialized = LastLoadResult == 0;
            return LastLoadResult;
        }
    }

    /// <summary>从磁盘重载到 ConfigStore，并同步 Native MotionAppConfig。</summary>
    public static int Reload()
    {
        lock (Gate)
        {
            if (string.IsNullOrEmpty(_configFilePath))
                return 1;

            PlatformConfigInterop.PCFG_SetConfigPath(_configFilePath);
            LastLoadResult = PlatformConfigInterop.PCFG_Load();
            if (LastLoadResult == 0)
                LastLoadResult = NativeMotion.MOTION_App_ReloadConfig();

            if (LastLoadResult == 0)
                ConfigChanged?.Invoke();
            return LastLoadResult;
        }
    }

    public static bool TryGetMotionString(string key, out string value)
    {
        lock (Gate)
        {
            if (!_initialized)
            {
                value = "";
                return false;
            }
            return PlatformConfigInterop.TryGetString("motion." + key, out value);
        }
    }

    public static bool TryGetAxisKinematicsJson(out string axisAccelJson, out string axisDecelJson)
    {
        axisAccelJson = "";
        axisDecelJson = "";
        if (!TryGetMotionString("axisAccelJson", out axisAccelJson))
            axisAccelJson = "";
        if (!TryGetMotionString("axisDecelJson", out axisDecelJson))
            axisDecelJson = "";
        return !string.IsNullOrWhiteSpace(axisAccelJson) || !string.IsNullOrWhiteSpace(axisDecelJson);
    }

    public static bool TryGetToolSettings(out MotionToolSettings settings)
    {
        settings = default;
        if (!TryGetMotionString("toolOffsetJson", out var offset) || string.IsNullOrWhiteSpace(offset))
            offset = "[0,0,0]";
        if (!TryGetMotionString("rotAxis", out var rotAxis) || string.IsNullOrWhiteSpace(rotAxis))
            rotAxis = "3";
        if (!TryGetMotionString("rotAbout", out var rotAbout) || string.IsNullOrWhiteSpace(rotAbout))
            rotAbout = "Z";
        settings = new MotionToolSettings
        {
            ToolOffsetJson = offset,
            RotAxis = rotAxis,
            RotAbout = rotAbout
        };
        return true;
    }
}

public readonly struct MotionToolSettings
{
    public string ToolOffsetJson { get; init; }
    public string RotAxis { get; init; }
    public string RotAbout { get; init; }
}