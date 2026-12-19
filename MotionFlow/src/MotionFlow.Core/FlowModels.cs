using System.Text.Json;
using System.Text.Json.Serialization;
using MotionFlow.Interop;

namespace MotionFlow.Core;

public sealed class FlowDocument
{
    [JsonPropertyName("version")]
    public int Version { get; set; } = 1;

    [JsonPropertyName("name")]
    public string Name { get; set; } = "untitled";

    [JsonPropertyName("nodes")]
    public List<FlowNode> Nodes { get; set; } = [];

    [JsonPropertyName("edges")]
    public List<FlowEdge> Edges { get; set; } = [];

    [JsonPropertyName("globals")]
    public FlowGlobals Globals { get; set; } = FlowGlobals.CreateDefault();

    public static FlowDocument CreateDefaultMotionChain()
    {
        var doc = new FlowDocument
        {
            Name = "motion-chain",
            Version = 2,
            Nodes =
            [
                new FlowNode
                {
                    Id = Guid.NewGuid().ToString("N")[..8],
                    Type = "Motion.Connect",
                    X = 80,
                    Y = 120,
                    Params = new Dictionary<string, string>
                    {
                        ["link"] = "simulator",
                        ["endpoint"] = "127.0.0.1",
                        ["timeoutMs"] = "2000"
                    }
                },
                new FlowNode
                {
                    Id = Guid.NewGuid().ToString("N")[..8],
                    Type = "Motion.DispatchPathSync",
                    X = 320,
                    Y = 120,
                    Params = new Dictionary<string, string>
                    {
                        ["axisCount"] = "4",
                        ["speed"] = "100",
                        ["pointsJson"] = "[[0,0,0,0],[10,0,0,0],[10,10,0,90]]"
                    }
                },
                new FlowNode
                {
                    Id = Guid.NewGuid().ToString("N")[..8],
                    Type = "Motion.ReadAxes",
                    X = 480,
                    Y = 120,
                    Params = new Dictionary<string, string>
                    {
                        ["axisCount"] = "4",
                        ["includeVelocity"] = "false",
                        ["refreshMs"] = "100",
                        ["tcpSpeedWindowMs"] = "400"
                    }
                },
                new FlowNode
                {
                    Id = Guid.NewGuid().ToString("N")[..8],
                    Type = "Motion.Disconnect",
                    X = 640,
                    Y = 120,
                    Params = new Dictionary<string, string>()
                }
            ]
        };
        if (doc.Nodes.Count >= 4)
        {
            doc.Edges =
            [
                new FlowEdge
                {
                    From = doc.Nodes[0].Id, To = doc.Nodes[1].Id,
                    FromPort = "execOut", ToPort = "execIn", Kind = "exec"
                },
                new FlowEdge
                {
                    From = doc.Nodes[1].Id, To = doc.Nodes[2].Id,
                    FromPort = "execOut", ToPort = "execIn", Kind = "exec"
                },
                new FlowEdge
                {
                    From = doc.Nodes[2].Id, To = doc.Nodes[3].Id,
                    FromPort = "execOut", ToPort = "execIn", Kind = "exec"
                }
            ];
        }
        FlowGlobals.ApplyToolFromPlatformConfigIfDefault(doc.Globals);
        return doc;
    }

    public FlowDocument WireLinearExecEdges()
    {
        Edges.RemoveAll(e => OperatorPorts.IsExecEdge(e));
        for (var i = 0; i < Nodes.Count - 1; i++)
        {
            Edges.Add(new FlowEdge
            {
                From = Nodes[i].Id,
                To = Nodes[i + 1].Id,
                FromPort = "execOut",
                ToPort = "execIn",
                Kind = "exec"
            });
        }
        return this;
    }

    public string ToJson(bool indented = true)
        => ToJsonInternal(indented, stripWiredParams: true);

    internal string ToJsonInternal(bool indented, bool stripWiredParams)
    {
        var payload = stripWiredParams ? FlowWiring.ForPersistence(this) : this;
        var opts = new JsonSerializerOptions { WriteIndented = indented };
        return JsonSerializer.Serialize(payload, opts);
    }

    public static FlowDocument FromJson(string json)
    {
        var doc = JsonSerializer.Deserialize<FlowDocument>(json) ?? new FlowDocument();
        doc.Globals ??= FlowGlobals.CreateDefault();
        doc.Globals.Normalize();
        FlowGlobals.MigrateNodeParamsInto(doc);
        FlowGlobals.ApplyToolFromPlatformConfigIfDefault(doc.Globals);
        return doc;
    }
}

public sealed class FlowNode
{
    [JsonPropertyName("id")]
    public string Id { get; set; } = "";

    [JsonPropertyName("type")]
    public string Type { get; set; } = "";

    [JsonPropertyName("x")]
    public double X { get; set; }

    [JsonPropertyName("y")]
    public double Y { get; set; }

    [JsonPropertyName("params")]
    public Dictionary<string, string> Params { get; set; } = new();
}

public sealed class FlowEdge
{
    [JsonPropertyName("from")]
    public string From { get; set; } = "";

    [JsonPropertyName("to")]
    public string To { get; set; } = "";

    [JsonPropertyName("fromPort")]
    public string FromPort { get; set; } = "";

    [JsonPropertyName("toPort")]
    public string ToPort { get; set; } = "";

    /// <summary>exec | data</summary>
    [JsonPropertyName("kind")]
    public string Kind { get; set; } = "exec";
}

public sealed class OperatorParamChoiceDef
{
    [JsonPropertyName("value")]
    public string Value { get; set; } = "";

    [JsonPropertyName("label")]
    public string? Label { get; set; }
}

