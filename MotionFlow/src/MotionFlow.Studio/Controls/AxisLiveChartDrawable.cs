using Microsoft.Maui.Graphics;
using MotionFlow.Studio.Services;

namespace MotionFlow.Studio.Controls;

public sealed class AxisLiveChartDrawable : IDrawable
{
    public Func<IReadOnlyList<ReadAxesLiveTelemetry.AxisChartSeries>>? GetSeries { get; set; }

    public void Draw(ICanvas canvas, RectF dirtyRect)
    {
        canvas.Antialias = true;
        canvas.FillColor = Color.FromArgb("#FAFBFC");
        canvas.FillRectangle(dirtyRect);

        var series = GetSeries?.Invoke();
        if (series is null || series.Count == 0)
        {
            canvas.FontSize = 13;
            canvas.FillColor = Color.FromArgb("#94A3B8");
            canvas.DrawString("等待轴数据…", dirtyRect, HorizontalAlignment.Center, VerticalAlignment.Center);
            return;
        }

        const float padL = 44f;
        const float padR = 12f;
        const float padT = 10f;
        const float padB = 22f;
        var plot = new RectF(dirtyRect.X + padL, dirtyRect.Y + padT,
            Math.Max(1, dirtyRect.Width - padL - padR), Math.Max(1, dirtyRect.Height - padT - padB));

        double yMin = double.PositiveInfinity;
        double yMax = double.NegativeInfinity;
        var maxLen = 0;
        foreach (var s in series)
        {
            maxLen = Math.Max(maxLen, s.History.Length);
            foreach (var v in s.History)
            {
                yMin = Math.Min(yMin, v);
                yMax = Math.Max(yMax, v);
            }
        }

        if (!double.IsFinite(yMin) || !double.IsFinite(yMax))
            return;
        if (Math.Abs(yMax - yMin) < 1e-6)
        {
            yMin -= 1;
            yMax += 1;
        }
        else
        {
            var margin = (yMax - yMin) * 0.08;
            yMin -= margin;
            yMax += margin;
        }

        DrawGrid(canvas, plot, yMin, yMax);

        foreach (var s in series)
        {
            if (s.History.Length < 2)
                continue;
            canvas.StrokeColor = Color.FromUint(s.ColorArgb);
            canvas.StrokeSize = 2f;
            var path = new PathF();
            for (var i = 0; i < s.History.Length; i++)
            {
                var t = s.History.Length <= 1 ? 0f : i / (float)(s.History.Length - 1);
                var x = plot.X + t * plot.Width;
                var y = MapY(s.History[i], yMin, yMax, plot);
                if (i == 0)
                    path.MoveTo(x, y);
                else
                    path.LineTo(x, y);
            }
            canvas.DrawPath(path);
        }

        canvas.FontSize = 10;
        canvas.FillColor = Color.FromArgb("#64748B");
        canvas.DrawString(yMax.ToString("F1"), plot.X - padL + 4, plot.Y - 2, padL - 8, 14,
            HorizontalAlignment.Right, VerticalAlignment.Center);
        canvas.DrawString(yMin.ToString("F1"), plot.X - padL + 4, plot.Bottom - 12, padL - 8, 14,
            HorizontalAlignment.Right, VerticalAlignment.Center);
        canvas.DrawString($"{maxLen} 点", plot.Right - 60, plot.Bottom + 4, 60, 14,
            HorizontalAlignment.Right, VerticalAlignment.Center);
    }

    private static void DrawGrid(ICanvas canvas, RectF plot, double yMin, double yMax)
    {
        canvas.StrokeColor = Color.FromArgb("#E2E8F0");
        canvas.StrokeSize = 1;
        canvas.DrawRectangle(plot);
        for (var i = 1; i <= 3; i++)
        {
            var y = plot.Y + plot.Height * i / 4f;
            canvas.DrawLine(plot.X, y, plot.Right, y);
        }
    }

    private static float MapY(double value, double yMin, double yMax, RectF plot)
    {
        var t = (value - yMin) / (yMax - yMin);
        return (float)(plot.Bottom - t * plot.Height);
    }
}