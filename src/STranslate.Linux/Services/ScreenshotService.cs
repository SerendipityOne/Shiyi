using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using STranslate.Linux.Views;

namespace STranslate.Linux.Services;

public sealed class ScreenshotService
{
    private bool _isCapturing;
    public bool IsCapturing => _isCapturing;

    /// <summary>框选、裁剪和识别共用本次截图文件，结束时清理临时目录。</summary>
    public async Task<string?> CaptureAsync(MainWindow owner, Action<Window> activate, CancellationToken cancellationToken)
    {
        if (_isCapturing) return null;
        if (Environment.GetEnvironmentVariable("XDG_SESSION_TYPE") != "x11")
            throw new NotSupportedException("截图目前仅支持 X11 会话。");
        _isCapturing = true;
        var directory = Path.Combine(Path.GetTempPath(), "stranslate-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(directory, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
            var screen = owner.Screens.Primary ?? throw new IOException("无法获取屏幕信息。");
            if (owner.Screens.All.Count != 1) throw new NotSupportedException("当前版本仅验收了单显示器截图。");
            owner.Hide();
            // 先完成窗口隐藏与待处理渲染，再捕获底图；选区遮罩在底图之后出现。
            await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
            // shortcut: 当前 GNOME 收起动画需要 250ms；支持其他合成器时改用对应的截图同步接口。
            await Task.Delay(250, cancellationToken);
            var full = Path.Combine(directory, "screen.png");
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(90));
            await ProcessRunner.RunAsync("import", ["-silent", "-window", "root", full], timeout.Token);
            var selection = await SelectRegionAsync(full, screen, activate, cancellationToken);
            if (selection is null) return null;
            var rect = selection.Value;
            var cropped = Path.Combine(directory, "selection.png");
            await ProcessRunner.RunAsync("convert", [full, "-crop", $"{rect.Width}x{rect.Height}+{rect.X}+{rect.Y}", "+repage", cropped], timeout.Token);
            var text = await ProcessRunner.RunAsync("tesseract", [cropped, "stdout", "-l", "chi_sim+chi_tra+eng"], timeout.Token);
            if (string.IsNullOrWhiteSpace(text)) throw new InvalidDataException("选区中没有识别到文字，请选择清晰的中英文文本。");
            return text.Trim();
        }
        finally
        {
            _isCapturing = false;
            // 目录为本次操作独占创建，只清理本次截图，不保留屏幕或识别文本历史。
            if (Directory.Exists(directory)) Directory.Delete(directory, true);
        }
    }

    /// <summary>裁剪只需要文件和像素坐标，框选结束即释放全屏位图，避免与 OCR 进程同时占用内存。</summary>
    private static async Task<PixelRect?> SelectRegionAsync(string full, Screen screen, Action<Window> activate,
        CancellationToken cancellationToken)
    {
        using var bitmap = new Bitmap(full);
        var overlay = new ScreenshotWindow(bitmap)
        {
            Position = screen.Bounds.Position,
            Width = screen.Bounds.Width / screen.Scaling, Height = screen.Bounds.Height / screen.Scaling
        };
        overlay.Show();
        activate(overlay);
        overlay.Focus();
        using var closeOnCancel = cancellationToken.Register(() => Dispatcher.UIThread.Post(overlay.Close));
        return await overlay.Result;
    }
}
