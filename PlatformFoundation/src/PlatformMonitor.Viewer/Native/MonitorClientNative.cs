using System.Runtime.InteropServices;
using System.Text;

namespace PlatformMonitor.Viewer.Native;

internal static class Utf8Fixed
{
    public static string Read(byte[]? bytes)
    {
        if (bytes is null || bytes.Length == 0)
            return "";
        var len = Array.IndexOf(bytes, (byte)0);
        if (len < 0)
            len = bytes.Length;
        return Encoding.UTF8.GetString(bytes, 0, len);
    }
}

[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct PmonAxisView
{
    public float Mpos;
    public float Dpos;
    public float Mspeed;
    public byte Idle;
    public byte R0;
    public byte R1;
    public byte R2;
    public int Alarm;
}

[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct PmonSparseSampleView
{
    public ushort CatalogId;
    public ushort R0;
    public float Value;
    public int Ok;
    public byte Kind;
    public byte Stale;
    public ushort R1;
    public ulong LastUpdateUs;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 48)]
    public byte[] NameBytes;

    public string Utf8Name => Utf8Fixed.Read(NameBytes);
}

[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct PmonSampleView
{
    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 48)]
    public byte[] NameBytes;

    public float Value;
    public int Ok;
    public byte Kind;
    public byte S0;
    public byte S1;
    public byte S2;

    public string Utf8Name => Utf8Fixed.Read(NameBytes);
}

[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct PmonEventView
{
    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 48)]
    public byte[] NameBytes;

    public byte Level;
    public byte Latched;
    public byte R0;
    public byte R1;
    public uint FireCount;
    public ulong LastFireUs;

    public string Utf8Name => Utf8Fixed.Read(NameBytes);
}

/// <summary>必须与 native/PlatformMonitorClient/MonitorClientExport.h 中 PmonSnapshotView 布局一致。</summary>
[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct PmonSnapshotView
{
    public uint Sequence;
    public uint SnapshotVersion;
    public uint AxisCount;
    public uint SampleCount;
    public ulong TimestampUs;
    public uint Connected;
    public uint EstopActive;
    public uint DigitalInBits;
    public int LastCmdRc;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 160)]
    public byte[] LastMessageBytes;

    public uint EventCount;
    public uint EventQueueSeq;
    public uint SparseSampleCount;
    public uint CatalogCount;
    public uint ExclusiveActive;
    public uint ExclusiveHolderPid;
    public ulong ExclusiveAcquiredUs;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 96)]
    public byte[] ExclusiveHolderLabelBytes;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 64)]
    public byte[] ExclusiveHolderProcessBytes;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 32)]
    public PmonAxisView[] Axes;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 24)]
    public PmonSampleView[] Samples;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 128)]
    public PmonSparseSampleView[] SparseSamples;

    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)]
    public PmonEventView[] Events;

    public string Utf8LastMessage => Utf8Fixed.Read(LastMessageBytes);
    public string Utf8ExclusiveLabel => Utf8Fixed.Read(ExclusiveHolderLabelBytes);
    public string Utf8ExclusiveProcess => Utf8Fixed.Read(ExclusiveHolderProcessBytes);

    public static PmonSnapshotView Create()
    {
        var snap = new PmonSnapshotView
        {
            LastMessageBytes = new byte[160],
            ExclusiveHolderLabelBytes = new byte[96],
            ExclusiveHolderProcessBytes = new byte[64],
            Axes = new PmonAxisView[32],
            Samples = new PmonSampleView[24],
            SparseSamples = new PmonSparseSampleView[128],
            Events = new PmonEventView[16],
        };
        for (var i = 0; i < snap.Samples.Length; i++)
            snap.Samples[i].NameBytes = new byte[48];
        for (var i = 0; i < snap.SparseSamples.Length; i++)
            snap.SparseSamples[i].NameBytes = new byte[48];
        for (var i = 0; i < snap.Events.Length; i++)
            snap.Events[i].NameBytes = new byte[48];
        return snap;
    }
}

public static class MonitorClientNative
{
    private const string Dll = "PlatformMonitorClient.dll";

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_Attach();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_AttachWait(int timeoutMs);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern void PMON_Client_Detach();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_ReadSnapshot(ref PmonSnapshotView snapshot);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_Ping(StringBuilder msgBuf, int msgCap);

    /// <summary>清除指定事件的 latch（经 Monitor 管道 AckEvent，clearLatch=1）。</summary>
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_AckEvent(int eventIndex);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_ReloadConfig();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_ReloadConfigMsg(StringBuilder msgBuf, int msgCap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_ReloadConfigPathMsg(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? configPathUtf8,
        StringBuilder msgBuf,
        int msgCap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetSampleCatalogEnabled(int catalogIndex, int enabled);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_PollSample(int catalogIndex);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_PollSampleByName(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string nameOrPollKeyUtf8);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_PollAllManual();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_Stop(int emergency);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_StopEx(int emergency, int axis);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_MoveAbs(int axisCount, float[] positions, float speed);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_Reconnect();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetOp(int bit, int value);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_Jog(int axis, int direction, float speed);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_Datum(int axis, int mode);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_MoveRel(int axis, float delta, float speed);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetAxisParams(int axis, float speed, float accel, float decel, float units);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetTable(int index, float value);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetVr(int index, float value);

    public const int LimitOmitI = 0x7FFFFFFF;
    public const float LimitOmitF = -1e30f;

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_ReadLimits(int axis, StringBuilder msgBuf, int msgCap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_SetLimits(int axis, int fwdIn, int revIn, int datumIn, float fsLimit,
        float rsLimit);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr PMON_Client_Version();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public static extern int PMON_Client_AcquireExclusive(string? labelUtf8, out ulong leaseToken);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_ReleaseExclusive();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int PMON_Client_ForceReleaseExclusive();
}