using MotionFlow.Interop;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio;

public partial class App : Application
{
	private readonly PlatformConfigWatchService _configWatch = new();

	public App()
	{
		StudioLogging.EnsureInitialized();
		InitializeComponent();
		AppDomain.CurrentDomain.UnhandledException += (_, e) =>
		{
			if (e.ExceptionObject is Exception ex)
				StudioDiagnostics.LogUnhandled("AppDomain", ex, e.IsTerminating);
		};
		TaskScheduler.UnobservedTaskException += (_, e) =>
		{
			StudioDiagnostics.Error(e.Exception, "Task", "未观察到的 Task 异常");
			e.SetObserved();
		};
		AppDomain.CurrentDomain.ProcessExit += (_, _) =>
			StudioDiagnostics.Info("Studio", "ProcessExit");
		Services.StudioStartup.ParseCommandLine();
		MotionAppConfigLoader.LoadDefaultConfig();
		_configWatch.Start();
	}

	protected override Window CreateWindow(IActivationState? activationState)
	{
		return new Window(new MainPage())
		{
			Title = "MotionFlow Studio",
			Width = 1180,
			Height = 720,
			MinimumWidth = 900,
			MinimumHeight = 520
		};
	}
}