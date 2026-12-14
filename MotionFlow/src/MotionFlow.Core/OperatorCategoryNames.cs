namespace MotionFlow.Core;

public static class OperatorCategoryNames
{
    public static string Display(string category) => category switch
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