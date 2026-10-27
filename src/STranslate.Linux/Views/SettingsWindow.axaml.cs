using Avalonia.Controls;
using Avalonia.Interactivity;
using STranslate.Linux.Models;

namespace STranslate.Linux.Views;

public partial class SettingsWindow : Window
{
    private readonly AppSettings _original = null!;
    private readonly Action<AppSettings, bool> _save = null!;

    public SettingsWindow() => InitializeComponent();

    public SettingsWindow(AppSettings settings, bool autostart, Action<AppSettings, bool> save) : this()
    {
        _original = settings;
        _save = save;
        EndpointBox.Text = settings.Endpoint;
        ModelBox.Text = settings.Model;
        KeyBox.Text = settings.ApiKey;
        InputHotkeyBox.Text = settings.InputHotkey;
        SelectionHotkeyBox.Text = settings.SelectionHotkey;
        OcrHotkeyBox.Text = settings.OcrHotkey;
        AutostartBox.IsChecked = autostart;
        KeyDown += (_, e) => { if (e.Key == Avalonia.Input.Key.Escape) Close(); };
    }

    private void SaveClick(object? sender, RoutedEventArgs e)
    {
        try
        {
            var settings = _original with
            {
                Endpoint = EndpointBox.Text?.Trim() ?? "", Model = ModelBox.Text?.Trim() ?? "",
                ApiKey = KeyBox.Text?.Trim() ?? "", InputHotkey = InputHotkeyBox.Text?.Trim() ?? "",
                SelectionHotkey = SelectionHotkeyBox.Text?.Trim() ?? "", OcrHotkey = OcrHotkeyBox.Text?.Trim() ?? ""
            };
            _save(settings, AutostartBox.IsChecked == true);
            Close();
        }
        catch (Exception exception) { ErrorLabel.Text = exception.Message; }
    }
    private void CancelClick(object? sender, RoutedEventArgs e) => Close();
}
