using System.Diagnostics;
using System.Text.Json;
using MotionFlow.Core;
using MotionFlow.Interop;
using PlatformFoundation.Logging;

namespace MotionFlow.Studio.Services;

/// <summary>结构化诊断日志（落盘到 MotionFlow.Studio app 日志），用于复现崩溃而非猜测。</summary>
internal static class StudioDiagnostics
{
    public static void EnsureLog() => StudioLogging.EnsureInitialized();

    public static void Info(string category, string message)
    {
        EnsureLog();
        if (LoggingHost.IsInitialized)
            AppLog.Info(category, message);
    }

    public static void Warn(string category, string message)
    {
        EnsureLog();
        if (LoggingHost.IsInitialized)
            AppLog.Warn(category, message);
    }

    public static void Error(string category, string message)
    {
        EnsureLog();
        if (LoggingHost.IsInitialized)
            AppLog.Error(category, message);
    }

    public static void Error(Exception ex, string category, string message, object? data = null)
    {
        EnsureLog();
        if (!LoggingHost.IsInitialized)
            return;

        var extra = data is null ? "" : " data=" + JsonSerializer.Serialize(data);
        AppLog.Error(category, $"{message}{extra} type={ex.GetType().FullName} msg={ex.Message}");
        if (ex.InnerException is not null)
            AppLog.Error(category, $"inner={ex.InnerException.GetType().FullName}: {ex.InnerException.Message}");
        var stack = ex.ToString();
        if (stack.Length > 12000)
            stack = stack[..12000] + "…(truncated)";
        AppLog.Error(category, stack);
    }

    public static void LogUnhandled(string source, Exception ex, bool isTerminating = false)
    {
        Error(ex, source, isTerminating ? "未处理异常(进程即将退出)" : "未处理异常");
        MemorySnapshot("after-unhandled");
    }

    public static void MemorySnapshot(string tag)
    {
        try
        {
            var p = Process.GetCurrentProcess();
            Info("Memory",
                $"{tag} wsMb={p.WorkingSet64 / (1024 * 1024)} privateMb={p.PrivateMemorySize64 / (1024 * 1024)} managedMb={GC.GetTotalMemory(false) / (1024 * 1024)}");
        }
        catch (Exception ex)
        {
            Warn("Memory", $"snapshot failed tag={tag}: {ex.Message}");
        }
    }

    public static void LogFlowNativeStart(int flowJsonChars, int nodeCountHint = -1)
    {
        MemorySnapshot("flow-run-start");
        Info("FlowNative",
            $"Run begin flowJsonChars={flowJsonChars}" +
            (nodeCountHint >= 0 ? $" nodesHint={nodeCountHint}" : ""));
    }

    public static void LogFlowNativeResult(NativeFlowRunResult result)
    {
        Info("FlowNative",
            $"Run end success={result.Success} stoppedByUser={result.StoppedByUser} executed={result.ExecutedNodes}/{result.TotalNodes} reportChars={result.ReportJson?.Length ?? 0} error={result.Error}");
        MemorySnapshot("flow-run-end");
    }

    public static void LogReportHydrateStart(int reportChars)
    {
        Info("FlowNative", $"Report hydrate begin chars={reportChars}");
        MemorySnapshot("report-hydrate-start");
    }

    public static void LogReportHydrateEnd(int wireSnapshots, int edgeData, int portOutputs, long elapsedMs)
    {
        Info("FlowNative",
            $"Report hydrate end ms={elapsedMs} wireSnapshots={wireSnapshots} edgeData={edgeData} portOutputs={portOutputs}");
        MemorySnapshot("report-hydrate-end");
    }

    public static void LogReadAxesSync(string nodeId, int cursor, int? jsonChars,
        ReadAxesHistorySync.Result? sync, int? uiTrailCount, string? error = null)
    {
        if (error is not null)
        {
            Warn("ReadAxes", $"sync fail node={nodeId} cursor={cursor} err={error}");
            return;
        }

        if (sync is null)
            return;

        var s = sync.Value;
        var large = s.NewPoses.Count >= 512 || s.Total >= 50_000 || (jsonChars ?? 0) >= 512_000;
        if (!large && s.NewPoses.Count == 0)
            return;

        Info("ReadAxes",
            $"sync node={nodeId} cursorIn={cursor} ackTotal={s.AckTotal} total={s.Total} window={s.TrailWindow} newPoses={s.NewPoses.Count} jsonChars={jsonChars} uiTrail={uiTrailCount}");
        if (large)
            MemorySnapshot("readaxes-sync-large");
    }
}