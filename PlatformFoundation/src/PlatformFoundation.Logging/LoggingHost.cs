namespace PlatformFoundation.Logging;

public sealed class LoggingHost : IDisposable
{
    private static LoggingHost? _instance;

    public static LoggingHost Instance =>
        _instance ?? throw new InvalidOperationException("Call LoggingHost.Initialize first.");

    public static bool IsInitialized => _instance != null;

    public static void Initialize(string applicationName, string? configFilePath = null, LoggingOptions? optionsOverride = null)
    {
        if (_instance != null)
            return;
        var options = optionsOverride ?? LoggingOptionsLoader.Load(configFilePath);
        _instance = new LoggingHost(applicationName, options);
        AppLog.Bind(_instance);
        OperationLog.Bind(_instance);
    }

    public static void Shutdown()
    {
        _instance?.Dispose();
        _instance = null;
    }

    private readonly string _applicationName;
    private readonly LoggingOptions _options;
    private readonly string _logRoot;
    private DailyFileSink? _appSink;
    private DailyFileSink? _auditSink;

    public string ApplicationName => _applicationName;
    public string LogRoot => _logRoot;
    public LoggingOptions Options => _options;

    public event Action<string>? AppLineWritten;

    private LoggingHost(string applicationName, LoggingOptions options)
    {
        _applicationName = applicationName;
        _options = options;
        _logRoot = LogPaths.ResolveLogRoot(options.Directory);
        if (options.App.Enabled)
        {
            var folder = LogPaths.AppLogFolder(_logRoot, applicationName);
            _appSink = new DailyFileSink(folder, ".log", options.App.MaxFileMb);
        }
        if (options.Audit.Enabled)
        {
            var folder = LogPaths.AuditLogFolder(_logRoot, applicationName);
            _auditSink = new DailyFileSink(folder, ".oplog", options.Audit.MaxFileMb);
        }

        LogRetention.Prune(_logRoot, applicationName, options.App.MaxDays, options.Audit.MaxDays);
    }

    internal bool ShouldLog(LogLevel level) => level >= _options.App.Level;

    internal void WriteApp(LogLevel level, string category, string message)
    {
        if (_appSink == null || !ShouldLog(level))
            return;
        var ts = DateTimeOffset.Now.ToString("yyyy-MM-ddTHH:mm:ss.fffzzz");
        var line = $"{ts} [{level.ToString().ToUpperInvariant()}] [{category}] {message}";
        _appSink.WriteLine(line);
        AppLineWritten?.Invoke(line);
    }

    internal void WriteAudit(string jsonLine)
    {
        _auditSink?.WriteLine(jsonLine);
    }

    public void Dispose()
    {
        _appSink?.Dispose();
        _auditSink?.Dispose();
    }
}