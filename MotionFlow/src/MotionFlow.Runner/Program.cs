using MotionFlow.Core;

if (args.Length == 0 || args.Contains("-h") || args.Contains("--help"))
{
    Console.WriteLine("""
        MotionFlow.Runner — 后台运行流程 JSON（无界面）

        用法:
          MotionFlow.Runner.exe <flow.json>
          MotionFlow.Runner.exe --run <flow.json>

        退出码: 0 成功，1 失败，2 参数/文件错误
        """);
    return args.Length == 0 ? 2 : 0;
}

string? path = null;
for (var i = 0; i < args.Length; i++)
{
    if (args[i] is "--run" or "-r" && i + 1 < args.Length)
        path = args[++i];
    else if (!args[i].StartsWith('-') && (args[i].EndsWith(".json", StringComparison.OrdinalIgnoreCase) ||
                                          args[i].EndsWith(".flow.json", StringComparison.OrdinalIgnoreCase)))
        path = args[i];
}

if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
{
    Console.Error.WriteLine("找不到流程文件: " + path);
    return 2;
}

var catalog = OperatorCatalog.LoadFromNative();
Console.WriteLine("—— MotionFlow.Runner ——");
Console.WriteLine(path);

try
{
    var result = FlowRunner.RunFile(path, catalog, line => Console.WriteLine(line));
    Console.WriteLine(result.Success
        ? $"成功: {result.ExecutedNodes}/{result.TotalNodes} 节点"
        : $"失败: {result.Error}");
    return result.Success ? 0 : 1;
}
catch (Exception ex)
{
    Console.Error.WriteLine("错误: " + ex.Message);
    return 1;
}