using System.Text.Json;
using System.Text.Json.Serialization;

namespace MotionFlow.Studio.Services;

public sealed class FlowDirectoryEntry
{
    public string FullPath { get; init; } = "";

    public string FileName => Path.GetFileName(FullPath);
}

/// <summary>记住上次打开的流程目录。</summary>
public static class FlowFolderStore
{
    private static string StorePath =>
        Path.Combine(FileSystem.AppDataDirectory, "flow-workspace-folder.json");

    public static string? LoadFolder()
    {
        try
        {
            if (!File.Exists(StorePath))
                return null;
            var json = File.ReadAllText(StorePath);
            var dto = JsonSerializer.Deserialize<FolderDto>(json);
            var path = dto?.Folder;
            if (string.IsNullOrWhiteSpace(path) || !Directory.Exists(path))
                return null;
            return Path.GetFullPath(path);
        }
        catch
        {
            return null;
        }
    }

    public static void SaveFolder(string fullPath)
    {
        if (string.IsNullOrWhiteSpace(fullPath))
            return;
        try
        {
            fullPath = Path.GetFullPath(fullPath);
            if (!Directory.Exists(fullPath))
                return;
            Directory.CreateDirectory(FileSystem.AppDataDirectory);
            var json = JsonSerializer.Serialize(new FolderDto { Folder = fullPath },
                new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(StorePath, json);
        }
        catch
        {
            // ignore
        }
    }

    private sealed class FolderDto
    {
        [JsonPropertyName("folder")]
        public string Folder { get; set; } = "";
    }
}

public static class FlowDirectoryService
{
    public static IReadOnlyList<FlowDirectoryEntry> ListFlows(string folderPath)
    {
        if (string.IsNullOrWhiteSpace(folderPath) || !Directory.Exists(folderPath))
            return [];

        try
        {
            return Directory.EnumerateFiles(folderPath, "*.json", SearchOption.TopDirectoryOnly)
                .Where(IsLikelyFlowFile)
                .OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase)
                .Select(p => new FlowDirectoryEntry { FullPath = p })
                .ToList();
        }
        catch
        {
            return [];
        }
    }

    private static bool IsLikelyFlowFile(string fullPath)
    {
        var name = Path.GetFileName(fullPath);
        if (name.EndsWith(".flow.json", StringComparison.OrdinalIgnoreCase))
            return true;
        if (name.Contains("appsettings", StringComparison.OrdinalIgnoreCase))
            return false;
        if (name.StartsWith("package", StringComparison.OrdinalIgnoreCase))
            return false;
        return true;
    }

    public static string SuggestCopyFileName(string sourcePath)
    {
        var fileName = Path.GetFileName(sourcePath);
        if (fileName.EndsWith(".flow.json", StringComparison.OrdinalIgnoreCase))
            return fileName[..^10] + "-copy.flow.json";
        var stem = Path.GetFileNameWithoutExtension(sourcePath);
        var ext = Path.GetExtension(sourcePath);
        return stem + "-copy" + ext;
    }

    public static string CopyFlowAs(string sourcePath, string newFileName)
    {
        sourcePath = Path.GetFullPath(sourcePath);
        newFileName = newFileName.Trim();
        if (string.IsNullOrWhiteSpace(newFileName))
            throw new ArgumentException("文件名不能为空。");
        if (newFileName.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            throw new ArgumentException("文件名含有非法字符。");
        if (newFileName.Contains(Path.DirectorySeparatorChar) || newFileName.Contains(Path.AltDirectorySeparatorChar))
            throw new ArgumentException("只需输入文件名，不要包含路径。");

        var dir = Path.GetDirectoryName(sourcePath)
                  ?? throw new InvalidOperationException("无法确定目录。");
        var dest = Path.GetFullPath(Path.Combine(dir, newFileName));
        if (string.Equals(sourcePath, dest, StringComparison.OrdinalIgnoreCase))
            throw new IOException("新文件名不能与源文件相同。");
        if (File.Exists(dest))
            throw new IOException($"已存在同名文件：{newFileName}");

        File.Copy(sourcePath, dest);
        return dest;
    }

    public static void DeleteFlow(string fullPath)
    {
        fullPath = Path.GetFullPath(fullPath);
        if (!File.Exists(fullPath))
            return;
        File.Delete(fullPath);
    }
}