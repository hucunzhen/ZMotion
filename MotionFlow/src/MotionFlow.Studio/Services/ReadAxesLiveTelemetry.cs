using System.Globalization;
using MotionFlow.Core;

namespace MotionFlow.Studio.Services;

/// <summary>运行中 ReadAxes 的实时采样（采集窗曲线 + 流程图节点图例）。</summary>
public sealed class ReadAxesLiveTelemetry
{
    public const int MaxHistoryPoints = 240;
    public const int DefaultMaxTargetTrailPoses = 20000;
    /** maxTrailPoses=0 时 UI 侧仍保留硬上限，防止进程被 OOM 杀掉。 */
    public const int HardMaxTargetTrailPoses = 100_000;
    private readonly object _gate = new();
    private readonly Dictionary<string, NodeSeries> _byNode = new(StringComparer.Ordinal);

    public event Action? Changed;

    public static ReadOnlySpan<uint> AxisColors => [
        0xFF2563EB, 0xFFDC2626, 0xFF16A34A, 0xFFD97706, 0xFF7C3AED, 0xFF0891B2, 0xFFDB2777, 0xFF65A30D
    ];

    public void ClearAll()
    {
        lock (_gate)
            _byNode.Clear();
        Changed?.Invoke();
    }

    public void ResetNode(string nodeId)
    {
        lock (_gate)
        {
            _byNode.Remove(nodeId);
        }
        Changed?.Invoke();
    }

    public void UpdateTcpSpeed(string nodeId, double? speed)
    {
        lock (_gate)
            if (_byNode.TryGetValue(nodeId, out var series))
                series.TcpSpeedMmPerSec = speed;
    }

    public bool TryGetTcpSpeedMmPerSec(string nodeId, out double speed)
    {
        lock (_gate)
        {
            if (_byNode.TryGetValue(nodeId, out var series) && series.TcpSpeedMmPerSec.HasValue)
            {
                speed = series.TcpSpeedMmPerSec.Value;
                return true;
            }
        }

        speed = 0;
        return false;
    }

