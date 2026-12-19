namespace MotionFlow.Core;

/// <summary>属性面板：下拉与悬停说明，优先读 catalog 的 choices / description。</summary>
public static class OperatorParamHints
{
    /// <summary>下拉项。Value 写入流程；Label 给人看。</summary>
    public readonly record struct ParamChoice(string Value, string Label)
    {
        public override string ToString() => string.IsNullOrEmpty(Label) ? Value : Label;
    }

    public static IReadOnlyList<ParamChoice> FixedChoices(OperatorDef? op, OperatorParamDef param)
    {
        if (param.Choices is { Count: > 0 })
        {
            return param.Choices
                .Select(c => new ParamChoice(c.Value, string.IsNullOrWhiteSpace(c.Label) ? c.Value : c.Label!))
                .ToArray();
        }

        if (param.Enum is { Count: > 0 })
            return param.Enum.Select(v => new ParamChoice(v, v)).ToArray();

        var d = param.Default?.Trim();
        if (d is "true" or "false")
            return [new ParamChoice("false", "false"), new ParamChoice("true", "true")];

        return [];
    }

    public static string TooltipText(OperatorDef? op, OperatorParamDef param)
    {
        if (!string.IsNullOrWhiteSpace(param.Description))
            return param.Description.Trim();

        var choices = FixedChoices(op, param);
        if (choices.Count > 0)
            return $"可选值：{string.Join("、", choices.Select(c => c.Label))}";

        var head = string.IsNullOrWhiteSpace(param.DisplayName)
            ? param.Name
            : $"{param.DisplayName}（{param.Name}）";
        if (!string.IsNullOrWhiteSpace(param.Default))
            return $"{head}\n默认：{param.Default}";
        return head;
    }
}
