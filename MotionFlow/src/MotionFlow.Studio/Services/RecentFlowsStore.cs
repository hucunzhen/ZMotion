using System.Text.Json;
using System.Text.Json.Serialization;

namespace MotionFlow.Studio.Services;

public sealed class RecentFlowEntry
{
    [JsonPropertyName("path")]
    public string Path { get; set; } = "";

    [JsonPropertyName("openedUtc")]
    public DateTime OpenedUtc { get; set; }

    public string FileName => System.IO.Path.GetFileName(Path);
    public string Folder => System.IO.Path.GetDirectoryName(Path) ?? "";
}

public static class RecentFlowsStore
{
    private const int MaxEntries = 15;

    private static string StorePath =>
        System.IO.Path.Combine(FileSystem.AppDataDirectory, "recent-flows.json");

    public static IReadOnlyList<RecentFlowEntry> Load()
    {
        try
        {
            if (!File.Exists(StorePath))
                return [];
            var json = File.ReadAllText(StorePath);
            var list = JsonSerializer.Deserialize<List<RecentFlowEntry>>(json) ?? [];
            return list.Where(e => !string.IsNullOrWhiteSpace(e.Path) && File.Exists(e.Path)).ToList();
        }
        catch
        {
            return [];
        }
    }

    public static void Remember(string fullPath)
    {
        if (string.IsNullOrWhiteSpace(fullPath))
            return;
        try
        {
            fullPath = System.IO.Path.GetFullPath(fullPath);
        }
        catch
        {
            return;
        }

        if (!File.Exists(fullPath))
            return;

        var list = Load().ToList();
        list.RemoveAll(e => string.Equals(e.Path, fullPath, StringComparison.OrdinalIgnoreCase));
        list.Insert(0, new RecentFlowEntry { Path = fullPath, OpenedUtc = DateTime.UtcNow });
        if (list.Count > MaxEntries)
            list = list.Take(MaxEntries).ToList();

        try
        {
            Directory.CreateDirectory(FileSystem.AppDataDirectory);
            var json = JsonSerializer.Serialize(list, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(StorePath, json);
        }
        catch
        {
            // ignore persistence errors
        }
    }

    public static void Remove(string fullPath)
    {
        if (string.IsNullOrWhiteSpace(fullPath))
            return;
        try
        {
            fullPath = System.IO.Path.GetFullPath(fullPath);
        }
        catch
        {
            return;
        }

        var list = Load().ToList();
        var removed = list.RemoveAll(e => string.Equals(e.Path, fullPath, StringComparison.OrdinalIgnoreCase));
        if (removed == 0)
            return;
        SaveList(list);
    }

    public static void SaveList(IReadOnlyList<RecentFlowEntry> entries)
    {
        try
        {
            Directory.CreateDirectory(FileSystem.AppDataDirectory);
            var json = JsonSerializer.Serialize(entries, new JsonSerializerOptions { WriteIndented = true });
            File.WriteAllText(StorePath, json);
        }
        catch
        {
            // ignore
        }
    }
}