    public void Push(string nodeId, IReadOnlyList<AxisSample> samples, bool includeVelocity)
    {
        NodeSeries series;
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out series!))
            {
                series = new NodeSeries();
                _byNode[nodeId] = series;
            }

            series.IncludeVelocity = includeVelocity;
            foreach (var s in samples)
            {
                if (!series.Axes.TryGetValue(s.Axis, out var track))
                {
                    track = new AxisTrack(s.Axis);
                    series.Axes[s.Axis] = track;
                }
                track.Position = s.Position;
                track.Velocity = s.Velocity;
                track.History.Enqueue(s.Position);
                while (track.History.Count > MaxHistoryPoints)
                    track.History.Dequeue();
            }

        }

        Changed?.Invoke();
    }

    /// <summary>从 Native 后台缓冲批量追加轨迹点（UI 低频 Sync 时调用）。</summary>
    public void AppendTrailPoses(string nodeId, IReadOnlyList<ReadAxesHistorySync.PosePoint> poses,
        string latestAxesJson, bool includeVelocity, int maxTrailPoses = DefaultMaxTargetTrailPoses)
    {
        if (poses.Count == 0 && string.IsNullOrWhiteSpace(latestAxesJson))
            return;

        if (maxTrailPoses < 0)
            maxTrailPoses = 0;

        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series))
            {
                series = new NodeSeries();
                _byNode[nodeId] = series;
            }

            series.IncludeVelocity = includeVelocity;
            series.MaxTrailPoses = maxTrailPoses;
            var trimCap = maxTrailPoses > 0 ? maxTrailPoses : HardMaxTargetTrailPoses;
            foreach (var p in poses)
            {
                series.TargetTrail.Add(new TargetPose(p.X, p.Y, p.Z, p.RDeg));
                while (series.TargetTrail.Count > trimCap)
                {
                    series.TargetTrail.RemoveAt(0);
                    series.TrailVersion++;
                }
                series.TrailVersion++;
                EnqueueTrailSample(series, p);
            }

            if (!string.IsNullOrWhiteSpace(latestAxesJson))
            {
                foreach (var s in AxisSnapshotParser.ParseJson(latestAxesJson))
                {
                    if (!series.Axes.TryGetValue(s.Axis, out var track))
                    {
                        track = new AxisTrack(s.Axis);
                        series.Axes[s.Axis] = track;
                    }
                    track.Position = s.Position;
                    track.Velocity = s.Velocity;
                    if (poses.Count == 0)
                    {
                        track.History.Enqueue(s.Position);
                        while (track.History.Count > MaxHistoryPoints)
                            track.History.Dequeue();
                    }
                }
            }
        }

        Changed?.Invoke();
    }

    public IReadOnlyList<AxisLiveReading> GetReadings(string nodeId)
    {
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series))
                return [];
            return series.Axes.Values.OrderBy(a => a.Axis)
                .Select(a => new AxisLiveReading(a.Axis, a.Position, a.Velocity, series.IncludeVelocity,
                    AxisColors[a.Axis % AxisColors.Length]))
                .ToList();
        }
    }

    public IReadOnlyList<string> GetLegendLines(string nodeId)
    {
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series))
                return [];
            var lines = series.Axes.Values.OrderBy(a => a.Axis)
                .Select(a => FormatLegendLine(a, series.IncludeVelocity))
                .ToList();
            if (series.TcpSpeedMmPerSec is double tcpSp)
            {
                lines.Add("TCP " + tcpSp.ToString("0.0", CultureInfo.InvariantCulture) + " mm/s");
            }

            return lines;
        }
    }

    public int GetLegendLineCount(string nodeId) => GetLegendLines(nodeId).Count;

    public bool TryGetChartSeries(string nodeId, out IReadOnlyList<AxisChartSeries> chartSeries)
    {
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series) || series.Axes.Count == 0)
            {
                chartSeries = [];
                return false;
            }

            var list = new List<AxisChartSeries>();
            foreach (var track in series.Axes.Values.OrderBy(t => t.Axis))
            {
                var color = AxisColors[track.Axis % AxisColors.Length];
                list.Add(new AxisChartSeries(track.Axis, color, track.History.ToArray()));
            }
            chartSeries = list;
            return true;
        }
    }

    private static void EnqueueTrailSample(NodeSeries series, ReadAxesHistorySync.PosePoint p)
    {
        EnqueueAxisHistory(series, 0, p.X);
        EnqueueAxisHistory(series, 1, p.Y);
        EnqueueAxisHistory(series, 2, p.Z);
        EnqueueAxisHistory(series, 3, p.RDeg);
    }

    private static void EnqueueAxisHistory(NodeSeries series, int axis, double position)
    {
        if (!series.Axes.TryGetValue(axis, out var track))
        {
            track = new AxisTrack(axis);
            series.Axes[axis] = track;
        }
        track.Position = position;
        track.History.Enqueue(position);
        while (track.History.Count > MaxHistoryPoints)
            track.History.Dequeue();
    }

    private static string FormatLegendLine(AxisTrack track, bool includeVelocity)
    {
        var pos = track.Position.ToString("0.0000", CultureInfo.InvariantCulture);
        if (!includeVelocity || !track.Velocity.HasValue)
            return $"A{track.Axis}: {pos}";
        var vel = track.Velocity.Value.ToString("0.0000", CultureInfo.InvariantCulture);
        return $"A{track.Axis}: {pos}  v{vel}";
    }

    private sealed class NodeSeries
    {
        public bool IncludeVelocity { get; set; }
        /** 0 = 不裁剪 TargetTrail。 */
        public int MaxTrailPoses { get; set; }
        public Dictionary<int, AxisTrack> Axes { get; } = new();
        public List<TargetPose> TargetTrail { get; } = [];
        public int TrailVersion { get; set; }
        public double? TcpSpeedMmPerSec { get; set; }
    }

    private sealed class AxisTrack(int axis)
    {
        public int Axis { get; } = axis;
        public double Position { get; set; }
        public double? Velocity { get; set; }
        public Queue<double> History { get; } = new();
    }

    public readonly record struct AxisChartSeries(int Axis, uint ColorArgb, double[] History);

    public readonly record struct AxisLiveReading(int Axis, double Position, double? Velocity, bool ShowVelocity,
        uint ColorArgb);

    /// <summary>轴 0–2 为 XYZ；轴 3 常为螺旋线法向角（度）或姿态 R。</summary>
    public readonly record struct TargetPose(double X, double Y, double Z, double RDeg);

    public bool TryGetTargetPose(string nodeId, out TargetPose pose)
    {
        pose = default;
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series))
                return false;

            if (series.TargetTrail.Count > 0)
            {
                pose = series.TargetTrail[^1];
                return true;
            }

            static double Pos(Dictionary<int, AxisTrack> axes, int i)
                => axes.TryGetValue(i, out var t) ? t.Position : 0;

            if (series.Axes.Count == 0)
                return false;

            pose = new TargetPose(Pos(series.Axes, 0), Pos(series.Axes, 1), Pos(series.Axes, 2),
                Pos(series.Axes, 3));
            return true;
        }
    }

    public bool TryGetTargetTrail(string nodeId, out IReadOnlyList<TargetPose> trail)
    {
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series) || series.TargetTrail.Count == 0)
            {
                trail = [];
                return false;
            }

            trail = series.TargetTrail;
            return true;
        }
    }

    /// <summary>供 3D 轨迹增量渲染（版本号在每次追加轨迹点时递增）。</summary>
    public bool TryGetTargetTrailForRender(string nodeId, out IReadOnlyList<TargetPose> trail, out int trailVersion)
    {
        lock (_gate)
        {
            if (!_byNode.TryGetValue(nodeId, out var series) || series.TargetTrail.Count == 0)
            {
                trail = [];
                trailVersion = 0;
                return false;
            }

            trail = series.TargetTrail;
            trailVersion = series.TrailVersion;
            return true;
        }
    }

    public int GetTargetTrailCount(string nodeId)
    {
        lock (_gate)
        {
            return _byNode.TryGetValue(nodeId, out var series) ? series.TargetTrail.Count : 0;
        }
    }
}