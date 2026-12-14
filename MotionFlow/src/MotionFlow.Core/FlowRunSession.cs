using MotionFlow.Interop;

namespace MotionFlow.Core;

/// <summary>可暂停 / 继续 / 中断的流程运行会话（引擎句柄在运行完成前保持有效）。</summary>
public sealed class FlowRunSession : IDisposable
{
    private readonly NativeFlowEngine _engine = new();
    private Task<NativeFlowRunResult>? _runTask;
    private bool _disposed;

    public bool IsRunning => _runTask is { IsCompleted: false };

    public Task<NativeFlowRunResult> StartAsync(
        string flowJson,
        IReadOnlyList<OperatorDef>? catalog = null,
        Action<string>? onLogLine = null,
        Action<string>? onStepJson = null)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (IsRunning)
            throw new InvalidOperationException("已有流程在运行");

        catalog ??= OperatorCatalog.LoadFromNative();
        _engine.LoadFromJson(flowJson);
        _runTask = Task.Run(() =>
        {
            try
            {
                return _engine.Run(stepJson =>
                {
                    onStepJson?.Invoke(stepJson);
                    if (onLogLine is null)
                        return;
                    foreach (var line in FlowRunReportLog.FormatStep(stepJson, catalog))
                        onLogLine(line);
                });
            }
            catch (Exception ex)
            {
                throw new InvalidOperationException("MOTION_FlowEngine_Run 调用失败", ex);
            }
        });
        return _runTask;
    }

    public void Pause() => _engine.RequestPause();

    public void Resume() => _engine.Resume();

    /// <summary>中断流程（当前算子跑完后停住，不自动停轴）。</summary>
    public void Interrupt() => _engine.RequestStop(stopMotion: false);

    /// <summary>停止流程并对板卡减速停轴。</summary>
    public void StopWithMotion() => _engine.RequestStop(stopMotion: true);

    public int GetRunState() => _engine.GetRunState();

    public void Dispose()
    {
        if (_disposed)
            return;
        if (IsRunning)
            _engine.RequestStop(stopMotion: false);
        try
        {
            _runTask?.Wait(TimeSpan.FromSeconds(30));
        }
        catch (AggregateException ex)
        {
            _ = ex; // dispose：上层应已记录；不在 Core 引 logging
        }

        _engine.Dispose();
        _disposed = true;
    }
}