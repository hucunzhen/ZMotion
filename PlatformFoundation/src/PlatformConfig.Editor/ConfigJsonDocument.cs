using System.IO;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal sealed class ConfigJsonDocument
{
    public static readonly JsonSerializerOptions FormatOptions = new()
    {
        WriteIndented = true,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
    };

    public JsonNode Root { get; set; } = new JsonObject();

    public void LoadFromText(string text)
    {
        Root = JsonNode.Parse(text) ?? throw new JsonException("空文档");
    }

    public void LoadFromFile(string path)
    {
        LoadFromText(File.ReadAllText(path, Encoding.UTF8));
    }

    public string ToJsonText()
    {
        StripMonitorSampleEnabledFields(Root);
        return Root.ToJsonString(FormatOptions) + Environment.NewLine;
    }

    public static void StripMonitorSampleEnabledFields(JsonNode root)
    {
        if (root["monitor"]?["samples"] is not JsonObject samples)
            return;
        foreach (var prop in samples.ToList())
        {
            if (prop.Value is JsonObject item)
                item.Remove("enabled");
        }
    }

    public static bool TryFormat(string text, out string formatted, out string error)
    {
        formatted = "";
        error = "";
        try
        {
            using var doc = JsonDocument.Parse(text);
            formatted = JsonSerializer.Serialize(doc.RootElement, FormatOptions) + Environment.NewLine;
            return true;
        }
        catch (Exception ex)
        {
            error = ex.Message;
            return false;
        }
    }
}