using System.Text;
using PlatformMonitor.Viewer.Native;

namespace PlatformMonitor.Viewer;

/// <summary>等待已安装的 PlatformMonitor 就绪并连接快照（不重起系统级 Monitor）。</summary>
public static class MonitorAutoConnect
{
    public const int DefaultTimeoutMs = 60000;

    public static int AttachWait(int timeoutMs = DefaultTimeoutMs) =>
        MonitorClientNative.PMON_Client_AttachWait(timeoutMs);

    public static bool TryPing(out string message)
    {
        var sb = new StringBuilder(256);
        var rc = MonitorClientNative.PMON_Client_Ping(sb, sb.Capacity);
        message = sb.ToString();
        return rc >= 0 && rc == 0;
    }

    /// <summary>AttachWait + Ping；用于窗口 Loaded 自动连接。</summary>
    public static async Task<(bool Ok, string Status)> ConnectAsync(
        int timeoutMs = DefaultTimeoutMs,
        Action<string>? reportStatus = null,
        CancellationToken cancellationToken = default)
    {
        reportStatus?.Invoke("正在等待 PlatformMonitor…");
        try
        {
            var attachRc = await Task.Run(() => AttachWait(timeoutMs), cancellationToken).ConfigureAwait(true);
            if (attachRc != 0)
                return (false, $"Monitor 未就绪（{timeoutMs}ms 内无快照；请先启动同版本 PlatformMonitor）");

            var sb = new StringBuilder(256);
            var pingRc = await Task.Run(() => MonitorClientNative.PMON_Client_Ping(sb, sb.Capacity), cancellationToken)
                .ConfigureAwait(true);
            if (pingRc < 0)
                return (false, $"管道未就绪 rc={pingRc}");
            if (pingRc != 0)
                return (false, $"Ping rc={pingRc}: {sb}");

            return (true, string.IsNullOrWhiteSpace(sb.ToString()) ? "已连接 Monitor" : sb.ToString());
        }
        catch (EntryPointNotFoundException ex)
        {
            return (false, "PlatformMonitorClient.dll 过旧（" + ex.Message + "）。请重编 native 或运行 dev-run.ps1 同步 DLL。");
        }
        catch (DllNotFoundException ex)
        {
            return (false, "缺少 PlatformMonitorClient.dll: " + ex.Message);
        }
    }
}