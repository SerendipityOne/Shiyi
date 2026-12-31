using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Threading;
using STranslate.Linux.ViewModels;

namespace STranslate.Linux.Views;

public partial class MainWindow : Window
{
    private readonly DispatcherTimer _releaseTimer = new() { Interval = TimeSpan.FromMinutes(5) };
    public event Action? SettingsRequested;
    public event Action? ScreenshotRequested;
    public event Action? Idle;
    public bool IsExiting { get; set; }
    public bool IsDialogOpen { get; set; }
    public MainViewModel ViewModel => (MainViewModel)DataContext!;

    /// <summary>用户关闭浮窗时先隐藏，只有连续隐藏满五分钟或退出时才真正关闭。</summary>
    public MainWindow()
    {
        InitializeComponent();
        KeyDown += (_, e) => { if (e.Key == Key.Escape) { Hide(); e.Handled = true; } };
        Deactivated += (_, _) => { if (!IsDialogOpen && !ViewModel.IsPinned && !IsExiting) Hide(); };
        Closing += (_, e) => { if (!IsExiting) { e.Cancel = true; Hide(); } };
        _releaseTimer.Tick += (_, _) => Idle?.Invoke();
        Opened += (_, _) => _releaseTimer.Stop();
        Closed += (_, _) => _releaseTimer.Stop();
    }

    /// <summary>截图可能在首次显示前就调用 Hide，取消截图后也要回收这个窗口。</summary>
    public override void Hide()
    {
        base.Hide();
        _releaseTimer.Start();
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
