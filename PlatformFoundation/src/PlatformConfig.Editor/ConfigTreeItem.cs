using System.Collections.ObjectModel;
using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal sealed class ConfigTreeItem
{
    public ConfigTreeItem(string label, JsonNode node, ConfigTreeItem? parent, string? keyInParent)
    {
        Label = label;
        Node = node;
        Parent = parent;
        KeyInParent = keyInParent;
    }

    public string Label { get; }
    public JsonNode Node { get; }
    public ConfigTreeItem? Parent { get; }
    public string? KeyInParent { get; }
    public ObservableCollection<ConfigTreeItem> Children { get; } = new();

    public string DisplayText => Label;

    /** 从根到本节点（含）的 JSON 路径，如 motion、monitor.samples.4 */
    public string JsonPathForProperties()
    {
        var keys = new List<string>();
        for (var n = this; n != null; n = n.Parent)
        {
            if (n.KeyInParent is { } k)
                keys.Add(k);
        }
        keys.Reverse();
        return string.Join(".", keys);
    }

    public bool CanAddProperty => Node is JsonObject;
    public bool CanAddArrayItem => Node is JsonArray;
    public bool CanDelete => Parent is not null && KeyInParent is not null;

    public static ConfigTreeItem Build(JsonNode root)
    {
        var rootItem = new ConfigTreeItem("(根)", root, null, null);
        RebuildChildren(rootItem);
        return rootItem;
    }

    public static void RebuildChildren(ConfigTreeItem item)
    {
        item.Children.Clear();
        switch (item.Node)
        {
        case JsonObject obj:
            foreach (var prop in obj.OrderBy(p => p.Key, StringComparer.Ordinal))
                item.Children.Add(CreateChild(prop.Key, prop.Value!, item, prop.Key));
            break;
        case JsonArray arr:
            for (var i = 0; i < arr.Count; i++)
            {
                var child = arr[i];
                if (child is null)
                    continue;
                item.Children.Add(CreateChild($"[{i}]", child, item, i.ToString()));
            }
            break;
        }
    }

    private static ConfigTreeItem CreateChild(string label, JsonNode node, ConfigTreeItem parent, string keyInParent)
    {
        var preview = PreviewValue(node);
        var display = preview.Length > 0 ? $"{label}  {preview}" : label;
        var child = new ConfigTreeItem(display, node, parent, keyInParent);
        RebuildChildren(child);
        return child;
    }

    private static string PreviewValue(JsonNode node)
    {
        return node switch
        {
            JsonObject => "{…}",
            JsonArray a => $"[{a.Count}]",
            JsonValue v => Truncate(v.ToJsonString(), 48),
            _ => "",
        };
    }

    private static string Truncate(string s, int max)
    {
        if (s.Length <= max)
            return s;
        return s[..(max - 1)] + "…";
    }
}