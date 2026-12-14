using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace MotionFlow.Interop;

public static class NativeMotion
{
    private const string DllName = "MotionOperatorNative";

    [StructLayout(LayoutKind.Sequential)]
    public struct FlowRunResult
    {
        public int Success;
        public int ExecutedNodes;
        public int TotalNodes;
        public int StoppedByUser;
    }

    public const int FlowRunIdle = 0;
    public const int FlowRunRunning = 1;
    public const int FlowRunPaused = 2;
    public const int FlowRunStopped = 3;

    [UnmanagedFunctionPointer(CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    public delegate void MotionFlowStepLogFn(IntPtr stepJsonUtf8, IntPtr userData);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_GetVersion();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_App_LoadConfig(string? configPathUtf8);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_App_ReloadConfig();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_GetOperatorCatalogJson();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_FlowEngine_Create();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_FlowEngine_Free(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int MOTION_FlowEngine_LoadFromJson(IntPtr handle, IntPtr flowJsonUtf8);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_FlowEngine_SetStepLogCallback(
        IntPtr handle, MotionFlowStepLogFn? fn, IntPtr userData);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern FlowRunResult MOTION_FlowEngine_Run(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_FlowEngine_RequestPause(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_FlowEngine_Resume(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_FlowEngine_RequestStop(IntPtr handle, int stopMotion);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_FlowEngine_GetRunState(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_FlowEngine_GetLastError(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_FlowEngine_GetLastReportJson(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_Runtime_ReadAxes(int axisCount, int includeVelocity);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_Runtime_GetLastAxisDataJson();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_Runtime_GetLastError();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_Runtime_IsBoardConnected();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_Runtime_InvokeOperator(string operatorTypeUtf8, string paramsJsonUtf8);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_Runtime_GetLastMessage();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_Runtime_GetLastDataJson();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern void MOTION_ReadAxesHistory_ClearAll();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_ReadAxesHistory_Sync(string nodeIdUtf8, UIntPtr cursor);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_Monitor_ShouldWatchEstopInFlow();

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern int MOTION_Monitor_PollEstop(out int outActive);

    [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
    public static extern IntPtr MOTION_VerifyHelicalSpTest();

    /// <summary>Native 返回的 <c>const char*</c> 均为 UTF-8（含 JSON 与中文错误信息）。</summary>
    public static string PtrToString(IntPtr ptr)
        => ptr == IntPtr.Zero ? "" : Marshal.PtrToStringUTF8(ptr) ?? "";

    public static int MOTION_FlowEngine_LoadFromJsonUtf8(IntPtr handle, string flowJsonUtf8)
    {
        var bytes = Encoding.UTF8.GetBytes(flowJsonUtf8);
        var buf = new byte[bytes.Length + 1];
        bytes.CopyTo(buf, 0);
        var ptr = Marshal.AllocCoTaskMem(buf.Length);
        try
        {
            Marshal.Copy(buf, 0, ptr, buf.Length);
            return MOTION_FlowEngine_LoadFromJson(handle, ptr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(ptr);
        }
    }
}

public sealed class NativeFlowEngine : IDisposable
{
    private IntPtr _handle;
    private bool _disposed;
    private NativeMotion.MotionFlowStepLogFn? _pinnedCallback;
    private GCHandle _callbackTargetHandle;

    public NativeFlowEngine()
    {
        NativeLibraryBootstrap.Ensure();
        _handle = NativeMotion.MOTION_FlowEngine_Create();
        if (_handle == IntPtr.Zero)
            throw new InvalidOperationException("Failed to create native flow engine.");
    }

    public void LoadFromJson(string json)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var rc = NativeMotion.MOTION_FlowEngine_LoadFromJsonUtf8(_handle, json);
        if (rc != 0)
            throw new InvalidOperationException(
                NativeMotion.PtrToString(NativeMotion.MOTION_FlowEngine_GetLastError(_handle)));
    }

    public NativeFlowRunResult Run(Action<string>? onStepJson = null)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ClearStepCallback();
        if (onStepJson is not null)
        {
            _callbackTargetHandle = GCHandle.Alloc(onStepJson);
            _pinnedCallback = OnStepNative;
            NativeMotion.MOTION_FlowEngine_SetStepLogCallback(
                _handle, _pinnedCallback, GCHandle.ToIntPtr(_callbackTargetHandle));
        }
        else
        {
            NativeMotion.MOTION_FlowEngine_SetStepLogCallback(_handle, null, IntPtr.Zero);
        }

        var r = NativeMotion.MOTION_FlowEngine_Run(_handle);
        ClearStepCallback();
        return new NativeFlowRunResult
        {
            Success = r.Success != 0,
            ExecutedNodes = r.ExecutedNodes,
            TotalNodes = r.TotalNodes,
            StoppedByUser = r.StoppedByUser != 0,
            Error = NativeMotion.PtrToString(NativeMotion.MOTION_FlowEngine_GetLastError(_handle)),
            ReportJson = NativeMotion.PtrToString(NativeMotion.MOTION_FlowEngine_GetLastReportJson(_handle))
        };
    }

    public void RequestPause() => NativeMotion.MOTION_FlowEngine_RequestPause(_handle);

    public void Resume() => NativeMotion.MOTION_FlowEngine_Resume(_handle);

    public void RequestStop(bool stopMotion) =>
        NativeMotion.MOTION_FlowEngine_RequestStop(_handle, stopMotion ? 1 : 0);

    public int GetRunState() => NativeMotion.MOTION_FlowEngine_GetRunState(_handle);

    private void OnStepNative(IntPtr stepJsonUtf8, IntPtr userData)
    {
        if (userData == IntPtr.Zero)
            return;
        var target = GCHandle.FromIntPtr(userData).Target as Action<string>;
        if (target is null)
            return;
        var json = NativeMotion.PtrToString(stepJsonUtf8);
        if (!string.IsNullOrEmpty(json))
            target(json);
    }

    private void ClearStepCallback()
    {
        if (_pinnedCallback is not null)
            NativeMotion.MOTION_FlowEngine_SetStepLogCallback(_handle, null, IntPtr.Zero);
        _pinnedCallback = null;
        if (_callbackTargetHandle.IsAllocated)
            _callbackTargetHandle.Free();
    }

    public void Dispose()
    {
        if (_disposed)
            return;
        ClearStepCallback();
        if (_handle != IntPtr.Zero)
        {
            NativeMotion.MOTION_FlowEngine_Free(_handle);
            _handle = IntPtr.Zero;
        }
        _disposed = true;
        GC.SuppressFinalize(this);
    }
}

public sealed class NativeFlowRunResult
{
    public bool Success { get; init; }
    public int ExecutedNodes { get; init; }
    public int TotalNodes { get; init; }
    public bool StoppedByUser { get; init; }
    public string Error { get; init; } = "";
    public string ReportJson { get; init; } = "{}";
}

public static class NativeRuntimeAxes
{
    public static bool IsConnected
    {
        get
        {
            NativeLibraryBootstrap.Ensure();
            return NativeMotion.MOTION_Runtime_IsBoardConnected() != 0;
        }
    }

    public static (int Rc, string AxisJson, string Error) Read(int axisCount, bool includeVelocity)
    {
        NativeLibraryBootstrap.Ensure();
        var rc = NativeMotion.MOTION_Runtime_ReadAxes(axisCount, includeVelocity ? 1 : 0);
        return (rc,
            NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastAxisDataJson()),
            NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastError()));
    }
}

public static class NativeReadAxesHistory
{
    public static void ClearAll()
    {
        NativeLibraryBootstrap.Ensure();
        NativeMotion.MOTION_ReadAxesHistory_ClearAll();
    }

    public static string Sync(string nodeId, int cursor)
    {
        NativeLibraryBootstrap.Ensure();
        return NativeMotion.PtrToString(
            NativeMotion.MOTION_ReadAxesHistory_Sync(nodeId ?? "", new UIntPtr((uint)Math.Max(0, cursor))));
    }
}

public static class MotionRuntimeInvoke
{
    public sealed record Result(
        bool Ok,
        int Rc,
        string Error,
        string Message,
        string AxisDataJson,
        string DataJson);

    public static Result Invoke(string operatorType, IReadOnlyDictionary<string, string>? parameters = null)
    {
        NativeLibraryBootstrap.Ensure();
        var paramsJson = parameters is null || parameters.Count == 0
            ? "{}"
            : JsonSerializer.Serialize(parameters);
        var rc = NativeMotion.MOTION_Runtime_InvokeOperator(operatorType, paramsJson);
        var err = NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastError());
        var msg = NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastMessage());
        var data = NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastDataJson());
        var axes = NativeMotion.PtrToString(NativeMotion.MOTION_Runtime_GetLastAxisDataJson());
        return new Result(rc == 0, rc, err, msg, axes, data);
    }
}