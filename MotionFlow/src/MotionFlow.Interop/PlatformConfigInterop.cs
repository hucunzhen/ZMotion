using System.Runtime.InteropServices;
using System.Text;

namespace MotionFlow.Interop;

/// <summary>PlatformConfig.dll — 进程内配置接口（非直接读 appsettings.json 文件）。</summary>
public static class PlatformConfigInterop
{
    private const string DllName = "PlatformConfig";

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetVersion();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_SetConfigPath(string? pathUtf8);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_Load();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_Save();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetJson();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetLastError();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_GetString(string dottedPathUtf8, StringBuilder outBuf, int outCap);

    public static string PtrUtf8(IntPtr p) => p == IntPtr.Zero ? "" : Marshal.PtrToStringUTF8(p) ?? "";

    public static bool TryGetString(string dottedPath, out string value)
    {
        var sb = new StringBuilder(512);
        var rc = PCFG_GetString(dottedPath, sb, sb.Capacity);
        if (rc != 0)
        {
            value = "";
            return false;
        }
        value = sb.ToString();
        return true;
    }
}