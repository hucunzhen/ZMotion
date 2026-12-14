using MotionFlow.Core;
using MotionFlow.Interop;
using PlatformFoundation.Logging;

namespace MotionFlow.Studio.Services;

/// <summary>
/// 流程运行期间轮询 PlatformMonitor 急停（与运动直连无关；需 Monitor 已启动并配置 EStop 事件）。
/// </summary>
public sealed class MonitorEStopFlowGuard : IDisposable
{
    private CancellationTokenSource? _cts;
    private Task? _loop;
    private int _warnedUnavailable;

    public void Start(FlowRunSession session, Action<string> log, string? flowCorrelationId = null)
    {
        if (NativeMotion.MOTION_Monitor_ShouldWatchEstopInFlow() == 0)
            return;

        _cts = new CancellationTokenSource();
        var token = _cts.Token;
        _loop = Task.Run(async () =>
        {
            try
            {
                while (!token.IsCancellationRequested)
                {
                    if (!session.IsRunning)
                    {
                        await Task.Delay(50, token).ConfigureAwait(false);
                        continue;
                    }

                    var rc = NativeMotion.MOTION_Monitor_PollEstop(out var active);
                    if (rc != 0)
                    {
                        if (Interlocked.Exchange(ref _warnedUnavailable, 1) == 0)
                            log("Monitor 急停监视：未连上快照（请先运行 PlatformMonitor.exe，配置 monitor.events EStop）");
                    }
                    else if (active != 0)
                    {
                        session.StopWithMotion();
                        log("Monitor 急停有效 — 已请求停止流程并减速停轴");
                        OperationLog.Record("Flow", "MonitorEstopStop", "EStop",
                            correlationId: flowCorrelationId, result: OperationResult.Ok);
                        AppLog.Warn("Flow", "Monitor 急停联动停止流程");
                        break;
                    }

                    await Task.Delay(50, token).ConfigureAwait(false);
                }
            }
            catch (OperationCanceledException)
            {
                // normal shutdown
            }
        }, token);
    }

    public void Dispose()
    {
        if (_cts is null)
            return;
        try
        {
            _cts.Cancel();
            _loop?.Wait(TimeSpan.FromSeconds(2));
        }
        catch
        {
            // ignored
        }
        _cts.Dispose();
        _cts = null;
    }
}