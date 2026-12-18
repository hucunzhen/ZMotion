using System.Text.Json;
using MotionFlow.Interop;

namespace MotionFlow.Studio.Pages;

/// <summary>不经过流程图，直接操作 SharedMotionBoard（连接、读轴、限位、停机等）。</summary>
public partial class ControllerConsolePage : ContentPage
{
    private IDispatcherTimer? _pollTimer;
    private EventHandler? _pollTick;
    private bool _busy;

    private static readonly string[] LinkOptions = ["monitor", "simulator", "rtsys", "ethernet", "local"];

    public ControllerConsolePage()
    {
        InitializeComponent();
        LinkPicker.ItemsSource = LinkOptions;
        LinkPicker.SelectedIndex = 0;
        PositionSourcePicker.ItemsSource = new[] { "mpos", "dpos" };
        PositionSourcePicker.SelectedIndex = 0;
    }

    protected override void OnAppearing()
    {
        base.OnAppearing();
        NativeLibraryBootstrap.Ensure();
        RefreshConnectionStatus();
        if (AutoPollSwitch.IsToggled)
            StartPollTimer();
    }

    protected override void OnDisappearing()
    {
        StopPollTimer();
        base.OnDisappearing();
    }

    private void RefreshConnectionStatus()
    {
        ConnStatusLabel.Text = NativeRuntimeAxes.IsConnected
            ? "已连接 — 可与流程运行共用会话；流程 Disconnect 后此处也需重新连接。"
            : "未连接 — 请先连接或运行流程中的「连接控制器」。";
    }

    private async void OnConnect(object? sender, EventArgs e)
        => await RunOpAsync("连接", () => MotionRuntimeInvoke.Invoke("Motion.Connect", new Dictionary<string, string>
        {
            ["link"] = LinkOptions[Math.Clamp(LinkPicker.SelectedIndex, 0, LinkOptions.Length - 1)],
            ["endpoint"] = EndpointEntry.Text?.Trim() ?? "127.0.0.1",
            ["timeoutMs"] = "5000",
            ["units"] = string.IsNullOrWhiteSpace(UnitsEntry.Text) ? "1000" : UnitsEntry.Text.Trim()
        }), _ => RefreshConnectionStatus());

    private async void OnDisconnect(object? sender, EventArgs e)
        => await RunOpAsync("断开", () => MotionRuntimeInvoke.Invoke("Motion.Disconnect"), _ => RefreshConnectionStatus());

    private async void OnReadAxes(object? sender, EventArgs e) => await ReadAxesAsync();

    private async Task ReadAxesAsync()
    {
        if (!int.TryParse(AxisCountEntry.Text, out var axisCount) || axisCount <= 0)
            axisCount = 4;
        var posSrc = PositionSourcePicker.SelectedIndex == 1 ? "dpos" : "mpos";
        await RunOpAsync("读轴", () => MotionRuntimeInvoke.Invoke("Motion.ReadAxes", new Dictionary<string, string>
        {
            ["axisCount"] = axisCount.ToString(),
            ["includeVelocity"] = "true",
            ["positionSource"] = posSrc
        }), r =>
        {
            var text = !string.IsNullOrWhiteSpace(r.AxisDataJson) ? FormatAxisJson(r.AxisDataJson) : r.Message;
            AxesEditor.Text = text;
        });
    }

    private async void OnReadLimits(object? sender, EventArgs e)
    {
        var axis = LimitAxisEntry.Text?.Trim() ?? "0";
        await RunOpAsync("读限位", () => MotionRuntimeInvoke.Invoke("Motion.ReadLimits", new Dictionary<string, string>
        {
            ["axis"] = axis
        }), r => LimitsEditor.Text = PrettyJson(r.DataJson));
    }

    private async void OnSetLimits(object? sender, EventArgs e)
    {
        var p = new Dictionary<string, string> { ["axis"] = LimitAxisEntry.Text?.Trim() ?? "0" };
        AddIfPresent(p, "fwdIn", FwdInEntry.Text);
        AddIfPresent(p, "revIn", RevInEntry.Text);
        AddIfPresent(p, "datumIn", DatumInEntry.Text);
        AddIfPresent(p, "fsLimit", FsLimitEntry.Text);
        AddIfPresent(p, "rsLimit", RsLimitEntry.Text);
        await RunOpAsync("设限位", () => MotionRuntimeInvoke.Invoke("Motion.SetLimits", p),
            r => LimitsEditor.Text = PrettyJson(r.DataJson));
    }

    private async void OnMoveAbs(object? sender, EventArgs e)
        => await RunOpAsync("绝对移动", () => MotionRuntimeInvoke.Invoke("Motion.MoveAbs", new Dictionary<string, string>
        {
            ["axis"] = MoveAxisEntry.Text?.Trim() ?? "0",
            ["position"] = MovePosEntry.Text?.Trim() ?? "0",
            ["speed"] = MoveSpeedEntry.Text?.Trim() ?? "100"
        }));

    private async void OnHome(object? sender, EventArgs e)
        => await RunOpAsync("回原点", () => MotionRuntimeInvoke.Invoke("Motion.Home", new Dictionary<string, string>
        {
            ["axis"] = HomeAxisEntry.Text?.Trim() ?? "0",
            ["mode"] = HomeModeEntry.Text?.Trim() ?? "0",
            ["speed"] = HomeSpeedEntry.Text?.Trim() ?? "50"
        }));

