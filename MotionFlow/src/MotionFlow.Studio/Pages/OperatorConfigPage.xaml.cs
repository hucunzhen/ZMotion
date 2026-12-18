using Microsoft.Maui.Controls;
using MotionFlow.Core;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Pages;

public partial class OperatorConfigPage : ContentPage
{
    private readonly FlowEditorContext _ctx;
    private readonly string _nodeId;
    private readonly Dictionary<string, Func<string>> _readParamValue = new();
    private readonly DateTime _openedAtUtc = DateTime.UtcNow;

    public OperatorConfigPage(FlowEditorContext ctx, string nodeId, OperatorDef? def)
    {
        InitializeComponent();
        _ctx = ctx;
        _nodeId = nodeId;
        var node = ctx.FindNode(nodeId) ?? throw new InvalidOperationException("node not found");
        TypeLabel.Text = def?.DisplayName ?? node.Type;
        ToolTipProperties.SetText(TypeLabel, def?.TooltipText ?? node.Type);
        IdLabel.Text = $"{node.Type}  ·  id={node.Id}";

        var wiredParams = ctx.Document.Edges
            .Where(e => e.To == nodeId && string.Equals(e.Kind, "data", StringComparison.OrdinalIgnoreCase))
            .Select(e => e.ToPort)
            .ToHashSet(StringComparer.OrdinalIgnoreCase);

        foreach (var p in def?.Params ?? [])
        {
            if (FlowGlobals.IsToolParamName(p.Name))
                continue;
            if (wiredParams.Contains(p.Name))
            {
                FieldsPanel.Children.Add(new Label
                {
                    Text = $"{p.DisplayName} ({p.Name}) ← 已由数据线接入（运行后可预览）",
                    TextColor = Color.FromArgb("#D97706"),
                    FontSize = 12
                });
                AppendWiredInputPreview(p.Name, p.DisplayName);
                continue;
            }

            var paramTip = OperatorParamHints.TooltipText(def, p);
            var nameLabel = new Label
            {
                Text = $"{p.DisplayName} ({p.Name})",
                FontSize = 12,
                TextColor = Color.FromArgb("#64748B")
            };
            ToolTipProperties.SetText(nameLabel, paramTip);
            FieldsPanel.Children.Add(nameLabel);

            var paramText = node.Params.TryGetValue(p.Name, out var v) ? v : p.Default ?? "";
            if (paramText.Length > 4000 && string.Equals(p.Name, "pointsJson", StringComparison.Ordinal))
            {
                FieldsPanel.Children.Add(new Label
                {
                    Text = $"（pointsJson 过长：{paramText.Length:N0} 字符，请用数据线接入轨迹算子）",
                    FontSize = 11,
                    TextColor = Color.FromArgb("#64748B")
                });
                continue;
            }

            AppendParamEditor(def, p, paramText);
        }

        foreach (var port in OperatorPorts.For(node.Type).Where(p => p.Direction == PortDirection.Input && p.Kind == PortKind.Data))
        {
            if (def?.Params.Any(x => x.Name == port.Name) == true)
                continue;
            if (wiredParams.Contains(port.Name))
            {
                FieldsPanel.Children.Add(new Label
                {
                    Text = $"{port.DisplayName} ({port.Name}) ← 数据线",
                    TextColor = Color.FromArgb("#D97706"),
                    FontSize = 12
                });
                AppendWiredInputPreview(port.Name, port.DisplayName);
                continue;
            }
            var portLabel = new Label { Text = $"{port.DisplayName} (data)", FontSize = 12 };
            ToolTipProperties.SetText(portLabel, port.DisplayName);
            FieldsPanel.Children.Add(portLabel);
            var portText = node.Params.TryGetValue(port.Name, out var v) ? v : "";
            var portEntry = new Entry { Text = portText };
            ToolTipProperties.SetText(portEntry, port.DisplayName);
            FieldsPanel.Children.Add(portEntry);
            _readParamValue[port.Name] = () => portEntry.Text ?? "";
        }

        foreach (var outPort in OperatorPorts.For(node.Type)
                     .Where(p => p.Direction == PortDirection.Output && p.Kind == PortKind.Data))
        {
            FieldsPanel.Children.Add(new Label
            {
                Text = $"上次运行 · {outPort.DisplayName} ({outPort.Name})",
                FontSize = 12,
                FontAttributes = FontAttributes.Bold,
                TextColor = Color.FromArgb("#2563EB"),
                Margin = new Thickness(0, 8, 0, 0)
            });
            var preview = ctx.ResolveRunDataPreviewForPort(nodeId, outPort.Name);
            var previewText = RunDataFormatting.FormatForConfigView(preview);
            FieldsPanel.Children.Add(new Editor
            {
                Text = previewText,
                IsReadOnly = true,
                FontFamily = "Consolas",
                FontSize = 11,
                HeightRequest = Math.Clamp(PreviewEditorHeight(previewText), 72, 200),
                TextColor = Color.FromArgb("#1E293B")
            });
        }

        if (FieldsPanel.Children.Count == 0)
        {
            FieldsPanel.Children.Add(new Label
            {
                Text = "此算子无额外参数。",
                TextColor = Color.FromArgb("#64748B")
            });
        }
    }

