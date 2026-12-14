namespace PlatformFoundation.Logging;

public static class AppLog
{
    private static LoggingHost? _host;

    internal static void Bind(LoggingHost host) => _host = host;

    public static void Trace(string category, string message) => Write(LogLevel.Trace, category, message);
    public static void Debug(string category, string message) => Write(LogLevel.Debug, category, message);
    public static void Info(string category, string message) => Write(LogLevel.Info, category, message);
    public static void Warn(string category, string message) => Write(LogLevel.Warn, category, message);
    public static void Error(string category, string message) => Write(LogLevel.Error, category, message);

    public static void Error(Exception ex, string category, string message) =>
        Write(LogLevel.Error, category, $"{message}: {ex.Message}");

    private static void Write(LogLevel level, string category, string message)
    {
        if (_host == null)
            return;
        _host.WriteApp(level, category, message);
    }
}