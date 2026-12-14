using System.ComponentModel;
using System.Globalization;
using System.Runtime.CompilerServices;

namespace MotionFlow.Studio.Controls;

public sealed class AxisLegendItem : INotifyPropertyChanged
{
    private string _positionText = "—";
    private string _velocityText = "—";

    public int AxisIndex { get; private set; }
    public uint ColorArgb { get; private set; }
    public string AxisTitle { get; private set; } = "";
    public bool ShowVelocity { get; private set; }

    public Color SwatchColor => Color.FromUint(ColorArgb);

    public string PositionText
    {
        get => _positionText;
        private set
        {
            if (_positionText == value)
                return;
            _positionText = value;
            OnPropertyChanged();
        }
    }

    public string VelocityText
    {
        get => _velocityText;
        private set
        {
            if (_velocityText == value)
                return;
            _velocityText = value;
            OnPropertyChanged();
        }
    }

    public void UpdateFrom(int axis, uint colorArgb, double position, double? velocity, bool showVelocity)
    {
        if (AxisIndex != axis || ColorArgb != colorArgb)
        {
            AxisIndex = axis;
            ColorArgb = colorArgb;
            AxisTitle = $"轴 {axis}";
            ShowVelocity = showVelocity;
            OnPropertyChanged(nameof(AxisTitle));
            OnPropertyChanged(nameof(SwatchColor));
            OnPropertyChanged(nameof(ShowVelocity));
        }

        PositionText = position.ToString("F3", CultureInfo.InvariantCulture);
        VelocityText = showVelocity && velocity.HasValue
            ? velocity.Value.ToString("F3", CultureInfo.InvariantCulture)
            : "—";
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    private void OnPropertyChanged([CallerMemberName] string? name = null)
        => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}