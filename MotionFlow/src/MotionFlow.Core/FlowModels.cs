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

/// <summary>
/// 算子目录仅来自 Native（规则 1：算子实现在 C++）。
/// <see cref="Fallback"/> 不是算子实现，仅在 DLL 不可用时让 UI 能展示类型名，禁止用于正式运行。
/// C# 算子例外见 docs/OPERATOR_EXCEPTIONS.md。
/// </summary>
public static class OperatorCatalog
{
    public static IReadOnlyList<OperatorDef> LoadFromNative()
    {
        try
        {
            var json = NativeMotion.PtrToString(NativeMotion.MOTION_GetOperatorCatalogJson());
            if (string.IsNullOrWhiteSpace(json))
                return Fallback();
            var loaded = JsonSerializer.Deserialize<List<OperatorDef>>(json);
            if (loaded is null || loaded.Count == 0)
                return Fallback();
            return MergeMissingParams(loaded, Fallback());
        }
        catch (DllNotFoundException)
        {
            return Fallback();
        }
        catch (JsonException)
        {
            return Fallback();
        }
    }

    /** UI 专用：Fallback 里已有、Native catalog 尚未嵌入的新参数（如 Studio 刀尖轨迹）补进属性面板。 */
    internal static List<OperatorDef> MergeMissingParams(
        IReadOnlyList<OperatorDef> primary, IReadOnlyList<OperatorDef> supplement)
    {
        var byType = supplement.ToDictionary(o => o.Type, StringComparer.Ordinal);
        var merged = new List<OperatorDef>(primary.Count);
        foreach (var op in primary)
        {
            if (!byType.TryGetValue(op.Type, out var fb))
            {
                merged.Add(op);
                continue;
            }

            var names = new HashSet<string>(op.Params.Select(p => p.Name), StringComparer.Ordinal);
            var fbByName = fb.Params.ToDictionary(p => p.Name, StringComparer.Ordinal);
            var parms = new List<OperatorParamDef>();
            foreach (var p in op.Params)
            {
                if (!fbByName.TryGetValue(p.Name, out var fbP))
                {
                    parms.Add(p);
                    continue;
                }

                parms.Add(new OperatorParamDef
                {
                    Name = p.Name,
                    DisplayName = string.IsNullOrWhiteSpace(p.DisplayName) ? fbP.DisplayName : p.DisplayName,
                    Default = string.IsNullOrWhiteSpace(p.Default) ? fbP.Default : p.Default,
                    Enum = p.Enum is { Count: > 0 } ? p.Enum : fbP.Enum,
                    Description = string.IsNullOrWhiteSpace(p.Description) ? fbP.Description : p.Description
                });
            }

            foreach (var p in fb.Params)
            {
                if (!names.Add(p.Name))
                    continue;
                parms.Add(p);
            }

            merged.Add(new OperatorDef
            {
                Type = op.Type,
                DisplayName = op.DisplayName,
                Category = op.Category,
                Description = string.IsNullOrEmpty(op.Description) ? fb.Description : op.Description,
                Params = parms
            });
        }

        return merged;
    }

    /// <summary>UI 降级镜像，须与 C++ catalog 保持同步；见 OPERATOR_EXCEPTIONS.md。</summary>
    public static IReadOnlyList<OperatorDef> Fallback() => OperatorCatalogFallback.Create();
}