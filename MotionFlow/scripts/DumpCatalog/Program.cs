using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using MotionFlow.Core;
using MotionFlow.Interop;

if (args.Length > 0 && args[0] == "--test-native")
{
    var studioDir = @"D:\work\MotionFlow\native\MotionOperatorNative\x64\Debug";
    Directory.SetCurrentDirectory(studioDir);
    NativeLibrary.Load(Path.Combine(studioDir, "MotionOperatorNative.dll"));
    var json = NativeMotion.PtrToString(NativeMotion.MOTION_GetOperatorCatalogJson()) ?? "";
    var list = JsonSerializer.Deserialize<List<OperatorDef>>(json);
    Console.WriteLine($"Native catalog OK: {list!.Count} operators, head={list[0].DisplayName}");
    return;
}

if (args.Length > 0 && args[0] == "--write-json")
{
    var jsonPath = args.Length > 1
        ? args[1]
        : @"D:\work\MotionFlow\native\MotionOperatorNative\MotionOperatorCatalog.json";
    var json = JsonSerializer.Serialize(OperatorCatalog.Fallback());
    File.WriteAllText(jsonPath, json, Encoding.UTF8);
    Console.WriteLine("Wrote " + jsonPath + " (" + json.Length + " chars)");
    return;
}

Console.WriteLine("Usage: DumpCatalog --write-json [path]");