namespace MotionFlow.Core;

public static class OperatorCategoryNames
{
    public static string Display(string category)
    {
        if (string.IsNullOrWhiteSpace(category))
            return category;
        if (OperatorCatalog.Categories.TryGetValue(category, out var display)
            && !string.IsNullOrWhiteSpace(display))
            return display;
        return category switch
        {
            "Motion" => "运动控制",
            "IO" => "数字 IO",
            "Safety" => "安全监控",
            "Flow" => "流程控制",
            "Traj" => "轨迹生成",
            "Data" => "数据处理",
            _ => category
        };
    }
}
