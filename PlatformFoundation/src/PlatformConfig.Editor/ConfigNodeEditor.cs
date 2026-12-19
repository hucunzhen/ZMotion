using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal static class ConfigNodeEditor
{
    public static JsonNode CreateDefaultNode(string valueKind)
    {
        return valueKind switch
        {
            "string" => JsonValue.Create(""),
            "number" => JsonValue.Create(0),
            "boolean" => JsonValue.Create(false),
            "null" => JsonValue.Create((string?)null),
            "object" => new JsonObject(),
            "array" => new JsonArray(),
            _ => JsonValue.Create(""),
        };
    }

    public static bool TryAddProperty(JsonObject parent, string key, string valueKind, out string error)
    {
        error = "";
        key = key.Trim();
        if (string.IsNullOrEmpty(key))
        {
            error = "字段名不能为空。";
            return false;
        }
        if (parent.ContainsKey(key))
        {
            error = $"已存在字段：{key}";
            return false;
        }
        parent[key] = CreateDefaultNode(valueKind);
        return true;
    }

    public static void AddArrayItem(JsonArray parent, string valueKind)
    {
        parent.Add(CreateDefaultNode(valueKind));
    }

    public static bool TryRenameProperty(JsonObject parent, string oldKey, string newKey, out string error)
    {
        error = "";
        newKey = newKey.Trim();
        if (string.IsNullOrEmpty(newKey))
        {
            error = "字段名不能为空。";
            return false;
        }
        if (oldKey == newKey)
            return true;
        if (!parent.TryGetPropertyValue(oldKey, out var node) || node is null)
        {
            error = "原字段不存在。";
            return false;
        }
        if (parent.ContainsKey(newKey))
        {
            error = $"目标字段已存在：{newKey}";
            return false;
        }
        parent.Remove(oldKey);
        parent[newKey] = node;
        return true;
    }

    public static bool TryRemoveChild(ConfigTreeItem item, out string error)
    {
        error = "";
        if (item.Parent is null || item.KeyInParent is null)
        {
            error = "不能删除根节点。";
            return false;
        }
        var parentNode = item.Parent.Node;
        if (parentNode is JsonObject obj)
        {
            obj.Remove(item.KeyInParent);
            return true;
        }
        if (parentNode is JsonArray arr && int.TryParse(item.KeyInParent, out var idx) && idx >= 0 && idx < arr.Count)
        {
            arr.RemoveAt(idx);
            return true;
        }
        error = "无法从父节点移除。";
        return false;
    }

    public static string NextNumericKey(JsonObject obj)
    {
        var max = -1;
        foreach (var k in obj.Select(p => p.Key))
        {
            if (int.TryParse(k, out var i) && i > max)
                max = i;
        }
        return (max + 1).ToString();
    }

    public static void CommitRowToParent(JsonObject parent, JsonPropertyRow row)
    {
        if (!row.TryApplyValueToNode(out _))
            return;
        parent[row.Key] = row.Node;
    }
}