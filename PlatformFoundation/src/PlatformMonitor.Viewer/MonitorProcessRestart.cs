using System.Diagnostics;
using System.IO;

namespace PlatformMonitor.Viewer;

/// <summary>结束并重新启动同目录下的 PlatformMonitor.exe（Viewer 自身不退出）。</summary>
public static class MonitorProcessRestart
{
    public static string ResolveMonitorExePath()
    {
        var exe = Path.Combine(AppContext.BaseDirectory, "PlatformMonitor.exe");
        return Path.GetFullPath(exe);
    }

    public static (bool Ok, string Message) StopRunningInstances(int waitExitMs = 8000)
    {
        var killed = 0;
        foreach (var proc in Process.GetProcessesByName("PlatformMonitor"))
        {
            try
            {
                if (proc.HasExited)
                    continue;
                proc.Kill(entireProcessTree: true);
                if (!proc.WaitForExit(waitExitMs))
                    return (false, $"PlatformMonitor (pid {proc.Id}) 在 {waitExitMs}ms 内未退出");
                killed++;
            }
            catch (Exception ex)
            {
                return (false, $"无法结束 PlatformMonitor (pid {proc.Id})：{ex.Message}");
            }
            finally
            {
                proc.Dispose();
            }
        }

        return (true, killed == 0 ? "未检测到运行中的 PlatformMonitor" : $"已结束 {killed} 个 PlatformMonitor 进程");
    }

    public static (bool Ok, string Message) StartMonitor(string configPath, bool background = true)
    {
        var exePath = ResolveMonitorExePath();
        if (!File.Exists(exePath))
            return (false, $"未找到 {exePath}");

        configPath = Path.GetFullPath(configPath);
        if (!File.Exists(configPath))
            return (false, $"配置文件不存在：{configPath}");

        var args = background
            ? $"--background --config \"{configPath}\""
            : $"--config \"{configPath}\"";

        try
        {
            var psi = new ProcessStartInfo
            {
                FileName = exePath,
                Arguments = args,
                WorkingDirectory = Path.GetDirectoryName(exePath) ?? AppContext.BaseDirectory,
                UseShellExecute = false,
            };
            var p = Process.Start(psi);
            p?.Dispose();
            return (true, $"已启动 PlatformMonitor（config={configPath}）");
        }
        catch (Exception ex)
        {
            return (false, $"启动失败：{ex.Message}");
        }
    }

    public static async Task<(bool Ok, string Status)> RestartAndConnectAsync(
        string configPath,
        Action<string>? reportStatus = null,
        int connectTimeoutMs = MonitorAutoConnect.DefaultTimeoutMs,
        CancellationToken cancellationToken = default)
    {
        reportStatus?.Invoke("正在断开快照…");
        var (stopOk, stopMsg) = await Task.Run(() => StopRunningInstances(), cancellationToken).ConfigureAwait(true);
        if (!stopOk)
            return (false, stopMsg);

        reportStatus?.Invoke(stopMsg);
        await Task.Delay(400, cancellationToken).ConfigureAwait(true);

        var (startOk, startMsg) = StartMonitor(configPath);
        if (!startOk)
            return (false, startMsg);

        reportStatus?.Invoke(startMsg);
        return await MonitorAutoConnect.ConnectAsync(connectTimeoutMs, reportStatus, cancellationToken).ConfigureAwait(true);
    }
}