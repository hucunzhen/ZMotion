namespace MotionFlow.Core;

public static class ReadAxesTrailTransform
{
    public static IReadOnlyList<ReadAxesHistorySync.PosePoint> MapPoses(
        IReadOnlyList<ReadAxesHistorySync.PosePoint> jointPoses, TcpOffsetKinematics4 kin)
    {
        if (jointPoses.Count == 0)
            return jointPoses;
        var list = new List<ReadAxesHistorySync.PosePoint>(jointPoses.Count);
        foreach (var p in jointPoses)
            list.Add(kin.JointTrailToTcp(p));
        return list;
    }
}