    private async void OnReadAlarm(object? sender, EventArgs e)
        => await RunOpAsync("读报警", () => MotionRuntimeInvoke.Invoke("Motion.ReadAlarm", new Dictionary<string, string>
        {
            ["axis"] = AlarmAxisEntry.Text?.Trim() ?? "-1"
        }), r => AppendLogLine("报警: " + r.DataJson));

    private async void OnClearAlarm(object? sender, EventArgs e)
        => await RunOpAsync("清报警", () => MotionRuntimeInvoke.Invoke("Motion.ClearAlarm", new Dictionary<string, string>
        {
            ["axis"] = AlarmAxisEntry.Text?.Trim() ?? "-1"
        }));

    private async void OnStop(object? sender, EventArgs e)
        => await RunOpAsync("运动停止", () => MotionRuntimeInvoke.Invoke("Motion.Stop", new Dictionary<string, string>
        {
            ["axis"] = string.IsNullOrWhiteSpace(StopAxisEntry.Text) ? "-1" : StopAxisEntry.Text.Trim(),
            ["emergency"] = "false"
        }));

    private async void OnEmergencyStop(object? sender, EventArgs e)
        => await RunOpAsync("急停", () => MotionRuntimeInvoke.Invoke("Motion.Stop", new Dictionary<string, string>
        {
            ["axis"] = string.IsNullOrWhiteSpace(StopAxisEntry.Text) ? "-1" : StopAxisEntry.Text.Trim(),
            ["emergency"] = "true"
        }));

    private async void OnReadDigitalIn(object? sender, EventArgs e)
        => await RunOpAsync("读DI", () => MotionRuntimeInvoke.Invoke("Motion.ReadDigitalIn", new Dictionary<string, string>
        {
            ["bit"] = DiBitEntry.Text?.Trim() ?? "0",
            ["count"] = DiCountEntry.Text?.Trim() ?? "8"
        }), r => AppendLogLine("DI: " + r.DataJson));

    private void OnAutoPollToggled(object? sender, ToggledEventArgs e)
    {
        if (e.Value)
            StartPollTimer();
        else
            StopPollTimer();
    }

    private void StartPollTimer()
    {
        StopPollTimer();
        if (!int.TryParse(PollMsEntry.Text, out var ms) || ms < 50)
            ms = 500;
        _pollTimer = Dispatcher.CreateTimer();
        _pollTimer.Interval = TimeSpan.FromMilliseconds(ms);
        _pollTick = async (_, _) =>
        {
            if (_busy || !NativeRuntimeAxes.IsConnected)
                return;
            await ReadAxesAsync();
        };
        _pollTimer.Tick += _pollTick;
        _pollTimer.Start();
    }

    private void StopPollTimer()
    {
        if (_pollTimer is null)
            return;
        _pollTimer.Stop();
        if (_pollTick is not null)
            _pollTimer.Tick -= _pollTick;
        _pollTick = null;
        _pollTimer = null;
    }

    private async Task RunOpAsync(string title, Func<MotionRuntimeInvoke.Result> work, Action<MotionRuntimeInvoke.Result>? onSuccess = null)
    {
        if (_busy)
            return;
        _busy = true;
        ConnectBtn.IsEnabled = false;
        try
        {
            var result = await Task.Run(work);
            MainThread.BeginInvokeOnMainThread(() =>
            {
                if (result.Ok)
                {
                    AppendLogLine($"[{title}] {result.Message}");
                    onSuccess?.Invoke(result);
                }
                else
                    AppendLogLine($"[{title}] 失败 rc={result.Rc}: {result.Error}");
            });
        }
        catch (Exception ex)
        {
            MainThread.BeginInvokeOnMainThread(() => AppendLogLine($"[{title}] 异常: {ex.Message}"));
        }
        finally
        {
            MainThread.BeginInvokeOnMainThread(() =>
            {
                _busy = false;
                ConnectBtn.IsEnabled = true;
                RefreshConnectionStatus();
            });
        }
    }

    private void AppendLogLine(string line)
    {
        void Write()
        {
            var stamp = DateTime.Now.ToString("HH:mm:ss");
            LogEditor.Text += $"[{stamp}] {line}{Environment.NewLine}";
            LogEditor.CursorPosition = LogEditor.Text.Length;
        }

        if (MainThread.IsMainThread)
            Write();
        else
            MainThread.BeginInvokeOnMainThread(Write);
    }

    private static void AddIfPresent(Dictionary<string, string> map, string key, string? value)
    {
        if (!string.IsNullOrWhiteSpace(value))
            map[key] = value.Trim();
    }

    private static string PrettyJson(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return "";
        try
        {
            using var doc = JsonDocument.Parse(raw);
            return JsonSerializer.Serialize(doc, new JsonSerializerOptions { WriteIndented = true });
        }
        catch
        {
            return raw;
        }
    }

    private static string FormatAxisJson(string json)
    {
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return PrettyJson(json);
            var lines = new List<string>();
            foreach (var el in doc.RootElement.EnumerateArray())
            {
                var axis = el.TryGetProperty("axis", out var a) ? a.GetInt32() : 0;
                var pos = el.TryGetProperty("position", out var p) ? p.GetDouble() : 0;
                var kind = el.TryGetProperty("positionKind", out var k) ? k.GetString() : "pos";
                var vel = el.TryGetProperty("velocity", out var v) ? v.GetDouble() : (double?)null;
                lines.Add(vel.HasValue
                    ? $"轴{axis}  {kind}={pos:F4}  vel={vel.Value:F4}"
                    : $"轴{axis}  {kind}={pos:F4}");
            }
            return string.Join(Environment.NewLine, lines);
        }
        catch
        {
            return json;
        }
    }
}