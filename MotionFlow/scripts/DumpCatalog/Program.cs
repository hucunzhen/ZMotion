using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using MotionFlow.Core;
using MotionFlow.Interop;

if (args.Length > 0 && args[0] == "--test-native")
{
    var studioDir = @"D:\work\ZMotion\MotionFlow\native\MotionOperatorNative\x64\Debug";
    Directory.SetCurrentDirectory(studioDir);
    NativeLibrary.Load(Path.Combine(studioDir, "MotionOperatorNative.dll"));
    var json = NativeMotion.PtrToString(NativeMotion.MOTION_GetOperatorCatalogJson()) ?? "";
    var doc = OperatorCatalog.ParseDocument(json);
    Console.WriteLine($"Native catalog OK: {doc.Operators.Count} operators, head={doc.Operators[0].DisplayName}");
    return;
}

if (args.Length > 0 && args[0] == "--write-json")
{
    var jsonPath = args.Length > 1
        ? args[1]
        : Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\native\MotionOperatorNative\MotionOperatorCatalog.json"));
    Console.WriteLine("Use scripts/build-operator-catalog.py to regenerate catalog (single source).");
    Console.WriteLine("Would-be path: " + jsonPath);
    var embedded = OperatorCatalog.Fallback();
    var outJson = JsonSerializer.Serialize(new OperatorCatalogDocument
    {
        Version = 1,
        Categories = new Dictionary<string, string>(OperatorCatalog.Categories),
        Operators = embedded.ToList()
    }, new JsonSerializerOptions { WriteIndented = true });
    File.WriteAllText(jsonPath + ".dump.json", outJson, Encoding.UTF8);
    Console.WriteLine("Wrote dump only: " + jsonPath + ".dump.json");
    return;
}

Console.WriteLine("Usage: DumpCatalog --test-native | --write-json [path]");
