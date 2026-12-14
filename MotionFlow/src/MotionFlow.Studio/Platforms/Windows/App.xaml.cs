using Microsoft.UI.Xaml;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.WinUI;

public partial class App : MauiWinUIApplication
{
	public App()
	{
		StudioLogging.EnsureInitialized();
		InitializeComponent();
		UnhandledException += (_, e) =>
		{
			StudioDiagnostics.Error(e.Exception, "WinUI", "未处理 WinUI 异常");
			StudioDiagnostics.MemorySnapshot("winui-unhandled");
		};
	}

	protected override MauiApp CreateMauiApp() => MauiProgram.CreateMauiApp();
}