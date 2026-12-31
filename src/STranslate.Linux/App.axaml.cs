using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Platform;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.Input;
using STranslate.Linux.Services;
using STranslate.Linux.ViewModels;
using STranslate.Linux.Views;

namespace STranslate.Linux;

public partial class App : Application
{
    private readonly SettingsStore _store = new();
    private MainViewModel _viewModel = null!;
    private MainWindow? _window;
    private HttpClient? _http;
    private X11Hotkeys? _hotkeys;
    private TrayIcon? _tray;
    private readonly DesktopIntegration _integration = new();
    private readonly ScreenshotService _screenshots = new();
    private readonly CancellationTokenSource _exit = new();
    private IClassicDesktopStyleApplicationLifetime? _desktop;
    private NativeMenuItem? _autostartItem;

    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    /// <summary>托盘和翻译会话随应用常驻，后台启动时延迟创建窗口。</summary>
    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            _desktop = desktop;
            desktop.ShutdownMode = ShutdownMode.OnExplicitShutdown;
            try
            {
                var settings = _store.Load();
                _http = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
                _viewModel = new MainViewModel(new TranslationClient(_http), _store, settings);
                CreateTray();
                try
                {
                    _hotkeys = new X11Hotkeys(action => Dispatcher.UIThread.Post(() => HandleHotkey(action)));
                    _hotkeys.SetBindings(settings);
                }
                catch (Exception exception) { _viewModel.ReportError(exception); }
                Program.Instance?.Listen(() => Dispatcher.UIThread.Post(() => ShowInput()),
                    exception => Dispatcher.UIThread.Post(() => _viewModel.ReportError(exception)));
                if (desktop.Args?.Contains("--background") != true)
                {
                    Dispatcher.UIThread.Post(() => ShowInput());
                }
                desktop.Exit += (_, _) =>
                {
                    _exit.Cancel(); _viewModel.Stop(); _hotkeys?.Dispose(); _tray?.Dispose(); _http.Dispose();
                    _store.Log("application.exit", "normal");
                };
                _store.Log("application.start", "x11");
            }
            catch (Exception exception)
            {
                _store.Log("startup.error", exception.GetType().Name);
                desktop.MainWindow = new Window
                {
                    Title = "STranslate 启动失败", Width = 520, Height = 230,
                    Content = new TextBlock { Text = "无法读取配置，原文件未被覆盖。\n" + exception.Message, TextWrapping = Avalonia.Media.TextWrapping.Wrap, Margin = new Thickness(24) }
                };
                desktop.MainWindow.Closed += (_, _) => desktop.Shutdown(1);
            }
        }
        base.OnFrameworkInitializationCompleted();
    }

    /// <summary>已关闭的窗口无法再次显示，重建时复用原会话及其后台翻译结果。</summary>
    private MainWindow GetOrCreateWindow()
    {
        if (_window is not null) return _window;

        var window = new MainWindow { DataContext = _viewModel };
        window.SettingsRequested += ShowSettings;
        window.ScreenshotRequested += () => HandleHotkey(HotkeyAction.Screenshot);
        window.Closed += (_, _) =>
        {
            window.DataContext = null;
            _window = null;
        };
        _window = window;
        return window;
    }

    /// <summary>设置对话框只能挂在当前可见的主窗口上。</summary>
    private async void ShowSettings()
    {
        var owner = _window;
        if (owner is not { IsVisible: true, IsDialogOpen: false }) return;
        owner.IsDialogOpen = true;
        try
        {
            var dialog = new SettingsWindow(_viewModel.Settings, _integration.IsEnabled, (settings, autostart) =>
            {
                var previous = _viewModel.Settings;
                _hotkeys?.SetBindings(settings);
                try { _store.Save(settings); }
                catch { _hotkeys?.SetBindings(previous); throw; }
                _viewModel.UpdateSettings(settings);
                _integration.SetEnabled(autostart);
                if (_autostartItem is not null) _autostartItem.IsChecked = _integration.IsEnabled;
                _viewModel.Status = "设置已保存。";
            });
            var closed = dialog.ShowDialog(owner);
            ActivateWindow(dialog);
            await closed;
        }
        catch (Exception exception) { _viewModel.ReportError(exception); }
        finally { owner.IsDialogOpen = false; }
    }

    /// <summary>无主窗口时也允许托盘切换自启和退出程序。</summary>
    private void CreateTray()
    {
        var menu = new NativeMenu();
        var show = new NativeMenuItem("打开翻译窗口") { Command = new RelayCommand(() => ShowInput()) };
        var settings = new NativeMenuItem("设置") { Command = new RelayCommand(() => { ShowInput(false); ShowSettings(); }) };
        _autostartItem = new NativeMenuItem("登录自动启动")
        {
            ToggleType = NativeMenuItemToggleType.CheckBox, IsChecked = _integration.IsEnabled
        };
        _autostartItem.Click += (_, _) =>
        {
            try { _integration.SetEnabled(!_integration.IsEnabled); }
            catch (Exception exception) { _viewModel.ReportError(exception); ShowInput(false); }
            _autostartItem.IsChecked = _integration.IsEnabled;
        };
        menu.Items.Add(show); menu.Items.Add(settings); menu.Items.Add(_autostartItem);
        menu.Items.Add(new NativeMenuItemSeparator());
        menu.Items.Add(new NativeMenuItem("退出程序") { Command = new RelayCommand(() =>
        {
            if (_window is not null) _window.IsExiting = true;
            _desktop!.Shutdown();
        }) });
        _tray = new TrayIcon
        {
            Icon = new WindowIcon(AssetLoader.Open(new Uri("avares://STranslate.Linux/Assets/app.ico"))),
            ToolTipText = "STranslate Linux", Menu = menu, IsVisible = true,
            Command = new RelayCommand(() => ShowInput())
        };
        TrayIcon.SetIcons(this, new TrayIcons { _tray });
    }

    /// <summary>各唤醒入口共用鼠标附近的定位逻辑，截图期间保持浮窗隐藏。</summary>
    private void ShowInput(bool focus = true)
    {
        if (_screenshots.IsCapturing) return;
        var window = GetOrCreateWindow();
        var point = _hotkeys?.GetPointerPosition() ?? new PixelPoint(80, 80);
        var screen = window.Screens.ScreenFromPoint(point) ?? window.Screens.Primary;
        if (screen is not null)
        {
            var area = screen.WorkingArea;
            var frameExtra = window.FrameSize is { } frame ? frame.Height - window.ClientSize.Height : 40;
            window.MaxWidth = area.Width / screen.Scaling;
            window.MaxHeight = area.Height / screen.Scaling - frameExtra;
            var width = (int)(window.Width * screen.Scaling);
            var height = (int)((window.Height + frameExtra) * screen.Scaling);
            window.Position = new PixelPoint(
                Math.Clamp(point.X + 16, area.X, Math.Max(area.X, area.Right - width)),
                Math.Clamp(point.Y + 16, area.Y, Math.Max(area.Y, area.Bottom - height)));
        }
        window.Show(); ActivateWindow(window);
        if (focus) window.FocusInput();
    }

    private void ActivateWindow(Window window)
    {
        window.Activate();
        Dispatcher.UIThread.Post(() =>
        {
            if (window.IsVisible && (window != _window || !_window.IsDialogOpen))
                _hotkeys?.FocusWindow(window);
        }, DispatcherPriority.Background);
    }

    /// <summary>取词可在无窗口时开始，截图需要窗口提供屏幕信息。</summary>
    private async void HandleHotkey(HotkeyAction action)
    {
        if (_window?.IsDialogOpen == true || _screenshots.IsCapturing) return;
        try
        {
            if (action == HotkeyAction.Input) { ShowInput(); return; }
            string? text;
            if (action == HotkeyAction.Selection)
            {
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(_exit.Token);
                timeout.CancelAfter(TimeSpan.FromSeconds(3));
                text = await ProcessRunner.RunAsync("xclip", ["-selection", "primary", "-out"], timeout.Token);
                if (string.IsNullOrWhiteSpace(text)) throw new InvalidOperationException("没有有效的选中文字，请选中文字或手动粘贴。");
            }
            else
            {
                text = await _screenshots.CaptureAsync(GetOrCreateWindow(), ActivateWindow, _exit.Token);
                if (text is null) { _viewModel.Status = "已取消截图。"; return; }
            }
            _viewModel.Input = text;
            ShowInput(false);
            await _viewModel.TranslateAsync();
        }
        catch (OperationCanceledException)
        {
            if (!_exit.IsCancellationRequested) { _viewModel.Status = "取词或截图超时，请重试。"; ShowInput(false); }
        }
        catch (Exception exception)
        {
            _viewModel.ReportError(exception);
            ShowInput(false);
        }
    }
}
