using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using STranslate.Linux.ViewModels;

namespace STranslate.Linux.Views;

public partial class MainWindow : Window
{
    public event Action? SettingsRequested;
    public event Action? ScreenshotRequested;
    public bool IsExiting { get; set; }
    public bool IsDialogOpen { get; set; }
    public MainViewModel ViewModel => (MainViewModel)DataContext!;

    public MainWindow()
    {
        InitializeComponent();
        KeyDown += (_, e) => { if (e.Key == Key.Escape) { Hide(); e.Handled = true; } };
        Deactivated += (_, _) => { if (!IsDialogOpen && !ViewModel.IsPinned && !IsExiting) Hide(); };
        Closing += (_, e) => { if (!IsExiting) { e.Cancel = true; Hide(); } };
    }

    public void FocusInput() => InputBox.Focus();
    private void SettingsClick(object? sender, RoutedEventArgs e) => SettingsRequested?.Invoke();
    private void ScreenshotClick(object? sender, RoutedEventArgs e) => ScreenshotRequested?.Invoke();

    private async void PasteClick(object? sender, RoutedEventArgs e)
    {
        try
        {
            var text = await Clipboard!.TryGetTextAsync();
            if (string.IsNullOrEmpty(text)) ViewModel.Status = "剪贴板中没有文字。";
            else InputBox.Text = text;
        }
        catch (Exception exception) { ViewModel.ReportError(exception); }
    }

    private async void CopyClick(object? sender, RoutedEventArgs e)
    {
        try
        {
            if (string.IsNullOrEmpty(ViewModel.Output)) { ViewModel.Status = "没有可复制的译文。"; return; }
            await Clipboard!.SetTextAsync(ViewModel.Output);
            ViewModel.Status = "译文已复制。";
        }
        catch (Exception exception) { ViewModel.ReportError(exception); }
    }
}