public sealed class OperatorParamDef
{
    [JsonPropertyName("name")]
    public string Name { get; set; } = "";

    [JsonPropertyName("displayName")]
    public string DisplayName { get; set; } = "";

    [JsonPropertyName("default")]
    public string? Default { get; set; }

    [JsonPropertyName("enum")]
    public List<string>? Enum { get; set; }

    [JsonPropertyName("choices")]
    public List<OperatorParamChoiceDef>? Choices { get; set; }

    [JsonPropertyName("description")]
    public string? Description { get; set; }
}

public sealed class OperatorDef
{
    [JsonPropertyName("type")]
    public string Type { get; set; } = "";

    [JsonPropertyName("displayName")]
    public string DisplayName { get; set; } = "";

    [JsonPropertyName("category")]
    public string Category { get; set; } = "";

    [JsonPropertyName("description")]
    public string Description { get; set; } = "";

    [JsonPropertyName("params")]
    public List<OperatorParamDef> Params { get; set; } = [];

    [JsonPropertyName("ports")]
    public List<OperatorPortDef>? Ports { get; set; }

    [JsonIgnore]
    public string TooltipText
    {
        get
        {
            var cat = OperatorCategoryNames.Display(Category);
            var head = string.IsNullOrWhiteSpace(DisplayName)
                ? Type
                : $"{DisplayName}（{Type}）";
            if (string.IsNullOrWhiteSpace(Description))
                return string.IsNullOrWhiteSpace(cat) ? head : $"{head}\n分类：{cat}";
            return string.IsNullOrWhiteSpace(cat)
                ? $"{head}\n{Description}"
                : $"{head}\n分类：{cat}\n{Description}";
        }
    }
}

/// <summary>catalog JSON 文档：{ version, categories, operators }；亦兼容旧版纯 operators 数组。</summary>
public sealed class OperatorCatalogDocument
{
    [JsonPropertyName("version")]
    public int Version { get; set; } = 1;

    [JsonPropertyName("categories")]
    public Dictionary<string, string>? Categories { get; set; }

    [JsonPropertyName("operators")]
    public List<OperatorDef> Operators { get; set; } = [];
}

/// <summary>
/// 算子元数据唯一来源：Native 嵌入的 <c>MotionOperatorCatalog.json</c>（规则 1：实现仍在 C++）。
/// <see cref="Fallback"/> 读取同文件的 Core 嵌入副本，仅 DLL 不可用时给 UI 展示，禁止用于正式运行。
/// </summary>
public static class OperatorCatalog
{
    private static readonly object Gate = new();
    private static IReadOnlyList<OperatorDef>? _current;
    private static IReadOnlyDictionary<string, string>? _categories;

    public static IReadOnlyList<OperatorDef> Current
    {
        get
        {
            lock (Gate)
                return _current ?? Fallback();
        }
    }

    public static IReadOnlyDictionary<string, string> Categories
    {
        get
        {
            lock (Gate)
                return _categories ?? EmptyCategories;
        }
    }

    private static readonly IReadOnlyDictionary<string, string> EmptyCategories =
        new Dictionary<string, string>(StringComparer.Ordinal);

    public static IReadOnlyList<OperatorDef> LoadFromNative()
    {
        try
        {
            var json = NativeMotion.PtrToString(NativeMotion.MOTION_GetOperatorCatalogJson());
            if (string.IsNullOrWhiteSpace(json))
                return SetCurrent(ParseDocument(LoadEmbeddedJson()));
            return SetCurrent(ParseDocument(json));
        }
        catch (DllNotFoundException)
        {
            return SetCurrent(ParseDocument(LoadEmbeddedJson()));
        }
        catch (JsonException)
        {
            return SetCurrent(ParseDocument(LoadEmbeddedJson()));
        }
    }

    /// <summary>与 Native catalog 同内容的嵌入 JSON（无 DLL 时 UI 展示）。</summary>
    public static IReadOnlyList<OperatorDef> Fallback()
        => SetCurrent(ParseDocument(LoadEmbeddedJson()));

    public static bool TryGet(string operatorType, out OperatorDef? def)
    {
        def = Current.FirstOrDefault(o => string.Equals(o.Type, operatorType, StringComparison.Ordinal));
        return def is not null;
    }

    public static OperatorCatalogDocument ParseDocument(string json)
    {
        using var doc = JsonDocument.Parse(json);
        if (doc.RootElement.ValueKind == JsonValueKind.Array)
        {
            var ops = JsonSerializer.Deserialize<List<OperatorDef>>(json) ?? [];
            return new OperatorCatalogDocument { Version = 1, Operators = ops };
        }

        return JsonSerializer.Deserialize<OperatorCatalogDocument>(json)
               ?? new OperatorCatalogDocument();
    }

    private static IReadOnlyList<OperatorDef> SetCurrent(OperatorCatalogDocument doc)
    {
        lock (Gate)
        {
            _current = doc.Operators;
            _categories = doc.Categories is { Count: > 0 }
                ? new Dictionary<string, string>(doc.Categories, StringComparer.Ordinal)
                : EmptyCategories;
            return _current;
        }
    }

    private static string LoadEmbeddedJson()
    {
        var asm = typeof(OperatorCatalog).Assembly;
        const string name = "MotionFlow.Core.OperatorCatalog.embedded.json";
        using var stream = asm.GetManifestResourceStream(name)
                           ?? throw new InvalidOperationException(
                               $"embedded catalog missing: {name}（请先运行 scripts/build-operator-catalog.py）");
        using var reader = new StreamReader(stream);
        return reader.ReadToEnd();
    }
}