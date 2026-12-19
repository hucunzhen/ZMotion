using MotionFlow.Core;
using MotionFlow.Interop;
using Xunit;
using Pose = MotionFlow.Core.ReadAxesHistorySync.PosePoint;

namespace MotionFlow.Tests;

public partial class FlowTests
{
    public sealed class TcpPathFactAttribute : FactAttribute
    {
        public TcpPathFactAttribute()
        {
            if (Environment.GetEnvironmentVariable("MOTION_TEST_TCP_PATH") != "1")
                Skip = "Set MOTION_TEST_TCP_PATH=1 to run motion on local zsimu.";
        }
    }

    [Fact]
    public void SelectionHonorsSubsetAndRejectsInvalidTypes()
    {
        Assert.Equal(new[] {"SineWave","Rose"}, SimulatorPathCheck.Selection("SineWave,Rose,Rose"));
        Assert.Throws<ArgumentException>(() => SimulatorPathCheck.Selection(""));
        Assert.Throws<ArgumentException>(() => SimulatorPathCheck.Selection("Ellipse,Motion.Connect"));
    }

    [TcpPathFact]
    public async Task TcpPathRoundTrip()
    {
        bool reported = false;
        try
        {
            NativeLibraryBootstrap.Ensure();
            Assert.Equal(0, PlatformConfigService.Initialize());
            var batch = await SimulatorPathCheck.RunBatchAsync(
                flow =>
                {
                    var dispatch = Assert.Single(flow.Nodes, node => node.Id == "dispatch");
                    Assert.Equal("Motion.DispatchPathBuffer", dispatch.Type);
                    Assert.Equal("pvt", dispatch.Params["interpMode"]);
                    Assert.Equal("1", dispatch.Params["pvtTickMs"]);
                    Assert.Equal("false", dispatch.Params["append"]);
                    Assert.Equal("true", dispatch.Params["waitComplete"]);
                    return Task.Run(() => FlowRunner.RunJson(flow.ToJson()));
                }, Console.WriteLine);
            reported = true;
            Console.WriteLine(batch);
            Assert.True(batch.Passed == batch.Total,batch.ToString());
        }
        catch (Exception ex) when (!reported)
        {
            SimulatorPathCheck.FailureReport(ex.Message);
            throw;
        }
        finally
        {
            if (NativeRuntimeAxes.IsConnected)
                MotionRuntimeInvoke.Invoke("Motion.Disconnect");
        }
    }

    [Theory]
    [InlineData(5.0, true)]
    [InlineData(4.0, false)]
    [InlineData(6.4, false)]
    [InlineData(0.0, false)]
    public void SpeedUsesOnlyAxisFeedback(double velocity, bool passes)
    {
        var poses = Enumerable.Range(0,101).Select(i=>new Pose(i,0,0,0)).ToArray();
        var v = poses.Select(_ => new double[]{-velocity,0,0,0}).ToArray();
        var result = SimulatorPathCheck.MeasureSpeed(poses,v,new TcpOffsetKinematics4(),5);
        Assert.Equal(passes,result.Passed);
        Assert.Equal(velocity,result.Peak,6);
    }

    [Fact]
    public void RotationCanCancelOrAddToTranslation()
    {
        TcpOffsetKinematics4.TryFromFlowParams(new Dictionary<string,string>{
            ["toolOffsetJson"]="[10,0,0]", ["rotAbout"]="Z", ["rotAxis"]="3" },out var kin);
        var pose=new Pose(0,0,0,90);
        Assert.Equal(0,kin.FromMspeedSample(pose,[5,0,0,90/Math.PI])!.Value,6);
        Assert.Equal(10,kin.FromMspeedSample(pose,[5,0,0,-90/Math.PI])!.Value,6);
    }

    [Fact]
    public void MissingSpeedCannotFallBackToPositionDifferences()
    {
        Pose[] p=[new(0,0,0,0),new(1,0,0,0)];
        var kin=new TcpOffsetKinematics4();
        Assert.Throws<InvalidOperationException>(() => SimulatorPathCheck.MeasureSpeed(p,[],kin,5));
        Assert.Throws<InvalidOperationException>(() => SimulatorPathCheck.MeasureSpeed(p,[null,null],kin,5));
        Assert.Null(kin.FromMspeedSample(p[0],[0,0,double.NaN,0]));
    }

    [Fact]
    public void SampleRatioExcludesEndsButPeakIncludesThem()
    {
        var p=Enumerable.Range(0,101).Select(i=>new Pose(i,0,0,0)).ToArray();
        var v=p.Select(_=>new double[]{3,4,0,0}).ToArray();
        v[0]=[7,0,0,0];
        v[50]=[0,0,0,0];
        var result=SimulatorPathCheck.MeasureSpeed(p,v,new TcpOffsetKinematics4(),5);
        Assert.Equal(90.0/91,result.Ratio,6);
        Assert.False(result.Passed);
    }

    [Fact]
    public void TcpComparisonRejectsStationaryIncompleteAndDisplacedTrails()
    {
        var plan = Enumerable.Range(0,73).Select(i => new Pose(
            5*Math.Cos(i*Math.PI/36),3*Math.Sin(i*Math.PI/36),10,0)).ToArray();
        Assert.True(SimulatorPathCheck.Compare(plan,plan).Passed);
        Assert.False(SimulatorPathCheck.Compare(plan,Enumerable.Repeat(plan[0],100).ToArray()).Passed);
        Assert.False(SimulatorPathCheck.Compare(plan,plan[..60]).Passed);
        Assert.False(SimulatorPathCheck.Compare(plan,plan.Reverse().ToArray()).Passed);
        Assert.False(SimulatorPathCheck.Compare(plan,plan[..37].Concat(plan[..36].Reverse()).ToArray()).Passed);
        Assert.False(SimulatorPathCheck.Compare(plan,plan.Select(p => p with { Z=11 }).ToArray()).Passed);
    }
}
