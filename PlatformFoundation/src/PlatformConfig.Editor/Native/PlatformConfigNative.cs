using System.Runtime.InteropServices;
using System.Text;

namespace PlatformConfig.Editor.Native;

internal static class PlatformConfigNative
{
    private const string Dll = "PlatformConfig";

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetVersion();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_SetConfigPath([MarshalAs(UnmanagedType.LPUTF8Str)] string? pathUtf8);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_Load();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_Save();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetJson();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PCFG_SetJson([MarshalAs(UnmanagedType.LPUTF8Str)] string jsonUtf8);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PCFG_GetLastError();

    public static string PtrUtf8(IntPtr p) => p == IntPtr.Zero ? "" : Marshal.PtrToStringUTF8(p) ?? "";

    public static void EnsureConfigPath(string configFileFullPath)
    {
        PCFG_SetConfigPath(configFileFullPath);
    }
}