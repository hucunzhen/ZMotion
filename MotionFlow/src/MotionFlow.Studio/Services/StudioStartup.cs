namespace MotionFlow.Studio.Services;

/// <summary>命令行启动：传入流程文件并在后台执行。</summary>
public static class StudioStartup
{
    public static string? FlowPathToLoad { get; private set; }
    public static bool RunInBackground { get; private set; }

    public static void ParseCommandLine(string[]? args = null)
    {
        FlowPathToLoad = null;
        RunInBackground = false;
        args ??= Environment.GetCommandLineArgs();

        for (var i = 1; i < args.Length; i++)
        {
            var a = args[i];
            if (a is "--run" or "-r")
            {
                RunInBackground = true;
                if (i + 1 < args.Length && !args[i + 1].StartsWith('-'))
                    FlowPathToLoad = args[++i];
            }
            else if (a is "--background" or "-b")
            {
                RunInBackground = true;
            }
            else if (!a.StartsWith('-') &&
                     (a.EndsWith(".json", StringComparison.OrdinalIgnoreCase) ||
                      a.EndsWith(".flow.json", StringComparison.OrdinalIgnoreCase)))
            {
                FlowPathToLoad = a;
            }
        }
    }
}