    private void AppendParamEditor(OperatorDef? def, OperatorParamDef p, string paramText)
    {
        var choices = OperatorParamHints.FixedChoices(def, p).ToList();
        if (choices.Count > 0)
        {
            var normalized = paramText.Trim();
            var matchIdx = choices.FindIndex(x =>
                string.Equals(x.Value, normalized, StringComparison.OrdinalIgnoreCase));
            if (matchIdx < 0 && !string.IsNullOrEmpty(normalized))
            {
                choices.Insert(0, new OperatorParamHints.ParamChoice(normalized, normalized));
                matchIdx = 0;
            }
            else if (matchIdx < 0)
                matchIdx = 0;

            var picker = new Picker
            {
                ItemsSource = choices,
                SelectedIndex = Math.Clamp(matchIdx, 0, choices.Count - 1),
                HorizontalOptions = LayoutOptions.Fill
            };
            var tip = OperatorParamHints.TooltipText(def, p);
            ToolTipProperties.SetText(picker, tip);
            FieldsPanel.Children.Add(picker);
            _readParamValue[p.Name] = () =>
                picker.SelectedItem is OperatorParamHints.ParamChoice selected
                    ? selected.Value
                    : paramText;
            return;
        }

        var entry = new Entry { Text = paramText };
        ToolTipProperties.SetText(entry, OperatorParamHints.TooltipText(def, p));
        FieldsPanel.Children.Add(entry);
        _readParamValue[p.Name] = () => entry.Text ?? "";
    }

    private void AppendWiredInputPreview(string portName, string displayName)
    {
        var edge = _ctx.Document.Edges.FirstOrDefault(e =>
            e.To == _nodeId && string.Equals(e.Kind, "data", StringComparison.OrdinalIgnoreCase)
            && string.Equals(e.ToPort, portName, StringComparison.OrdinalIgnoreCase));
        var payload = edge is not null ? _ctx.ResolveRunDataPreviewForEdge(edge) : null;
        var previewText = RunDataFormatting.FormatForConfigView(payload);
        FieldsPanel.Children.Add(new Editor
        {
            Text = previewText,
            IsReadOnly = true,
            FontFamily = "Consolas",
            FontSize = 11,
            HeightRequest = Math.Clamp(PreviewEditorHeight(previewText), 64, 180),
            TextColor = Color.FromArgb("#334155")
        });
    }

    private static double PreviewEditorHeight(string text)
    {
        var lines = 1 + text.Count(c => c == '\n');
        return Math.Clamp(lines * 16 + 24, 64, 200);
    }

    private void OnDone(object? sender, EventArgs e)
    {
        if ((DateTime.UtcNow - _openedAtUtc).TotalMilliseconds < 250)
            return;

        var node = _ctx.FindNode(_nodeId);
        if (node is not null)
        {
            foreach (var kv in _readParamValue)
                node.Params[kv.Key] = kv.Value() ?? "";
        }
        _ctx.InvalidateGraph?.Invoke();
        _ctx.AppendLog?.Invoke($"已保存算子参数: {TypeLabel.Text} (id={_nodeId})");
        if (PlatformFoundation.Logging.LoggingHost.IsInitialized)
        {
            PlatformFoundation.Logging.OperationLog.Record("Flow", "SaveOperatorParams",
                $"{TypeLabel.Text}#{_nodeId}");
        }
        StudioWindows.ClosePage(this);
    }
}