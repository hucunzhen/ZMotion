using System.IO;
using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal static class ConfigMerger
{
    /// <summary>把 template 里存在、target 里缺失的键递归并入 target（不覆盖已有值）。</summary>
    public static bool MergeMissingKeys(JsonObject target, JsonObject template)
    {
        var changed = false;
        foreach (var prop in template)
        {
            if (!target.TryGetPropertyValue(prop.Key, out var existing) || existing is null)
            {
                target[prop.Key] = prop.Value?.DeepClone();
                changed = true;
                continue;
            }
            if (existing is JsonObject tObj && prop.Value is JsonObject sObj && MergeMissingKeys(tObj, sObj))
                changed = true;
        }
        return changed;
    }

    public static bool MergeFileFromTemplate(string templatePath, string destPath)
    {
        if (!File.Exists(templatePath) || !File.Exists(destPath))
            return false;
        var template = JsonNode.Parse(File.ReadAllText(templatePath)) as JsonObject;
        var dest = JsonNode.Parse(File.ReadAllText(destPath)) as JsonObject;
        if (template is null || dest is null)
            return false;
        if (!MergeMissingKeys(dest, template))
            return false;
        File.WriteAllText(destPath, dest.ToJsonString(ConfigJsonDocument.FormatOptions) + Environment.NewLine);
        return true;
    }

    /// <summary>CLI: PlatformConfig.Editor.exe --merge-config template.json dest.json</summary>
    public static int TryRunMergeCli(string[] args)
    {
        if (args.Length < 3 ||
            !string.Equals(args[0], "--merge-config", StringComparison.OrdinalIgnoreCase))
            return -1;
        var template = args[1];
        var dest = args[2];
        try
        {
            if (!File.Exists(dest) || !File.Exists(template))
                return 2;
            return MergeFileFromTemplate(template, dest) ? 0 : 1;
        }
        catch
        {
            return 3;
        }
    }
}