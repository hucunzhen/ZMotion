using MotionFlow.Core;
using System.Text.Json;
using Xunit;

namespace MotionFlow.Tests;

public partial class FlowTests
{
    static readonly string[] Curves = ["Traj.Ellipse", "Traj.SineWave", "Traj.FigureEight", "Traj.Rose"];

    static MotionFlow.Interop.NativeFlowRunResult Generate(string type, Dictionary<string,string> parameters)
    {
        var doc = new FlowDocument { Nodes = [new() { Id = "curve", Type = type, Params = parameters }] };
        return FlowRunner.RunJson(doc.ToJson());
    }

    static double[][] Points(string type, Dictionary<string,string> parameters)
    {
        var result = Generate(type, parameters);
        Assert.True(result.Success, result.Error);
        var store = new FlowPointSeriesStore();
        store.LoadFromReport(result.ReportJson);
        return store.All[FlowPointSeriesStore.RefKey("curve", "pointsJson")];
    }

    [Theory]
    [InlineData("Traj.Ellipse", 90, 0, 12)]
    [InlineData("Traj.SineWave", 30, -16.6666667, 12)]
    [InlineData("Traj.FigureEight", 45, 14.1421356, 12)]
    [InlineData("Traj.Rose", 36, 0, 0)]
    public void CurveGeometry(string type, int index, double x, double y)
    {
        var p = Points(type, new());
        Assert.Equal(361, p.Length);
        Assert.InRange(Math.Abs(p[index][0]-x), 0, 0.0001);
        Assert.InRange(Math.Abs(p[index][1]-y), 0, 0.0001);
        if (type == "Traj.SineWave")
        {
            Assert.Equal(-20, p[0][0]);
            Assert.Equal(20, p[^1][0]);
        }
        else Assert.Equal(p[0], p[^1]);
    }

    [Fact]
    public void PlanePreservesNonParticipatingAxes()
    {
        var p = Points("Traj.Ellipse", new() { ["plane"]="YZ", ["centerJson"]="[1,2,3,4]", ["segments"]="24" });
        Assert.Equal(25, p.Length);
        Assert.Equal(new double[] {1,22,3,4}, p[0]);
        Assert.All(p, row => { Assert.Equal(1,row[0]); Assert.Equal(4,row[3]); });
    }

    [Theory]
    [InlineData("width", "0")]
    [InlineData("axisCount", "1")]
    [InlineData("segments", "10001")]
    [InlineData("segments", "12abc")]
    [InlineData("plane", "AB")]
    [InlineData("order", "0")]
    public void RejectInvalidRose(string key, string value)
    {
        var result = Generate("Traj.Rose", new() { [key]=value });
        Assert.False(result.Success);
        Assert.Contains("Invalid plane", result.Error);
    }

    [Fact]
    public void RenderNativeSamples()
    {
        var catalog = OperatorCatalog.Fallback();
        var curves = Curves.Select(type => {
            var op = catalog.Single(o => o.Type == type);
            var points = Points(type, op.Params.ToDictionary(p => p.Name, p => p.Default!));
            Assert.Equal(361, points.Length);
            return new { type, name = op.DisplayName, points };
        }).ToArray();
        var page = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "curves.html"));
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "preview.html"),
            page.Replace("/*DATA*/", JsonSerializer.Serialize(curves)));
    }
}
