namespace MotionFlow.Interop;

public static class MotionAppConfigLoader
{
    public static string? LastLoadedPath => PlatformConfigService.ConfigFilePath;
    public static int LastLoadResult => PlatformConfigService.LastLoadResult;

    public static string? ResolveConfigPath() => AppsettingsPathResolver.Resolve();

    /// <summary>启动：PCFG_Load + Native；运行期读配置一律走 <see cref="PlatformConfigService"/>。</summary>
    public static void LoadDefaultConfig(string? configFilePath = null) =>
        PlatformConfigService.Initialize(configFilePath);
}