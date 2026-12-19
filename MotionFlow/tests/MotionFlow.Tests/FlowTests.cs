using MotionFlow.Core;
using MotionFlow.Interop;
using System.Text.Json;
using Xunit;

namespace MotionFlow.Tests;

// One class keeps the shared catalog and native runtime sequential.
public partial class FlowTests
{
    static FlowDocument Sample() => FlowDocument.FromJson(
        File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "helix-only.flow.json")));

    [Fact]
    public void SampleRoundTrips()
    {
        var flow = FlowDocument.FromJson(Sample().ToJson());
        Assert.Equal("helix-only", flow.Name);
        var node = Assert.Single(flow.Nodes);
        Assert.Equal("Traj.Helix", node.Type);
        Assert.Equal("50", node.Params["radius"]);
    }

    [Theory]
    [InlineData("{")]
    [InlineData("""{"nodes":42}""")]
    public void RejectsMalformedDocument(string json) =>
        Assert.Throws<JsonException>(() => FlowDocument.FromJson(json));

    [Theory]
    [InlineData("data", "", "pointsJson")]
    [InlineData("DATA", "input", "input")]
    public void PersistenceOnlyStripsDataInputs(string kind, string port, string target)
    {
        var sink = new FlowNode { Id = "b", Params = { [target] = "old", ["local"] = "keep" } };
        var doc = new FlowDocument {
            Nodes = [new() { Id = "a" }, sink],
            Edges = [new() { From = "a", To = "b", Kind = kind, ToPort = port },
                     new() { From = "a", To = "b", ToPort = "local" }]
        };
        Assert.True(FlowWiring.IsParamWired(doc, "b", target.ToUpperInvariant()));
        Assert.False(FlowWiring.IsParamWired(doc, "a", target));
        var saved = FlowDocument.FromJson(doc.ToJson()).Nodes[1];
        Assert.DoesNotContain(target, saved.Params.Keys);
        Assert.Equal("keep", saved.Params["local"]);
        Assert.Equal("old", sink.Params[target]);
    }

    [Fact]
    public void EmbeddedCatalogMatchesNative()
    {
        NativeLibraryBootstrap.Ensure();
        var json = NativeMotion.PtrToString(NativeMotion.MOTION_GetOperatorCatalogJson());
        var actual = OperatorCatalog.ParseDocument(json).Operators;
        static string[] Schema(IEnumerable<OperatorDef> ops) => ops.Select(o =>
            o.Type + JsonSerializer.Serialize(o.Params.OrderBy(p => p.Name, StringComparer.Ordinal)
                .Select(p => new { p.Name, p.Default, p.Enum, p.Choices }))).Order(StringComparer.Ordinal).ToArray();
        Assert.NotEmpty(actual);
        Assert.Equal(Schema(OperatorCatalog.Fallback()), Schema(actual));
    }

    [Fact]
    public void OfflineHelixRunsWithStepReport()
    {
        var doc = Sample();
        Assert.Equal("Traj.Helix", Assert.Single(doc.Nodes).Type);
        var steps = new List<string>();
        var result = FlowRunner.RunJson(doc.ToJson(), onStepJson: steps.Add);
        Assert.True(result.Success, result.Error);
        Assert.Equal(1, result.ExecutedNodes);
        Assert.Equal(2, steps.Count);
        using var start = JsonDocument.Parse(steps[0]);
        using var end = JsonDocument.Parse(steps[1]);
        Assert.Equal("start", start.RootElement.GetProperty("event").GetString());
        foreach (var step in new[] { start, end })
        {
            Assert.Equal(doc.Nodes[0].Id, step.RootElement.GetProperty("id").GetString());
            Assert.Equal("Traj.Helix", step.RootElement.GetProperty("type").GetString());
        }
        Assert.Equal(0, end.RootElement.GetProperty("rc").GetInt32());
    }

    public sealed class SimulatorFactAttribute : FactAttribute
    {
        public SimulatorFactAttribute()
        {
            if (Environment.GetEnvironmentVariable("MOTION_TEST_ZSIMU") != "1")
                Skip = "Set MOTION_TEST_ZSIMU=1 with local zsimu running.";
        }
    }

    [SimulatorFact]
    public void LocalSimulatorConnectsAndDisconnects()
    {
        NativeLibraryBootstrap.Ensure();
        Assert.Equal(0, PlatformConfigService.Initialize());
        var flow = SimulatorTcpFlow.Create(600);
        var result = FlowRunner.RunJson(flow.ToJson());
        Assert.True(result.Success, result.Error);
        Assert.Equal(4, result.ExecutedNodes);
        Assert.False(NativeRuntimeAxes.IsConnected);
        Assert.True(ReadAxesHistorySync.TryParse(NativeReadAxesHistory.Sync("feedback", 0), out var history));
        Assert.True(history.NewPoses.Count > 1);
        Assert.True(TcpOffsetKinematics4.TryFromDocument(flow, out var kin));
        var tcp = ReadAxesTrailTransform.MapPoses(history.NewPoses, kin);
        Assert.All(tcp, p => Assert.True(double.IsFinite(p.X) && double.IsFinite(p.Y) && double.IsFinite(p.Z)));
        Assert.True(ReadAxesHistorySync.TryParse(NativeReadAxesHistory.Sync("feedback", history.AckTotal), out var tail));
        Assert.Empty(tail.NewPoses);
    }

    const string Chain = """
        {"version":2,"nodes":[{"id":"a","type":"Flow.Delay","params":{"ms":"1"}},
        {"id":"b","type":"Flow.Delay","params":{"ms":"1"}}],"edges":[{"from":"a","to":"b","kind":"exec"}]}
        """;

    [Fact]
    public void RejectsCycle()
    {
        var doc = FlowDocument.FromJson(Chain);
        doc.Edges.Add(new() { From = "b", To = "a" });
        var result = FlowRunner.RunJson(doc.ToJson());
        Assert.False(result.Success);
        Assert.Contains("cycle", result.Error, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public async Task InterruptBetweenNodesThenRestart()
    {
        using var session = new FlowRunSession();
        using var gate = new ManualResetEventSlim();
        var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var run = session.StartAsync(Chain, onStepJson: json => {
            using var step = JsonDocument.Parse(json);
            if (!step.RootElement.TryGetProperty("rc", out _)) return;
            entered.TrySetResult();
            gate.Wait(TimeSpan.FromSeconds(10));
        });
        try
        {
            await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
            Assert.True(session.IsRunning);
            Assert.Throws<InvalidOperationException>(() => { _ = session.StartAsync(Chain); });
            session.Interrupt();
        }
        finally { gate.Set(); }
        var stopped = await run.WaitAsync(TimeSpan.FromSeconds(5));
        Assert.True(stopped.StoppedByUser);
        Assert.Equal(1, stopped.ExecutedNodes);
        Assert.False(session.IsRunning);
        var next = await session.StartAsync(Chain).WaitAsync(TimeSpan.FromSeconds(5));
        Assert.True(next.Success, next.Error);
        Assert.Equal(2, next.ExecutedNodes);
    }

    [Fact]
    public void DisposedSessionRejectsStart()
    {
        var session = new FlowRunSession();
        session.Dispose();
        session.Dispose();
        Assert.Throws<ObjectDisposedException>(() => { _ = session.StartAsync(Chain); });
    }
}
