using System.Reflection;
using System.Runtime.InteropServices;

namespace MotionFlow.Interop;

/// <summary>从应用目录加载 MotionOperatorNative.dll / PlatformConfig.dll。</summary>
public static class NativeLibraryBootstrap
{
    private static bool _registered;

    public static void Ensure()
    {
        if (_registered)
            return;
        _registered = true;

        var rtsys = Environment.GetEnvironmentVariable("MOTION_RTSYS_HOME");
        if (string.IsNullOrWhiteSpace(rtsys))
            rtsys = @"D:\Zmotion\RTSys";
        if (Directory.Exists(rtsys))
        {
            var path = Environment.GetEnvironmentVariable("PATH") ?? "";
            if (!path.Contains(rtsys, StringComparison.OrdinalIgnoreCase))
                Environment.SetEnvironmentVariable("PATH", rtsys + Path.PathSeparator + path);
        }

        NativeLibrary.SetDllImportResolver(typeof(NativeMotion).Assembly, ResolveNativeLibrary);
    }

    private static IntPtr ResolveNativeLibrary(string name, Assembly? assembly, DllImportSearchPath? searchPath)
    {
        var baseDir = AppContext.BaseDirectory;
        if (name.Equals("MotionOperatorNative", StringComparison.OrdinalIgnoreCase)
            || name.Equals("MotionOperatorNative.dll", StringComparison.OrdinalIgnoreCase))
        {
            foreach (var path in new[]
                     {
                         Path.Combine(baseDir, "MotionOperatorNative.dll"),
                         Path.Combine(baseDir, "runtimes", "win-x64", "native", "MotionOperatorNative.dll")
                     })
            {
                if (File.Exists(path) && NativeLibrary.TryLoad(path, out var handle))
                    return handle;
            }
        }

        if (name.Equals("PlatformConfig", StringComparison.OrdinalIgnoreCase)
            || name.Equals("PlatformConfig.dll", StringComparison.OrdinalIgnoreCase))
        {
            var path = Path.Combine(baseDir, "PlatformConfig.dll");
            if (File.Exists(path) && NativeLibrary.TryLoad(path, out var handle))
                return handle;
        }

        return IntPtr.Zero;
    }
}