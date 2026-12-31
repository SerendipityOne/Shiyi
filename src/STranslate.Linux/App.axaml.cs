using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;
using STranslate.Linux.Services;
using STranslate.Linux.ViewModels;
using STranslate.Linux.Views;

namespace STranslate.Linux;

public partial class App : Application
{
    private readonly SettingsStore _store = new();
    private readonly DesktopIntegration _integration = new();
    private readonly ScreenshotService _screenshots = new();
    private readonly CancellationTokenSource _exit = new();
    private readonly HttpClient _http = new() { Timeout = Timeout.InfiniteTimeSpan };
    private IClassicDesktopStyleApplicationLifetime _desktop = null!;
    private MainViewModel _viewModel = null!;
    private MainWindow _window = null!;
    private X11Hotkeys? _hotkeys;
    private sealed record Session(string Input, string Output, string Status);

    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    /// <summary>每个界面进程只创建一个主窗口，先恢复内存中的会话，再响应唤醒命令。</summary>
    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            _desktop = desktop;
            desktop.ShutdownMode = ShutdownMode.OnExplicitShutdown;
            try
            {
                var session = Console.ReadLine();
                var settings = _store.Load();
                _viewModel = new MainViewModel(new TranslationClient(_http), _store, settings);
                if (!string.IsNullOrEmpty(session))
                {
                    var last = JsonSerializer.Deserialize<Session>(session)!;
                    _viewModel.Input = last.Input;
                    _viewModel.Output = last.Output;
                    _viewModel.Status = last.Status;
                }
                _window = new MainWindow { DataContext = _viewModel };
                _window.SettingsRequested += ShowSettings;
                _window.ScreenshotRequested += () => HandleHotkey(HotkeyAction.Screenshot);
                _window.Idle += ReleaseIfIdle;
                desktop.Exit += (_, _) =>
                {
                    _exit.Cancel();
                    _viewModel.Stop();
                    _hotkeys?.Dispose();
                    _http.Dispose();
                    _store.Log("application.exit", "normal");
                };

                try
                {
                    _hotkeys = new X11Hotkeys(action => Dispatcher.UIThread.Post(() => HandleHotkey(action)));
                    _hotkeys.SetBindings(settings);
                }
                catch (Exception exception) { _viewModel.ReportError(exception); }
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
            // 配置异常时，托盘仍需能够唤起或关闭错误窗口。
            _ = Task.Run(ListenToHost);
        }
        base.OnFrameworkInitializationCompleted();
    }

    /// <summary>标准输入是后台持有的私有管道；后台退出导致 EOF 时同步结束界面。</summary>
    private void ListenToHost()
    {
        while (Console.ReadLine() is { } command)
        {
            if (command == "quit") break;
            Dispatcher.UIThread.Post(() => HandleCommand(command));
        }
        Dispatcher.UIThread.Post(Shutdown);
    }

    /// <summary>仅首次唤醒和托盘操作经过管道，界面存活期间的热键由 X11Hotkeys 直接处理。</summary>
    private void HandleCommand(string command)
    {
        if (_desktop.MainWindow is { } failure)
        {
            failure.Activate();
            return;
        }
        switch (command)
        {
            case "input": ShowInput(); break;
            case "selection": HandleHotkey(HotkeyAction.Selection); break;
            case "screenshot": HandleHotkey(HotkeyAction.Screenshot); break;
            case "settings": ShowInput(false); ShowSettings(); break;
            case "autostart":
                try { _integration.SetEnabled(!_integration.IsEnabled); }
                catch (Exception exception) { _viewModel.ReportError(exception); ShowInput(false); }
                ReportAutostart();
                break;
        }
    }

    /// <summary>待机快照只包含当前显示内容，避免传递密钥或持久化翻译历史。</summary>
    private void ReleaseIfIdle()
    {
        if (_screenshots.IsCapturing || _viewModel.IsBusy || _window.IsDialogOpen) return;
        var session = new Session(_viewModel.Input, _viewModel.Output, _viewModel.Status);
        Console.WriteLine("session " + JsonSerializer.Serialize(session));
        Shutdown();
    }

    /// <summary>允许窗口真正关闭，将图形资源随界面进程一并交还给系统。</summary>
    private void Shutdown()
    {
        if (_window is not null) _window.IsExiting = true;
        _desktop.Shutdown();
    }

    /// <summary>托盘的勾选状态以实际启动项为准。</summary>
    private void ReportAutostart() => Console.WriteLine(_integration.IsEnabled ? "autostart 1" : "autostart 0");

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
                if (_hotkeys is not null) Console.WriteLine("keys " + _hotkeys.IdleBindings);
                _integration.SetEnabled(autostart);
                ReportAutostart();
                _viewModel.Status = "设置已保存。";
            });
            var closed = dialog.ShowDialog(owner);
            ActivateWindow(dialog);
            await closed;
        }
        catch (Exception exception) { _viewModel.ReportError(exception); }
        finally { owner.IsDialogOpen = false; }
    }

    /// <summary>各唤醒入口共用鼠标附近的定位逻辑，截图期间保持浮窗隐藏。</summary>
    private void ShowInput(bool focus = true)
    {
        if (_screenshots.IsCapturing) return;
        var window = _window;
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

    /// <summary>等窗口映射后再向 X11 窗口管理器请求焦点。</summary>
    private void ActivateWindow(Window window)
    {
        window.Activate();
        Dispatcher.UIThread.Post(() =>
        {
            if (window.IsVisible && (window != _window || !_window.IsDialogOpen))
                _hotkeys?.FocusWindow(window);
        }, DispatcherPriority.Background);
    }

    /// <summary>首次唤起和后续热键共用同一取词、截图和翻译路径。</summary>
    private async void HandleHotkey(HotkeyAction action)
    {
        if (_window.IsDialogOpen || _screenshots.IsCapturing) return;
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
                text = await _screenshots.CaptureAsync(_window, ActivateWindow, _exit.Token);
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
