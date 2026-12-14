using MotionFlow.Interop;

namespace MotionFlow.Core;

/// <summary>无 UI 运行流程（Native 引擎）。</summary>
public static class FlowRunner
{
    public static NativeFlowRunResult RunJson(
        string flowJson,
        IReadOnlyList<OperatorDef>? catalog = null,
        Action<string>? onLogLine = null,
        Action<string>? onStepJson = null)
    {
        NativeLibraryBootstrap.Ensure();
        catalog ??= OperatorCatalog.LoadFromNative();

        using var engine = new NativeFlowEngine();
        engine.LoadFromJson(flowJson);
        return engine.Run(stepJson =>
        {
            onStepJson?.Invoke(stepJson);
            if (onLogLine is null)
                return;
            foreach (var line in FlowRunReportLog.FormatStep(stepJson, catalog))
                onLogLine(line);
        });
    }

    public static NativeFlowRunResult RunFile(
        string filePath,
        IReadOnlyList<OperatorDef>? catalog = null,
        Action<string>? onLogLine = null)
    {
        var json = File.ReadAllText(filePath);
        return RunJson(json, catalog, onLogLine);
    }

    public static Task<NativeFlowRunResult> RunFileBackgroundAsync(
        string filePath,
        IReadOnlyList<OperatorDef>? catalog = null,
        Action<string>? onLogLine = null,
        CancellationToken cancellationToken = default)
        => Task.Run(() => RunFile(filePath, catalog, onLogLine), cancellationToken);
}