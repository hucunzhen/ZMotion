using System.Windows;

namespace PlatformConfig.Editor;

public partial class SimplePromptDialog : Window
{
    public string ResultText { get; private set; } = "";

    public SimplePromptDialog(string prompt, string defaultValue, bool multiline, string[]? comboItems)
    {
        InitializeComponent();
        PromptLabel.Text = prompt;
        if (comboItems is { Length: > 0 })
        {
            InputCombo.Visibility = Visibility.Visible;
            foreach (var c in comboItems)
                InputCombo.Items.Add(c);
            InputCombo.Text = defaultValue;
            InputCombo.SelectedItem = defaultValue;
        }
        else
        {
            InputBox.Visibility = Visibility.Visible;
            InputBox.Text = defaultValue;
            InputBox.AcceptsReturn = multiline;
            if (multiline)
                InputBox.MinHeight = 80;
        }
    }

    private void OnOk(object sender, RoutedEventArgs e)
    {
        ResultText = InputCombo.Visibility == Visibility.Visible
            ? (InputCombo.Text ?? "").Trim()
            : InputBox.Text.Trim();
        DialogResult = true;
    }
}