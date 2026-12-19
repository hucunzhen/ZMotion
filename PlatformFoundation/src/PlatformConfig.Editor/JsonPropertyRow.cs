using System.ComponentModel;
using System.Globalization;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;

namespace PlatformConfig.Editor;

internal sealed class JsonPropertyRow : INotifyPropertyChanged
{
    private string _key = "";
    private string _value = "";
    private string _valueKind = "string";
    private string _unitHint = "";

    public JsonPropertyRow(string key, JsonNode node, bool keyReadOnly, Action<JsonPropertyRow> onChanged, string? originalKey = null)
    {
        _key = key;
        OriginalKey = originalKey ?? key;
        Node = node;
        KeyReadOnly = keyReadOnly;
        _onChanged = onChanged;
        _valueKind = KindFromNode(node);
        _value = ValueFromNode(node);
    }

    private readonly Action<JsonPropertyRow> _onChanged;

    public JsonNode Node { get; private set; }

    public string OriginalKey { get; private set; }

    public void MarkKeyCommitted() => OriginalKey = Key;

    public bool KeyReadOnly { get; }

    public string UnitHint
    {
        get => _unitHint;
        set
        {
            if (_unitHint == value)
                return;
            _unitHint = value ?? "";
            OnPropertyChanged();
        }
    }

    public string Key
    {
        get => _key;
        set
        {
            if (KeyReadOnly || _key == value)
                return;
            _key = value;
            OnPropertyChanged();
            _onChanged(this);
        }
    }

    public string Value
    {
        get => _value;
        set
        {
            if (_value == value)
                return;
            _value = value;
            OnPropertyChanged();
        }
    }

    public string ValueKind
    {
        get => _valueKind;
        set
        {
            if (_valueKind == value)
                return;
            _valueKind = value;
            OnPropertyChanged();
            ApplyKindToNode();
            _onChanged(this);
        }
    }

    public void RefreshFromNode()
    {
        _valueKind = KindFromNode(Node);
        _value = ValueFromNode(Node);
        OnPropertyChanged(nameof(Value));
        OnPropertyChanged(nameof(ValueKind));
    }

    public bool TryApplyValueToNode(out string error)
    {
        error = "";
        try
        {
            Node = ValueKind switch
            {
                "string" => JsonValue.Create(_value),
                "number" => ParseNumber(_value),
                "boolean" => JsonValue.Create(ParseBool(_value)),
                "null" => JsonValue.Create((string?)null),
                "object" => ParseObject(_value),
                "array" => ParseArray(_value),
                _ => throw new FormatException($"未知类型：{ValueKind}"),
            };
            return true;
        }
        catch (Exception ex)
        {
            error = ex.Message;
            return false;
        }
    }

    private void ApplyKindToNode()
    {
        Node = ValueKind switch
        {
            "string" => JsonValue.Create(_value),
            "number" => JsonValue.Create(0),
            "boolean" => JsonValue.Create(false),
            "null" => JsonValue.Create((string?)null),
            "object" => new JsonObject(),
            "array" => new JsonArray(),
            _ => Node,
        };
        _value = ValueFromNode(Node);
        OnPropertyChanged(nameof(Value));
    }

    private static string KindFromNode(JsonNode node)
    {
        return node switch
        {
            JsonObject => "object",
            JsonArray => "array",
            JsonValue v when v.TryGetValue<bool>(out _) => "boolean",
            JsonValue v when v.TryGetValue<double>(out _) || v.TryGetValue<int>(out _) || v.TryGetValue<long>(out _) =>
                "number",
            JsonValue v when v.GetValueKind() == System.Text.Json.JsonValueKind.Null => "null",
            _ => "string",
        };
    }

    private static string ValueFromNode(JsonNode node)
    {
        return node switch
        {
            JsonObject or JsonArray => node.ToJsonString(),
            JsonValue v => v.ToString(),
            _ => "",
        };
    }

    private static JsonValue ParseNumber(string text)
    {
        if (int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var i))
            return JsonValue.Create(i);
        if (double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var d))
            return JsonValue.Create(d);
        throw new FormatException("无法解析为数字");
    }

    private static bool ParseBool(string text)
    {
        if (bool.TryParse(text, out var b))
            return b;
        if (text is "1" or "yes" or "on")
            return true;
        if (text is "0" or "no" or "off")
            return false;
        throw new FormatException("无法解析为布尔值");
    }

    private static JsonObject ParseObject(string text)
    {
        var n = JsonNode.Parse(text);
        if (n is not JsonObject o)
            throw new FormatException("需要 JSON 对象 { }");
        return o;
    }

    private static JsonArray ParseArray(string text)
    {
        var n = JsonNode.Parse(text);
        if (n is not JsonArray a)
            throw new FormatException("需要 JSON 数组 [ ]");
        return a;
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    private void OnPropertyChanged([CallerMemberName] string? name = null)
        => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}